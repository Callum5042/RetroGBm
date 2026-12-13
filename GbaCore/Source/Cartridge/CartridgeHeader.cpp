#include "GbaCore/Cartridge/CartridgeHeader.h"

#include <algorithm>
#include <array>
#include <format>
#include <string_view>

namespace
{
	// The compressed logo bitmap the BIOS compares against $004-$09F
	constexpr std::array<uint8_t, 156> HeaderLogo =
	{
		0x24, 0xFF, 0xAE, 0x51, 0x69, 0x9A, 0xA2, 0x21, 0x3D, 0x84, 0x82, 0x0A, 0x84, 0xE4, 0x09, 0xAD,
		0x11, 0x24, 0x8B, 0x98, 0xC0, 0x81, 0x7F, 0x21, 0xA3, 0x52, 0xBE, 0x19, 0x93, 0x09, 0xCE, 0x20,
		0x10, 0x46, 0x4A, 0x4A, 0xF8, 0x27, 0x31, 0xEC, 0x58, 0xC7, 0xE8, 0x33, 0x82, 0xE3, 0xCE, 0xBF,
		0x85, 0xF4, 0xDF, 0x94, 0xCE, 0x4B, 0x09, 0xC1, 0x94, 0x56, 0x8A, 0xC0, 0x13, 0x72, 0xA7, 0xFC,
		0x9F, 0x84, 0x4D, 0x73, 0xA3, 0xCA, 0x9A, 0x61, 0x58, 0x97, 0xA3, 0x27, 0xFC, 0x03, 0x98, 0x76,
		0x23, 0x1D, 0xC7, 0x61, 0x03, 0x04, 0xAE, 0x56, 0xBF, 0x38, 0x84, 0x00, 0x40, 0xA7, 0x0E, 0xFD,
		0xFF, 0x52, 0xFE, 0x03, 0x6F, 0x95, 0x30, 0xF1, 0x97, 0xFB, 0xC0, 0x85, 0x60, 0xD6, 0x80, 0x25,
		0xA9, 0x63, 0xBE, 0x03, 0x01, 0x4E, 0x38, 0xE2, 0xF9, 0xA2, 0x34, 0xFF, 0xBB, 0x3E, 0x03, 0x44,
		0x78, 0x00, 0x90, 0xCB, 0x88, 0x11, 0x3A, 0x94, 0x65, 0xC0, 0x7C, 0x63, 0x87, 0xF0, 0x3C, 0xAF,
		0xD6, 0x25, 0xE4, 0x8B, 0x38, 0x0A, 0xAC, 0x72, 0x21, 0xD4, 0xF8, 0x07,
	};

	// The ROM is mapped here, so the entry point branch is relative to it
	constexpr uint32_t RomBase = 0x08000000;

	// Header text is ASCII; anything else is shown as a space so it can't break the UI
	std::string ReadText(const std::vector<uint8_t>& filedata, size_t start, size_t length)
	{
		std::string text;
		for (size_t i = start; i < start + length; ++i)
		{
			uint8_t c = filedata[i];
			if (c == 0)
			{
				break;
			}

			text.push_back((c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : ' ');
		}

		// Trim trailing spaces
		while (!text.empty() && text.back() == ' ')
		{
			text.pop_back();
		}

		return text;
	}

	bool Contains(const std::vector<uint8_t>& filedata, std::string_view text)
	{
		return std::search(filedata.begin(), filedata.end(), text.begin(), text.end()) != filedata.end();
	}

	Gba::SaveType FindSaveType(const std::vector<uint8_t>& filedata)
	{
		// Each name is followed by a 3-digit library version, e.g. "SRAM_V113"
		if (Contains(filedata, "EEPROM_V"))
		{
			return Gba::SaveType::Eeprom;
		}
		else if (Contains(filedata, "SRAM_V") || Contains(filedata, "SRAM_F_V"))
		{
			return Gba::SaveType::Sram;
		}
		else if (Contains(filedata, "FLASH1M_V"))
		{
			return Gba::SaveType::Flash128;
		}
		else if (Contains(filedata, "FLASH_V") || Contains(filedata, "FLASH512_V"))
		{
			return Gba::SaveType::Flash64;
		}

		return Gba::SaveType::None;
	}
}

namespace Gba
{
	std::optional<uint32_t> CartridgeHeader::EntryPointAddress() const
	{
		// ARM "B" with the always condition: $EA, then a signed 24-bit word offset from PC + 8
		if ((entry_instruction & 0xFF000000) != 0xEA000000)
		{
			return std::nullopt;
		}

		int32_t offset = static_cast<int32_t>(entry_instruction << 8) >> 8;
		return static_cast<uint32_t>(RomBase + 8 + offset * 4);
	}

