#pragma once

#include <cstdint>
#include <string>
#include <vector>

// GameShark codes write a byte to RAM once per frame
struct GamesharkToken
{
	uint8_t bank = 0;
	uint8_t value = 0;
	uint16_t address = 0;
};

// Parses an 8 hex digit GameShark code. The code must already be valid.
GamesharkToken ParseGamesharkCode(const std::string& code);

// Game Genie codes replace a byte whenever the game reads it from ROM (0000-7FFF)
struct GameGenieToken
{
	uint16_t address = 0;
	uint8_t value = 0;

	// 9 digit codes only replace the byte when the ROM holds the compare value,
	// so the code only affects the intended ROM bank
	bool has_compare = false;
	uint8_t compare = 0;
};

// Parses a Game Genie code of 6 or 9 hex digits, with or without dashes (ABC-DEF or ABC-DEF-GHI).
// The code must already be valid.
GameGenieToken ParseGameGenieCode(const std::string& code);

enum class CheatCodeType
{
	Invalid,
	Gameshark,
	GameGenie
};

struct ParsedCheatCode
{
	CheatCodeType type = CheatCodeType::Invalid;

	// The code uppercased with whitespace removed. Game Genie codes are written as ABC-DEF or ABC-DEF-GHI.
	std::string text;

	// Only the token matching the type is set
	GamesharkToken gameshark;
	GameGenieToken game_genie;
};

// Works out the type of a single code and parses it. Whitespace and case are ignored.
// GameShark codes are 8 hex digits. Game Genie codes are 6 or 9 hex digits, either without
// dashes or with them in the usual places, and must patch an address in ROM (0000-7FFF).
ParsedCheatCode ParseCheatCode(const std::string& code);

struct CheatValidation
{
	// True when there is at least one code and every non-blank line is a valid code
	bool valid = false;

	// Valid codes found, in the form given by ParsedCheatCode::text
	std::vector<std::string> codes;

	// 1-based line number of the first invalid line, 0 if none
	size_t error_line = 0;

	// The first invalid line, trimmed
	std::string error_text;
};

// Validates cheat codes entered one per line (LF or CRLF). Blank lines are skipped and each
// remaining line must be a GameShark or Game Genie code (see ParseCheatCode). The two kinds can be mixed.
CheatValidation ValidateCheatCodes(const std::string& text);
