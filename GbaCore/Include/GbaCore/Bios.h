#pragma once

#include <cstdint>

namespace Gba
{
	constexpr uint32_t BiosSize = 0x4000;

	// The last BIOS instruction before the jump to the cartridge entry point.
	constexpr uint32_t BiosStartupExit = 0xDC;
	// The BIOS instruction that returns from a SWI.
	constexpr uint32_t BiosSwiExit = 0x188;
	constexpr uint32_t IrqVector = 0x18;

	// RetroGBm runs without the Nintendo BIOS. This stand-in holds only the
	// words that software can observe: reads from outside the BIOS return the
	// word the BIOS last prefetched (GBATEK, "BIOS Memory"), and its IRQ
	// handler, which calls the cartridge's handler at 0x03007FFC. Every
	// other word is zero.
	uint32_t BiosWord(uint32_t address);
}
