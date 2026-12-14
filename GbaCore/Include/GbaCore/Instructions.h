#pragma once

#include <cstdint>

namespace Gba
{
	class Bus;
	class Cpu;
}

namespace Gba::Op
{
	// The cartridge header expects an unconditional B.
	constexpr uint8_t BranchAlways = 0xEA;

	bool ReadStatus(Cpu& cpu, uint32_t opcode);
	bool WriteStatus(Cpu& cpu, uint32_t opcode);
	bool DataProcessing(Cpu& cpu, uint32_t opcode);
	bool Multiply(Cpu& cpu, uint32_t opcode);
	bool MultiplyLong(Cpu& cpu, uint32_t opcode);
	void BranchExchange(Cpu& cpu, uint8_t source);
	void ThumbMoveImmediate(Cpu& cpu, uint16_t opcode);
	void ThumbMoveHigh(Cpu& cpu, uint16_t opcode);
	void ThumbLoadAddress(Cpu& cpu, uint16_t opcode);
	bool StoreHalfword(Cpu& cpu, Bus& bus, uint32_t opcode);
	bool Push(Cpu& cpu, Bus& bus, uint16_t registers);
	bool Pop(Cpu& cpu, Bus& bus, uint16_t registers);
	void Branch(Cpu& cpu, uint32_t opcode);
	void BranchWithLink(Cpu& cpu, uint32_t opcode);

	constexpr uint32_t BranchTarget(uint32_t pc, uint32_t opcode)
	{
		// ARM reads PC two words ahead. Sign-extend the 24-bit word displacement.
		const int32_t offset = static_cast<int32_t>(opcode << 8) >> 8;
		return pc + 8 + offset * 4;
	}
}
