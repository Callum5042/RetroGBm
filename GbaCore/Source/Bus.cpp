#include "GbaCore/Bus.h"
#include "GbaCore/Cartridge/CartridgeHeader.h"

#include <bit>
#include <utility>

namespace Gba
{
	constexpr uint32_t IwramBase = 0x03000000;
	constexpr uint32_t DisplayControl = 0x04000000;
	constexpr uint32_t DisplayStatus = 0x04000004;
	constexpr uint32_t VerticalCount = 0x04000006;
	constexpr uint32_t PaletteBase = 0x05000000;
	constexpr uint32_t VramBase = 0x06000000;

	void Bus::LoadRom(std::vector<uint8_t> rom)
	{
		m_Rom = std::move(rom);
	}

	void Bus::Reset()
	{
		m_Iwram.fill(0);
		Video.Reset();
	}

	bool Bus::CanWriteWords(uint32_t address, uint32_t size) const
	{
		return (address & 3) == 0 &&
			((size <= m_Iwram.size() && address - IwramBase <= m_Iwram.size() - size) ||
			 (size <= Video.Vram.size() && address - VramBase <= Video.Vram.size() - size));
	}

	bool Bus::WriteByte(uint32_t address, uint8_t value)
	{
		// Byte stores to BG VRAM and palette RAM drive both byte lanes.
		if (address - VramBase < 0x14000 || address - PaletteBase < 1024)
		{
			return WriteHalfword(address & ~1u, static_cast<uint16_t>(value * 0x101));
		}
		const size_t offset = address - IwramBase;
		if (offset >= m_Iwram.size()) return false;
		m_Iwram[offset] = value;
		return true;
	}

	std::optional<uint8_t> Bus::ReadByte(uint32_t address) const
	{
		if (address - IwramBase < m_Iwram.size()) return m_Iwram[address - IwramBase];
		if (address - VramBase < Video.Vram.size()) return Video.Vram[address - VramBase];
		if (address - PaletteBase < 1024 || address - DisplayControl < 8)
		{
			const auto value = ReadHalfword(address & ~1u);
			if (value) return static_cast<uint8_t>(*value >> ((address & 1) * 8));
		}
		if (address - RomBase < m_Rom.size()) return m_Rom[address - RomBase];
		return std::nullopt;
	}

	bool Bus::WriteHalfword(uint32_t address, uint16_t value)
	{
		if (address & 1)
		{
			return false;
		}
		if (address == DisplayControl)
		{
			Video.Control = value;
		}
		else if (address == DisplayStatus)
		{
			Video.StatusControl = value & 0xFF38;
		}
		else if ((address - PaletteBase) / 2 < Video.Palette.size())
		{
			Video.Palette[(address - PaletteBase) / 2] = value;
		}
		else if (address - VramBase <= Video.Vram.size() - 2)
		{
			Video.Vram[address - VramBase] = static_cast<uint8_t>(value);
			Video.Vram[address - VramBase + 1] = static_cast<uint8_t>(value >> 8);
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
			return Video.Control;
		}
		if (address == DisplayStatus) return Video.Status();
		if (address == VerticalCount) return Video.Line();
		if ((address - PaletteBase) / 2 < Video.Palette.size())
		{
			return Video.Palette[(address - PaletteBase) / 2];
		}
		if (address - VramBase <= Video.Vram.size() - 2)
		{
			return static_cast<uint16_t>(Video.Vram[address - VramBase] | (Video.Vram[address - VramBase + 1] << 8));
		}
		if (address - IwramBase <= m_Iwram.size() - 2)
		{
			return static_cast<uint16_t>(m_Iwram[address - IwramBase] | (m_Iwram[address - IwramBase + 1] << 8));
		}
		return std::nullopt;
	}

	bool Bus::CanReadWord(uint32_t address) const
	{
		if (address == DisplayStatus || address - VramBase <= Video.Vram.size() - 4 ||
			(address - PaletteBase <= 1020 && !(address & 3))) return true;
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

		if (address == DisplayStatus || address - PaletteBase <= 1020)
		{
			return uint32_t(ReadHalfword(address).value()) | (uint32_t(ReadHalfword(address + 2).value()) << 16);
		}
		const uint8_t* data;
		if (address >= RomBase) data = &m_Rom[address - RomBase];
		else if (address >= VramBase) data = &Video.Vram[address - VramBase];
		else data = &m_Iwram[address - IwramBase];
		return uint32_t(data[0])
			| (uint32_t(data[1]) << 8)
			| (uint32_t(data[2]) << 16)
			| (uint32_t(data[3]) << 24);
	}

	std::optional<uint32_t> Bus::ReadArmData(uint32_t address, bool byte, uint32_t pc) const
	{
		// On the unused bus, ARM data reads see the prefetched instruction.
		// Keep unmapped peripherals and missing cartridge data unsupported.
		const bool unused = (address >= 0x00004000 && address < 0x02000000) || address >= 0x10000000;
		if (byte && !unused)
		{
			return ReadByte(address);
		}
		const auto word = ReadWord(unused ? pc + 8 : address & ~3u);
		if (!word) return std::nullopt;

		// LDR rotates an aligned word according to the original address.
		const uint32_t rotated = std::rotr(*word, static_cast<int>((address & 3) * 8));
		return byte ? rotated & 0xFF : rotated;
	}

	bool Bus::WriteWord(uint32_t address, uint32_t value)
	{
		if (!(address & 3) && address - PaletteBase <= 1020)
		{
			return WriteHalfword(address, static_cast<uint16_t>(value)) &&
				WriteHalfword(address + 2, static_cast<uint16_t>(value >> 16));
		}
		uint8_t* data;
		if (address - IwramBase <= m_Iwram.size() - 4) data = &m_Iwram[address - IwramBase];
		else if (address - VramBase <= Video.Vram.size() - 4) data = &Video.Vram[address - VramBase];
		else return false;

		for (size_t i = 0; i < 4; ++i)
		{
			data[i] = static_cast<uint8_t>(value >> (8 * i));
		}
		return true;
	}
}
