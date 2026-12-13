#include "RetroGBm/Pch.h"
#include "RetroGBm/Cheats.h"
#include <cctype>
#include <cstdlib>

namespace
{
	bool IsHex(const std::string& text)
	{
		for (char c : text)
		{
			if (!std::isxdigit(static_cast<unsigned char>(c)))
			{
				return false;
			}
		}

		return true;
	}

	uint8_t HexValue(char c)
	{
		if (c >= '0' && c <= '9')
		{
			return static_cast<uint8_t>(c - '0');
		}

		return static_cast<uint8_t>(std::toupper(static_cast<unsigned char>(c)) - 'A' + 10);
	}

	std::string RemoveDashes(const std::string& text)
	{
		std::string result;
		for (char c : text)
		{
			if (c != '-')
			{
				result += c;
			}
		}

		return result;
	}
}

GamesharkToken ParseGamesharkCode(const std::string& code)
{
	// Convert string to hex value
	char* endptr;
	uint32_t value = static_cast<uint32_t>(strtoul(code.c_str(), &endptr, 16));

	// Extract the values
	GamesharkToken token;
	token.bank = (value >> 24) & 0xFF;
	token.value = (value >> 16) & 0xFF;
	token.address = ((value & 0xFF) << 8) | ((value >> 8) & 0xFF);

	return token;
}

GameGenieToken ParseGameGenieCode(const std::string& code)
{
	// Digits ABCDEFGHI: AB is the new value, FCDE is the address XOR F000,
	// GI is the compare value rotated left by two after an XOR with BA, and H is unused
	const std::string digits = RemoveDashes(code);

	uint8_t d[9] = {};
	for (size_t i = 0; i < digits.size() && i < 9; ++i)
	{
		d[i] = HexValue(digits[i]);
	}

	GameGenieToken token;
	token.value = static_cast<uint8_t>((d[0] << 4) | d[1]);
	token.address = static_cast<uint16_t>(((d[5] ^ 0xF) << 12) | (d[2] << 8) | (d[3] << 4) | d[4]);

	if (digits.size() >= 9)
	{
		uint8_t compare = static_cast<uint8_t>((d[6] << 4) | d[8]);
		compare = static_cast<uint8_t>((compare >> 2) | (compare << 6));

		token.has_compare = true;
		token.compare = compare ^ 0xBA;
	}

	return token;
}

ParsedCheatCode ParseCheatCode(const std::string& code)
{
	ParsedCheatCode result;

	// Remove all whitespace, including the '\r' of CRLF line endings
	std::string text;
	for (char c : code)
	{
		if (!std::isspace(static_cast<unsigned char>(c)))
		{
			text += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
		}
	}

	if (text.size() == 8 && IsHex(text))
	{
		result.type = CheatCodeType::Gameshark;
		result.text = text;
		result.gameshark = ParseGamesharkCode(text);
		return result;
	}

	// Game Genie codes have no dashes, or dashes after the 3rd and 6th digits
	const bool dashes_placed = (text.size() == 7 && text[3] == '-') || (text.size() == 11 && text[3] == '-' && text[7] == '-');
	if (text.find('-') != std::string::npos && !dashes_placed)
	{
		return result;
	}

	const std::string digits = RemoveDashes(text);
	if ((digits.size() != 6 && digits.size() != 9) || !IsHex(digits))
	{
		return result;
	}

	// The Game Genie sits between the console and the cartridge, so it can only patch ROM
	const GameGenieToken token = ParseGameGenieCode(digits);
	if (token.address > 0x7FFF)
	{
		return result;
	}

	result.type = CheatCodeType::GameGenie;
	result.text = digits.substr(0, 3) + "-" + digits.substr(3, 3);
	if (digits.size() == 9)
	{
		result.text += "-" + digits.substr(6, 3);
	}

	result.game_genie = token;
	return result;
}

CheatValidation ValidateCheatCodes(const std::string& text)
{
	CheatValidation result;

	size_t line_number = 0;
	size_t start = 0;
	while (start <= text.size())
	{
		size_t end = text.find('\n', start);
		if (end == std::string::npos)
		{
			end = text.size();
		}

		const std::string line = text.substr(start, end - start);
		start = end + 1;
		++line_number;

		size_t first = line.find_first_not_of(" \t\r\f\v");
		if (first == std::string::npos)
		{
			continue;
		}

		const ParsedCheatCode code = ParseCheatCode(line);
		if (code.type == CheatCodeType::Invalid)
		{
			// Report the line as typed, without surrounding whitespace
			size_t last = line.find_last_not_of(" \t\r\f\v");

			result.valid = false;
			result.codes.clear();
			result.error_line = line_number;
			result.error_text = line.substr(first, last - first + 1);
			return result;
		}

		result.codes.push_back(code.text);
	}

	result.valid = !result.codes.empty();
	return result;
}
