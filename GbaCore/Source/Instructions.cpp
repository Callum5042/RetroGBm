#include "GbaCore/Instructions.h"
#include "GbaCore/Bus.h"
#include "GbaCore/Cpu.h"

#include <bit>

namespace Gba::Op
{
	static uint32_t Immediate(uint32_t opcode)
	{
		const int rotation = 2 * ((opcode >> 8) & 0xF);
		return std::rotr(opcode & 0xFFu, rotation);
	}

	static uint32_t Operand(const Cpu& cpu, uint8_t index)
	{
		return index == 15 ? cpu.ProgramCounter + 8 : cpu.GetRegister(index);
	}

	void WriteFlagsImmediate(Cpu& cpu, uint32_t opcode)
	{
		// MSR CPSR_f, #imm replaces all four condition flags.
		const uint32_t value = Immediate(opcode);
		for (CpuFlag flag : { CpuFlag::Negative, CpuFlag::Zero, CpuFlag::Carry, CpuFlag::Overflow })
		{
			cpu.SetFlag(flag, (value & static_cast<uint32_t>(flag)) != 0);
		}
		cpu.ProgramCounter += 4;
	}

	static void WriteLogicalResult(Cpu& cpu, uint32_t opcode, uint32_t value, bool carry)
	{
		const uint8_t destination = (opcode >> 12) & 0xF;
		cpu.SetRegister(destination, value);
		if (opcode & (1u << 20))
		{
			cpu.SetFlag(CpuFlag::Negative, (value >> 31) != 0);
			cpu.SetFlag(CpuFlag::Zero, value == 0);
			cpu.SetFlag(CpuFlag::Carry, carry);
		}
		if (destination != 15)
		{
			cpu.ProgramCounter += 4;
		}
	}

	static bool ImmediateCarry(const Cpu& cpu, uint32_t opcode, uint32_t immediate)
	{
		return (opcode & 0xF00) ? (immediate >> 31) != 0 : cpu.GetFlag(CpuFlag::Carry);
	}

	void MoveImmediate(Cpu& cpu, uint32_t opcode)
	{
		const uint32_t value = Immediate(opcode);
		WriteLogicalResult(cpu, opcode, value, ImmediateCarry(cpu, opcode, value));
	}

	void OrImmediate(Cpu& cpu, uint32_t opcode)
	{
		const uint32_t immediate = Immediate(opcode);
		const uint32_t value = Operand(cpu, (opcode >> 16) & 15) | immediate;
		WriteLogicalResult(cpu, opcode, value, ImmediateCarry(cpu, opcode, immediate));
	}

	void MoveShiftLeft(Cpu& cpu, uint32_t opcode)
	{
		const uint32_t value = Operand(cpu, opcode & 15);
		const uint32_t shift = (opcode >> 7) & 31;
		const bool carry = shift ? ((value >> (32 - shift)) & 1) != 0 : cpu.GetFlag(CpuFlag::Carry);
		WriteLogicalResult(cpu, opcode, value << shift, carry);
	}

	bool StoreHalfword(Cpu& cpu, Bus& bus, uint32_t opcode)
	{
		const uint32_t offset = (opcode & (1u << 22))
			? ((opcode >> 4) & 0xF0) | (opcode & 0xF)
			: cpu.GetRegister(opcode & 15);
		const uint32_t address = Operand(cpu, (opcode >> 16) & 15) + offset;
		const auto value = static_cast<uint16_t>(cpu.GetRegister((opcode >> 12) & 15));
		if (!bus.WriteHalfword(address, value))
		{
			return false;
		}
		cpu.ProgramCounter += 4;
		return true;
	}

	bool Push(Cpu& cpu, Bus& bus, uint16_t registers)
	{
		// The lowest numbered register goes at the new stack pointer.
		const uint32_t size = 4 * std::popcount(registers);
		if (!bus.CanAccessStack(cpu.StackPointer - size, size))
		{
			return false;
		}
		cpu.StackPointer -= size;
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
		return true;
	}

	bool Pop(Cpu& cpu, Bus& bus, uint16_t registers)
	{
		const uint32_t size = 4 * std::popcount(registers);
		if (!bus.CanAccessStack(cpu.StackPointer, size))
		{
			return false;
		}
		for (uint8_t i = 0; i < 16; ++i)
		{
			if (registers & (1u << i))
			{
				cpu.SetRegister(i, bus.ReadWord(cpu.StackPointer).value());
				cpu.StackPointer += 4;
			}
		}
		if (!(registers & 0x8000))
		{
			cpu.ProgramCounter += 4;
		}
		return true;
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
