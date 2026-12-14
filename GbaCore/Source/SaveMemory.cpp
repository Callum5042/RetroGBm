#include "GbaCore/SaveMemory.h"

#include <algorithm>

namespace Gba
{
	// SRAM is 32 KB and repeats through the 64 KB window.
	constexpr uint32_t SramSize = 32 * 1024;
	constexpr uint32_t FlashSectorSize = 4 * 1024;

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
		m_Data.assign(size, 0xFF);
		m_Changed = false;
		Reset();
	}

	void SaveMemory::Load(std::span<const uint8_t> data)
	{
		std::ranges::fill(m_Data, uint8_t(0xFF));
		std::copy_n(data.begin(), std::min(data.size(), m_Data.size()), m_Data.begin());
		m_Changed = false;
	}

	void SaveMemory::Reset()
	{
		m_Unlock = 0;
		m_Identify = m_EraseArmed = m_Program = m_SelectBank = false;
		m_Bank = 0;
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
}