	std::optional<CartridgeHeader> ReadCartridgeHeader(const std::vector<uint8_t>& filedata)
	{
		if (filedata.size() < CartridgeHeaderEnd)
		{
			return std::nullopt;
		}

		CartridgeHeader header;
		header.entry_instruction = static_cast<uint32_t>(filedata[0x00] | (filedata[0x01] << 8) | (filedata[0x02] << 16) | (filedata[0x03] << 24));
		header.logo_matches = std::equal(HeaderLogo.begin(), HeaderLogo.end(), filedata.begin() + 0x04);

		header.title = ReadText(filedata, 0xA0, 12);
		header.game_code = ReadText(filedata, 0xAC, 4);
		header.maker_code = ReadText(filedata, 0xB0, 2);
		header.fixed_value = filedata[0xB2];
		header.main_unit_code = filedata[0xB3];
		header.device_type = filedata[0xB4];
		header.version = filedata[0xBC];
		header.complement_check = filedata[0xBD];

		// Complement check covers $0A0-$0BC
		uint8_t checksum = 0;
		for (size_t i = 0xA0; i <= 0xBC; ++i)
		{
			checksum = static_cast<uint8_t>(checksum - filedata[i]);
		}
		header.computed_complement_check = static_cast<uint8_t>(checksum - 0x19);

		header.rom_size = filedata.size();
		header.save_type = FindSaveType(filedata);
		header.has_rtc = Contains(filedata, "SIIRTC_V");

		return header;
	}

	std::string CartridgeGameTypeName(const std::string& game_code)
	{
		if (game_code.empty())
		{
			return "None";
		}

		switch (game_code[0])
		{
			case 'A':
			case 'B':
			case 'C':
				return "Normal game";
			case 'F':
				return "Classic NES Series";
			case 'K':
				return "Tilt sensor";
			case 'P':
				return "e-Reader";
			case 'R':
				return "Rumble and gyro sensor";
			case 'U':
				return "Real-time clock and solar sensor";
			case 'V':
				return "Rumble";
			default:
				return std::format("Unknown ('{}')", game_code[0]);
		}
	}

	std::string CartridgeRegionName(const std::string& game_code)
	{
		if (game_code.size() != 4)
		{
			return "None";
		}

		switch (game_code[3])
		{
			case 'J':
				return "Japan";
			case 'E':
				return "USA";
			case 'P':
				return "Europe";
			case 'D':
				return "Germany";
			case 'F':
				return "France";
			case 'I':
				return "Italy";
			case 'S':
				return "Spain";
			default:
				return std::format("Unknown ('{}')", game_code[3]);
		}
	}

	std::string CartridgeRomSizeName(size_t rom_size)
	{
		constexpr size_t KiB = 1024;
		constexpr size_t MiB = 1024 * 1024;

		if (rom_size >= MiB && rom_size % MiB == 0)
		{
			return std::format("{} MiB", rom_size / MiB);
		}
		else if (rom_size >= MiB)
		{
			return std::format("{:.1f} MiB", static_cast<double>(rom_size) / MiB);
		}
		else if (rom_size % KiB == 0)
		{
			return std::format("{} KiB", rom_size / KiB);
		}

		return std::format("{} bytes", rom_size);
	}

	std::string CartridgeSaveTypeName(SaveType save_type)
	{
		switch (save_type)
		{
			case SaveType::Eeprom:
				return "EEPROM (512 bytes or 8 KiB)";
			case SaveType::Sram:
				return "SRAM (32 KiB)";
			case SaveType::Flash64:
				return "Flash (64 KiB)";
			case SaveType::Flash128:
				return "Flash (128 KiB)";
			case SaveType::None:
			default:
				return "None";
		}
	}
}
