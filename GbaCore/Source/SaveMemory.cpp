#include "GbaCore/SaveMemory.h"

#include <algorithm>

namespace Gba
{
	// SRAM is 32 KB and repeats through the 64 KB window.
	constexpr uint32_t SramSize = 32 * 1024;
	constexpr uint32_t FlashSectorSize = 4 * 1024;
	constexpr size_t SmallEepromSize = 512;
	constexpr size_t LargeEepromSize = 8 * 1024;
	// The largest save memory, 128 KB flash.
	constexpr size_t MaxSaveSize = 128 * 1024;
	// Each EEPROM address picks a block of 8 bytes.
	constexpr uint32_t EepromBlockSize = 8;

	void SaveMemory::Insert(SaveType type)
	{
		m_Type = type;
		size_t size = 0;
		switch (type)
		{
			case SaveType::Sram: size = SramSize; break;
			case SaveType::Flash64: size = 64 * 1024; break;
			case SaveType::Flash128: size = 128 * 1024; break;
			default: break;
		}
		// EEPROM's size isn't known until a save file or the game shows it.
		m_Data.assign(size, 0xFF);
		m_EepromAddressBits = 0;
		m_Changed = false;
		Reset();
	}

	size_t SaveMemory::Capacity() const
	{
		if (m_Type == SaveType::Eeprom && !m_EepromAddressBits) return LargeEepromSize;
		return m_Data.size();
	}

	void SaveMemory::SetEepromAddressBits(int bits)
	{
		m_EepromAddressBits = bits;
		m_Data.assign(bits == 6 ? SmallEepromSize : LargeEepromSize, 0xFF);
	}

	void SaveMemory::Load(std::span<const uint8_t> data)
	{
		if (m_Type == SaveType::Eeprom && !data.empty())
		{
			SetEepromAddressBits(data.size() >= LargeEepromSize ? 14 : 6);
		}
		std::ranges::fill(m_Data, uint8_t(0xFF));
		std::copy_n(data.begin(), std::min(data.size(), m_Data.size()), m_Data.begin());
		m_Changed = false;
	}

	void SaveMemory::Reset()
	{
		m_Unlock = 0;
		m_Identify = m_EraseArmed = m_Program = m_SelectBank = false;
		m_Bank = 0;
		m_EepromPhase = EepromPhase::Command;
		m_EepromBitCount = 0;
		m_EepromReadBit = EepromReplyBits;
	}

	void SaveMemory::BeginEepromTransfer(uint32_t count)
	{
		if (m_Type != SaveType::Eeprom || m_EepromAddressBits) return;
		if (count == 9 || count == 73) SetEepromAddressBits(6);
		else if (count == 17 || count == 81) SetEepromAddressBits(14);
	}

	uint16_t SaveMemory::ReadEeprom() const
	{
		if (m_Type != SaveType::Eeprom) return 1;
		if (m_EepromReadBit >= EepromReplyBits) return 1;

		const int bit = m_EepromReadBit++ - (EepromReplyBits - 64);
		if (bit < 0) return 0;
		// Each byte holds 8 bits of the block, the first sent in bit 7.
		const uint8_t byte = m_Data[m_EepromReadBlock * EepromBlockSize + bit / 8];
		return (byte >> (7 - bit % 8)) & 1;
	}

	void SaveMemory::WriteEeprom(uint16_t value)
	{
		if (m_Type != SaveType::Eeprom) return;
		// Without a save file or a DMA to go by, assume the small size.
		if (!m_EepromAddressBits) SetEepromAddressBits(6);

		const uint32_t bit = value & 1;
		++m_EepromBitCount;
		switch (m_EepromPhase)
		{
			case EepromPhase::Command:
				// A request starts with a 1. Until then the line is idle.
				if (m_EepromBitCount == 1 && !bit)
				{
					m_EepromBitCount = 0;
					return;
				}
				if (m_EepromBitCount < 2) return;
				m_EepromRead = bit;
				m_EepromReadBit = EepromReplyBits; // A new request ends any reply
				m_EepromAddress = 0;
				m_EepromPhase = EepromPhase::Address;
				break;
			case EepromPhase::Address:
				m_EepromAddress = (m_EepromAddress << 1) | bit;
				if (m_EepromBitCount < m_EepromAddressBits) return;
				// 8 KB uses the low 10 of its 14 address bits.
				m_EepromAddress &= static_cast<uint32_t>(m_Data.size() / EepromBlockSize - 1);
				m_EepromData = 0;
				m_EepromPhase = m_EepromRead ? EepromPhase::Stop : EepromPhase::Data;
				break;
			case EepromPhase::Data:
				m_EepromData = (m_EepromData << 1) | bit;
				if (m_EepromBitCount < 64) return;
				m_EepromPhase = EepromPhase::Stop;
				break;
			case EepromPhase::Stop:
				if (m_EepromRead)
				{
					m_EepromReadBlock = m_EepromAddress;
					m_EepromReadBit = 0;
				}
				else
				{
					// Writes finish at once, so the status read after is ready.
					for (uint32_t i = 0; i < EepromBlockSize; ++i)
					{
						m_Data[m_EepromAddress * EepromBlockSize + i] = static_cast<uint8_t>(m_EepromData >> (56 - 8 * i));
					}
					m_Changed = true;
				}
				m_EepromPhase = EepromPhase::Command;
				break;
		}
		m_EepromBitCount = 0;
	}

