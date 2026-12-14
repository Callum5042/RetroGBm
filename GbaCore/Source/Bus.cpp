#include "GbaCore/Bus.h"
#include "GbaCore/Cartridge/CartridgeHeader.h"

#include <algorithm>
#include <bit>
#include <utility>

namespace Gba
{
	constexpr uint32_t EwramBase = 0x02000000;
	constexpr uint32_t IwramBase = 0x03000000;
	constexpr uint32_t DisplayControl = 0x04000000;
	constexpr uint32_t DisplayStatus = 0x04000004;
	constexpr uint32_t VerticalCount = 0x04000006;
	constexpr uint32_t PaletteBase = 0x05000000;
	constexpr uint32_t VramBase = 0x06000000;

	// Fold an address in a mirrored region onto the region's first copy.
	static uint32_t Mirror(uint32_t address)
	{
		switch (address >> 24)
		{
		case 0x02: return EwramBase | (address & 0x3FFFF);
		case 0x03: return IwramBase | (address & 0x7FFF);
		case 0x05: return PaletteBase | (address & 0x3FF);
		case 0x06:
		{
			// 96 KB repeats every 128 KB. The top 32 KB repeats the 32 KB below it.
			const uint32_t offset = address & 0x1FFFF;
			return VramBase | (offset >= 0x18000 ? offset - 0x8000 : offset);
		}
		default: return address;
		}
	}

	void Bus::LoadRom(std::vector<uint8_t> rom)
	{
		m_Rom = std::move(rom);
	}

	void Bus::Reset()
	{
		std::ranges::fill(m_Ewram, uint8_t(0));
		m_Iwram.fill(0);
		Video.Reset();
	}

	const uint8_t* Bus::WorkRam(uint32_t address, uint32_t size) const
	{
		if (size <= m_Ewram.size() && address - EwramBase <= m_Ewram.size() - size) return &m_Ewram[address - EwramBase];
		if (size <= m_Iwram.size() && address - IwramBase <= m_Iwram.size() - size) return &m_Iwram[address - IwramBase];
		return nullptr;
	}

	uint8_t* Bus::WorkRam(uint32_t address, uint32_t size)
	{
		return const_cast<uint8_t*>(std::as_const(*this).WorkRam(address, size));
	}

	bool Bus::CanWriteWords(uint32_t address, uint32_t size) const
	{
		// Each word mirrors separately, so a block may wrap within its region.
		if (address & 3) return false;
		for (uint32_t i = 0; i < size; i += 4)
		{
			if (!CanWriteWord(Mirror(address + i))) return false;
		}
		return true;
	}

	bool Bus::CanWriteWord(uint32_t address) const
	{
		return (!(address & 3) && address - PaletteBase <= 1020) || WorkRam(address, 4) ||
			address - VramBase <= Video.Vram.size() - 4;
	}

	bool Bus::WriteByte(uint32_t address, uint8_t value)
	{
		address = Mirror(address);
		// Byte stores to BG VRAM and palette RAM drive both byte lanes.
		if (address - VramBase < 0x14000 || address - PaletteBase < 1024)
		{
			return WriteHalfword(address & ~1u, static_cast<uint16_t>(value * 0x101));
		}
		uint8_t* ram = WorkRam(address, 1);
		if (!ram) return false;
		*ram = value;
		return true;
	}

	std::optional<uint8_t> Bus::ReadByte(uint32_t address) const
	{
		address = Mirror(address);
		if (const uint8_t* ram = WorkRam(address, 1)) return *ram;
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
		address = Mirror(address);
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
		else if (uint8_t* ram = WorkRam(address, 2))
		{
			ram[0] = static_cast<uint8_t>(value);
			ram[1] = static_cast<uint8_t>(value >> 8);
		}
		else
		{
			return false;
		}
		return true;
	}

	std::optional<uint16_t> Bus::ReadHalfword(uint32_t address) const
	{
		address = Mirror(address);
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
		if (const uint8_t* ram = WorkRam(address, 2))
		{
			return static_cast<uint16_t>(ram[0] | (ram[1] << 8));
		}
		return std::nullopt;
	}

	bool Bus::CanReadWord(uint32_t address) const
	{
		address = Mirror(address);
		if (address == DisplayStatus || address - VramBase <= Video.Vram.size() - 4 ||
			(address - PaletteBase <= 1020 && !(address & 3))) return true;
		if (WorkRam(address, 4))
		{
			return true;
		}

		const size_t offset = address - RomBase;
		return offset < m_Rom.size() && m_Rom.size() - offset >= 4;
	}

	std::optional<uint32_t> Bus::ReadWord(uint32_t address) const
	{
		address = Mirror(address);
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
		else data = WorkRam(address, 4);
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
		address = Mirror(address);
		if (!CanWriteWord(address)) return false;
		if (address - PaletteBase <= 1020)
		{
			return WriteHalfword(address, static_cast<uint16_t>(value)) &&
				WriteHalfword(address + 2, static_cast<uint16_t>(value >> 16));
		}
		uint8_t* data = WorkRam(address, 4);
		if (!data) data = &Video.Vram[address - VramBase];

		for (size_t i = 0; i < 4; ++i)
		{
			data[i] = static_cast<uint8_t>(value >> (8 * i));
		}
		return true;
	}
}
