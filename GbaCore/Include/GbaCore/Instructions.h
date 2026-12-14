#pragma once

#include <cstdint>

namespace Gba
{
	class Bus;
	class Cpu;
}

namespace Gba::Op
{
	// Top byte of ARM B and BL with condition AL.
	constexpr uint8_t BranchAlways = 0xEA;
	constexpr uint8_t BranchWithLinkAlways = 0xEB;

	void MoveImmediate(Cpu& cpu, uint32_t opcode);
	void OrImmediate(Cpu& cpu, uint32_t opcode);
	void MoveShiftLeft(Cpu& cpu, uint32_t opcode);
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
