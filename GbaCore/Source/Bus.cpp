#include "GbaCore/Bus.h"
#include "GbaCore/Cartridge/CartridgeHeader.h"

#include <utility>

namespace Gba
{
	constexpr uint32_t IwramBase = 0x03000000;
	constexpr uint32_t DisplayControl = 0x04000000;
	constexpr uint32_t PaletteBase = 0x05000000;

	void Bus::LoadRom(std::vector<uint8_t> rom)
	{
		m_Rom = std::move(rom);
	}

	void Bus::Reset()
	{
		m_Iwram.fill(0);
		m_DisplayControl = 0;
		m_Palette.fill(0);
	}

	bool Bus::CanAccessStack(uint32_t address, uint32_t size) const
	{
		return (address & 3) == 0 && size <= m_Iwram.size() && address - IwramBase <= m_Iwram.size() - size;
	}

	bool Bus::WriteHalfword(uint32_t address, uint16_t value)
	{
		if (address & 1)
		{
			return false;
		}
		if (address == DisplayControl)
		{
			m_DisplayControl = value;
		}
		else if ((address - PaletteBase) / 2 < m_Palette.size())
		{
			m_Palette[(address - PaletteBase) / 2] = value;
		}
		else if (address - IwramBase <= m_Iwram.size() - 2)
		{
			m_Iwram[address - IwramBase] = static_cast<uint8_t>(value);
			m_Iwram[address - IwramBase + 1] = static_cast<uint8_t>(value >> 8);
		}
		else
		{
			return false;
		}
		return true;
	}

	std::optional<uint16_t> Bus::ReadHalfword(uint32_t address) const
	{
		if (address & 1)
		{
			return std::nullopt;
		}
		const size_t offset = address - RomBase;
		if (offset < m_Rom.size() && m_Rom.size() - offset >= 2)
		{
			return static_cast<uint16_t>(m_Rom[offset] | (m_Rom[offset + 1] << 8));
		}
		if (address == DisplayControl)
		{
			return m_DisplayControl;
		}
		if ((address - PaletteBase) / 2 < m_Palette.size())
		{
			return m_Palette[(address - PaletteBase) / 2];
		}
		if (address - IwramBase <= m_Iwram.size() - 2)
		{
			return static_cast<uint16_t>(m_Iwram[address - IwramBase] | (m_Iwram[address - IwramBase + 1] << 8));
		}
		return std::nullopt;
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
