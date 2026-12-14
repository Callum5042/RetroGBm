#pragma once

#include "GbaCore/Cartridge/CartridgeHeader.h"

#include <cstdint>
#include <span>
#include <vector>

namespace Gba
{
	// The cartridge's save memory at 0x0E000000-0x0FFFFFFF. It sits on an
	// 8-bit bus and repeats every 64 KB.
	class SaveMemory
	{
	public:
		static constexpr uint32_t Base = 0x0E000000;
		static bool Contains(uint32_t address) { return (address >> 25) == (Base >> 25); }

		// Fit erased memory of the cartridge's save type.
		void Insert(SaveType type);
		SaveType Type() const { return m_Type; }
		// A restart clears a flash chip's command state but keeps its data.
		void Reset();

		uint8_t Read(uint32_t address) const;
		void Write(uint32_t address, uint8_t value);

		// The stored bytes, laid out as a .sav file holds them. Empty with no
		// save memory.
		std::span<const uint8_t> Data() const { return m_Data; }
		// Fill the memory from a .sav file. A short file leaves the rest
		// erased, and bytes past the end of the memory are ignored.
		void Load(std::span<const uint8_t> data);
		// Whether the game has changed the data since the last ClearChanged.
		bool Changed() const { return m_Changed; }
		void ClearChanged() { m_Changed = false; }

	private:
		bool IsFlash() const { return m_Type == SaveType::Flash64 || m_Type == SaveType::Flash128; }
		void WriteFlash(uint32_t offset, uint8_t value);

		SaveType m_Type = SaveType::None;
		std::vector<uint8_t> m_Data;
		bool m_Changed = false;

		// Flash commands start with 0xAA at 0x5555 then 0x55 at 0x2AAA.
		int m_Unlock = 0;
		bool m_Identify = false; // Reads return the chip ID
		bool m_EraseArmed = false; // 0x80 was sent, an erase command may follow
		bool m_Program = false; // 0xA0 was sent, the next write stores a byte
		bool m_SelectBank = false; // 0xB0 was sent, a write to 0 picks the bank
		uint32_t m_Bank = 0; // Offset of the 64 KB bank in 128 KB flash
	};
}
