#pragma once

#include "GbaCore/Ppu.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace Gba
{
	class Bus
	{
	public:
		Ppu Video;
		void LoadRom(std::vector<uint8_t> rom);
		void Reset();
		bool CanWriteWords(uint32_t address, uint32_t size) const;
		bool WriteByte(uint32_t address, uint8_t value);
		std::optional<uint8_t> ReadByte(uint32_t address) const;
		bool WriteHalfword(uint32_t address, uint16_t value);
		std::optional<uint16_t> ReadHalfword(uint32_t address) const;
		bool CanReadWord(uint32_t address) const;
		std::optional<uint32_t> ReadWord(uint32_t address) const;
		bool WriteWord(uint32_t address, uint32_t value);
		std::optional<uint32_t> ReadArmData(uint32_t address, bool byte, uint32_t pc) const;

	private:
		std::vector<uint8_t> m_Rom;
		std::vector<uint8_t> m_Ewram = std::vector<uint8_t>(256 * 1024);
		std::array<uint8_t, 32 * 1024> m_Iwram = {};
		// Whether a word store to an already mirrored address is supported.
		bool CanWriteWord(uint32_t address) const;
		// The work RAM bytes for an access that fits inside EWRAM or IWRAM.
		const uint8_t* WorkRam(uint32_t address, uint32_t size) const;
		uint8_t* WorkRam(uint32_t address, uint32_t size);
	};
}