	uint8_t SaveMemory::Read(uint32_t address) const
	{
		const uint32_t offset = address & 0xFFFF;
		if (m_Type == SaveType::Sram) return m_Data[offset & (SramSize - 1)];
		if (IsFlash())
		{
			// The IDs of a Panasonic 64 KB chip, or a Sanyo 128 KB chip.
			const bool large = m_Type == SaveType::Flash128;
			if (m_Identify && offset < 2) return offset == 0 ? (large ? 0x62 : 0x32) : (large ? 0x13 : 0x1B);
			return m_Data[m_Bank + offset];
		}
		// With no memory fitted nothing drives the bus, so it reads as all ones.
		return 0xFF;
	}

	void SaveMemory::Write(uint32_t address, uint8_t value)
	{
		const uint32_t offset = address & 0xFFFF;
		if (m_Type == SaveType::Sram)
		{
			m_Data[offset & (SramSize - 1)] = value;
			m_Changed = true;
		}
		else if (IsFlash()) WriteFlash(offset, value);
	}

	void SaveMemory::WriteFlash(uint32_t offset, uint8_t value)
	{
		if (m_Program)
		{
			// Erased bytes can be programmed directly. Real chips can only
			// clear bits, but games erase first, so the value is stored as is.
			m_Data[m_Bank + offset] = value;
			m_Program = false;
			m_Changed = true;
			return;
		}
		if (m_SelectBank && offset == 0)
		{
			m_Bank = (value & 1) * 0x10000;
			m_SelectBank = false;
			return;
		}

		switch (m_Unlock)
		{
			case 0:
				m_Unlock = offset == 0x5555 && value == 0xAA;
				return;
			case 1:
				m_Unlock = offset == 0x2AAA && value == 0x55 ? 2 : 0;
				return;
		}

		// The command byte. Sector erase goes to the sector rather than 0x5555.
		m_Unlock = 0;
		const bool erase = m_EraseArmed;
		m_EraseArmed = false;
		if (erase && value == 0x30)
		{
			std::fill_n(m_Data.begin() + m_Bank + (offset & ~(FlashSectorSize - 1)), FlashSectorSize, uint8_t(0xFF));
			m_Changed = true;
			return;
		}
		if (offset != 0x5555) return;
		switch (value)
		{
			case 0x10: // Chip erase
				if (erase)
				{
					std::ranges::fill(m_Data, uint8_t(0xFF));
					m_Changed = true;
				}
				break;
			case 0x80: m_EraseArmed = true; break;
			case 0x90: m_Identify = true; break;
			case 0xA0: m_Program = true; break;
			case 0xB0: m_SelectBank = m_Type == SaveType::Flash128; break;
			case 0xF0: m_Identify = false; break;
		}
	}

	template<class Self, class Archive>
	void SaveMemory::Serialize(Self& self, Archive& state)
	{
		state.Block(self.m_Data, MaxSaveSize);
		state(self.m_Unlock);
		state(self.m_Identify);
		state(self.m_EraseArmed);
		state(self.m_Program);
		state(self.m_SelectBank);
		state(self.m_Bank);
		state(self.m_EepromAddressBits);
		state(self.m_EepromPhase);
		state(self.m_EepromBitCount);
		state(self.m_EepromRead);
		state(self.m_EepromAddress);
		state(self.m_EepromData);
		state(self.m_EepromReadBlock);
		state(self.m_EepromReadBit);
	}

	void SaveMemory::SaveState(State::Writer& state) const
	{
		state(m_Type);
		Serialize(*this, state);
	}

	void SaveMemory::LoadState(State::Reader& state)
	{
		SaveType type = SaveType::None;
		state(type);
		if (type != m_Type) throw State::InvalidState("The save state has a different save type");

		const auto previous = m_Data;
		Serialize(*this, state);

		// The data and command state must be ones the memory can reach, as
		// they index the data.
		bool valid = m_Unlock >= 0 && m_Unlock <= 2
			&& (m_Bank == 0 || (m_Type == SaveType::Flash128 && m_Bank == 0x10000))
			&& m_EepromBitCount >= 0 && m_EepromBitCount <= 64
			&& m_EepromReadBit >= 0 && m_EepromReadBit <= EepromReplyBits;
		if (m_Type == SaveType::Eeprom)
		{
			const size_t size = m_EepromAddressBits == 6 ? SmallEepromSize : m_EepromAddressBits == 14 ? LargeEepromSize : 0;
			const size_t blocks = size / EepromBlockSize;
			const bool addressed = m_EepromPhase == EepromPhase::Data || m_EepromPhase == EepromPhase::Stop;
			valid = valid && (m_EepromAddressBits == 0 || size != 0) && m_Data.size() == size
				&& static_cast<unsigned>(m_EepromPhase) <= static_cast<unsigned>(EepromPhase::Stop)
				&& (size != 0 || (m_EepromPhase == EepromPhase::Command && m_EepromReadBit == EepromReplyBits))
				&& (!addressed || m_EepromAddress < blocks)
				&& (m_EepromReadBit == EepromReplyBits || m_EepromReadBlock < blocks);
		}
		else
		{
			valid = valid && m_Data.size() == previous.size() && m_EepromAddressBits == 0;
		}
		if (!valid) throw State::InvalidState("Invalid save memory in the save state");

		if (m_Data != previous) m_Changed = true;
	}
}
