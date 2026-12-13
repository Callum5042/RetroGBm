#include "CppUnitTest.h"
#include "NullDisplayOutput.h"
#include "NullSoundOutput.h"
#include "NullNetworkOutput.h"

#include <RetroGBm/Cheats.h>
#include <RetroGBm/CgbEmulator.h>
#include <RetroGBm/Ram.h>

#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace CheatsTests
{
	TEST_CLASS(CheatsTests)
	{
	public:
		TEST_METHOD(ParseGamesharkCode_ReturnsToken)
		{
			// Act
			GamesharkToken token = ParseGamesharkCode("01FB04D2");

			// Assert
			Assert::AreEqual(static_cast<uint8_t>(0x01), token.bank);
			Assert::AreEqual(static_cast<uint8_t>(0xFB), token.value);
			Assert::AreEqual(static_cast<uint16_t>(0xD204), token.address);
		}

		TEST_METHOD(ParseGamesharkCode_HighBankByte_ReturnsToken)
		{
			// Act
			GamesharkToken token = ParseGamesharkCode("910730D2");

			// Assert
			Assert::AreEqual(static_cast<uint8_t>(0x91), token.bank);
			Assert::AreEqual(static_cast<uint8_t>(0x07), token.value);
			Assert::AreEqual(static_cast<uint16_t>(0xD230), token.address);
		}

		TEST_METHOD(ValidateCheatCodes_SingleCode_IsValid)
		{
			// Act
			CheatValidation result = ValidateCheatCodes("01FB04D2");

			// Assert
			Assert::IsTrue(result.valid);
			Assert::AreEqual(static_cast<size_t>(1), result.codes.size());
			Assert::AreEqual(std::string("01FB04D2"), result.codes[0]);
			Assert::AreEqual(static_cast<size_t>(0), result.error_line);
		}

		TEST_METHOD(ValidateCheatCodes_CrlfAndLf_SplitsLines)
		{
			// Act
			CheatValidation crlf = ValidateCheatCodes("019947D3\r\n019948D3\r\n019949D3");
			CheatValidation lf = ValidateCheatCodes("019947D3\n019948D3\n019949D3");

			// Assert
			std::vector<std::string> expected = { "019947D3", "019948D3", "019949D3" };
			Assert::IsTrue(crlf.valid);
			Assert::IsTrue(expected == crlf.codes);
			Assert::IsTrue(lf.valid);
			Assert::IsTrue(expected == lf.codes);
		}

		TEST_METHOD(ValidateCheatCodes_BlankLinesAndWhitespace_Ignored)
		{
			// Act
			CheatValidation result = ValidateCheatCodes("\r\n  01fb04d2  \r\n\r\n\t0199 47D3\r\n");

			// Assert
			Assert::IsTrue(result.valid);
			Assert::AreEqual(static_cast<size_t>(2), result.codes.size());
			Assert::AreEqual(std::string("01FB04D2"), result.codes[0]);
			Assert::AreEqual(std::string("019947D3"), result.codes[1]);
		}

		TEST_METHOD(ValidateCheatCodes_Empty_IsInvalidWithoutErrorLine)
		{
			// Act
			CheatValidation empty = ValidateCheatCodes("");
			CheatValidation blank = ValidateCheatCodes(" \r\n\t\r\n");

			// Assert
			Assert::IsFalse(empty.valid);
			Assert::AreEqual(static_cast<size_t>(0), empty.error_line);
			Assert::IsTrue(empty.codes.empty());
			Assert::IsFalse(blank.valid);
			Assert::AreEqual(static_cast<size_t>(0), blank.error_line);
		}

		TEST_METHOD(ValidateCheatCodes_TooShort_ReportsLine)
		{
			// Act
			CheatValidation result = ValidateCheatCodes("01FF16D0\r\n 01FF16D \r\n01FF17D0");

			// Assert
			Assert::IsFalse(result.valid);
			Assert::AreEqual(static_cast<size_t>(2), result.error_line);
			Assert::AreEqual(std::string("01FF16D"), result.error_text);
			Assert::IsTrue(result.codes.empty());
		}

		TEST_METHOD(ValidateCheatCodes_TooLong_ReportsLine)
		{
			// Act
			CheatValidation result = ValidateCheatCodes("01FF16D000");

			// Assert
			Assert::IsFalse(result.valid);
			Assert::AreEqual(static_cast<size_t>(1), result.error_line);
			Assert::AreEqual(std::string("01FF16D000"), result.error_text);
		}

		TEST_METHOD(ValidateCheatCodes_NonHex_ReportsLineCountingBlankLines)
		{
			// Act
			CheatValidation result = ValidateCheatCodes("01FB04D2\r\n\r\n01FG04D2");

			// Assert
			Assert::IsFalse(result.valid);
			Assert::AreEqual(static_cast<size_t>(3), result.error_line);
			Assert::AreEqual(std::string("01FG04D2"), result.error_text);
		}

		TEST_METHOD(ParseGameGenieCode_NineDigits_ReturnsTokenWithCompare)
		{
			// Act - address 0x4A17 is 4 (B ^ F), A, 1, 7 and compare 0xC8 is (C9 ror 2) ^ BA
			GameGenieToken token = ParseGameGenieCode("00A-17B-C49");

			// Assert
			Assert::AreEqual(static_cast<uint8_t>(0x00), token.value);
			Assert::AreEqual(static_cast<uint16_t>(0x4A17), token.address);
			Assert::IsTrue(token.has_compare);
			Assert::AreEqual(static_cast<uint8_t>(0xC8), token.compare);
		}

		TEST_METHOD(ParseGameGenieCode_SixDigits_ReturnsTokenWithoutCompare)
		{
			// Act
			GameGenieToken token = ParseGameGenieCode("3E1-23F");

			// Assert
			Assert::AreEqual(static_cast<uint8_t>(0x3E), token.value);
			Assert::AreEqual(static_cast<uint16_t>(0x0123), token.address);
			Assert::IsFalse(token.has_compare);
		}

		TEST_METHOD(ParseCheatCode_DetectsType)
		{
			// Act
			ParsedCheatCode gameshark = ParseCheatCode("01fb04d2");
			ParsedCheatCode genie_dashes = ParseCheatCode("00a-17b-c49");
			ParsedCheatCode genie_plain = ParseCheatCode("00A 17B C49");
			ParsedCheatCode genie_short = ParseCheatCode("3e123f");

			// Assert
			Assert::IsTrue(gameshark.type == CheatCodeType::Gameshark);
			Assert::AreEqual(std::string("01FB04D2"), gameshark.text);
			Assert::IsTrue(genie_dashes.type == CheatCodeType::GameGenie);
			Assert::AreEqual(std::string("00A-17B-C49"), genie_dashes.text);
			Assert::IsTrue(genie_plain.type == CheatCodeType::GameGenie);
			Assert::AreEqual(std::string("00A-17B-C49"), genie_plain.text);
			Assert::IsTrue(genie_short.type == CheatCodeType::GameGenie);
			Assert::AreEqual(std::string("3E1-23F"), genie_short.text);
		}

		TEST_METHOD(ParseCheatCode_Invalid)
		{
			// Assert - misplaced dashes, wrong lengths, non-hex and an address outside ROM (F digit 7 gives 0x8123)
			Assert::IsTrue(ParseCheatCode("00A1-7BC49").type == CheatCodeType::Invalid);
			Assert::IsTrue(ParseCheatCode("01FB-04D2").type == CheatCodeType::Invalid);
			Assert::IsTrue(ParseCheatCode("00A-17B-C4").type == CheatCodeType::Invalid);
			Assert::IsTrue(ParseCheatCode("00A17").type == CheatCodeType::Invalid);
			Assert::IsTrue(ParseCheatCode("00G-17B").type == CheatCodeType::Invalid);
			Assert::IsTrue(ParseCheatCode("3E1-237").type == CheatCodeType::Invalid);
			Assert::IsTrue(ParseCheatCode("").type == CheatCodeType::Invalid);
		}

		TEST_METHOD(ValidateCheatCodes_MixedTypes_IsValid)
		{
			// Act
			CheatValidation result = ValidateCheatCodes("01FB04D2\r\n00a17bc49\r\n3E1-23F");

			// Assert
			std::vector<std::string> expected = { "01FB04D2", "00A-17B-C49", "3E1-23F" };
			Assert::IsTrue(result.valid);
			Assert::IsTrue(expected == result.codes);
		}

		TEST_METHOD(ValidateCheatCodes_BadGameGenie_ReportsLine)
		{
			// Act
			CheatValidation result = ValidateCheatCodes("00A-17B-C49\r\n 00A-17B-C4 ");

			// Assert
			Assert::IsFalse(result.valid);
			Assert::AreEqual(static_cast<size_t>(2), result.error_line);
			Assert::AreEqual(std::string("00A-17B-C4"), result.error_text);
		}

		TEST_METHOD(ReadBus_GameGenieWithoutCompare_ReplacesRomByte)
		{
			// Arrange
			std::vector<uint8_t> rom(0x8000, 0x00);
			rom[0x0123] = 0x11;

			NullDisplayOutput display_output;
			NullSoundOutput sound_output;
			NullNetworkOutput network_output;
			CgbEmulator emulator(&display_output, &sound_output, &network_output);
			emulator.LoadRom(rom);

			// Act
			emulator.SetGamesharkCodes({ { "Test", { "3E1-23F" }, true } });

			// Assert
			Assert::AreEqual(static_cast<uint8_t>(0x3E), emulator.ReadBus(0x0123));
			Assert::AreEqual(static_cast<uint8_t>(0x00), emulator.ReadBus(0x0124));
		}

		TEST_METHOD(ReadBus_GameGenieWithCompare_OnlyReplacesMatchingByte)
		{
			// Arrange - 00A-17B-C49 replaces 0xC8 at 0x4A17 with 0x00
			std::vector<uint8_t> matching(0x8000, 0x00);
			matching[0x4A17] = 0xC8;
			std::vector<uint8_t> different(0x8000, 0x00);
			different[0x4A17] = 0xC9;

			NullDisplayOutput display_output;
			NullSoundOutput sound_output;
			NullNetworkOutput network_output;
			CgbEmulator emulator(&display_output, &sound_output, &network_output);
			const std::vector<CheatCode> codes = { { "Test", { "00A-17B-C49" }, true } };

			// Act
			emulator.LoadRom(matching);
			emulator.SetGamesharkCodes(codes);
			const uint8_t matching_value = emulator.ReadBus(0x4A17);

			emulator.LoadRom(different);
			emulator.SetGamesharkCodes(codes);
			const uint8_t different_value = emulator.ReadBus(0x4A17);

			// Assert
			Assert::AreEqual(static_cast<uint8_t>(0x00), matching_value);
			Assert::AreEqual(static_cast<uint8_t>(0xC9), different_value);
		}

		TEST_METHOD(ReadBus_DisabledGameGenie_NotApplied)
		{
			// Arrange
			std::vector<uint8_t> rom(0x8000, 0x00);
			rom[0x0123] = 0x11;

			NullDisplayOutput display_output;
			NullSoundOutput sound_output;
			NullNetworkOutput network_output;
			CgbEmulator emulator(&display_output, &sound_output, &network_output);
			emulator.LoadRom(rom);
			emulator.SetGamesharkCodes({ { "Test", { "3E1-23F" }, true } });

			// Act
			emulator.SetGamesharkCodeEnabled(0, false);

			// Assert
			Assert::AreEqual(static_cast<uint8_t>(0x11), emulator.ReadBus(0x0123));
		}

		TEST_METHOD(Tick_EnabledCheat_AppliedEachFrame)
		{
			// Arrange - ROM only cartridge filled with NOPs
			std::vector<uint8_t> rom(0x8000, 0x00);

			NullDisplayOutput display_output;
			NullSoundOutput sound_output;
			NullNetworkOutput network_output;
			CgbEmulator emulator(&display_output, &sound_output, &network_output);
			emulator.SetFramePacingEnabled(false);
			emulator.LoadRom(rom);

			emulator.SetGamesharkCodes({ { "Test", { "01FB04D2" }, true } });

			// Act - run more than one frame (70224 dots)
			for (int i = 0; i < 20000; ++i)
			{
				emulator.Tick();
			}

			// Assert
			Assert::AreEqual(static_cast<uint8_t>(0xFB), emulator.GetRam()->ReadWorkRam(0xD204));
		}

		TEST_METHOD(Tick_DisabledCheat_NotApplied)
		{
			// Arrange - ROM only cartridge filled with NOPs
			std::vector<uint8_t> rom(0x8000, 0x00);

			NullDisplayOutput display_output;
			NullSoundOutput sound_output;
			NullNetworkOutput network_output;
			CgbEmulator emulator(&display_output, &sound_output, &network_output);
			emulator.SetFramePacingEnabled(false);
			emulator.LoadRom(rom);

			emulator.SetGamesharkCodes({ { "Test", { "01FB04D2" }, false } });

			// Act - run more than one frame (70224 dots)
			for (int i = 0; i < 20000; ++i)
			{
				emulator.Tick();
			}

			// Assert
			Assert::AreEqual(static_cast<uint8_t>(0x00), emulator.GetRam()->ReadWorkRam(0xD204));
		}
	};
}
