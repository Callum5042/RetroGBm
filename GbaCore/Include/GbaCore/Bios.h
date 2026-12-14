#pragma once

#include <cstdint>

namespace Gba
{
	constexpr uint32_t BiosSize = 0x4000;

	// The last BIOS instruction before the jump to the cartridge entry point.
	constexpr uint32_t BiosStartupExit = 0xDC;

	// RetroGBm runs without the Nintendo BIOS. This stand-in holds only the
	// words that software can observe: reads from outside the BIOS return the
	// word the BIOS last prefetched (GBATEK, "BIOS Memory"). Every other word
	// is zero.
	uint32_t BiosWord(uint32_t address);
}
