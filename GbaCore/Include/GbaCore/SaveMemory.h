#pragma once

#include "GbaCore/Cartridge/CartridgeHeader.h"
#include "GbaCore/State.h"

#include <cstdint>
#include <span>
#include <vector>

namespace Gba
{
	// The cartridge's save memory. SRAM and flash sit at 0x0E000000-0x0FFFFFFF
	// on an 8-bit bus and repeat every 64 KB. EEPROM is serial, one bit per
	// halfword at 0x0D000000 (GBATEK "GBA Cart Backup EEPROM").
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

		// EEPROM takes requests one bit at a time in bit 0 of halfword writes:
		// 2 command bits (11 read, 10 write), a 6-bit address for 512 bytes or a
		// 14-bit one for 8 KB, 64 data bits for a write, then a stop bit. Reads
		// return 4 unused bits then the 64 bits of the block last asked for,
		// and 1 (ready) the rest of the time, so a read moves the reply on.
		uint16_t ReadEeprom() const;
		void WriteEeprom(uint16_t value);
		// A DMA of this many halfwords is about to write to EEPROM. Until the
		// size is known, a request's length tells which address width the game
		// uses: 9 or 73 bits for 512 bytes, 17 or 81 for 8 KB.
		void BeginEepromTransfer(uint32_t count);

		// The most bytes this memory can hold, which for EEPROM is the larger
		// size until the size is known.
		size_t Capacity() const;

		// The stored bytes, laid out as a .sav file holds them. Empty with no
		// save memory, and for EEPROM until its size is known.
		std::span<const uint8_t> Data() const { return m_Data; }
		// Fill the memory from a .sav file. A short file leaves the rest
		// erased, and bytes past the end of the memory are ignored. EEPROM
		// takes its size from the file: 8 KB from 8 KB or more, otherwise 512.
		void Load(std::span<const uint8_t> data);
		// Whether the game has changed the data since the last ClearChanged.
		bool Changed() const { return m_Changed; }
		void ClearChanged() { m_Changed = false; }

		// The data and any command in progress. Loading needs the same save
		// type, and marks the data changed if it differs.
		void SaveState(State::Writer& state) const;
		void LoadState(State::Reader& state);

	private:
		bool IsFlash() const { return m_Type == SaveType::Flash64 || m_Type == SaveType::Flash128; }
		void WriteFlash(uint32_t offset, uint8_t value);
		// Fit erased EEPROM of the size that a 6 or 14-bit address reaches.
		void SetEepromAddressBits(int bits);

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

		// EEPROM requests, in the order their parts arrive.
		enum class EepromPhase { Command, Address, Data, Stop };
		int m_EepromAddressBits = 0; // 6 or 14 once the size is known
		EepromPhase m_EepromPhase = EepromPhase::Command;
		int m_EepromBitCount = 0; // Bits received in this phase
		bool m_EepromRead = false; // The request is a read rather than a write
		uint32_t m_EepromAddress = 0;
		uint64_t m_EepromData = 0;
		// The block being read back and the next bit of the reply, of 68.
		// Reading moves the reply on, so these change on const reads.
		uint32_t m_EepromReadBlock = 0;
		mutable int m_EepromReadBit = EepromReplyBits;
		static constexpr int EepromReplyBits = 68;
		template<class Self, class Archive> static void Serialize(Self& self, Archive& state);
	};
}
