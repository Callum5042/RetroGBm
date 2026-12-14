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
		// The BIOS never returns from a division by zero.
		const int64_t numerator = static_cast<int32_t>(cpu.Registers[0]);
		const int64_t denominator = static_cast<int32_t>(cpu.Registers[1]);
		if (!denominator) return false;
		const int64_t quotient = numerator / denominator;
		cpu.Registers[0] = static_cast<uint32_t>(quotient);
		cpu.Registers[1] = static_cast<uint32_t>(numerator % denominator);
		cpu.Registers[3] = static_cast<uint32_t>(quotient < 0 ? -quotient : quotient);
		return true;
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
			default:
				return false;
		}
		bus.LeaveBios(BiosSwiExit);
		cpu.ProgramCounter += cpu.InstructionSize();
		return true;
	}
}
