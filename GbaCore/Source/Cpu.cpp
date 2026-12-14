#include "GbaCore/Cpu.h"
#include "GbaCore/Instructions.h"

namespace Gba
{
	uint32_t Cpu::GetRegister(uint8_t index) const
	{
		switch (index)
		{
			case 13: return StackPointer;
			case 14: return LinkRegister;
			case 15: return ProgramCounter;
			default: return Registers.at(index);
		}
	}

	void Cpu::SetRegister(uint8_t index, uint32_t value)
	{
		switch (index)
		{
			case 13: StackPointer = value; break;
			case 14: LinkRegister = value; break;
			case 15: ProgramCounter = value & (Thumb ? ~1u : ~3u); break;
			default: Registers.at(index) = value; break;
		}
	}

	bool Cpu::GetFlag(CpuFlag flag) const
	{
		return (m_Flags & static_cast<uint32_t>(flag)) != 0;
	}

	void Cpu::SetFlag(CpuFlag flag, bool value)
	{
		const auto mask = static_cast<uint32_t>(flag);
		m_Flags = value ? m_Flags | mask : m_Flags & ~mask;
	}

	bool Cpu::ConditionPassed(uint8_t condition) const
	{
		const bool n = GetFlag(CpuFlag::Negative);
		const bool z = GetFlag(CpuFlag::Zero);
		const bool c = GetFlag(CpuFlag::Carry);
		const bool v = GetFlag(CpuFlag::Overflow);
		switch (condition)
		{
			case 0x0: return z;              // EQ
			case 0x1: return !z;             // NE
			case 0x2: return c;              // CS
			case 0x3: return !c;             // CC
			case 0x4: return n;              // MI
			case 0x5: return !n;             // PL
			case 0x6: return v;              // VS
			case 0x7: return !v;             // VC
			case 0x8: return c && !z;        // HI
			case 0x9: return !c || z;        // LS
			case 0xA: return n == v;         // GE
			case 0xB: return n != v;         // LT
			case 0xC: return !z && n == v;   // GT
			case 0xD: return z || n != v;    // LE
			case 0xE: return true;           // AL
			default: return false;
		}
	}

	bool Cpu::ExecuteThumb(uint16_t opcode)
	{
		if ((opcode & 0xF800) == 0x2000)
		{
			Op::ThumbMoveImmediate(*this, opcode);
			return true;
		}
		if ((opcode & 0xFF00) == 0x4600 && (opcode & 0xC0) != 0)
		{
			Op::ThumbMoveHigh(*this, opcode);
			return true;
		}
		if ((opcode & 0xFF87) == 0x4700)
		{
			Op::BranchExchange(*this, (opcode >> 3) & 15);
			return true;
		}
		if ((opcode & 0xF000) == 0xA000)
		{
			Op::ThumbLoadAddress(*this, opcode);
			return true;
		}
		return false;
	}

	bool Cpu::Execute(Bus& bus, uint32_t opcode)
	{
		if (Thumb)
		{
			return ExecuteThumb(static_cast<uint16_t>(opcode));
		}

		const uint8_t condition = static_cast<uint8_t>(opcode >> 28);
		if (condition == 0xF) // Reserved on ARMv4T
		{
			return false;
		}
		if (!ConditionPassed(condition))
		{
			ProgramCounter += 4;
			return true;
		}

		opcode &= 0x0FFFFFFF;
		if ((opcode & 0x0FFFFFF0) == 0x012FFF10)
		{
			Op::BranchExchange(*this, opcode & 15);
			return true;
		}
		if ((opcode >> 12) == 0x328F)
		{
			Op::WriteFlagsImmediate(*this, opcode);
			return true;
		}

		const bool restoreStatus = (opcode & 0x0010F000) == 0x0010F000;
		// Immediate data processing. S with destination PC requires an SPSR.
		if ((opcode >> 25) == 1 && !restoreStatus)
		{
			const uint32_t operation = (opcode >> 21) & 15;
			if ((operation == 0xD || operation == 0xF) && (opcode & 0x000F0000))
			{
				return false; // MOV and MVN require Rn = 0.
			}
			switch (operation)
			{
				case 0x2: Op::SubtractImmediate(*this, opcode); break;
				case 0x4: Op::AddImmediate(*this, opcode); break;
				case 0x5: Op::AddWithCarryImmediate(*this, opcode); break;
				case 0x6: Op::SubtractWithCarryImmediate(*this, opcode); break;
				case 0xA:
					if ((opcode & 0x0010F000) != 0x00100000)
					{
						return false; // CMP requires S = 1 and Rd = 0.
					}
					Op::CompareImmediate(*this, opcode);
					break;
				case 0xC: Op::OrImmediate(*this, opcode); break;
				case 0xD: Op::MoveImmediate(*this, opcode); break;
				case 0xF: Op::MoveNotImmediate(*this, opcode); break;
				default: return false;
			}
			return true;
		}

		// Register operand with an immediate shift, or a register shift
		// with bit 7 clear and a non-PC shift count register.
		const bool validShift = !(opcode & 0x10) || (!(opcode & 0x80) && ((opcode >> 8) & 15) != 15);
		if ((opcode & 0x0FEF0000) == 0x01A00000 && !restoreStatus && validShift)
		{
			Op::MoveRegister(*this, opcode);
			return true;
		}
		if ((opcode & 0x0FF0F000) == 0x01500000 && validShift)
		{
			Op::CompareRegister(*this, opcode);
			return true;
		}

		// STRH with a positive immediate or register offset, no writeback.
		const bool immediateOffset = (opcode & 0x0FF000F0) == 0x01C000B0;
		const bool registerOffset = (opcode & 0x0FF00FF0) == 0x018000B0 && (opcode & 15) != 15;
		if ((immediateOffset || registerOffset) && ((opcode >> 12) & 15) != 15)
		{
			return Op::StoreHalfword(*this, bus, opcode);
		}

		// STMDB sp!, {registers}. Leave empty lists and
		// lists containing SP or PC for their ARM7-specific handling.
		const uint16_t registers = static_cast<uint16_t>(opcode);
		if ((opcode >> 16) == 0x92D && registers != 0 && (registers & 0xA000) == 0)
		{
			return Op::Push(*this, bus, registers);
		}

		// LDMIA sp!, {registers}, including returns via PC.
		if ((opcode >> 16) == 0x8BD && registers != 0 && (registers & 0x2000) == 0)
		{
			return Op::Pop(*this, bus, registers);
		}

		switch (opcode >> 24)
		{
			case 0xA:
				Op::Branch(*this, opcode);
				return true;
			case 0xB:
				Op::BranchWithLink(*this, opcode);
				return true;
			default:
				return false;
		}
	}
}
