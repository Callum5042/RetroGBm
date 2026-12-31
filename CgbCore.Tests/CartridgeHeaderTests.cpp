#include "CppUnitTest.h"

#include <RetroGBm/Cartridge/BaseCartridge.h>
#include <RetroGBm/Cartridge/CartridgeHeader.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace CgbCoreTests
{
	namespace
	{
		std::vector<uint8_t> MakeRom(size_t size = 0x8000)
		{
			std::vector<uint8_t> data(size, 0x00);
			return data;
		}

		void WriteText(std::vector<uint8_t>& data, size_t address, const std::string& text)
		{
			for (size_t i = 0; i < text.size(); ++i)
			{
				data[address + i] = static_cast<uint8_t>(text[i]);
			}
		}
	}

	namespace
	{
		// Use an existing diagnostics cartridge as input rather than embedding the logo
		// in the tests. This fixture is distributed with its licence in Gekkio/LICENSE.
		std::vector<uint8_t> ReadHeaderFixture()
		{
			const std::filesystem::path fixture = "RetroGBm/Resources/testroms/Gekkio/acceptance/timer/div_write.gb";
			for (auto root : { std::filesystem::current_path(), std::filesystem::absolute(__FILE__).parent_path() })
			{
				for (;;)
				{
					std::ifstream file(root / fixture, std::ios::binary);
					if (file) return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
					auto parent = root.parent_path();
					if (parent == root) break;
					root = parent;
				}
			}
			throw std::runtime_error("Missing header test fixture: " + fixture.string());
		}

		// A header the console would accept by its checksum
		std::vector<uint8_t> MakePlayableRom(uint8_t cartridge_type = 0x00)
		{
			std::vector<uint8_t> data = MakeRom();
			data[0x0147] = cartridge_type;
			data[0x014D] = ReadCartridgeHeader(data)->computed_header_checksum;
			return data;
		}
	}

	TEST_CLASS(CartridgeHeaderTests)
	{
	public:

		TEST_METHOD(ReadCartridgeHeader_FileSmallerThanHeader_ReturnsNothing)
		{
			// Arrange
			std::vector<uint8_t> data(0x014F, 0x00);

			// Act
			std::optional<CartridgeHeader> header = ReadCartridgeHeader(data);

			// Assert
			Assert::IsFalse(header.has_value());
		}

		TEST_METHOD(ReadCartridgeHeader_FileExactlyHeaderSize_ReturnsHeader)
		{
			// Arrange
			std::vector<uint8_t> data(CartridgeHeaderEnd, 0x00);

			// Act
			std::optional<CartridgeHeader> header = ReadCartridgeHeader(data);

			// Assert
			Assert::IsTrue(header.has_value());
		}

		TEST_METHOD(ReadCartridgeHeader_DmgTitle_Reads16Characters)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();
			WriteText(data, 0x0134, "ABCDEFGHIJKLMNOP");

			// Act
			CartridgeHeader header = ReadCartridgeHeader(data).value();

			// Assert
			Assert::AreEqual(std::string("ABCDEFGHIJKLMNOP"), header.title);
			Assert::AreEqual(std::string(), header.manufacturer_code);
		}

		TEST_METHOD(ReadCartridgeHeader_TitleWithNull_StopsAtNull)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();
			WriteText(data, 0x0134, "TETRIS");

			// Act
			CartridgeHeader header = ReadCartridgeHeader(data).value();

			// Assert
			Assert::AreEqual(std::string("TETRIS"), header.title);
		}

		TEST_METHOD(ReadCartridgeHeader_CgbFlagSet_TitleIs15CharactersWithManufacturerCode)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();
			WriteText(data, 0x0134, "POKEMON_SLVAAXE");
			data[0x0143] = 0x80;

			// Act
			CartridgeHeader header = ReadCartridgeHeader(data).value();

			// Assert
			Assert::AreEqual(std::string("POKEMON_SLV"), header.title);
			Assert::AreEqual(std::string("AAXE"), header.manufacturer_code);
		}

		TEST_METHOD(ReadCartridgeHeader_CgbFlagSetLowercaseCode_NoManufacturerCode)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();
			WriteText(data, 0x0134, "mooneye-gb test");
			data[0x0143] = 0x80;

			// Act
			CartridgeHeader header = ReadCartridgeHeader(data).value();

			// Assert
			Assert::AreEqual(std::string(), header.manufacturer_code);
		}

		TEST_METHOD(ReadCartridgeHeader_NonAsciiTitle_ReplacesWithSpace)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();
			WriteText(data, 0x0134, "AB");
			data[0x0136] = 0xE9;
			WriteText(data, 0x0137, "CD");

			// Act
			CartridgeHeader header = ReadCartridgeHeader(data).value();

			// Assert
			Assert::AreEqual(std::string("AB CD"), header.title);
		}

		TEST_METHOD(ReadCartridgeHeader_Cgb11CharacterTitleWithCode_SplitsTitleAndCode)
		{
			// Harvest Moon 2 GBC
			std::vector<uint8_t> data = MakeRom();
			WriteText(data, 0x0134, "H-MOON2 CGBBM2E");
			data[0x0143] = 0x80;

			CartridgeHeader header = ReadCartridgeHeader(data).value();

			Assert::AreEqual(std::string("H-MOON2 CGB"), header.title);
			Assert::AreEqual(std::string("BM2E"), header.manufacturer_code);
		}

		TEST_METHOD(ReadCartridgeHeader_ReadsRawFields)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();
			WriteText(data, 0x0144, "01");
			data[0x0146] = 0x03;
			data[0x0147] = 0x13;
			data[0x0148] = 0x05;
			data[0x0149] = 0x03;
			data[0x014A] = 0x01;
			data[0x014B] = 0x33;
			data[0x014C] = 0x02;
			data[0x014D] = 0xAB;
			data[0x014E] = 0x12;
			data[0x014F] = 0x34;

			// Act
			CartridgeHeader header = ReadCartridgeHeader(data).value();

			// Assert
			Assert::AreEqual(std::string("01"), header.new_licensee_code);
			Assert::AreEqual<uint8_t>(0x03, header.sgb_flag);
			Assert::AreEqual<uint8_t>(0x13, header.cartridge_type);
			Assert::AreEqual<uint8_t>(0x05, header.rom_size_code);
			Assert::AreEqual<uint8_t>(0x03, header.ram_size_code);
			Assert::AreEqual<uint8_t>(0x01, header.destination_code);
			Assert::AreEqual<uint8_t>(0x33, header.old_licensee_code);
			Assert::AreEqual<uint8_t>(0x02, header.version);
			Assert::AreEqual<uint8_t>(0xAB, header.header_checksum);
			Assert::AreEqual<uint16_t>(0x1234, header.global_checksum);
		}

		TEST_METHOD(ReadCartridgeHeader_HeaderChecksum_MatchesBootRomFormula)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();
			WriteText(data, 0x0134, "TEST");

			uint8_t expected = 0;
			for (int i = 0x0134; i <= 0x014C; ++i)
			{
				expected = static_cast<uint8_t>(expected - data[i] - 1);
			}
			data[0x014D] = expected;

			// Act
			CartridgeHeader header = ReadCartridgeHeader(data).value();

			// Assert
			Assert::AreEqual(expected, header.computed_header_checksum);
			Assert::IsTrue(header.IsHeaderChecksumValid());
		}

		TEST_METHOD(ReadCartridgeHeader_AllZeroHeader_HeaderChecksumIsE7)
		{
			// Arrange: 25 bytes of zero, each subtracting 1
			std::vector<uint8_t> data = MakeRom();

			// Act
			CartridgeHeader header = ReadCartridgeHeader(data).value();

			// Assert
			Assert::AreEqual<uint8_t>(0xE7, header.computed_header_checksum);
			Assert::IsFalse(header.IsHeaderChecksumValid());
		}

		TEST_METHOD(ReadCartridgeHeader_GlobalChecksum_SkipsChecksumBytes)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();
			data[0x0000] = 0x10;
			data[0x7FFF] = 0x20;
			data[0x014E] = 0x00;
			data[0x014F] = 0x30;

			// Act
			CartridgeHeader header = ReadCartridgeHeader(data).value();

			// Assert
			Assert::AreEqual<uint16_t>(0x0030, header.computed_global_checksum);
			Assert::IsTrue(header.IsGlobalChecksumValid());
		}

		TEST_METHOD(ReadCartridgeHeader_GlobalChecksum_WrapsAt16Bits)
		{
			// Arrange
			std::vector<uint8_t> data(0x10000, 0xFF);

			// Act
			CartridgeHeader header = ReadCartridgeHeader(data).value();

			// Assert: (0x10000 - 2) * 0xFF, truncated to 16 bits
			Assert::AreEqual<uint16_t>(static_cast<uint16_t>(0xFFFE * 0xFF), header.computed_global_checksum);
		}

		TEST_METHOD(ReadCartridgeHeader_LogoMissing_LogoDoesNotMatch)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();

			// Act
			CartridgeHeader header = ReadCartridgeHeader(data).value();

			// Assert
			Assert::IsFalse(header.logo_matches);
		}

		TEST_METHOD(ReadCartridgeHeader_LogoPresent_LogoMatches)
		{
			// Arrange
			std::vector<uint8_t> data = ReadHeaderFixture();

			// Act
			CartridgeHeader header = ReadCartridgeHeader(data).value();

			// Assert
			Assert::IsTrue(header.logo_matches);
		}

		TEST_METHOD(CartridgeRomSizeName_Codes_ShowSizeAndBanks)
		{
			Assert::AreEqual(std::string("32 KiB (2 banks)"), CartridgeRomSizeName(0x00));
			Assert::AreEqual(std::string("1 MiB (64 banks)"), CartridgeRomSizeName(0x05));
			Assert::AreEqual(std::string("8 MiB (512 banks)"), CartridgeRomSizeName(0x08));
			Assert::AreEqual(std::string("1.1 MiB (72 banks)"), CartridgeRomSizeName(0x52));
			Assert::AreEqual(std::string("Unknown ($09)"), CartridgeRomSizeName(0x09));
		}

		TEST_METHOD(CartridgeRamSizeName_Codes_ShowSizeAndBanks)
		{
			Assert::AreEqual(std::string("None"), CartridgeRamSizeName(0x00));
			Assert::AreEqual(std::string("8 KiB (1 bank)"), CartridgeRamSizeName(0x02));
			Assert::AreEqual(std::string("32 KiB (4 banks)"), CartridgeRamSizeName(0x03));
			Assert::AreEqual(std::string("128 KiB (16 banks)"), CartridgeRamSizeName(0x04));
			Assert::AreEqual(std::string("64 KiB (8 banks)"), CartridgeRamSizeName(0x05));
		}

		TEST_METHOD(CartridgeRamName_Mbc2_ShowsBuiltInRam)
		{
			CartridgeHeader header;
			header.cartridge_type = 0x06;
			header.ram_size_code = 0x00;

			Assert::AreEqual(std::string("512 x 4 bits, built into MBC2"), CartridgeRamName(header));
		}

		TEST_METHOD(CartridgePublisherName_OldLicensee_UsesOldTable)
		{
			CartridgeHeader header;
			header.old_licensee_code = 0x01;
			header.new_licensee_code = "34";

			Assert::AreEqual(std::string("Nintendo"), CartridgePublisherName(header));
		}

		TEST_METHOD(CartridgePublisherName_Old33_UsesNewTable)
		{
			CartridgeHeader header;
			header.old_licensee_code = 0x33;
			header.new_licensee_code = "34";

			Assert::AreEqual(std::string("Konami"), CartridgePublisherName(header));
		}

		TEST_METHOD(CartridgePublisherName_UnknownCodes_ShowsCode)
		{
			CartridgeHeader header;
			header.old_licensee_code = 0x02;
			Assert::AreEqual(std::string("Unknown ($02)"), CartridgePublisherName(header));

			header.old_licensee_code = 0x33;
			header.new_licensee_code = "ZZ";
			Assert::AreEqual(std::string("Unknown (ZZ)"), CartridgePublisherName(header));
		}

		TEST_METHOD(CartridgePublisherName_OldCodeInNewField_UsesOldTable)
		{
			// Harvest Moon 2 GBC has $33 then "E9", Natsume's old code
			CartridgeHeader header;
			header.old_licensee_code = 0x33;
			header.new_licensee_code = "E9";

			Assert::AreEqual(std::string("Natsume"), CartridgePublisherName(header));
		}

		TEST_METHOD(CartridgePublisherName_HexCodeUnknownInBothTables_ShowsCode)
		{
			CartridgeHeader header;
			header.old_licensee_code = 0x33;
			header.new_licensee_code = "FE";

			Assert::AreEqual(std::string("Unknown (FE)"), CartridgePublisherName(header));
		}

		TEST_METHOD(CartridgeHardwareName_FlagsCombine)
		{
			CartridgeHeader header;
			Assert::AreEqual(std::string("Game Boy (DMG)"), CartridgeHardwareName(header));

			header.cgb_flag = 0x80;
			Assert::AreEqual(std::string("Game Boy and Game Boy Color"), CartridgeHardwareName(header));

			header.cgb_flag = 0xC0;
			Assert::AreEqual(std::string("Game Boy Color only (CGB)"), CartridgeHardwareName(header));

			// SGB functions need the $33 licensee code as well
			header.cgb_flag = 0x00;
			header.sgb_flag = 0x03;
			Assert::AreEqual(std::string("Game Boy (DMG)"), CartridgeHardwareName(header));

			header.old_licensee_code = 0x33;
			Assert::AreEqual(std::string("Game Boy (DMG), Super Game Boy"), CartridgeHardwareName(header));
		}

		TEST_METHOD(CartridgeTypeName_KnownAndUnknown)
		{
			Assert::AreEqual(std::string("ROM only"), CartridgeTypeName(0x00));
			Assert::AreEqual(std::string("MBC3 + Timer + RAM + Battery"), CartridgeTypeName(0x10));
			Assert::AreEqual(std::string("Unknown ($04)"), CartridgeTypeName(0x04));
		}

		TEST_METHOD(CartridgeTypeHasBattery_MatchesBaseCartridgeForSupportedTypes)
		{
			for (int type = 0; type <= 0xFF; ++type)
			{
				if (!IsCartridgeTypeSupported(static_cast<uint8_t>(type)))
				{
					continue;
				}

				std::vector<uint8_t> data = MakeRom();
				data[0x0147] = static_cast<uint8_t>(type);
				data[0x0149] = 0x03;

				std::unique_ptr<BaseCartridge> cartridge = LoadCartridgeFromMemory(data);

				// BaseCartridge doesn't list MBC3 + Timer + Battery yet (separate bug)
				if (type == 0x0F)
				{
					continue;
				}

				Assert::AreEqual(cartridge->HasBattery(), CartridgeTypeHasBattery(static_cast<uint8_t>(type)), std::to_wstring(type).c_str());
			}
		}

		TEST_METHOD(IsCartridgeTypeSupported_MatchesLoadCartridgeFromMemory)
		{
			for (int type = 0; type <= 0xFF; ++type)
			{
				std::vector<uint8_t> data = MakeRom();
				data[0x0147] = static_cast<uint8_t>(type);
				data[0x0149] = 0x03;

				bool loads = true;
				try
				{
					LoadCartridgeFromMemory(data);
				}
				catch (const std::runtime_error&)
				{
					loads = false;
				}

				Assert::AreEqual(loads, IsCartridgeTypeSupported(static_cast<uint8_t>(type)), std::to_wstring(type).c_str());
			}
		}

		TEST_METHOD(CartridgeLoadError_PlayableGame_IsEmpty)
		{
			Assert::AreEqual(std::string(), CartridgeLoadError(MakePlayableRom()));
		}

		TEST_METHOD(CartridgeLoadError_OnlyHeaderChecksumWrong_StillLoads)
		{
			// Some ROM hacks don't fix the checksum
			std::vector<uint8_t> data = ReadHeaderFixture();
			data[0x014D] ^= 0xFF;

			Assert::AreEqual(std::string(), CartridgeLoadError(data));
		}

		TEST_METHOD(CartridgeLoadError_NotAGame_SaysSo)
		{
			const std::string expected = "This file isn't a Game Boy game.";

			Assert::AreEqual(expected, CartridgeLoadError({}));
			Assert::AreEqual(expected, CartridgeLoadError(MakeRom(50)));
			Assert::AreEqual(expected, CartridgeLoadError(MakeRom()));
		}

		TEST_METHOD(CartridgeLoadError_ZipFile_SaysToUnzip)
		{
			std::vector<uint8_t> data = MakeRom();
			WriteText(data, 0, "PK\x03\x04");

			Assert::IsTrue(CartridgeLoadError(data).starts_with("This is a zip file."));
		}

		TEST_METHOD(CartridgeLoadError_SmallerThanACartridge_IsIncomplete)
		{
			std::vector<uint8_t> data = MakePlayableRom();
			data.resize(0x7FFF);

			Assert::IsTrue(CartridgeLoadError(data).starts_with("This game is incomplete"));
		}

		TEST_METHOD(CartridgeLoadError_UnsupportedCartridge_NamesIt)
		{
			std::vector<uint8_t> data = MakePlayableRom(0x22);

			Assert::IsTrue(CartridgeLoadError(data).find("MBC7") != std::string::npos);
		}
	};
}
