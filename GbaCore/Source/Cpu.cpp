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
			case 15: ProgramCounter = value & ~3u; break; // ARM state
			default: Registers.at(index) = value; break;
		}
	}

	bool Cpu::Execute(Bus& bus, uint32_t opcode)
	{
		// MOV immediate, condition AL, S clear.
		if ((opcode >> 16) == 0xE3A0)
		{
			Op::MoveImmediate(*this, opcode);
			return true;
		}

		if ((opcode >> 20) == 0xE38)
		{
			Op::OrImmediate(*this, opcode);
			return true;
		}

		// MOV register with an immediate logical shift left.
		if ((opcode & 0xFFFF0070) == 0xE1A00000)
		{
			Op::MoveShiftLeft(*this, opcode);
			return true;
		}

		// STRH with a positive immediate or register offset, no writeback.
		const bool immediateOffset = (opcode & 0xFFF000F0) == 0xE1C000B0;
		const bool registerOffset = (opcode & 0xFFF00FF0) == 0xE18000B0 && (opcode & 15) != 15;
		if ((immediateOffset || registerOffset) && ((opcode >> 12) & 15) != 15)
		{
			return Op::StoreHalfword(*this, bus, opcode);
		}

		// STMDB sp!, {registers} with condition AL. Leave empty lists and
		// lists containing SP or PC for their ARM7-specific handling.
		const uint16_t registers = static_cast<uint16_t>(opcode);
		if ((opcode >> 16) == 0xE92D && registers != 0 && (registers & 0xA000) == 0)
		{
			return Op::Push(*this, bus, registers);
		}

		// LDMIA sp!, {registers}, including returns via PC.
		if ((opcode >> 16) == 0xE8BD && registers != 0 && (registers & 0x2000) == 0)
		{
			return Op::Pop(*this, bus, registers);
		}

		switch (opcode >> 24)
		{
			case Op::BranchAlways:
				Op::Branch(*this, opcode);
				return true;
			case Op::BranchWithLinkAlways:
				Op::BranchWithLink(*this, opcode);
				return true;
			default:
				return false;
		}
	}
}
