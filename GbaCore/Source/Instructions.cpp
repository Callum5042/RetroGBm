#include "GbaCore/Instructions.h"
#include "GbaCore/Bus.h"
#include "GbaCore/Cpu.h"

#include <bit>

namespace Gba::Op
{
	void MoveImmediate(Cpu& cpu, uint32_t opcode)
	{
		const uint8_t destination = (opcode >> 12) & 0xF;
		const int rotation = 2 * ((opcode >> 8) & 0xF);
		const uint32_t value = std::rotr(opcode & 0xFFu, rotation);
		cpu.SetRegister(destination, value);
		if (destination != 15)
		{
			cpu.ProgramCounter += 4;
		}
	}

	void Push(Cpu& cpu, Bus& bus, uint16_t registers)
	{
		// The lowest numbered register goes at the new stack pointer.
		cpu.StackPointer -= 4 * std::popcount(registers);
		uint32_t address = cpu.StackPointer;
		for (uint8_t i = 0; i <= 14; ++i)
		{
			if (registers & (1u << i))
			{
				bus.WriteWord(address, cpu.GetRegister(i));
				address += 4;
			}
		}

		cpu.ProgramCounter += 4;
	}

	void Branch(Cpu& cpu, uint32_t opcode)
	{
		cpu.ProgramCounter = BranchTarget(cpu.ProgramCounter, opcode);
	}

	void BranchWithLink(Cpu& cpu, uint32_t opcode)
	{
		// Save the address of the following ARM instruction before changing PC.
		cpu.LinkRegister = cpu.ProgramCounter + 4;
		Branch(cpu, opcode);
	}
}
