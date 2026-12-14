#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Gba
{
	constexpr uint32_t RomBase = 0x08000000;
	constexpr size_t MaxRomSize = 32 * 1024 * 1024;

	// Save hardware on the cartridge. The header doesn't say which one a game uses, so it's
	// found from the save library name Nintendo's SDK left in the ROM (e.g. "FLASH1M_V103").
	enum class SaveType
	{
		None,
		Eeprom,
		Sram,
		Flash64,
		Flash128,
	};

	// Everything in the cartridge header ($000-$0BF), read straight from the ROM bytes,
	// plus what can be worked out from the rest of the ROM. Works without loading the game.
	struct CartridgeHeader
	{
		uint32_t entry_instruction = 0;
		bool logo_matches = false;

		std::string title;
		std::string game_code;
		std::string maker_code;
		uint8_t fixed_value = 0;
		uint8_t main_unit_code = 0;
		uint8_t device_type = 0;
		uint8_t version = 0;

		uint8_t complement_check = 0;
		uint8_t computed_complement_check = 0;

		size_t rom_size = 0;
		SaveType save_type = SaveType::None;
		bool has_rtc = false;

		inline bool IsComplementCheckValid() const { return complement_check == computed_complement_check; }
		inline bool IsFixedValueValid() const { return fixed_value == 0x96; }

		// Where the entry point's ARM branch lands, or nothing when $000 isn't a branch
		std::optional<uint32_t> EntryPointAddress() const;
	};

	// Smallest file that holds a full header
	constexpr size_t CartridgeHeaderEnd = 0x00C0;

	// Returns nothing when the file is too small to hold a header
	std::optional<CartridgeHeader> ReadCartridgeHeader(const std::vector<uint8_t>& filedata);

	// Display text for the header fields
	std::string CartridgeGameTypeName(const std::string& game_code);
	std::string CartridgeRegionName(const std::string& game_code);
	std::string CartridgeRomSizeName(size_t rom_size);
	std::string CartridgeSaveTypeName(SaveType save_type);
}
