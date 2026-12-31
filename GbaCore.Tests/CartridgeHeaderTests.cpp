#include "CppUnitTest.h"

#include <GbaCore/Cartridge/CartridgeHeader.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;
using namespace Gba;

namespace GbaCoreTests
{
	namespace
	{
		std::vector<uint8_t> MakeRom(size_t size = 0x1000)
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

		void WriteComplementCheck(std::vector<uint8_t>& data)
		{
			uint8_t checksum = 0;
			for (size_t i = 0xA0; i <= 0xBC; ++i)
			{
				checksum = static_cast<uint8_t>(checksum - data[i]);
			}

			data[0xBD] = static_cast<uint8_t>(checksum - 0x19);
		}

		CartridgeHeader Read(const std::vector<uint8_t>& data)
		{
			std::optional<CartridgeHeader> header = ReadCartridgeHeader(data);
			Assert::IsTrue(header.has_value());
			return header.value();
		}
	}

	TEST_CLASS(CartridgeHeaderTests)
	{
	public:

		TEST_METHOD(ReadCartridgeHeader_FileSmallerThanHeader_ReturnsNothing)
		{
			// Arrange
			std::vector<uint8_t> data(CartridgeHeaderEnd - 1, 0x00);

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

		TEST_METHOD(ReadCartridgeHeader_TextFields_ReadFromHeader)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();
			WriteText(data, 0xA0, "POKEMON EMER");
			WriteText(data, 0xAC, "BPEE");
			WriteText(data, 0xB0, "01");

			// Act
			CartridgeHeader header = Read(data);

			// Assert
			Assert::AreEqual(std::string("POKEMON EMER"), header.title);
			Assert::AreEqual(std::string("BPEE"), header.game_code);
			Assert::AreEqual(std::string("01"), header.maker_code);
		}

		TEST_METHOD(ReadCartridgeHeader_ShortTitle_StopsAtPadding)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();
			WriteText(data, 0xA0, "F-ZERO2");
			WriteText(data, 0xAC, "BFZE");

			// Act
			CartridgeHeader header = Read(data);

			// Assert
			Assert::AreEqual(std::string("F-ZERO2"), header.title);
		}

		TEST_METHOD(ReadCartridgeHeader_ByteFields_ReadFromHeader)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();
			data[0xB2] = 0x96;
			data[0xB3] = 0x00;
			data[0xB4] = 0x80;
			data[0xBC] = 0x01;

			// Act
			CartridgeHeader header = Read(data);

