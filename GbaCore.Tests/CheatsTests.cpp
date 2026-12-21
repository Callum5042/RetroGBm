#include "CppUnitTest.h"

#include <GbaCore/Cartridge/CartridgeHeader.h>
#include <GbaCore/Cheats.h>
#include <GbaCore/GbaEmulator.h>

#include <cstdio>
#include <map>
#include <string>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;
using namespace Gba;

namespace GbaCoreTests
{
	TEST_CLASS(CheatsTests)
	{
		// Memory as bytes, so tests can see what each width of write did.
		class FakeMemory : public CheatMemory
		{
		public:
			std::map<uint32_t, uint8_t> bytes;
			std::vector<uint8_t> rom = std::vector<uint8_t>(0x400);

			std::optional<uint32_t> Read(uint32_t address, int width) override
			{
				uint32_t value = 0;
				for (int i = width - 1; i >= 0; --i) value = (value << 8) | Byte(address + i);
				return value;
			}

			void Write(uint32_t address, int width, uint32_t value) override
			{
				for (int i = 0; i < width; ++i) bytes[address + i] = static_cast<uint8_t>(value >> (i * 8));
			}

			std::optional<uint16_t> PatchRom(uint32_t address, uint16_t value) override
			{
				const uint32_t offset = address - RomBase;
				if (offset + 1 >= rom.size()) return std::nullopt;
				const uint16_t old = static_cast<uint16_t>(rom[offset] | (rom[offset + 1] << 8));
				rom[offset] = static_cast<uint8_t>(value);
				rom[offset + 1] = static_cast<uint8_t>(value >> 8);
				return old;
			}

			uint8_t Byte(uint32_t address) const
			{
				const auto it = bytes.find(address);
				return it == bytes.end() ? 0 : it->second;
			}
		};

		static std::string Hex(uint32_t op1, uint32_t op2)
		{
			char text[18];
			std::snprintf(text, sizeof(text), "%08X %08X", op1, op2);
			return text;
		}

		// A code as the device shows it, from what it does.
		static std::string Encrypt(uint32_t op1, uint32_t op2, CheatFormat format, const CheatSeeds& seeds = {})
		{
			EncryptCheatCode(op1, op2, format == CheatFormat::GameShark ? seeds.gameShark : seeds.actionReplay);
			return Hex(op1, op2);
		}

		static std::string Lines(const std::vector<std::string>& codes)
		{
			std::string text;
			for (const auto& code : codes) text += code + "\n";
			return text;
		}

		// Runs codes once, as one cheat that is on, and returns the memory.
		static FakeMemory Run(const std::vector<std::string>& codes, FakeMemory memory = {})
		{
			const CheatValidation validation = ValidateCheatCodes(Lines(codes));
			Assert::IsTrue(validation.valid, std::wstring(validation.error.begin(), validation.error.end()).c_str());
			RunCheatOps(validation.program.ops, memory);
			return memory;
		}

		// The Action Replay v3 codes from here on are unencrypted. Each first
		// stores 0x11, 0x21 and so on, then a test picks which later stores run.
		static FakeMemory RunWith(const std::vector<std::string>& codes, std::initializer_list<std::pair<uint32_t, uint8_t>> set)
		{
			FakeMemory memory;
			for (const auto& [address, value] : set) memory.bytes[address] = value;
			return Run(codes, memory);
		}

		static void AssertBytes(const FakeMemory& memory, std::initializer_list<std::pair<uint32_t, uint8_t>> expected)
		{
			for (const auto& [address, value] : expected)
			{
				Assert::AreEqual(uint32_t(value), uint32_t(memory.Byte(address)), (L"Byte at " + std::to_wstring(address)).c_str());
			}
		}

	public:
		TEST_METHOD(Tea_MatchesTheReferenceVector)
		{
			// All-zero key and block
			uint32_t op1 = 0, op2 = 0;
			EncryptCheatCode(op1, op2, { 0, 0, 0, 0 });
			Assert::AreEqual(0x41EA3A0Au, op1);
			Assert::AreEqual(0x94BAA940u, op2);

			DecryptCheatCode(op1, op2, { 0, 0, 0, 0 });
			Assert::AreEqual(0u, op1);
			Assert::AreEqual(0u, op2);
		}

		TEST_METHOD(Tea_DecryptUndoesEncrypt)
		{
			uint32_t op1 = 0x02001234, op2 = 0x000000FF;
			EncryptCheatCode(op1, op2, CheatSeeds::GameSharkDefault);
			Assert::AreNotEqual(0x02001234u, op1);
			DecryptCheatCode(op1, op2, CheatSeeds::GameSharkDefault);
			Assert::AreEqual(0x02001234u, op1);
			Assert::AreEqual(0x000000FFu, op2);
		}

		TEST_METHOD(Reseed_WithZeroGivesTheDefaultKeys)
		{
			// The default keys are the ones a DEADFACE code with 0000 picks,
			// which checks both tables of each format
			Assert::IsTrue(ReseedCheatCodes(CheatFormat::GameShark, 0) == CheatSeeds::GameSharkDefault);
			Assert::IsTrue(ReseedCheatCodes(CheatFormat::ActionReplay, 0) == CheatSeeds::ActionReplayDefault);
		}

		TEST_METHOD(Reseed_ChangesTheKeys)
		{
			const auto seeds = ReseedCheatCodes(CheatFormat::GameShark, 0x1234);
			Assert::IsFalse(seeds == CheatSeeds::GameSharkDefault);
			// Key 0, byte 0: table1[0x12] + table2[0x34] = 0x56 + 0xBA
			Assert::AreEqual(uint32_t(0x10), seeds[0] >> 24);
		}

		TEST_METHOD(Validate_BlankAndJunk)
		{
			Assert::IsFalse(ValidateCheatCodes("").valid);
			Assert::IsFalse(ValidateCheatCodes("\r\n \n").valid);
			Assert::AreEqual(size_t(0), ValidateCheatCodes("\n").error_line);

			const auto shortCode = ValidateCheatCodes("\n01FF47D3\n");
			Assert::IsFalse(shortCode.valid);
			Assert::AreEqual(size_t(2), shortCode.error_line);
			Assert::AreEqual(std::string("01FF47D3"), shortCode.error_text);

			const auto codeBreaker = ValidateCheatCodes("82001234 0063");
			Assert::IsFalse(codeBreaker.valid);
			Assert::AreEqual(std::string("is a CodeBreaker code, not supported yet"), codeBreaker.error);

			Assert::IsFalse(ValidateCheatCodes("0200123G 00000063").valid);
		}

		TEST_METHOD(Validate_TidiesTheCodes)
		{
			const std::string code = Encrypt(0x02001234, 0x63, CheatFormat::GameShark);
			std::string messy = code;
			for (char& c : messy) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			messy.erase(messy.find(' '), 1);
			messy.insert(4, " ");

			const auto validation = ValidateCheatCodes("  " + messy + " \r\n\r\n");
			Assert::IsTrue(validation.valid);
			Assert::AreEqual(size_t(1), validation.codes.size());
			Assert::AreEqual(code, validation.codes[0]);
		}

		TEST_METHOD(Validate_FindsAnEncryptedGameSharkCode)
		{
			const auto validation = ValidateCheatCodes(Encrypt(0x02001234, 0x63, CheatFormat::GameShark));
			Assert::IsTrue(validation.valid);
			Assert::IsTrue(validation.program.format == CheatFormat::GameShark);
			Assert::IsTrue(validation.program.encrypted);
			Assert::AreEqual(size_t(1), validation.program.ops.size());
			const CheatOp& op = validation.program.ops[0];
			Assert::IsTrue(op.kind == CheatOp::Kind::Write);
			Assert::AreEqual(uint32_t(1), uint32_t(op.width));
			Assert::AreEqual(0x02001234u, op.address);
			Assert::AreEqual(0x63u, op.value);
		}

		TEST_METHOD(Validate_FindsAnEncryptedActionReplayCode)
		{
			// A halfword store to 0x03001234
			const auto validation = ValidateCheatCodes(Encrypt(0x02301234, 0x03E7, CheatFormat::ActionReplay));
			Assert::IsTrue(validation.valid);
			Assert::IsTrue(validation.program.format == CheatFormat::ActionReplay);
			Assert::IsTrue(validation.program.encrypted);
			Assert::AreEqual(size_t(1), validation.program.ops.size());
			Assert::AreEqual(0x03001234u, validation.program.ops[0].address);
			Assert::AreEqual(uint32_t(2), uint32_t(validation.program.ops[0].width));
			Assert::AreEqual(0x03E7u, validation.program.ops[0].value);
		}

		TEST_METHOD(Validate_PublishedActionReplayMasterCode)
		{
			// Pokemon Emerald's master code: a hook at 0x080005EC, then the game ID "BPEE"
			uint32_t op1 = 0xD8BAE4D9, op2 = 0x4864DCE5;
			DecryptCheatCode(op1, op2, CheatSeeds::ActionReplayDefault);
			Assert::AreEqual(0xC40005ECu, op1);
			op1 = 0xA86CDBA5; op2 = 0x19BA49B3;
			DecryptCheatCode(op1, op2, CheatSeeds::ActionReplayDefault);
			Assert::AreEqual(0x45455042u, op1);
			Assert::AreEqual(0x001DC0DEu, op2);

			const auto validation = ValidateCheatCodes("D8BAE4D9 4864DCE5\nA86CDBA5 19BA49B3");
			Assert::IsTrue(validation.valid);
			Assert::IsTrue(validation.program.format == CheatFormat::ActionReplay);
			Assert::IsTrue(validation.program.encrypted);
			Assert::IsTrue(validation.program.ops.empty());
		}

		TEST_METHOD(Validate_UnencryptedCodes)
		{
			const auto gameShark = ValidateCheatCodes("12001234 0000BEEF");
			Assert::IsTrue(gameShark.valid);
			Assert::IsTrue(gameShark.program.format == CheatFormat::GameShark);
			Assert::IsFalse(gameShark.program.encrypted);

			const auto actionReplay = ValidateCheatCodes("00300000 00000078");
			Assert::IsTrue(actionReplay.valid);
			Assert::IsTrue(actionReplay.program.format == CheatFormat::ActionReplay);
			Assert::IsFalse(actionReplay.program.encrypted);
		}

		TEST_METHOD(Validate_MultiLineCodeNeedsItsLastLine)
		{
			// An Action Replay ROM patch takes its value from the next line
			const auto validation = ValidateCheatCodes("00000000 18000100");
			Assert::IsFalse(validation.valid);
			Assert::AreEqual(std::string("needs another line after it"), validation.error);
			Assert::AreEqual(size_t(1), validation.error_line);
		}

		TEST_METHOD(Validate_DeadfaceChangesTheKeysForLaterCodes)
		{
			const uint16_t parameters = 0x4321;
			CheatSeeds changed;
			changed.gameShark = ReseedCheatCodes(CheatFormat::GameShark, parameters);

			const std::string deadface = Encrypt(0xDEADFACE, parameters, CheatFormat::GameShark);
			const std::string write = Encrypt(0x02000010, 0x7F, CheatFormat::GameShark, changed);

			CheatSeeds seeds;
			const auto validation = ValidateCheatCodes(deadface + "\n" + write, seeds);
			Assert::IsTrue(validation.valid);
			Assert::IsTrue(validation.program.format == CheatFormat::GameShark);
			Assert::AreEqual(size_t(1), validation.program.ops.size());
			Assert::AreEqual(0x02000010u, validation.program.ops[0].address);
			Assert::AreEqual(0x7Fu, validation.program.ops[0].value);

			// And for the cheats after
			Assert::IsTrue(seeds == changed);
			const auto next = ValidateCheatCodes(Encrypt(0x02000020, 0x01, CheatFormat::GameShark, changed), seeds);
			Assert::IsTrue(next.valid);
			Assert::AreEqual(0x02000020u, next.program.ops[0].address);
		}

		TEST_METHOD(GameShark_WritesEachWidth)
		{
			const FakeMemory memory = Run({
				Encrypt(0x02000000, 0x12, CheatFormat::GameShark),
				Encrypt(0x12000002, 0x3456, CheatFormat::GameShark),
				Encrypt(0x22000004, 0x789ABCDE, CheatFormat::GameShark),
			});
			AssertBytes(memory, { { 0x02000000, 0x12 }, { 0x02000001, 0 }, { 0x02000002, 0x56 }, { 0x02000003, 0x34 },
				{ 0x02000004, 0xDE }, { 0x02000005, 0xBC }, { 0x02000006, 0x9A }, { 0x02000007, 0x78 } });
		}

		TEST_METHOD(GameShark_IfSkipsTheNextCode)
		{
			// If the halfword at 0x02000000 is 5, store 0x99 at 0x02000010
			const std::vector<std::string> codes = {
				Encrypt(0x02000011, 0x01, CheatFormat::GameShark),
				Encrypt(0xD2000000, 0x00000005, CheatFormat::GameShark),
				Encrypt(0x02000010, 0x99, CheatFormat::GameShark),
			};
			AssertBytes(Run(codes), { { 0x02000010, 0 }, { 0x02000011, 1 } });
			AssertBytes(RunWith(codes, { { 0x02000000, 5 } }), { { 0x02000010, 0x99 }, { 0x02000011, 1 } });

			// Not equal
			const std::vector<std::string> notEqual = {
				Encrypt(0xD2000000, 0x00100005, CheatFormat::GameShark),
				Encrypt(0x02000010, 0x99, CheatFormat::GameShark),
			};
			AssertBytes(Run(notEqual), { { 0x02000010, 0x99 } });
		}

		TEST_METHOD(GameShark_MultiIfSkipsSeveralCodes)
		{
			// If the halfword at 0x02000000 is 5, run the next two codes
			const std::vector<std::string> codes = {
				Encrypt(0xE0020005, 0x02000000, CheatFormat::GameShark),
				Encrypt(0x02000010, 0x10, CheatFormat::GameShark),
				Encrypt(0x02000011, 0x11, CheatFormat::GameShark),
				Encrypt(0x02000012, 0x12, CheatFormat::GameShark),
			};
			AssertBytes(Run(codes), { { 0x02000010, 0 }, { 0x02000011, 0 }, { 0x02000012, 0x12 } });
			AssertBytes(RunWith(codes, { { 0x02000000, 5 } }), { { 0x02000010, 0x10 }, { 0x02000011, 0x11 }, { 0x02000012, 0x12 } });
		}

		TEST_METHOD(GameShark_GroupWrite)
		{
			// Stores 0x01020304 at the three addresses that follow, two a line
			const FakeMemory memory = Run({
				Encrypt(0x30000003, 0x01020304, CheatFormat::GameShark),
				Encrypt(0x02000000, 0x02000008, CheatFormat::GameShark),
				Encrypt(0x02000010, 0x00000000, CheatFormat::GameShark),
			});
			AssertBytes(memory, { { 0x02000000, 0x04 }, { 0x02000003, 0x01 }, { 0x02000008, 0x04 }, { 0x02000010, 0x04 }, { 0x02000013, 0x01 } });
			Assert::AreEqual(size_t(12), memory.bytes.size());
		}

		TEST_METHOD(GameShark_RomPatch)
		{
			const auto validation = ValidateCheatCodes(Encrypt(0x60000080, 0x0000BEEF, CheatFormat::GameShark));
			Assert::IsTrue(validation.valid);
			Assert::AreEqual(size_t(1), validation.program.romPatches.size());
			Assert::AreEqual(0x08000100u, validation.program.romPatches[0].address);
			Assert::AreEqual(uint32_t(0xBEEF), uint32_t(validation.program.romPatches[0].value));
		}

		TEST_METHOD(GameShark_HookAndGameIdDoNothing)
		{
			const auto validation = ValidateCheatCodes(Lines({
				Encrypt(0x0000ABCD, 0x001DC0DE, CheatFormat::GameShark),
				Encrypt(0xF8000400, 0x00000001, CheatFormat::GameShark),
			}));
			Assert::IsTrue(validation.valid);
			Assert::IsTrue(validation.program.format == CheatFormat::GameShark);
			Assert::IsTrue(validation.program.ops.empty());
		}

		TEST_METHOD(ActionReplay_WritesEachWidth)
		{
			AssertBytes(Run({ "00300000 00000078", "02300002 00005678", "04300004 12345678" }), {
				{ 0x03000000, 0x78 }, { 0x03000002, 0x78 }, { 0x03000003, 0x56 },
				{ 0x03000004, 0x78 }, { 0x03000005, 0x56 }, { 0x03000006, 0x34 }, { 0x03000007, 0x12 } });
		}

		TEST_METHOD(ActionReplay_ByteFill)
		{
			// The rest of the second word is how many more bytes to fill
			const FakeMemory memory = Run({ "00300010 00000255" });
			AssertBytes(memory, { { 0x03000010, 0x55 }, { 0x03000011, 0x55 }, { 0x03000012, 0x55 }, { 0x03000013, 0 } });
		}

		TEST_METHOD(ActionReplay_Slides)
		{
			// Value 1 going up by 1, twice, every 2 elements
			AssertBytes(Run({ "00000000 80300000", "00000001 01020002" }), {
				{ 0x03000000, 1 }, { 0x03000001, 0 }, { 0x03000002, 2 }, { 0x03000003, 0 }, { 0x03000004, 0 } });
			AssertBytes(Run({ "00000000 82300000", "00000001 01020002" }), {
				{ 0x03000000, 1 }, { 0x03000002, 0 }, { 0x03000004, 2 }, { 0x03000008, 0 } });
			AssertBytes(Run({ "00000000 84300000", "00000001 01020002" }), {
				{ 0x03000000, 1 }, { 0x03000004, 0 }, { 0x03000008, 2 }, { 0x03000010, 0 } });
		}

		TEST_METHOD(ActionReplay_PointerAndAdd)
		{
			FakeMemory memory;
			memory.Write(0x03000000, 4, 0x02000100);
			memory.Write(0x03000010, 2, 0x00FF);
			// Store 0x42 at the pointer plus 3 elements, and add 2 to the halfword
			memory = Run({ "40300000 00000342", "82300010 00000002" }, memory);
			AssertBytes(memory, { { 0x02000103, 0x42 }, { 0x03000010, 0x01 }, { 0x03000011, 0x01 } });
		}

		TEST_METHOD(ActionReplay_IfRunsTheNextCode)
		{
			const std::vector<std::string> codes = { "00300001 00000011", "08300000 00000000", "00300001 00000012", "00300000 00000001" };
			AssertBytes(Run(codes), { { 0x03000000, 1 }, { 0x03000001, 0x12 } });
			AssertBytes(RunWith(codes, { { 0x03000000, 1 } }), { { 0x03000000, 1 }, { 0x03000001, 0x11 } });
		}

		TEST_METHOD(ActionReplay_TwoIfs)
		{
			const std::vector<std::string> codes = {
				"00300002 00000021", "00300003 00000031",
				"08300000 00000000", "00300002 00000022",
				"08300001 00000000", "00300003 00000032",
				"00300000 00000001",
			};
			AssertBytes(Run(codes), { { 0x03000002, 0x22 }, { 0x03000003, 0x32 } });
			AssertBytes(RunWith(codes, { { 0x03000000, 1 } }), { { 0x03000002, 0x21 }, { 0x03000003, 0x32 } });
			AssertBytes(RunWith(codes, { { 0x03000001, 1 } }), { { 0x03000002, 0x22 }, { 0x03000003, 0x31 } });
			AssertBytes(RunWith(codes, { { 0x03000000, 1 }, { 0x03000001, 1 } }), { { 0x03000002, 0x21 }, { 0x03000003, 0x31 } });
		}

		TEST_METHOD(ActionReplay_IfRunsTheNextTwoCodes)
		{
			const std::vector<std::string> codes = {
				"00300001 00000011", "00300002 00000021",
				"48300000 00000000", "00300001 00000012", "00300002 00000022",
				"00300000 00000001",
			};
			AssertBytes(Run(codes), { { 0x03000001, 0x12 }, { 0x03000002, 0x22 } });
			AssertBytes(RunWith(codes, { { 0x03000000, 1 } }), { { 0x03000001, 0x11 }, { 0x03000002, 0x21 } });
		}

		TEST_METHOD(ActionReplay_IfInsideAnIf)
		{
			const std::vector<std::string> codes = {
				"00300002 00000021",
				"48300000 00000000", "08300001 00000000", "00300002 00000022",
				"00300000 00000001",
			};
			AssertBytes(Run(codes), { { 0x03000002, 0x22 } });
			AssertBytes(RunWith(codes, { { 0x03000000, 1 } }), { { 0x03000002, 0x21 } });
			AssertBytes(RunWith(codes, { { 0x03000001, 1 } }), { { 0x03000002, 0x21 } });
			AssertBytes(RunWith(codes, { { 0x03000000, 1 }, { 0x03000001, 1 } }), { { 0x03000002, 0x21 } });
		}

		TEST_METHOD(ActionReplay_Block)
		{
			const std::vector<std::string> codes = {
				"00300001 00000011",
				"88300000 00000000", "00300001 00000012", "00000000 40000000",
				"00300000 00000001",
			};
			AssertBytes(Run(codes), { { 0x03000001, 0x12 } });
			AssertBytes(RunWith(codes, { { 0x03000000, 1 } }), { { 0x03000001, 0x11 } });
		}

		TEST_METHOD(ActionReplay_BlockWithElse)
		{
			const std::vector<std::string> codes = {
				"00300001 00000011", "00300002 00000021",
				"88300000 00000000", "00300001 00000012",
				"00000000 60000000", "00300002 00000022",
				"00000000 40000000",
				"00300000 00000001",
			};
			AssertBytes(Run(codes), { { 0x03000001, 0x12 }, { 0x03000002, 0x21 } });
			AssertBytes(RunWith(codes, { { 0x03000000, 1 } }), { { 0x03000001, 0x11 }, { 0x03000002, 0x22 } });
		}

		TEST_METHOD(ActionReplay_TwoBlocksWithElses)
		{
			const std::vector<std::string> codes = {
				"00300002 00000021", "00300003 00000031", "00300004 00000041", "00300005 00000051", "00300006 00000061",
				"88300000 00000000", "00300002 00000022", "00000000 60000000", "00300003 00000032", "00000000 40000000",
				"00300004 00000042",
				"88300001 00000000", "00300005 00000052", "00000000 60000000", "00300006 00000062", "00000000 40000000",
				"00300000 00000001",
			};
			AssertBytes(Run(codes), { { 0x03000002, 0x22 }, { 0x03000003, 0x31 }, { 0x03000004, 0x42 }, { 0x03000005, 0x52 }, { 0x03000006, 0x61 } });
			AssertBytes(RunWith(codes, { { 0x03000000, 1 } }), { { 0x03000002, 0x21 }, { 0x03000003, 0x32 }, { 0x03000004, 0x42 }, { 0x03000005, 0x52 }, { 0x03000006, 0x61 } });
			AssertBytes(RunWith(codes, { { 0x03000001, 1 } }), { { 0x03000002, 0x22 }, { 0x03000003, 0x31 }, { 0x03000004, 0x42 }, { 0x03000005, 0x51 }, { 0x03000006, 0x62 } });
			AssertBytes(RunWith(codes, { { 0x03000000, 1 }, { 0x03000001, 1 } }), { { 0x03000002, 0x21 }, { 0x03000003, 0x32 }, { 0x03000004, 0x42 }, { 0x03000005, 0x51 }, { 0x03000006, 0x62 } });
		}

		TEST_METHOD(ActionReplay_IfsInsideBothHalvesOfABlock)
		{
			const std::vector<std::string> codes = {
				"00300003 00000031", "00300004 00000041", "00300005 00000051", "00300006 00000061", "00300007 00000071", "00300008 00000081",
				"88300000 00000000",
				"00300003 00000032", "08300001 00000000", "00300004 00000042", "00300005 00000052",
				"00000000 60000000",
				"00300006 00000062", "08300002 00000000", "00300007 00000072", "00300008 00000082",
				"00000000 40000000",
				"00300000 00000001",
			};
			AssertBytes(Run(codes), { { 3, 0 }, { 0x03000003, 0x32 }, { 0x03000004, 0x42 }, { 0x03000005, 0x52 }, { 0x03000006, 0x61 }, { 0x03000007, 0x71 }, { 0x03000008, 0x81 } });
			AssertBytes(RunWith(codes, { { 0x03000000, 1 } }), { { 0x03000003, 0x31 }, { 0x03000004, 0x41 }, { 0x03000005, 0x51 }, { 0x03000006, 0x62 }, { 0x03000007, 0x72 }, { 0x03000008, 0x82 } });
			AssertBytes(RunWith(codes, { { 0x03000001, 1 } }), { { 0x03000003, 0x32 }, { 0x03000004, 0x41 }, { 0x03000005, 0x52 }, { 0x03000006, 0x61 }, { 0x03000007, 0x71 }, { 0x03000008, 0x81 } });
			AssertBytes(RunWith(codes, { { 0x03000000, 1 }, { 0x03000002, 1 } }), { { 0x03000003, 0x31 }, { 0x03000004, 0x41 }, { 0x03000005, 0x51 }, { 0x03000006, 0x62 }, { 0x03000007, 0x71 }, { 0x03000008, 0x82 } });
		}

		TEST_METHOD(ActionReplay_TestsThatNeverPass)
		{
			AssertBytes(Run({ "00300001 00000011", "0E300000 00000000", "00300001 00000012", "00300000 00000001" }), { { 0x03000001, 0x11 } });
			AssertBytes(Run({ "00300001 00000011", "00300002 00000021", "4E300000 00000000", "00300001 00000012", "00300002 00000022", "00300000 00000001" }),
				{ { 0x03000001, 0x11 }, { 0x03000002, 0x21 } });
			AssertBytes(Run({ "00300001 00000011", "00300002 00000021", "8E300000 00000000", "00300001 00000012", "00000000 60000000", "00300002 00000022", "00000000 40000000" }),
				{ { 0x03000001, 0x11 }, { 0x03000002, 0x22 } });
		}

		TEST_METHOD(ActionReplay_SignedAndUnsignedTests)
		{
			// 0xFF is -1 signed, so less than 1 signed but not unsigned
			const std::vector<std::string> signedLess = { "18300000 00000001", "00300001 00000001" };
			const std::vector<std::string> unsignedLess = { "28300000 00000001", "00300001 00000001" };
			AssertBytes(RunWith(signedLess, { { 0x03000000, 0xFF } }), { { 0x03000001, 1 } });
			AssertBytes(RunWith(unsignedLess, { { 0x03000000, 0xFF } }), { { 0x03000001, 0 } });

			// And passes when any of the bits are set
			const std::vector<std::string> anyBits = { "38300000 00000006", "00300001 00000001" };
			AssertBytes(RunWith(anyBits, { { 0x03000000, 0x04 } }), { { 0x03000001, 1 } });
			AssertBytes(RunWith(anyBits, { { 0x03000000, 0x08 } }), { { 0x03000001, 0 } });
		}

		TEST_METHOD(ActionReplay_RomPatchAndIoWrite)
		{
			const auto validation = ValidateCheatCodes(Lines({ "00000000 18000080", "0000BEEF 00000000", "C6000200 00001234" }));
			Assert::IsTrue(validation.valid);
			Assert::IsTrue(validation.program.format == CheatFormat::ActionReplay);
			Assert::AreEqual(size_t(1), validation.program.romPatches.size());
			Assert::AreEqual(0x08000100u, validation.program.romPatches[0].address);
			Assert::AreEqual(uint32_t(0xBEEF), uint32_t(validation.program.romPatches[0].value));
			Assert::AreEqual(size_t(1), validation.program.ops.size());
			Assert::AreEqual(0x04000200u, validation.program.ops[0].address);
			Assert::AreEqual(uint32_t(2), uint32_t(validation.program.ops[0].width));
		}

		TEST_METHOD(ActionReplay_UnsupportedTestsAreRejected)
		{
			// Encrypted, the line could still be some other code, but not this one
			const auto validation = ValidateCheatCodes("C8300000 00000000");
			Assert::IsFalse(validation.valid && validation.program.format == CheatFormat::ActionReplay && !validation.program.encrypted);
		}

		TEST_METHOD(Engine_OnlyRunsCheatsThatAreOn)
		{
			CheatEngine engine;
			engine.SetCheats({ { "a", { "00300000 00000001" }, true }, { "b", { "00300001 00000002" }, false } });
			FakeMemory memory;
			engine.Apply(memory);
			AssertBytes(memory, { { 0x03000000, 1 }, { 0x03000001, 0 } });

			Assert::IsTrue(engine.SetCheatEnabled(1, true));
			engine.Apply(memory);
			AssertBytes(memory, { { 0x03000001, 2 } });
			Assert::IsFalse(engine.SetCheatEnabled(2, true));
		}

		TEST_METHOD(Engine_SkipsCheatsThatDontDecode)
		{
			CheatEngine engine;
			engine.SetCheats({ { "bad", { "00000000 1800008000" }, true }, { "good", { "00300000 00000001" }, true } });
			FakeMemory memory;
			engine.Apply(memory);
			AssertBytes(memory, { { 0x03000000, 1 } });
			Assert::AreEqual(uint32_t(0), uint32_t(memory.rom[0x100]));
		}

		TEST_METHOD(Engine_PatchesAndRestoresTheRom)
		{
			CheatEngine engine;
			FakeMemory memory;
			memory.rom[0x100] = 0x34;
			memory.rom[0x101] = 0x12;
			engine.SetCheats({ { "patch", { "00000000 18000080", "0000BEEF 00000000" }, true } });
			engine.Apply(memory);
			Assert::AreEqual(uint32_t(0xEF), uint32_t(memory.rom[0x100]));
			Assert::AreEqual(uint32_t(0xBE), uint32_t(memory.rom[0x101]));

			Assert::IsTrue(engine.SetCheatEnabled(0, false));
			engine.Apply(memory);
			Assert::AreEqual(uint32_t(0x34), uint32_t(memory.rom[0x100]));
			Assert::AreEqual(uint32_t(0x12), uint32_t(memory.rom[0x101]));

			// Two cheats patching the same halfword, removed one at a time
			engine.SetCheats({
				{ "first", { "00000000 18000080", "00001111 00000000" }, true },
				{ "second", { "00000000 18000080", "00002222 00000000" }, true },
			});
			engine.Apply(memory);
			Assert::AreEqual(uint32_t(0x22), uint32_t(memory.rom[0x100]));
			Assert::IsTrue(engine.RemoveCheat(1));
			engine.Apply(memory);
			Assert::AreEqual(uint32_t(0x11), uint32_t(memory.rom[0x100]));
			Assert::IsTrue(engine.RemoveCheat(0));
			engine.Apply(memory);
			Assert::AreEqual(uint32_t(0x34), uint32_t(memory.rom[0x100]));
		}

		TEST_METHOD(Engine_SeedsBeforeCarryDeadfaceOn)
		{
			const uint16_t parameters = 0x0BAD;
			CheatEngine engine;
			engine.SetCheats({
				{ "master", { Encrypt(0xDEADFACE, parameters, CheatFormat::GameShark) }, false },
				{ "other", { "00300000 00000001" }, false },
			});
			Assert::IsTrue(engine.SeedsBefore(0) == CheatSeeds{});
			const CheatSeeds after = engine.SeedsBefore(2);
			Assert::IsTrue(after.gameShark == ReseedCheatCodes(CheatFormat::GameShark, parameters));
			Assert::IsTrue(after.actionReplay == CheatSeeds::ActionReplayDefault);

			// A cheat after the master code decodes with its keys, even with the master off
			CheatSeeds changed;
			changed.gameShark = after.gameShark;
			engine.AddCheat({ "hp", { Encrypt(0x02000000, 0x63, CheatFormat::GameShark, changed) }, true });
			FakeMemory memory;
			engine.Apply(memory);
			AssertBytes(memory, { { 0x02000000, 0x63 } });
		}

		TEST_METHOD(Emulator_AppliesCheatsEachFrame)
		{
			// A ROM that loops forever on its first instruction
			std::vector<uint8_t> rom(0x400);
			rom[0] = 0xFE; rom[1] = 0xFF; rom[2] = 0xFF; rom[3] = 0xEA; // b .
			rom[0x100] = 0x34; rom[0x101] = 0x12;

			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(rom));
			emulator.Cheats().SetCheats({
				{ "ram", { Encrypt(0x23000000, 0x12345678, CheatFormat::GameShark) }, true },
				{ "rom", { Encrypt(0x60000080, 0x0000BEEF, CheatFormat::GameShark) }, true },
			});

			Assert::AreEqual(0u, emulator.ReadWord(0x03000000).value());
			Assert::IsTrue(emulator.RunUntilVBlank());
			Assert::AreEqual(0x12345678u, emulator.ReadWord(0x03000000).value());
			Assert::AreEqual(uint32_t(0xBEEF), uint32_t(emulator.ReadHalfword(0x08000100).value()));

			Assert::IsTrue(emulator.Cheats().SetCheatEnabled(1, false));
			Assert::IsTrue(emulator.RunUntilVBlank());
			Assert::AreEqual(uint32_t(0x1234), uint32_t(emulator.ReadHalfword(0x08000100).value()));

			// The checksum is of the ROM as loaded
			const auto checksum = emulator.RomChecksum();
			Assert::IsTrue(emulator.Cheats().SetCheatEnabled(1, true));
			Assert::IsTrue(emulator.RunUntilVBlank());
			Assert::IsTrue(checksum == emulator.RomChecksum());
		}
	};
}
