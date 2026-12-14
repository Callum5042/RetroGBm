#include "GbaCore/SaveMemory.h"

namespace Gba
{
	// SRAM is 32 KB and repeats through the 64 KB window.
	constexpr uint32_t SramSize = 32 * 1024;

	void SaveMemory::Insert(SaveType type)
	{
		m_Type = type;
		m_Data.assign(type == SaveType::Sram ? SramSize : 0, 0xFF);
	}

	uint8_t SaveMemory::Read(uint32_t address) const
	{
		// With no memory fitted nothing drives the bus, so it reads as all ones.
		if (m_Type != SaveType::Sram) return 0xFF;
		return m_Data[address & (SramSize - 1)];
	}

	void SaveMemory::Write(uint32_t address, uint8_t value)
	{
		if (m_Type == SaveType::Sram) m_Data[address & (SramSize - 1)] = value;
	}
}