			// Assert
			Assert::AreEqual<uint8_t>(0x96, header.fixed_value);
			Assert::IsTrue(header.IsFixedValueValid());
			Assert::AreEqual<uint8_t>(0x00, header.main_unit_code);
			Assert::AreEqual<uint8_t>(0x80, header.device_type);
			Assert::AreEqual<uint8_t>(0x01, header.version);
		}

		TEST_METHOD(ReadCartridgeHeader_WrongFixedValue_IsNotValid)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();
			data[0xB2] = 0x00;

			// Act
			CartridgeHeader header = Read(data);

			// Assert
			Assert::IsFalse(header.IsFixedValueValid());
		}

		TEST_METHOD(ReadCartridgeHeader_CorrectComplementCheck_IsValid)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();
			WriteText(data, 0xA0, "POKEMON FIRE");
			WriteText(data, 0xAC, "BPRE");
			WriteText(data, 0xB0, "01");
			data[0xB2] = 0x96;
			data[0xBC] = 0x01;
			WriteComplementCheck(data);

			// Act
			CartridgeHeader header = Read(data);

			// Assert
			Assert::IsTrue(header.IsComplementCheckValid());
			Assert::AreEqual<uint8_t>(data[0xBD], header.computed_complement_check);
		}

		TEST_METHOD(ReadCartridgeHeader_KnownHeader_ComputesComplementCheck)
		{
			// Arrange: an all-zero header except the fixed $96, so the sum is -$96 - $19
			std::vector<uint8_t> data = MakeRom();
			data[0xB2] = 0x96;

			// Act
			CartridgeHeader header = Read(data);

			// Assert
			Assert::AreEqual<uint8_t>(0x51, header.computed_complement_check);
		}

		TEST_METHOD(ReadCartridgeHeader_WrongComplementCheck_IsNotValid)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();
			data[0xB2] = 0x96;
			WriteComplementCheck(data);
			data[0xBD] = static_cast<uint8_t>(data[0xBD] + 1);

			// Act
			CartridgeHeader header = Read(data);

			// Assert
			Assert::IsFalse(header.IsComplementCheckValid());
		}

		TEST_METHOD(ReadCartridgeHeader_BlankLogo_DoesNotMatch)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();

			// Act
			CartridgeHeader header = Read(data);

			// Assert
			Assert::IsFalse(header.logo_matches);
		}

		TEST_METHOD(ReadCartridgeHeader_RecognisesLogoInDiagnosticRom)
		{
			const auto root = std::filesystem::path(__FILE__).parent_path().parent_path();
			std::ifstream rom(root / "RetroGBm/Resources/testroms/GBA/mgba/suite.gba", std::ios::binary);
			std::vector<uint8_t> header(CartridgeHeaderEnd);
			Assert::IsTrue(static_cast<bool>(rom.read(reinterpret_cast<char*>(header.data()), header.size())));
			Assert::IsTrue(Read(header).logo_matches);
			header[0x9F] ^= 1;
			Assert::IsFalse(Read(header).logo_matches);
		}

		TEST_METHOD(EntryPointAddress_BranchInstruction_ReturnsTarget)
		{
			// Arrange: "B $080000C0", stored little-endian as 2E 00 00 EA
			std::vector<uint8_t> data = MakeRom();
			data[0x00] = 0x2E;
			data[0x01] = 0x00;
			data[0x02] = 0x00;
			data[0x03] = 0xEA;

			// Act
			CartridgeHeader header = Read(data);

			// Assert
			Assert::AreEqual<uint32_t>(0xEA00002E, header.entry_instruction);
			Assert::IsTrue(header.EntryPointAddress().has_value());
			Assert::AreEqual<uint32_t>(0x080000C0, header.EntryPointAddress().value());
		}

		TEST_METHOD(EntryPointAddress_BackwardBranch_ReturnsTarget)
		{
			// Arrange: offset -2 words lands on the branch itself
			std::vector<uint8_t> data = MakeRom();
			data[0x00] = 0xFE;
			data[0x01] = 0xFF;
			data[0x02] = 0xFF;
			data[0x03] = 0xEA;

			// Act
			CartridgeHeader header = Read(data);

			// Assert
			Assert::AreEqual<uint32_t>(0x08000000, header.EntryPointAddress().value());
		}

		TEST_METHOD(EntryPointAddress_NotABranch_ReturnsNothing)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();

			// Act
			CartridgeHeader header = Read(data);

			// Assert
			Assert::IsFalse(header.EntryPointAddress().has_value());
		}

		TEST_METHOD(ReadCartridgeHeader_RomSize_IsFileSize)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom(0x2000);

			// Act
			CartridgeHeader header = Read(data);

			// Assert
			Assert::AreEqual<size_t>(0x2000, header.rom_size);
		}

		TEST_METHOD(ReadCartridgeHeader_NoSaveLibrary_NoSave)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();

			// Act
			CartridgeHeader header = Read(data);

			// Assert
			Assert::IsTrue(header.save_type == SaveType::None);
			Assert::IsFalse(header.has_rtc);
		}

		TEST_METHOD(ReadCartridgeHeader_SaveLibraryNames_FindSaveType)
		{
			const std::vector<std::pair<std::string, SaveType>> cases =
			{
				{ "EEPROM_V124", SaveType::Eeprom },
				{ "SRAM_V113", SaveType::Sram },
				{ "SRAM_F_V102", SaveType::Sram },
				{ "FLASH_V126", SaveType::Flash64 },
				{ "FLASH512_V131", SaveType::Flash64 },
				{ "FLASH1M_V103", SaveType::Flash128 },
			};

			for (const auto& [library, expected] : cases)
			{
				// Arrange: past the header, where games keep it
				std::vector<uint8_t> data = MakeRom();
				WriteText(data, 0x800, library);

				// Act
				CartridgeHeader header = Read(data);

				// Assert
				Assert::IsTrue(header.save_type == expected, std::wstring(library.begin(), library.end()).c_str());
			}
		}

		TEST_METHOD(ReadCartridgeHeader_RtcLibraryName_HasRtc)
		{
			// Arrange
			std::vector<uint8_t> data = MakeRom();
			WriteText(data, 0x800, "FLASH1M_V103");
			WriteText(data, 0x900, "SIIRTC_V001");

			// Act
			CartridgeHeader header = Read(data);

			// Assert
			Assert::IsTrue(header.save_type == SaveType::Flash128);
			Assert::IsTrue(header.has_rtc);
		}

		TEST_METHOD(CartridgeRegionName_GameCodeLastLetter_NamesRegion)
		{
			Assert::AreEqual(std::string("USA"), CartridgeRegionName("BPEE"));
			Assert::AreEqual(std::string("Europe"), CartridgeRegionName("AX4P"));
			Assert::AreEqual(std::string("Japan"), CartridgeRegionName("AXVJ"));
			Assert::AreEqual(std::string("Unknown ('Z')"), CartridgeRegionName("AXVZ"));
			Assert::AreEqual(std::string("None"), CartridgeRegionName(""));
		}

		TEST_METHOD(CartridgeGameTypeName_GameCodeFirstLetter_NamesType)
		{
			Assert::AreEqual(std::string("Normal game"), CartridgeGameTypeName("BPEE"));
			Assert::AreEqual(std::string("Classic NES Series"), CartridgeGameTypeName("FSME"));
			Assert::AreEqual(std::string("None"), CartridgeGameTypeName(""));
		}

		TEST_METHOD(CartridgeRomSizeName_Sizes_FormatsUnits)
		{
			Assert::AreEqual(std::string("16 MiB"), CartridgeRomSizeName(16 * 1024 * 1024));
			Assert::AreEqual(std::string("1.5 MiB"), CartridgeRomSizeName(1536 * 1024));
			Assert::AreEqual(std::string("256 KiB"), CartridgeRomSizeName(256 * 1024));
			Assert::AreEqual(std::string("192 bytes"), CartridgeRomSizeName(192));
		}

		TEST_METHOD(CartridgeSaveTypeName_EachType_HasName)
		{
			Assert::AreEqual(std::string("None"), CartridgeSaveTypeName(SaveType::None));
			Assert::AreEqual(std::string("SRAM (32 KiB)"), CartridgeSaveTypeName(SaveType::Sram));
			Assert::AreEqual(std::string("Flash (128 KiB)"), CartridgeSaveTypeName(SaveType::Flash128));
		}
	};
}
