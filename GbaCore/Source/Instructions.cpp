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
		return index == 15 ? cpu.ProgramCounter + (cpu.Thumb ? 4 : 8) : cpu.GetRegister(index);
	}

	void BranchExchange(Cpu& cpu, uint8_t source)
	{
		const uint32_t target = Operand(cpu, source);
		cpu.Thumb = (target & 1) != 0;
		cpu.SetRegister(15, target);
	}

	void ThumbMoveImmediate(Cpu& cpu, uint16_t opcode)
	{
		const uint32_t value = opcode & 0xFF;
		cpu.SetRegister((opcode >> 8) & 7, value);
		cpu.SetFlag(CpuFlag::Negative, false);
		cpu.SetFlag(CpuFlag::Zero, value == 0);
		cpu.ProgramCounter += 2;
	}

	void ThumbMoveHigh(Cpu& cpu, uint16_t opcode)
	{
		const uint8_t destination = ((opcode >> 4) & 8) | (opcode & 7);
		cpu.SetRegister(destination, Operand(cpu, (opcode >> 3) & 15));
		if (destination != 15)
		{
			cpu.ProgramCounter += 2;
		}
	}

	void ThumbLoadAddress(Cpu& cpu, uint16_t opcode)
	{
		// PC-relative Thumb addresses use the word-aligned visible PC.
		const uint32_t base = (opcode & 0x800) ? cpu.StackPointer : ((cpu.ProgramCounter + 4) & ~3u);
		cpu.SetRegister((opcode >> 8) & 7, base + (opcode & 0xFF) * 4);
		cpu.ProgramCounter += 2;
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

	static void SetResultFlags(Cpu& cpu, uint32_t value, bool carry)
	{
		cpu.SetFlag(CpuFlag::Negative, (value >> 31) != 0);
		cpu.SetFlag(CpuFlag::Zero, value == 0);
		cpu.SetFlag(CpuFlag::Carry, carry);
	}

	static void WriteDestination(Cpu& cpu, uint32_t opcode, uint32_t value)
	{
		const uint8_t destination = (opcode >> 12) & 0xF;
		cpu.SetRegister(destination, value);
		if (destination != 15)
		{
			cpu.ProgramCounter += 4;
		}
	}

	static uint32_t AddWithCarry(Cpu& cpu, uint32_t opcode, uint32_t right, bool carryIn)
	{
		const uint32_t left = Operand(cpu, (opcode >> 16) & 15);
		const uint64_t sum = uint64_t(left) + right + carryIn;
		const uint32_t result = static_cast<uint32_t>(sum);
		if (opcode & (1u << 20))
		{
			SetResultFlags(cpu, result, (sum >> 32) != 0);
			// Signed overflow requires equal input signs and a different result sign.
			cpu.SetFlag(CpuFlag::Overflow, (~(left ^ right) & (left ^ result) & 0x80000000u) != 0);
		}
		return result;
	}

	void AddImmediate(Cpu& cpu, uint32_t opcode)
	{
		WriteDestination(cpu, opcode, AddWithCarry(cpu, opcode, Immediate(opcode), false));
	}

	void AddWithCarryImmediate(Cpu& cpu, uint32_t opcode)
	{
		WriteDestination(cpu, opcode, AddWithCarry(cpu, opcode, Immediate(opcode), cpu.GetFlag(CpuFlag::Carry)));
	}

	void SubtractImmediate(Cpu& cpu, uint32_t opcode)
	{
		// A - B = A + ~B + 1. Carry out means no borrow.
		WriteDestination(cpu, opcode, AddWithCarry(cpu, opcode, ~Immediate(opcode), true));
	}

	void SubtractWithCarryImmediate(Cpu& cpu, uint32_t opcode)
	{
		WriteDestination(cpu, opcode, AddWithCarry(cpu, opcode, ~Immediate(opcode), cpu.GetFlag(CpuFlag::Carry)));
	}

	void CompareImmediate(Cpu& cpu, uint32_t opcode)
	{
		AddWithCarry(cpu, opcode, ~Immediate(opcode), true);
		cpu.ProgramCounter += 4;
	}

	static void WriteResult(Cpu& cpu, uint32_t opcode, uint32_t value, bool carry)
	{
		if (opcode & (1u << 20))
		{
			SetResultFlags(cpu, value, carry);
		}
		WriteDestination(cpu, opcode, value);
	}

	static bool ImmediateCarry(const Cpu& cpu, uint32_t opcode, uint32_t immediate)
	{
		return (opcode & 0xF00) ? (immediate >> 31) != 0 : cpu.GetFlag(CpuFlag::Carry);
	}

	void MoveImmediate(Cpu& cpu, uint32_t opcode)
	{
		const uint32_t value = Immediate(opcode);
		WriteResult(cpu, opcode, value, ImmediateCarry(cpu, opcode, value));
	}

	void MoveNotImmediate(Cpu& cpu, uint32_t opcode)
	{
		const uint32_t value = Immediate(opcode);
		WriteResult(cpu, opcode, ~value, ImmediateCarry(cpu, opcode, value));
	}

	void OrImmediate(Cpu& cpu, uint32_t opcode)
	{
		const uint32_t immediate = Immediate(opcode);
		const uint32_t value = Operand(cpu, (opcode >> 16) & 15) | immediate;
		WriteResult(cpu, opcode, value, ImmediateCarry(cpu, opcode, immediate));
	}

	void MoveShiftLeft(Cpu& cpu, uint32_t opcode)
	{
		const uint32_t value = Operand(cpu, opcode & 15);
		const uint32_t shift = (opcode >> 7) & 31;
		const bool carry = shift ? ((value >> (32 - shift)) & 1) != 0 : cpu.GetFlag(CpuFlag::Carry);
		WriteResult(cpu, opcode, value << shift, carry);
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
