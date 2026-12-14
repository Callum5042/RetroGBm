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

	void Cpu::Execute(Bus& bus, uint32_t opcode)
	{
		// MOV immediate, condition AL, S clear.
		if ((opcode >> 16) == 0xE3A0)
		{
			Op::MoveImmediate(*this, opcode);
			return;
		}

		// STMDB sp!, {registers} with condition AL. Leave empty lists and
		// lists containing SP or PC for their ARM7-specific handling.
		const uint16_t registers = static_cast<uint16_t>(opcode);
		if ((opcode >> 16) == 0xE92D && registers != 0 && (registers & 0xA000) == 0)
		{
			Op::Push(*this, bus, registers);
			return;
		}

		switch (opcode >> 24)
		{
			case Op::BranchAlways:
				Op::Branch(*this, opcode);
				break;
			case Op::BranchWithLinkAlways:
				Op::BranchWithLink(*this, opcode);
				break;
			default:
				// Keep fetching sequentially for instructions we don't implement yet.
				ProgramCounter += 4;
				break;
		}
	}
}
