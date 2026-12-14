#include "GbaCore/SaveMemory.h"

namespace Gba
{
	void SaveMemory::Insert(SaveType type)
	{
		m_Type = type;
	}

	uint8_t SaveMemory::Read(uint32_t) const
	{
		// Nothing drives the bus, so it reads as all ones.
		return 0xFF;
	}

	void SaveMemory::Write(uint32_t, uint8_t)
	{
	}
}
