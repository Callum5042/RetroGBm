#include "GbaCore/Cpu.h"
#include "GbaCore/Instructions.h"

#include <utility>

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
			case 15: ProgramCounter = value & (IsThumb() ? ~1u : ~3u); break;
			default: Registers.at(index) = value; break;
		}
	}

	bool Cpu::GetFlag(CpuFlag flag) const
	{
		return (m_Cpsr & static_cast<uint32_t>(flag)) != 0;
	}

	void Cpu::SetFlag(CpuFlag flag, bool value)
	{
		const auto mask = static_cast<uint32_t>(flag);
		m_Cpsr = value ? m_Cpsr | mask : m_Cpsr & ~mask;
	}

	void Cpu::SetThumb(bool thumb)
	{
		m_Cpsr = thumb ? m_Cpsr | 0x20u : m_Cpsr & ~0x20u;
	}

	bool Cpu::SetCpsr(uint32_t value)
	{
		size_t bank;
		switch (value & 0x1F)
		{
			case 0x10: // User and System share registers.
			case 0x1F: bank = 0; break;
			case 0x11: bank = 1; break; // FIQ
			case 0x12: bank = 2; break; // IRQ
			case 0x13: bank = 3; break; // Supervisor
			case 0x17: bank = 4; break; // Abort
			case 0x1B: bank = 5; break; // Undefined
			default: return false;
		}

		if (bank != m_Bank)
		{
			if (bank == 1 || m_Bank == 1)
			{
				for (size_t i = 0; i < m_AlternateHigh.size(); ++i)
				{
					std::swap(Registers[8 + i], m_AlternateHigh[i]);
				}
			}
			m_Banks[m_Bank].sp = StackPointer;
			m_Banks[m_Bank].lr = LinkRegister;
			m_Bank = bank;
			StackPointer = m_Banks[bank].sp;
			LinkRegister = m_Banks[bank].lr;
		}
		m_Cpsr = value;
		return true;
	}

	bool Cpu::WriteStatus(bool saved, uint32_t fields, uint32_t value)
	{
		if (saved && !HasSpsr()) return false;

		uint32_t mask = (fields & 8) ? 0xF0000000u : 0;
		if ((fields & 1) && (m_Cpsr & 0x1F) != 0x10)
		{
			// Only BX and exception returns can change the active T bit.
			mask |= saved ? 0xFFu : 0xDFu;
		}
		if (saved)
		{
			m_Banks[m_Bank].savedStatus = (GetSpsr() & ~mask) | (value & mask);
			return true;
		}
		return SetCpsr((m_Cpsr & ~mask) | (value & mask));
	}

	bool Cpu::RestoreStatus()
	{
		return HasSpsr() && SetCpsr(GetSpsr());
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
		if (IsThumb())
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
		if ((opcode & 0x0FBF0FFF) == 0x010F0000)
		{
			return Op::ReadStatus(*this, opcode);
		}
		if ((opcode & 0x0FB0FFF0) == 0x0120F000 || (opcode & 0x0FB0F000) == 0x0320F000)
		{
			return Op::WriteStatus(*this, opcode);
		}

		if ((opcode & 0x0FC000F0) == 0x00000090)
		{
			return Op::Multiply(*this, opcode);
		}
		if ((opcode & 0x0F8000F0) == 0x00800090)
		{
			return Op::MultiplyLong(*this, opcode);
		}

		// Bits 7 and 4 both set in the register form select other instruction
		// families (including halfword transfers and multiplies).
		const bool immediate = (opcode >> 25) == 1;
		const bool shiftedRegister = (opcode >> 25) == 0 && (opcode & 0x90) != 0x90;
		if (immediate || shiftedRegister)
		{
			return Op::DataProcessing(*this, opcode);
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
