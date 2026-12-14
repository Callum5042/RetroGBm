#include "GbaCore/Bios.h"
#include "GbaCore/Bus.h"
#include "GbaCore/Cpu.h"
#include "GbaCore/Instructions.h"

namespace Gba
{
	uint32_t BiosWord(uint32_t address)
	{
		switch (address & (BiosSize - 4))
		{
			case BiosStartupExit + 8: return 0xE129F000; // MSR CPSR_fc, R0
			case IrqVector: return 0xEA000042; // B 0x128
			case 0x128: return 0xE92D500F; // STMDB SP!, {R0-R3, R12, LR}
			case 0x12C: return 0xE3A00301; // MOV R0, #0x04000000
			case 0x130: return 0xE28FE000; // ADD LR, PC, #0
			case 0x134: return 0xE510F004; // LDR PC, [R0, #-4]
			case 0x138: return 0xE8BD500F; // LDMIA SP!, {R0-R3, R12, LR}
			case 0x13C: return 0xE25EF004; // SUBS PC, LR, #4
			case 0x144: return 0xE55EC002; // LDRB R12, [LR, #-2], prefetched by the IRQ return
			case BiosSwiExit + 8: return 0xE3A02004; // MOV R2, #4
			default: return 0;
		}
	}
}

namespace Gba::Op
{
	static bool Divide(Cpu& cpu)
	{
		const int64_t numerator = static_cast<int32_t>(cpu.Registers[0]);
		const int64_t denominator = static_cast<int32_t>(cpu.Registers[1]);
		if (!denominator)
		{
			// The BIOS shifts the denominator up until it passes half the
			// numerator, which zero never does unless the numerator is 0 or
			// +-1. Then one subtraction step leaves a quotient bit of 1.
			if (numerator < -1 || numerator > 1) return false;
			cpu.Registers[0] = numerator < 0 ? 0xFFFFFFFF : 1;
			cpu.Registers[1] = static_cast<uint32_t>(numerator);
			cpu.Registers[3] = 1;
			return true;
		}
		const int64_t quotient = numerator / denominator;
		cpu.Registers[0] = static_cast<uint32_t>(quotient);
		cpu.Registers[1] = static_cast<uint32_t>(numerator % denominator);
		cpu.Registers[3] = static_cast<uint32_t>(quotient < 0 ? -quotient : quotient);
		return true;
	}

	// The 32-bit product the BIOS's MUL gives, as a signed value.
	static int32_t Multiply(int32_t a, int32_t b)
	{
		return static_cast<int32_t>(static_cast<uint32_t>(a) * static_cast<uint32_t>(b));
	}

	struct ArcTanSteps
	{
		int32_t angle; // R0
		int32_t square; // -tan^2, left in R1
		int32_t series; // The polynomial, left in R3
	};

	// The BIOS evaluates arctan of a 1.14 fixed point tangent as tan times a
	// polynomial in -tan^2, with 14-bit fractions throughout. Angles are
	// 0x10000 to the turn.
	static ArcTanSteps ArcTanOf(int32_t tangent)
	{
		const int32_t square = -(Multiply(tangent, tangent) >> 14);
		int32_t series = (Multiply(0xA9, square) >> 14) + 0x390;
		for (const int32_t coefficient : { 0x91C, 0xFB6, 0x16AA, 0x2081, 0x3651, 0xA2F9 })
		{
			series = (Multiply(series, square) >> 14) + coefficient;
		}
		return { Multiply(tangent, series) >> 16, square, series };
	}

	static void ArcTan(Cpu& cpu)
	{
		const auto steps = ArcTanOf(static_cast<int32_t>(cpu.Registers[0]));
		cpu.Registers[0] = static_cast<uint32_t>(steps.angle);
		cpu.Registers[1] = static_cast<uint32_t>(steps.square);
		cpu.Registers[3] = static_cast<uint32_t>(steps.series);
	}

	// The angle of the point (R0, R1), from 0 to 0xFFFF. The BIOS takes the
	// arctan of the smaller coordinate over the larger, then adds the octant.
	static void ArcTan2(Cpu& cpu)
	{
		const auto x = static_cast<int32_t>(cpu.Registers[0]);
		const auto y = static_cast<int32_t>(cpu.Registers[1]);
		// The arctan of a / b, with R1 left as ArcTan leaves it.
		const auto arcTan = [&cpu](int32_t a, int32_t b)
		{
			const auto ratio = static_cast<int32_t>(int64_t(static_cast<int32_t>(static_cast<uint32_t>(a) << 14)) / b);
			const auto steps = ArcTanOf(ratio);
			cpu.Registers[1] = static_cast<uint32_t>(steps.square);
			return steps.angle;
		};

		int32_t angle;
		if (!y) angle = x >= 0 ? 0 : 0x8000;
		else if (!x) angle = y >= 0 ? 0x4000 : 0xC000;
		else if (y >= 0)
		{
			if (x >= 0 && x >= y) angle = arcTan(y, x);
			else if (x < 0 && -x >= y) angle = arcTan(y, x) + 0x8000;
			else angle = 0x4000 - arcTan(x, y);
		}
		else
		{
			if (x < 0 && -x > -y) angle = arcTan(y, x) + 0x8000;
			else if (x > 0 && x >= -y) angle = arcTan(y, x) + 0x10000;
			else angle = 0xC000 - arcTan(x, y);
		}
		cpu.Registers[0] = static_cast<uint16_t>(angle);
		// The BIOS leaves a pointer into itself in R3.
		cpu.Registers[3] = 0x170;
	}

