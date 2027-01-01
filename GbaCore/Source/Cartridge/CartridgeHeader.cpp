#include "GbaCore/Cartridge/CartridgeHeader.h"
#include "GbaCore/Instructions.h"

#include <algorithm>
#include <format>
#include <string_view>

namespace
{
	// File-format identification only, not authentication. The inspector doesn't
	// need a copy of the manufacturer's artwork to report whether it matches.
	bool MatchesHeaderLogo(const uint8_t* field)
	{
		uint64_t fingerprint = 0xcbf29ce484222325ULL;
		for (size_t i = 0; i < 156; ++i)
		{
			fingerprint = (fingerprint ^ field[i]) * 0x100000001b3ULL;
		}
		return fingerprint == 0xa486c96c34b7ed76ULL;
	}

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
		if ((entry_instruction >> 24) != Op::BranchAlways)
		{
			return std::nullopt;
		}

		return Op::BranchTarget(RomBase, entry_instruction);
	}

	std::optional<CartridgeHeader> ReadCartridgeHeader(const std::vector<uint8_t>& filedata)
	{
		if (filedata.size() < CartridgeHeaderEnd)
		{
			return std::nullopt;
		}

		CartridgeHeader header;
		header.entry_instruction = static_cast<uint32_t>(filedata[0x00] | (filedata[0x01] << 8) | (filedata[0x02] << 16) | (filedata[0x03] << 24));
		header.logo_matches = MatchesHeaderLogo(filedata.data() + 0x04);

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
