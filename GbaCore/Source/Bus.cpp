#include "GbaCore/Bus.h"
#include "GbaCore/Cartridge/CartridgeHeader.h"

#include <utility>

namespace Gba
{
	constexpr uint32_t IwramBase = 0x03000000;

	void Bus::LoadRom(std::vector<uint8_t> rom)
	{
		m_Rom = std::move(rom);
	}

	void Bus::Reset()
	{
		m_Iwram.fill(0);
	}

	bool Bus::CanReadWord(uint32_t address) const
	{
		if (address - IwramBase <= m_Iwram.size() - 4)
		{
			return true;
		}

		const size_t offset = address - RomBase;
		return offset < m_Rom.size() && m_Rom.size() - offset >= 4;
	}

	std::optional<uint32_t> Bus::ReadWord(uint32_t address) const
	{
		if (!CanReadWord(address))
		{
			return std::nullopt;
		}

		const uint8_t* data = address >= RomBase
			? &m_Rom[address - RomBase]
			: &m_Iwram[address - IwramBase];
		return uint32_t(data[0])
			| (uint32_t(data[1]) << 8)
			| (uint32_t(data[2]) << 16)
			| (uint32_t(data[3]) << 24);
	}

	void Bus::WriteWord(uint32_t address, uint32_t value)
	{
		const size_t offset = address - IwramBase;
		if (offset > m_Iwram.size() - 4)
		{
			return;
		}

		for (size_t i = 0; i < 4; ++i)
		{
			m_Iwram[offset + i] = static_cast<uint8_t>(value >> (8 * i));
		}
	}
}