	static void SquareRoot(Cpu& cpu)
	{
		// The largest root whose square fits in R0, bit by bit.
		const uint32_t value = cpu.Registers[0];
		uint32_t root = 0;
		for (uint32_t bit = 1u << 15; bit; bit >>= 1)
		{
			const uint32_t trial = root | bit;
			if (uint64_t(trial) * trial <= value) root = trial;
		}
		cpu.Registers[0] = root;
	}

	// The BIOS IRQ flags. The cartridge's IRQ handler sets the bits IntrWait checks.
	constexpr uint32_t BiosInterruptFlags = 0x03007FF8;
	constexpr uint32_t InterruptMasterEnable = 0x04000208;

	// Whether an IntrWait for the interrupts in mask has finished. If not, the
	// CPU halts and the SWI runs again once the IRQ it was waiting for returns.
	static bool IntrWait(Bus& bus, bool discard, uint16_t mask)
	{
		uint16_t flags = bus.ReadHalfword(BiosInterruptFlags).value();
		// Only the first run discards requests that came before the call.
		if (!bus.IntrWaitMask && discard) flags &= ~mask;
		bus.WriteHalfword(InterruptMasterEnable, 1);
		if (flags & mask)
		{
			bus.WriteHalfword(BiosInterruptFlags, flags & ~mask);
			bus.IntrWaitMask = 0;
			return true;
		}
		bus.WriteHalfword(BiosInterruptFlags, flags);
		bus.IntrWaitMask = mask;
		bus.Halt();
		return false;
	}

	// CpuSet and CpuFastSet copy nothing if their source starts or ends
	// outside RAM, I/O and the cartridge, which keeps the BIOS unreadable.
	static bool CanCopyFrom(uint32_t source, uint32_t bytes)
	{
		return (source & 0x0E000000) && ((source + bytes) & 0x0E000000);
	}

	// Copy or fill (bit 24) R2 bits 0-20 halfwords or words (bit 26) from R0 to R1.
	static bool CpuSet(Cpu& cpu, Bus& bus)
	{
		const uint32_t control = cpu.Registers[2];
		const uint32_t count = control & 0x1FFFFF;
		const bool fill = (control & (1u << 24)) != 0;
		const bool words = (control & (1u << 26)) != 0;
		uint32_t source = cpu.Registers[0];
		uint32_t destination = cpu.Registers[1];
		if (!CanCopyFrom(source, count * (words ? 4 : 2))) return true;

		for (uint32_t i = 0; i < count; ++i)
		{
			if (words)
			{
				// Word loads and stores ignore the low address bits, except on the save memory's 8-bit bus.
				const auto value = bus.LoadWord(source);
				if (!value || !bus.StoreWord(destination, *value)) return false;
			}
			else
			{
				// LDRH from an odd address rotates the halfword, so STRH stores its high byte.
				const auto value = bus.LoadHalfword(source);
				if (!value) return false;
				const auto stored = static_cast<uint16_t>((source & 1) ? *value >> 8 : *value);
				if (!bus.StoreHalfword(destination, stored)) return false;
			}
			if (!fill) source += words ? 4 : 2;
			destination += words ? 4 : 2;
		}
		return true;
	}

	// Copy or fill (bit 24) words from R0 to R1, 8 at a time: R2 bits 0-20
	// round up to a multiple of 8.
	static bool CpuFastSet(Cpu& cpu, Bus& bus)
	{
		const uint32_t control = cpu.Registers[2];
		const uint32_t count = ((control & 0x1FFFFF) + 7) & ~7u;
		const bool fill = (control & (1u << 24)) != 0;
		uint32_t source = cpu.Registers[0];
		uint32_t destination = cpu.Registers[1];
		if (!CanCopyFrom(source, count * 4)) return true;

		for (uint32_t i = 0; i < count; ++i)
		{
			const auto value = bus.LoadWord(source);
			if (!value || !bus.StoreWord(destination, *value)) return false;
			if (!fill) source += 4;
			destination += 4;
		}
		return true;
	}

	bool SoftwareInterrupt(Cpu& cpu, Bus& bus, uint8_t function)
	{
		// The BIOS functions run here rather than as BIOS code, so the
		// caller's registers and stack are left as the BIOS would leave them.
		switch (function)
		{
			case 0x02:
				bus.Halt();
				break;
			case 0x05:
				// VBlankIntrWait is IntrWait(1, 1).
				cpu.Registers[0] = cpu.Registers[1] = 1;
				[[fallthrough]];
			case 0x04:
				if (!IntrWait(bus, cpu.Registers[0] != 0, static_cast<uint16_t>(cpu.Registers[1]))) return true;
				break;
			case 0x06:
				if (!Divide(cpu)) return false;
				break;
			case 0x08:
				SquareRoot(cpu);
				break;
			case 0x09:
				ArcTan(cpu);
				break;
			case 0x0A:
				ArcTan2(cpu);
				break;
			case 0x0B:
				if (!CpuSet(cpu, bus)) return false;
				break;
			case 0x0C:
				if (!CpuFastSet(cpu, bus)) return false;
				break;
			default:
				return false;
		}
		bus.LeaveBios(BiosSwiExit);
		cpu.ProgramCounter += cpu.InstructionSize();
		return true;
	}
}
