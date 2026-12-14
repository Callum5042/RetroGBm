#pragma once

#include <array>
#include <cstdint>

namespace Gba
{
	class Bus;

	class Cpu
	{
	public:
		std::array<uint32_t, 13> Registers = {}; // R0-R12
		uint32_t StackPointer = 0; // R13
		uint32_t ProgramCounter = 0;
		uint32_t LinkRegister = 0; // R14

		uint32_t GetRegister(uint8_t index) const;
		void SetRegister(uint8_t index, uint32_t value);
		// False leaves PC on the instruction we couldn't execute.
		bool Execute(Bus& bus, uint32_t opcode);
	};
}
