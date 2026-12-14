#pragma once

#include <array>
#include <cstdint>

namespace Gba
{
	class Bus;

	enum class CpuFlag : uint32_t
	{
		Negative = 1u << 31,
		Zero = 1u << 30,
		Carry = 1u << 29,
		Overflow = 1u << 28
	};

	class Cpu
	{
	public:
		std::array<uint32_t, 13> Registers = {}; // R0-R12
		uint32_t StackPointer = 0; // R13
		uint32_t ProgramCounter = 0;
		uint32_t LinkRegister = 0; // R14
		bool Thumb = false; // CPSR T bit

		uint32_t GetRegister(uint8_t index) const;
		void SetRegister(uint8_t index, uint32_t value);
		bool GetFlag(CpuFlag flag) const;
		void SetFlag(CpuFlag flag, bool value);

		// False leaves PC on the instruction we couldn't execute.
		bool Execute(Bus& bus, uint32_t opcode);

	private:
		uint32_t m_Flags = 0; // CPSR bits 31-28 (NZCV)
		bool ConditionPassed(uint8_t condition) const;
		bool ExecuteThumb(uint16_t opcode);
	};
}
