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
		return index == 15 ? cpu.ProgramCounter + (cpu.IsThumb() ? 4 : 8) : cpu.GetRegister(index);
	}

	void BranchExchange(Cpu& cpu, uint8_t source)
	{
		const uint32_t target = Operand(cpu, source);
		cpu.SetThumb((target & 1) != 0);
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

	bool Divide(Cpu& cpu)
	{
		// High-level BIOS Div for programs that format numbers without a BIOS ROM.
		const int64_t numerator = static_cast<int32_t>(cpu.Registers[0]);
		const int64_t denominator = static_cast<int32_t>(cpu.Registers[1]);
		if (!denominator) return false;
		const int64_t quotient = numerator / denominator;
		cpu.Registers[0] = static_cast<uint32_t>(quotient);
		cpu.Registers[1] = static_cast<uint32_t>(numerator % denominator);
		cpu.Registers[3] = static_cast<uint32_t>(quotient < 0 ? -quotient : quotient);
		cpu.ProgramCounter += 4;
		return true;
	}

	bool ReadStatus(Cpu& cpu, uint32_t opcode)
	{
		const bool saved = (opcode & (1u << 22)) != 0;
		const uint8_t destination = (opcode >> 12) & 15;
		if (destination == 15 || (saved && !cpu.HasSpsr())) return false;
		cpu.SetRegister(destination, saved ? cpu.GetSpsr() : cpu.GetCpsr());
		cpu.ProgramCounter += 4;
		return true;
	}

	bool WriteStatus(Cpu& cpu, uint32_t opcode)
	{
		const bool saved = (opcode & (1u << 22)) != 0;
		const bool immediate = (opcode & (1u << 25)) != 0;
		if (!immediate && (opcode & 15) == 15) return false;
		const uint32_t value = immediate ? Immediate(opcode) : cpu.GetRegister(opcode & 15);
		if (!cpu.WriteStatus(saved, (opcode >> 16) & 15, value)) return false;
		cpu.ProgramCounter += 4;
		return true;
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

	static uint32_t AddWithCarry(Cpu& cpu, uint32_t left, uint32_t right, bool carryIn, bool setFlags)
	{
		const uint64_t sum = uint64_t(left) + right + carryIn;
		const uint32_t result = static_cast<uint32_t>(sum);
		if (setFlags)
		{
			SetResultFlags(cpu, result, (sum >> 32) != 0);
			// Signed overflow requires equal input signs and a different result sign.
			cpu.SetFlag(CpuFlag::Overflow, (~(left ^ right) & (left ^ result) & 0x80000000u) != 0);
		}
		return result;
	}

	struct ShiftResult
	{
		uint32_t value;
		bool carry;
	};

	static ShiftResult ShiftRegister(const Cpu& cpu, uint32_t opcode)
	{
		const bool byRegister = (opcode & 0x10) != 0;
		const uint32_t amount = byRegister
			? cpu.GetRegister((opcode >> 8) & 15) & 0xFF
			: (opcode >> 7) & 31;
		const uint8_t source = opcode & 15;
		// A register-specified shift reads Rm one cycle later.
		const uint32_t value = byRegister && source == 15 ? cpu.ProgramCounter + 12 : Operand(cpu, source);
		const bool carry = cpu.GetFlag(CpuFlag::Carry);
		if (byRegister && amount == 0)
		{
			return { value, carry };
		}

		switch ((opcode >> 5) & 3)
		{
			case 0: // LSL
				if (amount == 0) return { value, carry };
				if (amount >= 32) return { 0, amount == 32 && (value & 1) != 0 };
				return { value << amount, ((value >> (32 - amount)) & 1) != 0 };

			case 1: // LSR #0 encodes LSR #32.
				if (amount > 32) return { 0, false };
				if (amount == 0 || amount == 32) return { 0, (value >> 31) != 0 };
				return { value >> amount, ((value >> (amount - 1)) & 1) != 0 };

			case 2: // ASR #0 encodes ASR #32.
			{
				const bool sign = (value >> 31) != 0;
				if (amount == 0 || amount >= 32) return { sign ? 0xFFFFFFFFu : 0u, sign };
				const auto shifted = static_cast<int32_t>(value) >> amount;
				return { static_cast<uint32_t>(shifted), ((value >> (amount - 1)) & 1) != 0 };
			}

			default: // ROR #0 encodes RRX, rotating through the carry flag.
			{
				if (amount == 0) return { (uint32_t(carry) << 31) | (value >> 1), (value & 1) != 0 };
				const uint32_t rotated = std::rotr(value, static_cast<int>(amount));
				return { rotated, (rotated >> 31) != 0 };
			}
		}
	}

	static ShiftResult ShiftImmediate(const Cpu& cpu, uint32_t opcode)
	{
		const uint32_t value = Immediate(opcode);
		const bool carry = (opcode & 0xF00) ? (value >> 31) != 0 : cpu.GetFlag(CpuFlag::Carry);
		return { value, carry };
	}

	bool DataProcessing(Cpu& cpu, uint32_t opcode)
	{
		const bool immediate = (opcode & (1u << 25)) != 0;
		const bool registerShift = !immediate && (opcode & 0x10);
		const uint32_t operation = (opcode >> 21) & 15;
		const bool s = (opcode & (1u << 20)) != 0;
		const uint8_t source = (opcode >> 16) & 15;
		const uint8_t destination = (opcode >> 12) & 15;
		const bool testOnly = operation >= 8 && operation <= 11;

		const bool restoreStatus = s && destination == 15;
		const bool setFlags = s && !restoreStatus;
		if (testOnly && (!s || (destination != 0 && destination != 15))) return false;
		if ((operation == 0xD || operation == 0xF) && source != 0) return false;
		if (registerShift && ((opcode >> 8) & 15) == 15) return false;

		// Legacy test/compare encodings with Rd = PC restore the saved
		// status when available, but never write an ALU result to PC.
		if (testOnly && restoreStatus)
		{
			if (cpu.HasSpsr() && !cpu.RestoreStatus()) return false;
			cpu.ProgramCounter += 4;
			return true;
		}

		const uint32_t left = registerShift && source == 15 ? cpu.ProgramCounter + 12 : Operand(cpu, source);
		const ShiftResult operand = immediate ? ShiftImmediate(cpu, opcode) : ShiftRegister(cpu, opcode);
		const uint32_t right = operand.value;
		const bool carry = cpu.GetFlag(CpuFlag::Carry);

		// Subtraction uses A + ~B + carry, where a clear carry borrows one.
		uint32_t result;
		switch (operation)
		{
			case 0x0: // AND
			case 0x8: result = left & right; break; // TST
			case 0x1: // EOR
			case 0x9: result = left ^ right; break; // TEQ
			case 0x2: // SUB
			case 0xA: result = AddWithCarry(cpu, left, ~right, true, setFlags); break; // CMP
			case 0x3: result = AddWithCarry(cpu, right, ~left, true, setFlags); break; // RSB
			case 0x4: // ADD
			case 0xB: result = AddWithCarry(cpu, left, right, false, setFlags); break; // CMN
			case 0x5: result = AddWithCarry(cpu, left, right, carry, setFlags); break; // ADC
			case 0x6: result = AddWithCarry(cpu, left, ~right, carry, setFlags); break; // SBC
			case 0x7: result = AddWithCarry(cpu, right, ~left, carry, setFlags); break; // RSC
			case 0xC: result = left | right; break; // ORR
			case 0xD: result = right; break; // MOV
			case 0xE: result = left & ~right; break; // BIC
			case 0xF: result = ~right; break; // MVN
			default: return false;
		}

		const bool logical = operation <= 1 || operation == 8 || operation == 9 || operation >= 12;
		if (logical && setFlags)
		{
			SetResultFlags(cpu, result, operand.carry);
		}

		if (testOnly)
		{
			cpu.ProgramCounter += 4;
		}
		else
		{
			// Read operands in the old bank, then align PC in the restored state.
			if (restoreStatus && !cpu.RestoreStatus()) return false;
			WriteDestination(cpu, opcode, result);
		}
		return true;
	}

	bool Multiply(Cpu& cpu, uint32_t opcode)
	{
		const bool accumulate = (opcode & (1u << 21)) != 0;
		const uint8_t rd = (opcode >> 16) & 15;
		const uint8_t rn = (opcode >> 12) & 15;
		const uint8_t rs = (opcode >> 8) & 15;
		const uint8_t rm = opcode & 15;
		if (rd == 15 || rn == 15 || rs == 15 || rm == 15 || (!accumulate && rn != 0))
		{
			return false;
		}

		// Read both operands before writeback. Some software uses MLA with Rd == Rm.
		uint32_t result = cpu.GetRegister(rm) * cpu.GetRegister(rs);
		if (accumulate)
		{
			result += cpu.GetRegister(rn);
		}
		cpu.SetRegister(rd, result);
		if (opcode & (1u << 20))
		{
			cpu.SetFlag(CpuFlag::Negative, (result >> 31) != 0);
			cpu.SetFlag(CpuFlag::Zero, result == 0);
		}
		cpu.ProgramCounter += 4;
		return true;
	}

	bool MultiplyLong(Cpu& cpu, uint32_t opcode)
	{
		const uint8_t high = (opcode >> 16) & 15;
		const uint8_t low = (opcode >> 12) & 15;
		const uint8_t rs = (opcode >> 8) & 15;
		const uint8_t rm = opcode & 15;
		if (high == 15 || low == 15 || rs == 15 || rm == 15 || high == low || high == rm || low == rm)
		{
			return false;
		}

		const uint32_t left = cpu.GetRegister(rm);
		const uint32_t right = cpu.GetRegister(rs);
		uint64_t result;
		if (opcode & (1u << 22)) // SMULL / SMLAL
		{
			const int64_t product = int64_t(static_cast<int32_t>(left)) * static_cast<int32_t>(right);
			result = static_cast<uint64_t>(product);
		}
		else // UMULL / UMLAL
		{
			result = uint64_t(left) * right;
		}
		if (opcode & (1u << 21))
		{
			// Accumulate modulo 2^64, including for signed products.
			result += (uint64_t(cpu.GetRegister(high)) << 32) | cpu.GetRegister(low);
		}
		cpu.SetRegister(low, static_cast<uint32_t>(result));
		cpu.SetRegister(high, static_cast<uint32_t>(result >> 32));
		if (opcode & (1u << 20))
		{
			cpu.SetFlag(CpuFlag::Negative, (result >> 63) != 0);
			cpu.SetFlag(CpuFlag::Zero, result == 0);
		}
		cpu.ProgramCounter += 4;
		return true;
	}

	bool SingleDataTransfer(Cpu& cpu, Bus& bus, uint32_t opcode)
	{
		const bool registerOffset = (opcode & (1u << 25)) != 0;
		const bool preIndex = (opcode & (1u << 24)) != 0;
		const bool add = (opcode & (1u << 23)) != 0;
		const bool byte = (opcode & (1u << 22)) != 0;
		const bool writeBack = !preIndex || (opcode & (1u << 21));
		const bool load = (opcode & (1u << 20)) != 0;
		const uint8_t rn = (opcode >> 16) & 15;
		const uint8_t rd = (opcode >> 12) & 15;

		// Address offsets allow only immediate shifts. Bit 4 selects an
		// undefined encoding when the offset comes from a register.
		if (registerOffset && ((opcode & 0x10) || (opcode & 15) == 15)) return false;
		if ((writeBack && rn == 15) || (byte && rd == 15)) return false;

		const uint32_t base = Operand(cpu, rn);
		const uint32_t offset = registerOffset ? ShiftRegister(cpu, opcode).value : opcode & 0xFFF;
		const uint32_t updated = add ? base + offset : base - offset;
		const uint32_t address = preIndex ? updated : base;
		if (load)
		{
			const auto value = bus.ReadArmData(address, byte, cpu.ProgramCounter);
			if (!value) return false;
			cpu.SetRegister(rd, *value);
		}
		else
		{
			// STR reads the original register before writeback. PC is read
			// one cycle later than it is for address calculation.
			const uint32_t value = rd == 15 ? cpu.ProgramCounter + 12 : cpu.GetRegister(rd);
			const bool written = byte ? bus.WriteByte(address, static_cast<uint8_t>(value))
				: bus.WriteWord(address & ~3u, value);
			if (!written) return false;
		}

		// On ARM7 the loaded value wins when Rd and Rn are the same.
		if (writeBack && !(load && rd == rn)) cpu.SetRegister(rn, updated);
		if (!(load && rd == 15)) cpu.ProgramCounter += 4;
		return true;
	}

	bool Swap(Cpu& cpu, Bus& bus, uint32_t opcode)
	{
		const bool byte = (opcode & (1u << 22)) != 0;
		const uint8_t rn = (opcode >> 16) & 15;
		const uint8_t rd = (opcode >> 12) & 15;
		const uint8_t rm = opcode & 15;
		if (rn == 15 || rd == 15 || rm == 15 || rn == rd || rn == rm) return false;

		// Capture both values before writing either one. Rd may equal Rm.
		const uint32_t address = cpu.GetRegister(rn);
		const uint32_t source = cpu.GetRegister(rm);
		const auto original = bus.ReadArmData(address, byte, cpu.ProgramCounter);
		if (!original) return false;
		const bool written = byte ? bus.WriteByte(address, static_cast<uint8_t>(source))
			: bus.WriteWord(address & ~3u, source);
		if (!written) return false;
		cpu.SetRegister(rd, *original);
		cpu.ProgramCounter += 4;
		return true;
	}

	bool HalfwordTransfer(Cpu& cpu, Bus& bus, uint32_t opcode)
	{
		const bool preIndex = (opcode & (1u << 24)) != 0;
		const bool add = (opcode & (1u << 23)) != 0;
		const bool immediate = (opcode & (1u << 22)) != 0;
		const bool writeBack = !preIndex || (opcode & (1u << 21));
		const bool load = (opcode & (1u << 20)) != 0;
		const uint8_t rn = (opcode >> 16) & 15;
		const uint8_t rd = (opcode >> 12) & 15;
		const bool sign = (opcode & 0x40) != 0;
		const bool halfword = (opcode & 0x20) != 0;
		if (!immediate && ((opcode & 0xF00) || (opcode & 15) == 15)) return false;
		if ((writeBack && rn == 15) || rd == 15 || (!load && sign)) return false;
		if (!preIndex && (opcode & (1u << 21))) return false;

		const uint32_t offset = immediate
			? ((opcode >> 4) & 0xF0) | (opcode & 0xF)
			: cpu.GetRegister(opcode & 15);
		const uint32_t base = Operand(cpu, rn);
		const uint32_t updated = add ? base + offset : base - offset;
		const uint32_t address = preIndex ? updated : base;
		if (!load)
		{
			const auto value = static_cast<uint16_t>(cpu.GetRegister(rd));
			if (!bus.WriteHalfword(address & ~1u, value)) return false;
		}
		else if (sign && (!halfword || (address & 1)))
		{
			// ARM7 treats odd LDRSH as LDRSB at the original address.
			const auto value = bus.ReadByte(address);
			if (!value) return false;
			cpu.SetRegister(rd, static_cast<uint32_t>(static_cast<int8_t>(*value)));
		}
		else
		{
			const auto value = bus.ReadHalfword(address & ~1u);
			if (!value) return false;
			uint32_t result = sign ? static_cast<uint32_t>(static_cast<int16_t>(*value)) : *value;
			if (address & 1) result = std::rotr(result, 8);
			cpu.SetRegister(rd, result);
		}
		if (writeBack && !(load && rd == rn)) cpu.SetRegister(rn, updated);
		cpu.ProgramCounter += 4;
		return true;
	}

	bool BlockDataTransfer(Cpu& cpu, Bus& bus, uint32_t opcode)
	{
		const bool before = (opcode & (1u << 24)) != 0;
		const bool increment = (opcode & (1u << 23)) != 0;
		const bool special = (opcode & (1u << 22)) != 0;
		const bool writeBack = (opcode & (1u << 21)) != 0;
		const bool load = (opcode & (1u << 20)) != 0;
		const uint8_t rn = (opcode >> 16) & 15;
		if (rn == 15) return false;

		// On ARM7 an empty list transfers only PC but addresses the block
		// as if all sixteen registers had been selected.
		uint16_t list = static_cast<uint16_t>(opcode);
		const uint32_t size = list ? 4 * std::popcount(list) : 64;
		if (!list) list = 0x8000;
		const bool loadPC = load && (list & 0x8000);
		const bool userBank = special && !loadPC;
		const uint32_t base = cpu.GetRegister(rn);
		const uint32_t updated = increment ? base + size : base - size;
		// Transfer in ascending register order from the lowest aligned address.
		// Keep the original low bits for base writeback.
		uint32_t address = (increment ? base : updated) & ~3u;
		if (before == increment) address += 4;

		if (load)
		{
			// Stage the register changes so a blocked read or invalid SPSR
			// leaves the CPU at the faulting instruction.
			Cpu next = cpu;
			if (writeBack && !(list & (1u << rn))) next.SetRegister(rn, updated);
			for (uint8_t reg = 0; reg < 16; ++reg)
			{
				if (!(list & (1u << reg))) continue;
				const auto value = bus.ReadWord(address);
				if (!value) return false;
				if (reg == 15 && special && !next.RestoreStatus()) return false;
				if (userBank) next.SetUserRegister(reg, *value);
				else next.SetRegister(reg, *value);
				address += 4;
			}
			if (!loadPC) next.ProgramCounter += 4;
			cpu = next;
			return true;
		}

		if (!bus.CanWriteWords(address, 4 * std::popcount(list))) return false;
		const int first = std::countr_zero(list);
		for (uint8_t reg = 0; reg < 16; ++reg)
		{
			if (!(list & (1u << reg))) continue;
			uint32_t value = userBank ? cpu.GetUserRegister(reg) : cpu.GetRegister(reg);
			if (reg == 15) value = cpu.ProgramCounter + 12;
			// Writeback is visible to stores after the first transfer.
			if (writeBack && reg == rn && reg != first) value = updated;
			bus.WriteWord(address, value);
			address += 4;
		}
		if (writeBack) cpu.SetRegister(rn, updated);
		cpu.ProgramCounter += 4;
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
