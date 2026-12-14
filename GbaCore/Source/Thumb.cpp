#include "GbaCore/Instructions.h"
#include "GbaCore/Cpu.h"

namespace Gba::Op
{
	// Thumb ALU instructions behave like ARM data processing with condition AL.
	// Translating them reuses the ARM shifter, carry and overflow rules.
	static uint32_t ArmDataProcessing(uint32_t operation, bool setFlags, uint8_t rn, uint8_t rd, uint32_t operand)
	{
		return 0xE0000000u | (operation << 21) | (uint32_t(setFlags) << 20) |
			(uint32_t(rn) << 16) | (uint32_t(rd) << 12) | operand;
	}

	static uint32_t ArmImmediate(uint32_t value)
	{
		return (1u << 25) | value;
	}

	static uint32_t ArmRegisterShift(uint8_t rm, uint32_t shift, uint8_t rs)
	{
		return (uint32_t(rs) << 8) | (shift << 5) | 0x10 | rm;
	}

	static uint32_t ShiftOrAddSubtract(uint16_t opcode)
	{
		const uint8_t rd = opcode & 7;
		const uint8_t rs = (opcode >> 3) & 7;
		if ((opcode & 0x1800) != 0x1800)
		{
			// THUMB 1: LSL/LSR/ASR Rd, Rs, #imm5. #0 means #32 for LSR and ASR, as in ARM.
			const uint32_t shift = (opcode >> 11) & 3;
			const uint32_t amount = (opcode >> 6) & 31;
			return ArmDataProcessing(0xD, true, 0, rd, (amount << 7) | (shift << 5) | rs);
		}

		// THUMB 2: ADD/SUB Rd, Rs, Rn or #imm3.
		const uint32_t operation = (opcode & 0x200) ? 0x2 : 0x4;
		const uint32_t operand = (opcode >> 6) & 7;
		return ArmDataProcessing(operation, true, rs, rd, (opcode & 0x400) ? ArmImmediate(operand) : operand);
	}

	static uint32_t ImmediateOperation(uint16_t opcode)
	{
		// THUMB 3: MOV/CMP/ADD/SUB Rd, #imm8.
		static constexpr uint32_t operations[] = { 0xD, 0xA, 0x4, 0x2 };
		const uint32_t operation = operations[(opcode >> 11) & 3];
		const uint8_t reg = (opcode >> 8) & 7;
		const uint8_t rn = operation == 0xD ? 0 : reg;
		const uint8_t rd = operation == 0xA ? 0 : reg;
		return ArmDataProcessing(operation, true, rn, rd, ArmImmediate(opcode & 0xFF));
	}

	static uint32_t AluOperation(uint16_t opcode)
	{
		// THUMB 4: register to register operations, all of which set flags.
		const uint8_t rd = opcode & 7;
		const uint8_t rs = (opcode >> 3) & 7;
		const uint32_t operation = (opcode >> 6) & 15;
		switch (operation)
		{
			case 0x2: return ArmDataProcessing(0xD, true, 0, rd, ArmRegisterShift(rd, 0, rs)); // LSL
			case 0x3: return ArmDataProcessing(0xD, true, 0, rd, ArmRegisterShift(rd, 1, rs)); // LSR
			case 0x4: return ArmDataProcessing(0xD, true, 0, rd, ArmRegisterShift(rd, 2, rs)); // ASR
			case 0x7: return ArmDataProcessing(0xD, true, 0, rd, ArmRegisterShift(rd, 3, rs)); // ROR
			case 0x8: return ArmDataProcessing(0x8, true, rd, 0, rs); // TST
			case 0x9: return ArmDataProcessing(0x3, true, rs, rd, ArmImmediate(0)); // NEG is RSBS Rd, Rs, #0
			case 0xA: return ArmDataProcessing(0xA, true, rd, 0, rs); // CMP
			case 0xB: return ArmDataProcessing(0xB, true, rd, 0, rs); // CMN
			case 0xD: return 0xE0100090u | (uint32_t(rd) << 16) | (uint32_t(rd) << 8) | rs; // MULS Rd, Rs, Rd
			case 0xF: return ArmDataProcessing(0xF, true, 0, rd, rs); // MVN
			default: return ArmDataProcessing(operation, true, rd, rd, rs); // AND, EOR, ADC, SBC, ORR, BIC
		}
	}

	static std::optional<uint32_t> HighRegisterOperation(uint16_t opcode)
	{
		// THUMB 5: ADD/CMP/MOV with at least one of R8-R15. Only CMP sets flags.
		if ((opcode & 0xC0) == 0) return std::nullopt;
		const uint8_t rd = ((opcode >> 4) & 8) | (opcode & 7);
		const uint8_t rs = (opcode >> 3) & 15;
		switch ((opcode >> 8) & 3)
		{
			case 0: return ArmDataProcessing(0x4, false, rd, rd, rs);
			case 1: return ArmDataProcessing(0xA, true, rd, 0, rs);
			case 2: return ArmDataProcessing(0xD, false, 0, rd, rs);
			default: return std::nullopt; // BX is decoded before translation.
		}
	}

	std::optional<uint32_t> ThumbToArm(uint16_t opcode)
	{
		if ((opcode & 0xE000) == 0x0000) return ShiftOrAddSubtract(opcode);
		if ((opcode & 0xE000) == 0x2000) return ImmediateOperation(opcode);
		if ((opcode & 0xFC00) == 0x4000) return AluOperation(opcode);
		if ((opcode & 0xFC00) == 0x4400) return HighRegisterOperation(opcode);
		return std::nullopt;
	}

	void ThumbAdjustStack(Cpu& cpu, uint16_t opcode)
	{
		// THUMB 13: ADD SP, #+/-imm7 << 2, without changing flags.
		const uint32_t offset = (opcode & 0x7F) * 4;
		cpu.StackPointer += (opcode & 0x80) ? 0 - offset : offset;
		cpu.ProgramCounter += 2;
	}

	bool ThumbConditionalBranch(Cpu& cpu, uint16_t opcode)
	{
		// THUMB 16: condition 1110 is undefined and 1111 encodes SWI.
		const uint8_t condition = (opcode >> 8) & 15;
		if (condition >= 0xE) return false;
		if (!cpu.ConditionPassed(condition))
		{
			cpu.ProgramCounter += 2;
			return true;
		}
		const int32_t offset = static_cast<int8_t>(opcode & 0xFF);
		cpu.ProgramCounter += 4 + offset * 2;
		return true;
	}

	void ThumbBranch(Cpu& cpu, uint16_t opcode)
	{
		// THUMB 18: sign-extend the 11-bit halfword displacement.
		const int32_t offset = static_cast<int32_t>(uint32_t(opcode) << 21) >> 21;
		cpu.ProgramCounter += 4 + offset * 2;
	}

	void ThumbBranchWithLink(Cpu& cpu, uint16_t opcode)
	{
		// THUMB 19: two instructions. The first adds the sign-extended upper
		// half of the 22-bit offset to PC in LR, the second adds the lower
		// half and leaves the return address, with bit 0 set, in LR.
		const uint32_t offset = opcode & 0x7FF;
		if ((opcode & 0x800) == 0)
		{
			const int32_t high = static_cast<int32_t>(offset << 21) >> 9;
			cpu.LinkRegister = cpu.ProgramCounter + 4 + high;
			cpu.ProgramCounter += 2;
			return;
		}
		const uint32_t next = cpu.ProgramCounter + 2;
		cpu.ProgramCounter = (cpu.LinkRegister + offset * 2) & ~1u;
		cpu.LinkRegister = next | 1;
	}
}
