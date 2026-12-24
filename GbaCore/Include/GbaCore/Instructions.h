#pragma once

#include <cstdint>
#include <optional>

namespace Gba
{
	class Bus;
	class Cpu;
}

namespace Gba::Op
{
	// The cartridge header expects an unconditional B.
	constexpr uint8_t BranchAlways = 0xEA;

	// Run the BIOS function a SWI selects: RegisterRamReset, Halt, IntrWait,
	// VBlankIntrWait, Div, DivArm, Sqrt, ArcTan, ArcTan2, CpuSet, CpuFastSet,
	// BgAffineSet, ObjAffineSet, BitUnPack, LZ77, Huffman, RL, SoundBias or
	// MidiKey2Freq.
	bool SoftwareInterrupt(Cpu& cpu, Bus& bus, uint8_t function);
	bool ReadStatus(Cpu& cpu, uint32_t opcode);
	bool WriteStatus(Cpu& cpu, uint32_t opcode);
	bool DataProcessing(Cpu& cpu, uint32_t opcode);
	enum class MultiplyKind { Short, LongSigned, LongUnsigned };
	// The carry flag a flag-setting MUL/MLA (Short), SMULL/SMLAL or
	// UMULL/UMLAL leaves, from how the hardware's multiplier array runs.
	bool MultiplyCarry(MultiplyKind kind, uint32_t multiplicand, uint32_t multiplier, uint64_t accumulator);
	bool Multiply(Cpu& cpu, uint32_t opcode);
	bool MultiplyLong(Cpu& cpu, uint32_t opcode);
	void BranchExchange(Cpu& cpu, uint8_t source);
	void ThumbLoadAddress(Cpu& cpu, uint16_t opcode);
	// The ARM encoding of a Thumb ALU instruction, if it has one.
	std::optional<uint32_t> ThumbToArm(uint16_t opcode);
	void ThumbAdjustStack(Cpu& cpu, uint16_t opcode);
	bool ThumbLoadPCRelative(Cpu& cpu, Bus& bus, uint16_t opcode);
	bool ThumbConditionalBranch(Cpu& cpu, uint16_t opcode);
	void ThumbBranch(Cpu& cpu, uint16_t opcode);
	void ThumbBranchWithLink(Cpu& cpu, uint16_t opcode);
	bool SingleDataTransfer(Cpu& cpu, Bus& bus, uint32_t opcode);
	bool HalfwordTransfer(Cpu& cpu, Bus& bus, uint32_t opcode);
	bool Swap(Cpu& cpu, Bus& bus, uint32_t opcode);
	bool BlockDataTransfer(Cpu& cpu, Bus& bus, uint32_t opcode);
	void Branch(Cpu& cpu, uint32_t opcode);
	void BranchWithLink(Cpu& cpu, uint32_t opcode);

	constexpr uint32_t BranchTarget(uint32_t pc, uint32_t opcode)
	{
		// ARM reads PC two words ahead. Sign-extend the 24-bit word displacement.
		const int32_t offset = static_cast<int32_t>(opcode << 8) >> 8;
		return pc + 8 + offset * 4;
	}
}
