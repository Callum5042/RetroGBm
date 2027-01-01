#include "CppUnitTest.h"

#include <GbaCore/Cartridge/CartridgeHeader.h>
#include <GbaCore/GbaEmulator.h>
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <ctime>
#include <cstdlib>
#include <cstring>
#include <format>
#include <functional>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <sstream>
#include <string_view>
#include <utility>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;
using namespace Gba;

namespace GbaCoreTests
{
	TEST_CLASS(GbaEmulatorTests)
	{
		static std::filesystem::path ArmRomPath()
		{
			const auto root = std::filesystem::path(__FILE__).parent_path().parent_path();
			return root / "RetroGBm/Resources/testroms/GBA/jsmolka/arm/arm.gba";
		}

		static std::filesystem::path ThumbRomPath()
		{
			return ArmRomPath().parent_path().parent_path() / "thumb/thumb.gba";
		}

		static std::filesystem::path MemoryRomPath()
		{
			return ArmRomPath().parent_path().parent_path() / "memory/memory.gba";
		}

		static std::filesystem::path PpuRomPath(std::string_view name)
		{
			return ArmRomPath().parent_path().parent_path() / "ppu" / std::format("{}.gba", name);
		}

		static std::filesystem::path SuiteRomPath()
		{
			return ArmRomPath().parent_path().parent_path().parent_path() / "mgba/suite.gba";
		}

		static std::filesystem::path BiosRomPath()
		{
			return ArmRomPath().parent_path().parent_path() / "bios/bios.gba";
		}

		// Run an ARM test ROM (jsmolka/gba-tests a7113b67) from reset to the
		// start of the check at the given offset. A failed check sets R12 and
		// branches to the result at the given offset instead. Offsets are from
		// where the ROM's code runs.
		static void VerifyChecksBefore(const std::filesystem::path& path, uint32_t result, uint32_t end, std::wstring_view checks, int budget = 1000, uint32_t base = RomBase)
		{
			const auto name = path.filename().wstring();
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(path));
			for (int steps = 0; steps < budget; ++steps)
			{
				const uint32_t pc = emulator.GetPC();
				if (pc == base + end)
				{
					Assert::AreEqual(0u, emulator.GetRegister(12), std::format(L"{} {} checks", name, checks).c_str());
					return;
				}
				if (pc == base + result)
				{
					Assert::Fail(std::format(L"{} failed test {}", name, emulator.GetRegister(12)).c_str());
				}
				if (!emulator.Tick())
				{
					Assert::Fail(std::format(L"INCOMPLETE - {} stopped in the {} checks after {} instructions at PC 0x{:08X}, opcode 0x{:08X}",
						name, checks, steps, pc, emulator.FetchOpcode().value_or(0)).c_str());
				}
			}
			Assert::Fail(std::format(L"{} exceeded the instruction budget at PC 0x{:08X}", name, emulator.GetPC()).c_str());
		}

		static void VerifyMemoryChecksBefore(uint32_t end, std::wstring_view checks)
		{
			VerifyChecksBefore(MemoryRomPath(), 0x350, end, checks);
		}

		// bios.gba branches to its result at 244 after a failed check.
		static void VerifyBiosChecksBefore(uint32_t end, std::wstring_view checks)
		{
			VerifyChecksBefore(BiosRomPath(), 0x244, end, checks, 200000);
		}

		static std::filesystem::path SaveRomPath(std::string_view name)
		{
			return ArmRomPath().parent_path().parent_path() / "save" / std::format("{}.gba", name);
		}

		// Run a save test ROM to its result and check what it draws. With
		// failedCheck set, the ROM's final conditional branch at that offset
		// is inverted first, so it must report that check as failed.
		struct SaveRom
		{
			std::string_view name;
			uint32_t idle;
			uint32_t finalBranch;
			uint32_t finalCheck;
		};
		static void VerifySaveRom(const SaveRom& save, bool invertFinalBranch)
		{
			std::ifstream file(SaveRomPath(save.name), std::ios::binary);
			Assert::IsTrue(file.is_open());
			std::vector<uint8_t> rom(std::istreambuf_iterator<char>{file}, {});
			if (invertFinalBranch)
			{
				// BNE to BEQ
				Assert::IsTrue(rom.at(save.finalBranch + 3) == 0x1A);
				rom[save.finalBranch + 3] = 0x0A;
			}
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(rom));
			const ResultLayout layout = { RomBase + save.idle, RomBase + save.idle + 0xB4 };
			const auto failed = std::format("Failed test {:03}", save.finalCheck);
			VerifyResultFrame(emulator, invertFinalBranch ? std::string_view(failed) : "All tests passed", layout);
			Assert::AreEqual(invertFinalBranch ? save.finalCheck : 0u, emulator.GetRegister(12));
		}
		static constexpr SaveRom NoneSave = { "none", 0x2A8, 0x120, 2 };
		static constexpr SaveRom SramSave = { "sram", 0x470, 0x2E8, 9 };
		static constexpr SaveRom Flash64Save = { "flash64", 0xAC8, 0x938, 11 };
		static constexpr SaveRom Flash128Save = { "flash128", 0xC4C, 0xAC4, 12 };

		static std::filesystem::path NesRomPath()
		{
			return ArmRomPath().parent_path().parent_path() / "nes/nes.gba";
		}

		// nes.gba copies its code from ROM offset 114 to VRAM at 0x06014000
		// and runs it there. A failed check branches to the result at 1E4.
		static constexpr uint32_t NesCodeBase = 0x06014000 - 0x114;
		static void VerifyNesChecksBefore(uint32_t end, std::wstring_view checks)
		{
			VerifyChecksBefore(NesRomPath(), 0x1E4, end, checks, 20000, NesCodeBase);
		}

		static void LoadArmRom(GbaEmulator& emulator)
		{
			Assert::IsTrue(emulator.LoadRom(ArmRomPath()));
		}

		static uint32_t RunArmChecks(GbaEmulator& emulator)
		{
			// jsmolka/gba-tests a7113b67. Both paths enter the VBlank wait
			// at 1D4C, then the ROM tests R12 at 1D74 to choose the message.
			constexpr uint32_t result = RomBase + 0x1D4C;
			constexpr uint32_t finalSuccessBranch = RomBase + 0x1D3C;
			Assert::AreEqual(0xEA000002u, emulator.ReadWord(finalSuccessBranch).value());
			Assert::AreEqual(0xE1B0C00Cu, emulator.ReadWord(RomBase + 0x1D74).value());

			bool enteredChecks = false;
			for (int steps = 0; steps < 100000; ++steps)
			{
				const uint32_t pc = emulator.GetPC();
				if (pc == RomBase + 0xF8)
				{
					enteredChecks = true;
				}
				if (!emulator.Tick())
				{
					if (!emulator.IsBlocked())
					{
						Assert::Fail(std::format(L"Unmapped fetch at PC 0x{:08X}", pc).c_str());
					}
					Assert::Fail(std::format(L"INCOMPLETE - arm.gba stopped after {} instructions at PC 0x{:08X}, opcode 0x{:08X} (unsupported instruction or access)",
						steps, pc, emulator.FetchOpcode().value()).c_str());
				}
				if (emulator.GetPC() == result)
				{
					const auto failed = emulator.GetRegister(12);
					Assert::IsTrue(enteredChecks && (failed != 0 || pc == finalSuccessBranch), L"Unexpected path to the result");
					Logger::WriteMessage(std::format("arm.gba reached the result after {} instructions from PC 0x{:08X}, R12 = {}", steps + 1, pc, failed).c_str());
					return failed;
				}
			}
			Assert::Fail(std::format(L"arm.gba exceeded the instruction budget at PC 0x{:08X}", emulator.GetPC()).c_str());
			return 0xFFFFFFFFu;
		}

		// Where each test ROM idles after drawing its result, its 8x8 font,
		// and its text and background colours.
		struct ResultLayout
		{
			uint32_t idle;
			uint32_t glyphs;
			uint32_t ink = 0xFF000000u;
			uint32_t paper = 0xFFFFFFFFu;
		};
		static constexpr ResultLayout ArmResult = { RomBase + 0x1EC4, RomBase + 0x1F78 };
		static constexpr ResultLayout ThumbResult = { RomBase + 0xAAC, RomBase + 0xB60 };
		static constexpr ResultLayout MemoryResult = { RomBase + 0x4C8, RomBase + 0x57C };
		static constexpr ResultLayout BiosResult = { RomBase + 0x3C0, RomBase + 0x474 };
		// nes.gba idles in its VRAM copy. Its font is still in the ROM.
		static constexpr ResultLayout NesResult = { NesCodeBase + 0x35C, RomBase + 0x410 };
		// hello.gba writes white text and leaves palette entry 0 black.
		static constexpr ResultLayout HelloResult = { RomBase + 0x160, RomBase + 0x214, 0xFFFFFFFFu, 0xFF000000u };

		static void VerifyResultFrame(GbaEmulator& emulator, std::string_view text, ResultLayout layout = ArmResult)
		{
			// The ROM waits for VBlank before writing its characters, then idles.
			// The next visible frame must contain the exact 8x8 glyphs from its font.
			for (int frame = 0; frame < 120; ++frame)
			{
				const bool idle = emulator.GetPC() == layout.idle;
				if (!emulator.RunUntilVBlank())
				{
					Assert::Fail(std::format(L"Rendering stopped at PC 0x{:08X}, opcode 0x{:08X}",
						emulator.GetPC(), emulator.FetchOpcode().value_or(0)).c_str());
				}
				if (idle) break;
			}
			Assert::AreEqual(layout.idle, emulator.GetPC());
			const auto& pixels = emulator.GetDisplay().pixels;
			const int left = (Display::Width - static_cast<int>(text.size()) * 8) / 2;
			for (int y = 0; y < Display::Height; ++y)
			{
				for (int x = 0; x < Display::Width; ++x)
				{
					bool ink = false;
					if (y >= 76 && y < 84 && x >= left && x < Display::Width - left)
					{
						const char ch = text[(x - left) / 8];
						const uint32_t glyph = layout.glyphs + (ch - ' ') * 8;
						const auto bits = emulator.ReadWord(glyph + ((y - 76) / 4) * 4).value();
						ink = (bits >> (((y - 76) % 4) * 8 + (x - left) % 8)) & 1;
					}
					if (pixels[y * Display::Width + x] != (ink ? layout.ink : layout.paper))
					{
						Assert::Fail(std::format(L"Unexpected result pixel at ({}, {})", x, y).c_str());
					}
				}
			}
		}

	public:
		TEST_METHOD(ArmGba_DisplaysAllTestsPassed)
		{
			GbaEmulator emulator;
			LoadArmRom(emulator);
			VerifyResultFrame(emulator, "All tests passed");
		}

		TEST_METHOD(ThumbGba_DisplaysAllTestsPassed)
		{
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(ThumbRomPath()));
			VerifyResultFrame(emulator, "All tests passed", ThumbResult);
		}

		TEST_METHOD(ThumbGba_InvertingFinalConditionReportsFailure233)
		{
			std::ifstream file(ThumbRomPath(), std::ios::binary);
			Assert::IsTrue(file.is_open());
			std::vector<uint8_t> rom(std::istreambuf_iterator<char>{file}, {});
			// Invert the BNE in check 233 to BEQ so the ROM reports it as failed.
			Assert::IsTrue(rom.at(0x925) == 0xD1);
			rom[0x925] = 0xD0;
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(rom));
			VerifyResultFrame(emulator, "Failed test 233", ThumbResult);
			Assert::AreEqual(233u, emulator.GetRegister(7));
		}

		TEST_METHOD(MemoryGba_PassesRamPaletteAndVramMirrorChecks1Through5)
		{
			VerifyMemoryChecksBefore(0x1DC, L"RAM, palette and VRAM mirror");
		}

		TEST_METHOD(Bus_RamPaletteAndVramMirrorAcrossTheirRegions)
		{
			Bus bus;
			Assert::IsTrue(bus.WriteWord(0x03FF8004, 0x11223344));
			Assert::AreEqual(0x11223344u, bus.ReadWord(0x03000004).value());
			Assert::IsTrue(bus.WriteHalfword(0x05000402, 0x7FFF));
			Assert::AreEqual(0x7FFFu, uint32_t(bus.ReadHalfword(0x05FFFC02).value()));
			// VRAM repeats every 128 KB, and 0x18000-0x1FFFF repeats 0x10000-0x17FFF.
			Assert::IsTrue(bus.WriteWord(0x06038010, 0xCAFEF00D));
			Assert::AreEqual(0xCAFEF00Du, bus.ReadWord(0x06010010).value());
			Assert::AreEqual(0xF00Du, uint32_t(bus.ReadHalfword(0x06FF0010).value()));
			Assert::AreEqual(uint8_t(0xFE), bus.ReadByte(0x06018012).value());
			// Each word of a block mirrors on its own, so a block can wrap.
			Assert::IsTrue(bus.CanWriteWords(0x03007FFC, 8));
			Assert::IsTrue(bus.CanWriteWords(0x0501FFFC, 8));
			Assert::IsFalse(bus.CanWriteWords(0x03007FFE, 4));
		}

		TEST_METHOD(MemoryGba_PassesOamMirrorCheck6)
		{
			VerifyMemoryChecksBefore(0x204, L"OAM mirror");
		}

		TEST_METHOD(Bus_OamMirrorsEvery1KBIgnoresByteStoresAndClearsOnReset)
		{
			Bus bus;
			Assert::IsTrue(bus.WriteWord(0x07000400, 0x11223344));
			Assert::AreEqual(0x11223344u, bus.ReadWord(0x07FFFC00).value());
			Assert::IsTrue(bus.WriteHalfword(0x070003FE, 0xABCD));
			Assert::AreEqual(uint8_t(0xAB), bus.ReadByte(0x070007FF).value());
			Assert::IsTrue(bus.CanWriteWords(0x070003FC, 8));
			// The store succeeds but leaves OAM unchanged.
			Assert::IsTrue(bus.WriteByte(0x07000001, 0xFF));
			Assert::AreEqual(0x11223344u, bus.ReadWord(0x07000000).value());
			Assert::IsFalse(bus.ReadWord(0x070003FE).has_value());
			bus.Reset();
			Assert::AreEqual(0u, bus.ReadWord(0x07000000).value());
		}

		TEST_METHOD(MemoryGba_PassesGamePakMirrorChecks7And8)
		{
			VerifyMemoryChecksBefore(0x24C, L"GamePak mirror");
		}

		TEST_METHOD(MemoryGba_PassesOamByteStoreCheck50)
		{
			VerifyMemoryChecksBefore(0x270, L"OAM byte store");
		}

		TEST_METHOD(Bus_RomRepeatsInEachWaitStateRegion)
		{
			Bus bus;
			std::vector<uint8_t> rom(CartridgeHeaderEnd);
			rom[0xBC] = 0x78;
			rom[0xBD] = 0x56;
			rom[0xBE] = 0x34;
			rom[0xBF] = 0x12;
			bus.LoadRom(rom);
			Assert::AreEqual(0x12345678u, bus.ReadWord(0x0A0000BC).value());
			Assert::AreEqual(0x1234u, uint32_t(bus.ReadHalfword(0x0C0000BE).value()));
			Assert::AreEqual(uint8_t(0x56), bus.ReadByte(0x0C0000BD).value());
			// Each region is 32 MB. Past the end of a smaller ROM, each halfword
			// reads as its offset in halfwords.
			Assert::AreEqual(0x00610060u, bus.ReadWord(0x0A0000C0).value());
			Assert::AreEqual(0x005F005Eu, bus.ReadWord(0x0B0000BC).value());
			Assert::AreEqual(uint8_t(0x61), bus.ReadByte(0x080000C2).value());
			// Save memory follows the three ROM regions.
			Assert::AreEqual(0xFFFFFFFFu, bus.ReadWord(0x0E0000BC).value());
			// The ROM ignores stores.
			Assert::IsTrue(bus.WriteWord(0x0A0000BC, 0));
			Assert::IsTrue(bus.WriteHalfword(0x080000BC, 0));
			Assert::IsTrue(bus.WriteByte(0x080000BC, 0));
			Assert::AreEqual(0x12345678u, bus.ReadWord(0x080000BC).value());
		}

		TEST_METHOD(MemoryGba_PassesVideoByteStoreChecks51Through54)
		{
			VerifyMemoryChecksBefore(0x350, L"video byte store");
		}

		TEST_METHOD(MemoryGba_DisplaysAllTestsPassed)
		{
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(MemoryRomPath()));
			VerifyResultFrame(emulator, "All tests passed", MemoryResult);
			Assert::AreEqual(0u, emulator.GetRegister(12));
		}

		TEST_METHOD(MemoryGba_InvertingFinalConditionReportsFailure54)
		{
			std::ifstream file(MemoryRomPath(), std::ios::binary);
			Assert::IsTrue(file.is_open());
			std::vector<uint8_t> rom(std::istreambuf_iterator<char>{file}, {});
			// Invert the BNE in check 54 to BEQ. The ROM always prints three digits.
			Assert::IsTrue(rom.at(0x343) == 0x1A);
			rom[0x343] = 0x0A;
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(rom));
			VerifyResultFrame(emulator, "Failed test 054", MemoryResult);
			Assert::AreEqual(54u, emulator.GetRegister(12));
		}

		// Run shades.gba or stripes.gba until it idles with its picture set up.
		static void RunToIdle(GbaEmulator& emulator, std::string_view name, uint32_t idle)
		{
			Assert::IsTrue(emulator.LoadRom(PpuRomPath(name)));
			for (int i = 0; i < 2; ++i)
			{
				if (!emulator.RunUntilVBlank())
				{
					Assert::Fail(std::format(L"INCOMPLETE - stopped at PC 0x{:08X}, opcode 0x{:08X}",
						emulator.GetPC(), emulator.FetchOpcode().value_or(0)).c_str());
				}
			}
			Assert::AreEqual(RomBase + idle, emulator.GetPC());
		}

		static uint32_t Rgba(uint16_t colour)
		{
			const auto expand = [](uint32_t c) { c &= 31; return (c << 3) | (c >> 2); };
			return 0xFF000000u | expand(colour) | (expand(colour >> 5) << 8) | (expand(colour >> 10) << 16);
		}

		// The frame after the ROM idles must match its BGR555 picture exactly.
		static void VerifyPicture(GbaEmulator& emulator, auto expected)
		{
			const auto& pixels = emulator.GetDisplay().pixels;
			for (int y = 0; y < Display::Height; ++y)
			{
				for (int x = 0; x < Display::Width; ++x)
				{
					if (pixels[y * Display::Width + x] != Rgba(expected(x, y)))
					{
						Assert::Fail(std::format(L"Unexpected pixel 0x{:08X} at ({}, {})", pixels[y * Display::Width + x], x, y).c_str());
					}
				}
			}
		}

		TEST_METHOD(ShadesGba_DrawsSixteenShadesOfBlueIn16PixelBands)
		{
			// Mode 0 BG0: the map repeats each tile twice, and tile n is filled
			// with palette entry n, blue level 2n. Tile 0 is transparent over
			// the black backdrop.
			GbaEmulator emulator;
			RunToIdle(emulator, "shades", 0x15C);
			VerifyPicture(emulator, [](int x, int) { return static_cast<uint16_t>(((x / 16) * 2) << 10); });
		}

		TEST_METHOD(StripesGba_DrawsGreenEveryOtherTileOverTheBackdrop)
		{
			// Even map columns use blank tile 1, so the backdrop shows through.
			// Odd columns keep tile 0, filled with green palette entry 1.
			GbaEmulator emulator;
			RunToIdle(emulator, "stripes", 0x140);
			VerifyPicture(emulator, [](int x, int) { return static_cast<uint16_t>((x / 8) % 2 ? 0x6290 : 0x560B); });
		}

		// BG tiles at 0x06004000 and a map at 0x06000800 for BG0.
		static constexpr uint32_t TileBase = 0x06004000;
		static constexpr uint32_t MapBase = 0x06000800;
		static constexpr uint32_t Red = 0xFF0000FFu;
		static constexpr uint32_t Green = 0xFF00FF00u;
		static constexpr uint32_t Blue = 0xFFFF0000u;
		static constexpr uint32_t White = 0xFFFFFFFFu;

		// Fill a 4bpp tile with one palette entry.
		static void FillTile(Bus& bus, uint32_t tile, uint8_t index)
		{
			for (uint32_t i = 0; i < 32; i += 2)
			{
				Assert::IsTrue(bus.WriteHalfword(TileBase + tile * 32 + i, static_cast<uint16_t>(index * 0x1111)));
			}
		}

		TEST_METHOD(Ppu_TextBackgroundFlipsTilesAndUsesPaletteBanks)
		{
			Bus bus;
			bus.WriteHalfword(0x04000000, 0x100);
			bus.WriteHalfword(0x04000008, 0x104);
			bus.WriteHalfword(0x05000000, 0x7FFF);
			bus.WriteHalfword(0x05000042, 0x001F); // Bank 2, entries 1 to 3
			bus.WriteHalfword(0x05000044, 0x03E0);
			bus.WriteHalfword(0x05000046, 0x7C00);
			// Tile 1: entries 1 and 2 at the top left, entry 3 at the bottom left.
			bus.WriteHalfword(TileBase + 32, 0x0021);
			bus.WriteHalfword(TileBase + 32 + 28, 0x0003);
			bus.WriteHalfword(MapBase, 0x2001);
			bus.WriteHalfword(MapBase + 2, 0x2401); // Horizontal flip
			bus.WriteHalfword(MapBase + 4, 0x2801); // Vertical flip
			bus.Video.Tick(Ppu::CyclesPerFrame);

			const auto& pixels = bus.Video.GetDisplay().pixels;
			const auto at = [&](int x, int y) { return pixels[y * Display::Width + x]; };
			Assert::AreEqual(Red, at(0, 0));
			Assert::AreEqual(Green, at(1, 0));
			Assert::AreEqual(White, at(2, 0));
			Assert::AreEqual(Blue, at(0, 7));
			Assert::AreEqual(Red, at(15, 0));
			Assert::AreEqual(Green, at(14, 0));
			Assert::AreEqual(Blue, at(16, 0));
			Assert::AreEqual(Red, at(16, 7));
			Assert::AreEqual(Green, at(17, 7));
			Assert::AreEqual(White, at(24, 0));
		}

		TEST_METHOD(Ppu_TextBackgroundEightBitTilesIgnorePaletteBanks)
		{
			Bus bus;
			bus.WriteHalfword(0x04000000, 0x100);
			bus.WriteHalfword(0x04000008, 0x184);
			bus.WriteHalfword(0x05000102, 0x001F); // Entry 0x81
			bus.WriteHalfword(TileBase + 64, 0x0081);
			bus.WriteHalfword(MapBase, 0xF001);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			const auto& pixels = bus.Video.GetDisplay().pixels;
			Assert::AreEqual(Red, pixels[0]);
			Assert::AreEqual(0xFF000000u, pixels[1]);
		}

		TEST_METHOD(Ppu_TextBackgroundScrollsAndWrapsAcrossWideMaps)
		{
			Bus bus;
			bus.WriteHalfword(0x04000000, 0x100);
			bus.WriteHalfword(0x04000008, 0x4104); // 512 x 256
			bus.WriteHalfword(0x05000002, 0x001F);
			bus.WriteHalfword(0x05000004, 0x03E0);
			FillTile(bus, 1, 1);
			FillTile(bus, 2, 2);
			bus.WriteHalfword(MapBase, 1); // Left screen, top left
			bus.WriteHalfword(MapBase + 0x800, 2); // Right screen, top left
			const auto& pixels = bus.Video.GetDisplay().pixels;
			const auto draw = [&](uint16_t x, uint16_t y)
			{
				bus.WriteHalfword(0x04000010, x);
				bus.WriteHalfword(0x04000012, y);
				bus.Video.Tick(Ppu::CyclesPerFrame);
			};

			draw(0, 0);
			Assert::AreEqual(Red, pixels[7]);
			Assert::AreEqual(0xFF000000u, pixels[8]);
			draw(256, 0);
			Assert::AreEqual(Green, pixels[0]);
			// Scrolling past the right edge wraps to the left screen.
			draw(504, 0);
			Assert::AreEqual(0xFF000000u, pixels[0]);
			Assert::AreEqual(Red, pixels[8]);
			// The map is 256 high, so line 8 at offset 248 shows row 0.
			draw(0, 248);
			Assert::AreEqual(0xFF000000u, pixels[0]);
			Assert::AreEqual(Red, pixels[8 * Display::Width]);
		}

		TEST_METHOD(Ppu_BackgroundsDrawByPriorityThenNumber)
		{
			Bus bus;
			bus.WriteHalfword(0x05000002, 0x001F);
			bus.WriteHalfword(0x05000004, 0x03E0);
			FillTile(bus, 1, 1);
			FillTile(bus, 2, 2);
			bus.WriteHalfword(MapBase, 1); // BG0: tile 1 in columns 0 and 1
			bus.WriteHalfword(MapBase + 2, 1);
			bus.WriteHalfword(MapBase + 0x800, 2); // BG1: tile 2 in column 0
			const auto& pixels = bus.Video.GetDisplay().pixels;
			const auto draw = [&](uint16_t control, uint16_t priority0, uint16_t priority1)
			{
				bus.WriteHalfword(0x04000000, control);
				bus.WriteHalfword(0x04000008, 0x104 | priority0);
				bus.WriteHalfword(0x0400000A, 0x204 | priority1);
				bus.Video.Tick(Ppu::CyclesPerFrame);
			};

			// At equal priority BG0 is in front.
			draw(0x300, 0, 0);
			Assert::AreEqual(Red, pixels[0]);
			// A lower priority value is in front, and its transparent pixels
			// show the background behind.
			draw(0x300, 1, 0);
			Assert::AreEqual(Green, pixels[0]);
			Assert::AreEqual(Red, pixels[8]);
			// A disabled background is not drawn.
			draw(0x100, 1, 0);
			Assert::AreEqual(Red, pixels[0]);
			draw(0x200, 1, 0);
			Assert::AreEqual(0xFF000000u, pixels[8]);
		}

		// OBJ tiles start at 0x06010000 and the OBJ palette at 0x05000200.
		static constexpr uint32_t ObjTileBase = 0x06010000;
		static constexpr uint32_t ObjPalette = 0x05000200;

		// Every OAM entry starts as an 8 x 8 sprite at (0, 0), so tests hide them all first.
		static void HideSprites(Bus& bus)
		{
			for (uint32_t i = 0; i < 128; ++i)
			{
				Assert::IsTrue(bus.WriteHalfword(0x07000000 + i * 8, 0x200));
			}
		}

		static void SetSprite(Bus& bus, uint32_t number, uint16_t attribute0, uint16_t attribute1, uint16_t attribute2)
		{
			Assert::IsTrue(bus.WriteHalfword(0x07000000 + number * 8, attribute0));
			Assert::IsTrue(bus.WriteHalfword(0x07000002 + number * 8, attribute1));
			Assert::IsTrue(bus.WriteHalfword(0x07000004 + number * 8, attribute2));
		}

		// Fill a 4bpp OBJ tile with one palette entry.
		static void FillObjTile(Bus& bus, uint32_t tile, uint8_t index)
		{
			for (uint32_t i = 0; i < 32; i += 2)
			{
				Assert::IsTrue(bus.WriteHalfword(ObjTileBase + tile * 32 + i, static_cast<uint16_t>(index * 0x1111)));
			}
		}

		// Sprites are worked out a line ahead, so line 0's while the last line
		// of the frame before is drawn. Run a frame for that, then the frame
		// to check.
		static void DrawFrameWithSprites(Bus& bus)
		{
			bus.Video.Tick(2 * Ppu::CyclesPerFrame);
		}

		// An 8 x 8 red sprite (OAM entry 0, tile 1) moved by writing its X
		// at exact cycles, to see which lines show each position.
		struct SpriteMoves
		{
			Bus bus;
			uint32_t position = 0;

			SpriteMoves(uint16_t y)
			{
				bus.WriteHalfword(0x04000000, 0x1040);
				bus.WriteHalfword(ObjPalette + 2, 0x001F);
				for (uint32_t i = 0; i < 32; i += 4) bus.WriteWord(ObjTileBase + 32 + i, 0x11111111);
				HideSprites(bus);
				SetSprite(bus, 0, y, 0, 1);
			}

			// Run to a cycle of a line, counted from the first frame's line 0
			// (line 228 is the next frame's line 0), and move the sprite there.
			void MoveTo(unsigned line, unsigned cycle, uint16_t x)
			{
				RunTo(line * Ppu::CyclesPerLine + cycle);
				Assert::IsTrue(bus.WriteHalfword(0x07000002, x));
			}

			// Draw the rest of the frame starting at the given line.
			void Finish(unsigned frameStart)
			{
				RunTo((frameStart + Display::Height) * Ppu::CyclesPerLine);
			}

			// Where the sprite is on a line: 0, 100 or -1 for nowhere.
			int XOn(int y) const
			{
				if (PixelAt(bus, 0, y) == Red) return 0;
				if (PixelAt(bus, 100, y) == Red) return 100;
				return -1;
			}

			void RunTo(uint32_t target)
			{
				Assert::IsTrue(target >= position);
				bus.Video.Tick(target - position);
				position = target;
			}
		};

		TEST_METHOD(Ppu_OamChangesShowFromTheLineAfterNext)
		{
			// Line 64's sprites are worked out while line 63 is drawn, so a
			// move in line 63's HBlank shows from line 65, as the mGBA suite's
			// OAM Update Delay test shows on hardware.
			SpriteMoves hblank(60);
			hblank.MoveTo(63, Ppu::HBlankStart + 10, 100);
			hblank.Finish(0);
			for (int y = 60; y <= 64; ++y) Assert::AreEqual(0, hblank.XOn(y));
			for (int y = 65; y <= 67; ++y) Assert::AreEqual(100, hblank.XOn(y));

			// Moved during line 64, before it is drawn: line 64 is already
			// worked out.
			SpriteMoves line(60);
			line.MoveTo(64, 20, 100);
			line.Finish(0);
			Assert::AreEqual(0, line.XOn(64));
			Assert::AreEqual(100, line.XOn(65));
		}

		TEST_METHOD(Ppu_LineZeroSpritesComeFromTheLastLineOfTheFrameBefore)
		{
			// Moved in VBlank: the whole next frame shows the new place.
			SpriteMoves vblank(0);
			vblank.MoveTo(200, 20, 100);
			vblank.Finish(228);
			Assert::AreEqual(100, vblank.XOn(0));
			Assert::AreEqual(100, vblank.XOn(7));

			// Moved in the last line's HBlank: line 0 was worked out already.
			SpriteMoves last(0);
			last.MoveTo(227, Ppu::HBlankStart + 10, 100);
			last.Finish(228);
			Assert::AreEqual(0, last.XOn(0));
			Assert::AreEqual(100, last.XOn(1));
		}

		TEST_METHOD(Ppu_NextLineOfSpritesSurvivesASaveState)
		{
			SpriteMoves original(60);
			original.MoveTo(63, Ppu::HBlankStart + 10, 100);

			std::stringstream stream;
			State::Writer writer(stream);
			original.bus.Video.SaveState(writer);
			SpriteMoves copy(0);
			State::Reader reader(stream);
			copy.bus.Video.LoadState(reader);
			copy.position = original.position;
			original.Finish(0);
			copy.Finish(0);
			// Line 64 comes from the line of sprites saved before the move.
			Assert::AreEqual(0, copy.XOn(64));
			Assert::AreEqual(100, copy.XOn(65));
		}

		TEST_METHOD(Ppu_SpritesFlipTilesAndUsePaletteBanks)
		{
			Bus bus;
			bus.WriteHalfword(0x04000000, 0x1040); // OBJ on, 1D mapping
			bus.WriteHalfword(ObjPalette + 0x22, 0x001F); // Bank 1, entries 1 to 3
			bus.WriteHalfword(ObjPalette + 0x24, 0x03E0);
			bus.WriteHalfword(ObjPalette + 0x26, 0x7C00);
			// Tile 1: entries 1 and 2 at the top left, entry 3 at the bottom left.
			bus.WriteHalfword(ObjTileBase + 32, 0x0021);
			bus.WriteHalfword(ObjTileBase + 32 + 28, 0x0003);
			HideSprites(bus);
			SetSprite(bus, 0, 0, 0, 0x1001);
			SetSprite(bus, 1, 0, 0x1000 | 8, 0x1001); // Horizontal flip
			SetSprite(bus, 2, 0, 0x2000 | 16, 0x1001); // Vertical flip
			SetSprite(bus, 3, 16, 24, 0x1001);
			DrawFrameWithSprites(bus);

			const auto& pixels = bus.Video.GetDisplay().pixels;
			const auto at = [&](int x, int y) { return pixels[y * Display::Width + x]; };
			Assert::AreEqual(Red, at(0, 0));
			Assert::AreEqual(Green, at(1, 0));
			Assert::AreEqual(0xFF000000u, at(2, 0));
			Assert::AreEqual(Blue, at(0, 7));
			Assert::AreEqual(Red, at(15, 0));
			Assert::AreEqual(Green, at(14, 0));
			Assert::AreEqual(Blue, at(15, 7));
			Assert::AreEqual(Blue, at(16, 0));
			Assert::AreEqual(Red, at(16, 7));
			Assert::AreEqual(Green, at(17, 7));
			Assert::AreEqual(Red, at(24, 16));
			Assert::AreEqual(0xFF000000u, at(24, 15));
		}

		TEST_METHOD(Ppu_SpriteTilesFollowOneOrTwoDimensionalMapping)
		{
			Bus bus;
			bus.WriteHalfword(ObjPalette + 2, 0x001F);
			bus.WriteHalfword(ObjPalette + 4, 0x03E0);
			bus.WriteHalfword(ObjPalette + 6, 0x7C00);
			bus.WriteHalfword(ObjPalette + 8, 0x7FFF);
			FillObjTile(bus, 4, 1);
			FillObjTile(bus, 5, 2);
			FillObjTile(bus, 6, 3);
			FillObjTile(bus, 36, 4);
			HideSprites(bus);
			SetSprite(bus, 0, 0, 0x4000, 4); // 16 x 16 from tile 4
			const auto& pixels = bus.Video.GetDisplay().pixels;
			const auto at = [&](int x, int y) { return pixels[y * Display::Width + x]; };
			const auto draw = [&](uint16_t control)
			{
				bus.WriteHalfword(0x04000000, control);
				DrawFrameWithSprites(bus);
			};

			// 1D: the second row of tiles follows the first.
			draw(0x1040);
			Assert::AreEqual(Red, at(0, 0));
			Assert::AreEqual(Green, at(8, 0));
			Assert::AreEqual(Blue, at(0, 8));
			Assert::AreEqual(0xFF000000u, at(8, 8));
			Assert::AreEqual(0xFF000000u, at(16, 0));
			// 2D: the second row starts 32 tiles on.
			draw(0x1000);
			Assert::AreEqual(Green, at(8, 0));
			Assert::AreEqual(White, at(0, 8));
			Assert::AreEqual(0xFF000000u, at(0, 16));
			// 32 x 8: four tiles in one row.
			SetSprite(bus, 0, 0x4000, 0x4000, 4);
			draw(0x1000);
			Assert::AreEqual(Blue, at(16, 0));
			Assert::AreEqual(0xFF000000u, at(24, 0));
			Assert::AreEqual(0xFF000000u, at(0, 8));
		}

		TEST_METHOD(Ppu_EightBitSpritesIgnorePaletteBanks)
		{
			Bus bus;
			bus.WriteHalfword(ObjPalette + 0x102, 0x001F); // Entry 0x81
			// An 8bpp tile takes 64 bytes, here from tile number 2.
			bus.WriteHalfword(ObjTileBase + 64, 0x0081);
			HideSprites(bus);
			SetSprite(bus, 0, 0x2000, 0, 0xF003);
			const auto& pixels = bus.Video.GetDisplay().pixels;

			// 2D mapping ignores bit 0 of the tile number.
			bus.WriteHalfword(0x04000000, 0x1000);
			DrawFrameWithSprites(bus);
			Assert::AreEqual(Red, pixels[0]);
			Assert::AreEqual(0xFF000000u, pixels[1]);
			// 1D mapping starts at tile 3, half way into the 8bpp tile.
			bus.WriteHalfword(0x04000000, 0x1040);
			DrawFrameWithSprites(bus);
			Assert::AreEqual(0xFF000000u, pixels[0]);
		}

		TEST_METHOD(Ppu_SpritesWrapAtTheScreenEdgesAndCanBeHidden)
		{
			Bus bus;
			bus.WriteHalfword(ObjPalette + 2, 0x001F);
			FillObjTile(bus, 1, 1);
			HideSprites(bus);
			const auto& pixels = bus.Video.GetDisplay().pixels;
			const auto at = [&](int x, int y) { return pixels[y * Display::Width + x]; };
			const auto draw = [&](uint16_t control)
			{
				bus.WriteHalfword(0x04000000, control);
				DrawFrameWithSprites(bus);
			};

			// X 508 and Y 252 put the sprite's bottom right quarter at the top left.
			SetSprite(bus, 0, 252, 508, 1);
			draw(0x1000);
			Assert::AreEqual(Red, at(0, 0));
			Assert::AreEqual(Red, at(3, 3));
			Assert::AreEqual(0xFF000000u, at(4, 0));
			Assert::AreEqual(0xFF000000u, at(0, 4));
			// DISPCNT bit 12 turns sprites off.
			draw(0);
			Assert::AreEqual(0xFF000000u, at(0, 0));
			// Bit 9 of a regular sprite's attribute 0 hides it.
			SetSprite(bus, 0, 0x200 | 252, 508, 1);
			draw(0x1000);
			Assert::AreEqual(0xFF000000u, at(0, 0));
		}

		TEST_METHOD(Ppu_BitmapModesDrawOnlyObjTilesFrom512)
		{
			Bus bus;
			bus.WriteHalfword(ObjPalette + 2, 0x001F);
			FillObjTile(bus, 0, 1);
			FillObjTile(bus, 512, 1);
			HideSprites(bus);
			SetSprite(bus, 0, 0, 0, 0);
			SetSprite(bus, 1, 0, 8, 512);
			const auto& pixels = bus.Video.GetDisplay().pixels;

			// Mode 4 with BG2 off: tile 0 is BG data, so only the backdrop shows.
			bus.WriteHalfword(0x04000000, 0x1004);
			DrawFrameWithSprites(bus);
			Assert::AreEqual(0xFF000000u, pixels[0]);
			Assert::AreEqual(Red, pixels[8]);
			bus.WriteHalfword(0x04000000, 0x1000);
			DrawFrameWithSprites(bus);
			Assert::AreEqual(Red, pixels[0]);
			Assert::AreEqual(Red, pixels[8]);
		}

		TEST_METHOD(Ppu_SpritesDrawInFrontOfBackgroundsOfTheSamePriority)
		{
			Bus bus;
			bus.WriteHalfword(0x05000002, 0x001F); // BG entry 1
			bus.WriteHalfword(ObjPalette + 2, 0x03E0);
			bus.WriteHalfword(ObjPalette + 4, 0x7C00);
			FillTile(bus, 1, 1);
			bus.WriteHalfword(MapBase, 1); // BG0: tile 1 in column 0
			FillObjTile(bus, 1, 1);
			FillObjTile(bus, 2, 2);
			HideSprites(bus);
			const auto& pixels = bus.Video.GetDisplay().pixels;
			const auto draw = [&](uint16_t control, uint16_t backgroundPriority, uint16_t spritePriority)
			{
				bus.WriteHalfword(0x04000000, control);
				bus.WriteHalfword(0x04000008, 0x104 | backgroundPriority);
				SetSprite(bus, 0, 0x4000, 0, static_cast<uint16_t>(1 | (spritePriority << 10))); // 16 x 8
				DrawFrameWithSprites(bus);
			};

			draw(0x1100, 1, 1);
			Assert::AreEqual(Green, pixels[0]);
			Assert::AreEqual(Blue, pixels[8]);
			// Behind BG0, the sprite still shows where BG0 is transparent.
			draw(0x1100, 0, 1);
			Assert::AreEqual(Red, pixels[0]);
			Assert::AreEqual(Blue, pixels[8]);
			draw(0x1000, 0, 3);
			Assert::AreEqual(Green, pixels[0]);
		}

		TEST_METHOD(Ppu_SemiTransparentSpritesBlendWhereTheWindowTurnsEffectsOff)
		{
			// Pokemon Emerald draws its fog this way: semi-transparent sprites
			// in windows without the effects bit.
			Bus bus;
			bus.WriteHalfword(0x05000002, 0x001F); // BG entry 1
			bus.WriteHalfword(ObjPalette + 2, 0x7C00);
			FillTile(bus, 1, 1);
			bus.WriteHalfword(MapBase, 1); // BG0: tile 1 in column 0
			bus.WriteHalfword(0x04000008, 0x104);
			FillObjTile(bus, 1, 1);
			HideSprites(bus);
			bus.WriteHalfword(0x04000040, 0x00F0); // WIN0 covers the screen
			bus.WriteHalfword(0x04000044, 0x00A0);
			bus.WriteHalfword(0x04000048, 0x0011); // BG0 and OBJ, no effects
			bus.WriteHalfword(0x04000052, 0x0808); // Half of each colour
			bus.WriteHalfword(0x04000054, 16); // Full brightness
			const auto draw = [&](uint16_t blendControl, uint16_t spriteMode)
			{
				bus.WriteHalfword(0x04000000, 0x3100); // BG0, OBJ and WIN0 on
				bus.WriteHalfword(0x04000050, blendControl);
				SetSprite(bus, 0, static_cast<uint16_t>(spriteMode << 10), 0, 1);
				DrawFrameWithSprites(bus);
				return PixelAt(bus, 0, 0);
			};

			Assert::AreEqual(Rgba(0x3C0F), draw(0x0100, 1));
			// The window still turns off every other effect: alpha blending of
			// a normal sprite, and brightness with no second target behind.
			Assert::AreEqual(Blue, draw(0x0150, 0));
			Assert::AreEqual(Blue, draw(0x0090, 1));
		}

		TEST_METHOD(Ppu_WindowWithEqualEdgesPastTheScreenIsEmpty)
		{
			// Pokemon Emerald hides WIN1 this way in dark caves. WIN1V can leave
			// the window on for every line, so its edges have to keep it empty.
			Bus bus;
			bus.WriteHalfword(0x05000002, 0x001F); // BG entry 1
			FillTile(bus, 1, 1);
			bus.WriteHalfword(MapBase, 1); // BG0: tile 1 in column 0
			bus.WriteHalfword(0x04000008, 0x104);
			HideSprites(bus);
			bus.WriteHalfword(0x04000046, 0x00A0); // WIN1 on every visible line
			bus.WriteHalfword(0x04000048, 0x0100); // BG0 inside WIN1 only
			bus.WriteHalfword(0x0400004A, 0);
			bus.WriteHalfword(0x04000000, 0x4100); // BG0 and WIN1 on
			const auto draw = [&](uint16_t edges)
			{
				bus.WriteHalfword(0x04000042, edges);
				DrawFrameWithSprites(bus);
				return PixelAt(bus, 0, 0);
			};

			Assert::AreEqual(Rgba(0), draw(0xFFFF));
			Assert::AreEqual(Rgba(0), draw(0xF5FA)); // 245 to 250
			// An end past the screen still reaches its edge, and a start after
			// the end still wraps round.
			Assert::AreEqual(Rgba(0x001F), draw(0x00FF));
			Assert::AreEqual(Rgba(0x001F), draw(0xFFFE));
		}

		TEST_METHOD(Ppu_OverlappingSpritesPickPriorityThenOamNumber)
		{
			Bus bus;
			bus.WriteHalfword(0x04000000, 0x1000);
			bus.WriteHalfword(ObjPalette + 2, 0x001F);
			bus.WriteHalfword(ObjPalette + 4, 0x03E0);
			FillObjTile(bus, 1, 1);
			FillObjTile(bus, 2, 2);
			HideSprites(bus);
			const auto& pixels = bus.Video.GetDisplay().pixels;

			// At equal priority the lower OAM number is in front.
			SetSprite(bus, 0, 0, 0, 0x401);
			SetSprite(bus, 1, 0, 0, 0x402);
			DrawFrameWithSprites(bus);
			Assert::AreEqual(Red, pixels[0]);
			// A lower priority value wins over a lower OAM number.
			SetSprite(bus, 1, 0, 0, 0x002);
			DrawFrameWithSprites(bus);
			Assert::AreEqual(Green, pixels[0]);
			// Transparent pixels do not hide the sprite behind.
			SetSprite(bus, 1, 0, 0, 0x003);
			DrawFrameWithSprites(bus);
			Assert::AreEqual(Red, pixels[0]);
		}

		// Affine parameter group n is the fourth halfword of OAM entries 4n to 4n + 3.
		static void SetAffine(Bus& bus, uint32_t group, int16_t pa, int16_t pb, int16_t pc, int16_t pd)
		{
			const int16_t parameters[] = { pa, pb, pc, pd };
			for (uint32_t i = 0; i < 4; ++i)
			{
				Assert::IsTrue(bus.WriteHalfword(0x07000006 + group * 32 + i * 8, static_cast<uint16_t>(parameters[i])));
			}
		}

		// OBJ tile 1: entry 1 at the top left, 2 at the top right and 3 at the bottom left.
		static void SetCornerTile(Bus& bus)
		{
			bus.WriteHalfword(ObjPalette + 2, 0x001F);
			bus.WriteHalfword(ObjPalette + 4, 0x03E0);
			bus.WriteHalfword(ObjPalette + 6, 0x7C00);
			bus.WriteHalfword(ObjTileBase + 32, 0x0001);
			bus.WriteHalfword(ObjTileBase + 32 + 2, 0x2000);
			bus.WriteHalfword(ObjTileBase + 32 + 28, 0x0003);
		}

		TEST_METHOD(Ppu_AffineSpritesTransformAboutTheirCentre)
		{
			Bus bus;
			bus.WriteHalfword(0x04000000, 0x1000);
			SetCornerTile(bus);
			HideSprites(bus);
			const auto& pixels = bus.Video.GetDisplay().pixels;
			const auto at = [&](int x, int y) { return pixels[y * Display::Width + x]; };
			const auto draw = [&](int16_t pa, int16_t pd, uint16_t attribute0)
			{
				// Group 8 sets attribute 1 bit 12, which is not a flip on an affine sprite.
				SetAffine(bus, 8, pa, 0, 0, pd);
				SetSprite(bus, 0, attribute0, 8 << 9, 1);
				DrawFrameWithSprites(bus);
			};

			draw(256, 256, 0x100);
			Assert::AreEqual(Red, at(0, 0));
			Assert::AreEqual(Green, at(7, 0));
			Assert::AreEqual(Blue, at(0, 7));
			// PA -1 mirrors about the centre, so screen x 0 maps to sprite x 8,
			// outside the sprite, and x 1 to sprite x 7. Sprite x 0 is not shown.
			draw(-256, 256, 0x100);
			Assert::AreEqual(0xFF000000u, at(0, 0));
			Assert::AreEqual(Green, at(1, 0));
			Assert::AreEqual(0xFF000000u, at(0, 7));
			// Half steps in double size: each sprite pixel covers 2 x 2 of the 16 x 16 area.
			draw(128, 128, 0x300);
			Assert::AreEqual(Red, at(0, 0));
			Assert::AreEqual(Red, at(1, 1));
			Assert::AreEqual(Green, at(14, 0));
			Assert::AreEqual(Green, at(15, 1));
			Assert::AreEqual(Blue, at(0, 15));
			Assert::AreEqual(0xFF000000u, at(2, 0));
			// Without double size the 8 x 8 area shows only the middle of the zoomed sprite.
			draw(128, 128, 0x100);
			Assert::AreEqual(0xFF000000u, at(0, 0));
			Assert::AreEqual(0xFF000000u, at(7, 0));
		}

		TEST_METHOD(Ppu_DegenerateAffineSpritesRepeatPixelsOfTheCentre)
		{
			Bus bus;
			bus.WriteHalfword(0x04000000, 0x1000);
			bus.WriteHalfword(ObjPalette + 2, 0x001F);
			bus.WriteHalfword(ObjTileBase + 32 + 18, 0x0001); // Tile 1, pixel (4, 4)
			HideSprites(bus);
			SetSprite(bus, 0, 0x100, 0, 1);
			const auto& pixels = bus.Video.GetDisplay().pixels;
			const auto at = [&](int x, int y) { return pixels[y * Display::Width + x]; };

			// A zero matrix shows the centre pixel everywhere.
			SetAffine(bus, 0, 0, 0, 0, 0);
			DrawFrameWithSprites(bus);
			Assert::AreEqual(Red, at(0, 0));
			Assert::AreEqual(Red, at(7, 7));
			Assert::AreEqual(0xFF000000u, at(8, 0));
			// With PD 0 every line shows the middle row.
			SetAffine(bus, 0, 256, 0, 0, 0);
			DrawFrameWithSprites(bus);
			Assert::AreEqual(Red, at(4, 0));
			Assert::AreEqual(Red, at(4, 7));
			Assert::AreEqual(0xFF000000u, at(3, 0));
		}

		// Mode 2 with BG2 on, 8bpp tiles at 0x06004000 and a map at 0x06000800.
		// Palette entry n is BGR555 colour n, so a pixel's colour names its
		// index. Tile 1 holds indices 1 to 64 row by row; tile 2 is all 100.
		static void SetUpAffineBackground(Bus& bus, uint16_t control = 0x0104)
		{
			bus.WriteHalfword(0x04000000, 0x402);
			bus.WriteHalfword(0x0400000C, control);
			for (unsigned n = 0; n < 256; ++n) bus.Video.Palette[n] = static_cast<uint16_t>(n);
			for (unsigned i = 0; i < 64; ++i)
			{
				bus.Video.Vram[0x4000 + 64 + i] = static_cast<uint8_t>(1 + i);
				bus.Video.Vram[0x4000 + 128 + i] = 100;
			}
		}

		// Affine maps hold one byte per tile, size / 8 tiles to a row.
		static void SetAffineMapEntry(Bus& bus, unsigned size, unsigned tileX, unsigned tileY, uint8_t tile)
		{
			bus.Video.Vram[0x800 + tileY * (size / 8) + tileX] = tile;
		}

		static void WriteReferencePoint(Bus& bus, uint32_t address, uint32_t value)
		{
			Assert::IsTrue(bus.WriteHalfword(address, static_cast<uint16_t>(value)));
			Assert::IsTrue(bus.WriteHalfword(address + 2, static_cast<uint16_t>(value >> 16)));
		}

		static uint32_t PixelAt(const Bus& bus, int x, int y)
		{
			return bus.Video.GetDisplay().pixels[y * Display::Width + x];
		}

		TEST_METHOD(Ppu_AffineBackgroundIdentityDrawsTheMapAndWrapsWithBit13)
		{
			Bus bus;
			SetUpAffineBackground(bus);
			SetAffineMapEntry(bus, 128, 0, 0, 1);
			SetAffineMapEntry(bus, 128, 1, 0, 2);
			SetAffineMapEntry(bus, 128, 15, 15, 2);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			for (int y = 0; y < 8; ++y)
			{
				for (int x = 0; x < 8; ++x) Assert::AreEqual(Rgba(static_cast<uint16_t>(1 + x + y * 8)), PixelAt(bus, x, y));
			}
			Assert::AreEqual(Rgba(100), PixelAt(bus, 8, 0));
			Assert::AreEqual(Rgba(100), PixelAt(bus, 15, 7));
			Assert::AreEqual(Rgba(0), PixelAt(bus, 16, 0));
			Assert::AreEqual(Rgba(0), PixelAt(bus, 0, 8));
			Assert::AreEqual(Rgba(100), PixelAt(bus, 127, 127));
			// Past the 128 pixel map nothing draws.
			Assert::AreEqual(Rgba(0), PixelAt(bus, 128, 0));
			Assert::AreEqual(Rgba(0), PixelAt(bus, 0, 128));

			// With bit 13 the map repeats.
			bus.WriteHalfword(0x0400000C, 0x2104);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(1), PixelAt(bus, 128, 0));
			Assert::AreEqual(Rgba(1), PixelAt(bus, 0, 128));
			Assert::AreEqual(Rgba(64), PixelAt(bus, 135, 135));
			Assert::AreEqual(Rgba(0), PixelAt(bus, 239, 0));
		}

		TEST_METHOD(Ppu_AffineBackgroundScalesMirrorsAndRotatesWithPaAndPc)
		{
			Bus bus;
			SetUpAffineBackground(bus);
			SetAffineMapEntry(bus, 128, 0, 0, 1);
			SetAffineMapEntry(bus, 128, 1, 0, 2);

			// PA 0.5: each map pixel covers two screen pixels.
			bus.WriteHalfword(0x04000020, 0x80);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(1), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(1), PixelAt(bus, 1, 0));
			Assert::AreEqual(Rgba(2), PixelAt(bus, 2, 0));
			Assert::AreEqual(Rgba(8), PixelAt(bus, 15, 0));
			Assert::AreEqual(Rgba(100), PixelAt(bus, 16, 0));
			Assert::AreEqual(Rgba(100), PixelAt(bus, 31, 0));
			Assert::AreEqual(Rgba(0), PixelAt(bus, 32, 0));

			// PA -1 from X 7 mirrors the tile, and the map's left edge ends it.
			bus.WriteHalfword(0x04000020, 0xFF00);
			WriteReferencePoint(bus, 0x04000028, 7 << 8);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(8), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(1), PixelAt(bus, 7, 0));
			Assert::AreEqual(Rgba(0), PixelAt(bus, 8, 0));

			// PA 0 and PC 1: each line runs down the map's first column.
			bus.WriteHalfword(0x04000020, 0);
			bus.WriteHalfword(0x04000024, 0x100);
			WriteReferencePoint(bus, 0x04000028, 0);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(1), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(9), PixelAt(bus, 1, 0));
			Assert::AreEqual(Rgba(57), PixelAt(bus, 7, 0));
			Assert::AreEqual(Rgba(0), PixelAt(bus, 8, 0));
			Assert::AreEqual(Rgba(9), PixelAt(bus, 0, 1));
			Assert::AreEqual(Rgba(57), PixelAt(bus, 6, 1));
		}

		TEST_METHOD(Ppu_AffineReferencePointsAdvanceByPbAndPdEachLine)
		{
			Bus bus;
			SetUpAffineBackground(bus);
			SetAffineMapEntry(bus, 128, 0, 0, 1);

			// PD 2: each line skips a map row.
			bus.WriteHalfword(0x04000026, 0x200);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(1), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(17), PixelAt(bus, 0, 1));
			Assert::AreEqual(Rgba(49), PixelAt(bus, 0, 3));
			Assert::AreEqual(Rgba(0), PixelAt(bus, 0, 4));

			// PB 1 and PD 0: each line starts a pixel further right on row 0.
			bus.WriteHalfword(0x04000022, 0x100);
			bus.WriteHalfword(0x04000026, 0);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(1), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(6), PixelAt(bus, 0, 5));
			Assert::AreEqual(Rgba(8), PixelAt(bus, 2, 5));
			Assert::AreEqual(Rgba(0), PixelAt(bus, 3, 5));
		}

		TEST_METHOD(Ppu_AffineReferencePointsReloadWhenWrittenAndAtVBlank)
		{
			Bus bus;
			SetUpAffineBackground(bus);
			SetAffineMapEntry(bus, 128, 0, 0, 1);
			SetAffineMapEntry(bus, 128, 0, 1, 2);

			// Lines 0 to 3 are drawn by the HBlank of line 3. Writing Y then
			// moves line 4 to map row 8.
			const unsigned toLine3HBlank = 3 * Ppu::CyclesPerLine + Ppu::HBlankStart;
			bus.Video.Tick(toLine3HBlank);
			WriteReferencePoint(bus, 0x0400002C, 8 << 8);
			bus.Video.Tick(Ppu::CyclesPerFrame - toLine3HBlank);
			Assert::AreEqual(Rgba(25), PixelAt(bus, 0, 3));
			Assert::AreEqual(Rgba(100), PixelAt(bus, 0, 4));
			Assert::AreEqual(Rgba(100), PixelAt(bus, 0, 11));
			Assert::AreEqual(Rgba(0), PixelAt(bus, 0, 12));

			// VBlank reloads Y, so the next frame starts at row 8.
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(100), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(100), PixelAt(bus, 0, 7));
			Assert::AreEqual(Rgba(0), PixelAt(bus, 0, 8));
		}

		TEST_METHOD(Ppu_AffineReferencePointsAreSigned28BitValues)
		{
			Bus bus;
			SetUpAffineBackground(bus);
			SetAffineMapEntry(bus, 128, 0, 0, 1);

			// -8.0 with bit 27 set; bits 28 to 31 are ignored.
			WriteReferencePoint(bus, 0x04000028, 0xFFFFF800);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(0), PixelAt(bus, 7, 0));
			Assert::AreEqual(Rgba(1), PixelAt(bus, 8, 0));
			Assert::AreEqual(Rgba(8), PixelAt(bus, 15, 0));

			// With bit 27 clear the same low bits are far past the map.
			WriteReferencePoint(bus, 0x04000028, 0xF7FFF800);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(0), PixelAt(bus, 8, 0));
		}

		TEST_METHOD(Ppu_AffineMapSizesSetTilesPerRowAndWhereTheyWrap)
		{
			// 256 pixel map: 32 tiles to a row.
			Bus bus;
			SetUpAffineBackground(bus, 0x4104);
			SetAffineMapEntry(bus, 256, 16, 0, 2);
			SetAffineMapEntry(bus, 256, 0, 1, 1);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(0), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(100), PixelAt(bus, 128, 0));
			Assert::AreEqual(Rgba(1), PixelAt(bus, 0, 8));

			// 1024 pixel map at 0x8000, repeating: 128 tiles to a row.
			bus.Reset();
			SetUpAffineBackground(bus, 0xF004);
			bus.Video.Vram[0x8000 + 127] = 2;
			bus.Video.Vram[0x8000 + 128] = 1;
			WriteReferencePoint(bus, 0x04000028, 1016 << 8);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(100), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(100), PixelAt(bus, 7, 0));
			Assert::AreEqual(Rgba(0), PixelAt(bus, 8, 0));
			Assert::AreEqual(Rgba(1), PixelAt(bus, 8, 8));
		}

		TEST_METHOD(Ppu_Mode2DrawsOnlyBg2AndBg3ByPriority)
		{
			Bus bus;
			SetUpAffineBackground(bus, 0x0105); // BG2 at priority 1
			bus.WriteHalfword(0x04000000, 0xF02);
			// BG3 at priority 0 with its map at 0x1000.
			bus.WriteHalfword(0x0400000E, 0x0204);
			bus.Video.Vram[0x1000] = 2;
			// BG0 would draw tile 1 at priority 0 as a text background.
			bus.WriteHalfword(0x04000008, 0x0384);
			bus.Video.Vram[0x1800] = 1;
			SetAffineMapEntry(bus, 128, 0, 0, 1);
			SetAffineMapEntry(bus, 128, 1, 0, 1);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(100), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(1), PixelAt(bus, 8, 0));

			// At the same priority BG2 is in front of BG3.
			bus.WriteHalfword(0x0400000E, 0x0205);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(1), PixelAt(bus, 0, 0));
		}

		TEST_METHOD(Ppu_Mode1DrawsTextBg0AndBg1WithAffineBg2)
		{
			Bus bus;
			SetUpAffineBackground(bus, 0x0105); // BG2 at priority 1
			bus.WriteHalfword(0x04000000, 0xF01);
			// Text BG0 at priority 0 with tile 2 in its first map entry.
			bus.WriteHalfword(0x04000008, 0x0384);
			bus.Video.Vram[0x1800] = 2;
			// Text BG1 at priority 2 with tile 1 in its second and third entries.
			bus.WriteHalfword(0x0400000A, 0x0486);
			bus.Video.Vram[0x2002] = 1;
			bus.Video.Vram[0x2004] = 1;
			// BG3 would draw tile 2 in its fourth entry at priority 0.
			bus.WriteHalfword(0x0400000E, 0x0584);
			bus.Video.Vram[0x2806] = 2;
			// BG2's byte map: as a text map its second entry would be empty.
			SetAffineMapEntry(bus, 128, 0, 0, 1);
			SetAffineMapEntry(bus, 128, 1, 0, 2);
			bus.Video.Tick(Ppu::CyclesPerFrame);

			// BG0 in front of BG2, BG2 in front of BG1, then BG1 alone.
			Assert::AreEqual(Rgba(100), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(100), PixelAt(bus, 8, 0));
			Assert::AreEqual(Rgba(1), PixelAt(bus, 16, 0));
			Assert::AreEqual(Rgba(2), PixelAt(bus, 17, 0));
			Assert::AreEqual(Rgba(0), PixelAt(bus, 24, 0));

			// BG2 follows its transform: PA 0.5 stretches tile 1 over 16 pixels.
			bus.WriteHalfword(0x04000008, 0);
			bus.WriteHalfword(0x04000020, 0x80);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(1), PixelAt(bus, 1, 0));
			Assert::AreEqual(Rgba(8), PixelAt(bus, 15, 0));
		}

		TEST_METHOD(Bus_DisplayAndBackgroundRegistersAcceptWordWrites)
		{
			Bus bus;
			Assert::IsTrue(bus.WriteWord(0x04000000, 0x00010403));
			Assert::AreEqual(0x0403u, uint32_t(bus.Video.Control));
			Assert::AreEqual(0x00010403u, bus.ReadWord(0x04000000).value());

			// Bit 13 of BG0CNT and BG1CNT is unused.
			Assert::IsTrue(bus.WriteWord(0x04000008, 0xFFFFFFFF));
			Assert::IsTrue(bus.WriteWord(0x0400000C, 0xFFFFFFFF));
			Assert::AreEqual(0xDFFFDFFFu, bus.ReadWord(0x04000008).value());
			Assert::AreEqual(0xFFFFFFFFu, bus.ReadWord(0x0400000C).value());
			Assert::AreEqual(uint8_t(0xDF), bus.ReadByte(0x04000009).value());

			// Scroll offsets keep 9 bits and read as the open bus.
			Assert::IsTrue(bus.WriteWord(0x04000014, 0x02340123));
			Assert::IsTrue(bus.WriteHalfword(0x0400001E, 0xFFFF));
			Assert::AreEqual(0x123u, uint32_t(bus.Video.HorizontalOffset[1]));
			Assert::AreEqual(0x034u, uint32_t(bus.Video.VerticalOffset[1]));
			Assert::AreEqual(0x1FFu, uint32_t(bus.Video.VerticalOffset[3]));
			Assert::IsTrue(bus.WriteWord(0x03000008, 0xDEADBEEF));
			bus.BeginInstruction(0x03000000, 4);
			Assert::AreEqual(0xDEADBEEFu, bus.ReadWord(0x04000014).value());
			Assert::AreEqual(0xBEEFu, uint32_t(bus.ReadHalfword(0x04000010).value()));

			bus.Reset();
			Assert::AreEqual(0u, bus.ReadWord(0x04000000).value());
			Assert::AreEqual(0u, bus.ReadWord(0x0400000C).value());
			Assert::AreEqual(0u, uint32_t(bus.Video.VerticalOffset[3]));
		}

		TEST_METHOD(HelloGba_DisplaysHelloWorld)
		{
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(PpuRomPath("hello")));
			VerifyResultFrame(emulator, "Hello world!", HelloResult);
		}

		TEST_METHOD(BiosGba_PassesStartupOpenBusCheck1)
		{
			VerifyBiosChecksBefore(0x124, L"startup open bus");
		}

		TEST_METHOD(Bus_BiosReadsOutsideTheBiosSeeItsLastPrefetchedWord)
		{
			Bus bus;
			// After startup the BIOS last prefetched the word at DC + 8.
			Assert::AreEqual(0xE129F000u, bus.ReadWord(0x00000000).value());
			Assert::AreEqual(0xE129F000u, bus.ReadWord(0x00003FFC).value());
			Assert::AreEqual(0xF000u, uint32_t(bus.ReadHalfword(0x00000100).value()));
			Assert::AreEqual(uint8_t(0xE1), bus.ReadByte(0x00000003).value());
			Assert::AreEqual(0x00E129F0u, bus.ReadArmData(0x00000001, false, RomBase).value());
			Assert::AreEqual(0xF0u, bus.ReadArmData(0x00000001, true, RomBase).value());
			// While the BIOS runs it reads its own words, and the latch follows
			// the word two instructions ahead.
			bus.BeginInstruction(BiosStartupExit - 8, 4);
			Assert::AreEqual(0u, bus.ReadWord(0x00000000).value());
			Assert::AreEqual(0xE129F000u, bus.ReadWord(BiosStartupExit + 8).value());
			bus.BeginInstruction(0x00000000, 4);
			bus.BeginInstruction(RomBase, 4);
			Assert::AreEqual(0u, bus.ReadWord(BiosStartupExit + 8).value());
			// Fetches always see the BIOS. Reset restores the startup latch.
			Assert::AreEqual(0xE129F000u, bus.Fetch(BiosStartupExit + 8, false).value());
			Assert::AreEqual(0xE129u, bus.Fetch(BiosStartupExit + 10, true).value());
			bus.Reset();
			Assert::AreEqual(0xE129F000u, bus.ReadWord(0x00000000).value());
		}

		TEST_METHOD(BiosGba_PassesSwiOpenBusCheck2)
		{
			VerifyBiosChecksBefore(0x154, L"SWI open bus");
		}

		TEST_METHOD(Execute_CpuSetAndCpuFastSetCopyAndFill)
		{
			Bus bus;
			Cpu cpu;
			cpu.ProgramCounter = RomBase;
			for (uint32_t i = 0; i < 9; ++i)
			{
				Assert::IsTrue(bus.WriteWord(0x02000000 + i * 4, 0x01010101 * (i + 1)));
			}

			// CpuSet: 3 halfwords, from an odd source, which stores each halfword's high byte.
			cpu.Registers[0] = 0x02000001;
			cpu.Registers[1] = 0x03000000;
			cpu.Registers[2] = 3;
			Assert::IsTrue(cpu.Execute(bus, 0xEF0B0000));
			Assert::AreEqual(0x00010001u, bus.ReadWord(0x03000000).value());
			Assert::AreEqual(0x0002u, uint32_t(bus.ReadHalfword(0x03000004).value()));
			Assert::AreEqual(RomBase + 4, cpu.ProgramCounter);

			// CpuSet: fill 2 words from a misaligned source and destination.
			cpu.Registers[0] = 0x02000006;
			cpu.Registers[1] = 0x03000013;
			cpu.Registers[2] = (1u << 26) | (1u << 24) | 2;
			Assert::IsTrue(cpu.Execute(bus, 0xEF0B0000));
			Assert::AreEqual(0x02020202u, bus.ReadWord(0x03000010).value());
			Assert::AreEqual(0x02020202u, bus.ReadWord(0x03000014).value());
			Assert::AreEqual(0u, bus.ReadWord(0x03000018).value());

			// CpuFastSet rounds 1 word up to a block of 8.
			cpu.Registers[0] = 0x02000000;
			cpu.Registers[1] = 0x03000100;
			cpu.Registers[2] = 1;
			Assert::IsTrue(cpu.Execute(bus, 0xEF0C0000));
			Assert::AreEqual(0x08080808u, bus.ReadWord(0x0300011C).value());
			Assert::AreEqual(0u, bus.ReadWord(0x03000120).value());

			// Neither copies from the BIOS.
			cpu.Registers[0] = 0;
			cpu.Registers[1] = 0x03000200;
			cpu.Registers[2] = 8;
			Assert::IsTrue(cpu.Execute(bus, 0xEF0C0000));
			Assert::IsTrue(cpu.Execute(bus, 0xEF0B0000));
			Assert::AreEqual(0u, bus.ReadWord(0x03000200).value());
		}

		TEST_METHOD(Execute_ArcTanAndArcTan2FollowTheBiosPolynomial)
		{
			Bus bus;
			Cpu cpu;
			cpu.ProgramCounter = RomBase;
			// tan = 1.0 is an eighth of a turn. R1 and R3 keep -tan^2 and the polynomial.
			cpu.Registers[0] = 0x4000;
			Assert::IsTrue(cpu.Execute(bus, 0xEF090000)); // SWI 09h (ArcTan)
			Assert::AreEqual(0x2000u, cpu.Registers[0]);
			Assert::AreEqual(0xFFFFC000u, cpu.Registers[1]);
			Assert::AreEqual(0x8000u, cpu.Registers[3]);

			// ArcTan2 measures from the positive x axis, 0x10000 to the turn.
			cpu.Registers[0] = 0xFFFF8000; // x
			cpu.Registers[1] = 0x8000; // y
			Assert::IsTrue(cpu.Execute(bus, 0xEF0A0000)); // SWI 0Ah (ArcTan2)
			Assert::AreEqual(0x6000u, cpu.Registers[0]);
			Assert::AreEqual(0xFFFFC000u, cpu.Registers[1]);
			Assert::AreEqual(0x170u, cpu.Registers[3]);
			cpu.Registers[0] = 0x4000;
			cpu.Registers[1] = 0xFFFF0000;
			Assert::IsTrue(cpu.Execute(bus, 0xEF0A0000));
			Assert::AreEqual(0xC9FCu, cpu.Registers[0]);
			// On an axis it returns early, leaving R1.
			cpu.Registers[0] = 0xFFFFFFFF;
			cpu.Registers[1] = 0;
			Assert::IsTrue(cpu.Execute(bus, 0xEF0A0000));
			Assert::AreEqual(0x8000u, cpu.Registers[0]);
			Assert::AreEqual(0u, cpu.Registers[1]);
			Assert::AreEqual(RomBase + 16, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_SoftwareInterruptRunsDivAndSqrtInArmAndThumb)
		{
			Bus bus;
			Cpu cpu;
			cpu.ProgramCounter = RomBase;
			cpu.Registers[0] = 0xFFFFFFFF;
			Assert::IsTrue(cpu.Execute(bus, 0xEF080000)); // SWI 08h (Sqrt)
			Assert::AreEqual(0xFFFFu, cpu.Registers[0]);
			Assert::AreEqual(RomBase + 4, cpu.ProgramCounter);
			// Reads of the BIOS now see the word after its SWI return.
			Assert::AreEqual(0xE3A02004u, bus.ReadWord(0x00000000).value());
			cpu.Registers[0] = 24;
			Assert::IsTrue(cpu.Execute(bus, 0xEF080000));
			Assert::AreEqual(4u, cpu.Registers[0]);

			cpu.SetThumb(true);
			cpu.Registers[0] = static_cast<uint32_t>(-7);
			cpu.Registers[1] = 2;
			Assert::IsTrue(cpu.Execute(bus, 0xDF06)); // SWI 06h (Div)
			Assert::AreEqual(static_cast<uint32_t>(-3), cpu.Registers[0]);
			Assert::AreEqual(static_cast<uint32_t>(-1), cpu.Registers[1]);
			Assert::AreEqual(3u, cpu.Registers[3]);
			Assert::AreEqual(RomBase + 10, cpu.ProgramCounter);

			// The BIOS hangs dividing anything but 0 and +-1 by zero.
			cpu.Registers[0] = static_cast<uint32_t>(-1);
			cpu.Registers[1] = 0;
			Assert::IsTrue(cpu.Execute(bus, 0xDF06));
			Assert::AreEqual(0xFFFFFFFFu, cpu.Registers[0]);
			Assert::AreEqual(0xFFFFFFFFu, cpu.Registers[1]);
			Assert::AreEqual(1u, cpu.Registers[3]);
			cpu.Registers[0] = 2;
			cpu.Registers[1] = 0;
			Assert::IsFalse(cpu.Execute(bus, 0xDF06));
			// Other functions are unsupported.
			Assert::IsFalse(cpu.Execute(bus, 0xDF00));
			cpu.SetThumb(false);
			Assert::IsFalse(cpu.Execute(bus, 0xEF000000));
			Assert::AreEqual(RomBase + 12, cpu.ProgramCounter);
			cpu.SetFlag(CpuFlag::Zero, true);
			Assert::IsTrue(cpu.Execute(bus, 0x1F000000)); // SWINE is skipped
			Assert::AreEqual(RomBase + 16, cpu.ProgramCounter);
		}

		// Run a BIOS function from ARM code, as SWI with the function in bits 16-23.
		static void CallBios(Cpu& cpu, Bus& bus, uint8_t function)
		{
			const uint32_t pc = cpu.ProgramCounter;
			Assert::IsTrue(cpu.Execute(bus, 0xEF000000u | (uint32_t(function) << 16)));
			Assert::AreEqual(pc + 4, cpu.ProgramCounter);
		}

		static void WriteBytes(Bus& bus, uint32_t address, std::initializer_list<uint8_t> bytes)
		{
			for (const uint8_t byte : bytes) Assert::IsTrue(bus.WriteByte(address++, byte));
		}

		TEST_METHOD(Execute_RegisterRamResetClearsTheSelectedMemoryAndRegisters)
		{
			Bus bus;
			Cpu cpu;
			cpu.ProgramCounter = RomBase;
			for (const uint32_t address : { 0x02000000u, 0x03000000u, 0x03007E00u, 0x05000000u, 0x06000000u, 0x07000000u })
			{
				Assert::IsTrue(bus.WriteWord(address, 0x12345678));
			}
			Assert::IsTrue(bus.WriteHalfword(0x04000000, 0x0100));
			Assert::IsTrue(bus.WriteHalfword(0x04000008, 0x1234));
			Assert::IsTrue(bus.WriteHalfword(0x04000200, 1));
			Assert::IsTrue(bus.WriteHalfword(0x04000208, 1));
			Assert::IsTrue(bus.WriteHalfword(0x04000020, 0x55));
			Assert::IsTrue(bus.WriteHalfword(0x04000022, 0x1234));

			// EWRAM, palette and the registers other than sound and serial.
			cpu.Registers[0] = 0x85;
			CallBios(cpu, bus, 0x01);
			// BG2 and BG3 get the identity transform.
			Assert::IsTrue(std::ranges::equal(Ppu::AffineReset, bus.Video.Affine));
			Assert::AreEqual(0u, bus.ReadWord(0x02000000).value());
			Assert::AreEqual(0x12345678u, bus.ReadWord(0x03000000).value());
			Assert::AreEqual(0u, bus.ReadWord(0x05000000).value());
			Assert::AreEqual(0x12345678u, bus.ReadWord(0x06000000).value());
			Assert::AreEqual(0x12345678u, bus.ReadWord(0x07000000).value());
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000008).value()));
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000200).value()));
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000208).value()));
			// The screen is always left in forced blank.
			Assert::AreEqual(0x80u, uint32_t(bus.ReadHalfword(0x04000000).value()));

			// IWRAM keeps its top 512 bytes, which hold the stacks.
			cpu.Registers[0] = 0x1A;
			CallBios(cpu, bus, 0x01);
			Assert::AreEqual(0u, bus.ReadWord(0x03000000).value());
			Assert::AreEqual(0x12345678u, bus.ReadWord(0x03007E00).value());
			Assert::AreEqual(0u, bus.ReadWord(0x06000000).value());
			Assert::AreEqual(0u, bus.ReadWord(0x07000000).value());
		}

		TEST_METHOD(Execute_DecompressionUnpacksLz77RunLengthAndHuffmanData)
		{
			Bus bus;
			Cpu cpu;
			cpu.ProgramCounter = RomBase;
			const auto text = [&bus](uint32_t address, size_t length)
			{
				std::string result;
				for (size_t i = 0; i < length; ++i) result += static_cast<char>(bus.ReadByte(address + static_cast<uint32_t>(i)).value());
				return result;
			};

			// LZ77: "ABC", then 6 bytes from 3 back, then "D".
			Assert::IsTrue(bus.WriteWord(0x02000000, 0x00000A10));
			WriteBytes(bus, 0x02000004, { 0x10, 'A', 'B', 'C', 0x30, 0x02, 'D' });
			cpu.Registers[0] = 0x02000000;
			cpu.Registers[1] = 0x03000000;
			CallBios(cpu, bus, 0x11);
			Assert::AreEqual(std::string("ABCABCABCD"), text(0x03000000, 10));
			// The VRAM form stores halfwords, so it reaches OBJ VRAM, which ignores bytes.
			cpu.Registers[1] = 0x06010000;
			CallBios(cpu, bus, 0x12);
			Assert::AreEqual(std::string("ABCABCABCD"), text(0x06010000, 10));

			// Run length: 'x' four times, then the literals "abc".
			Assert::IsTrue(bus.WriteWord(0x02000020, 0x00000730));
			WriteBytes(bus, 0x02000024, { 0x81, 'x', 0x02, 'a', 'b', 'c' });
			cpu.Registers[0] = 0x02000020;
			cpu.Registers[1] = 0x03000020;
			CallBios(cpu, bus, 0x14);
			Assert::AreEqual(std::string("xxxxabc"), text(0x03000020, 7));
			cpu.Registers[1] = 0x06010020;
			CallBios(cpu, bus, 0x15);
			Assert::AreEqual(std::string("xxxxabc"), text(0x06010020, 7));

			// Huffman, 8-bit: a root whose children are the leaves 'P' (0)
			// and 'Q' (1), then the bits 0110 at the top of a word.
			Assert::IsTrue(bus.WriteWord(0x02000040, 0x00000428));
			WriteBytes(bus, 0x02000044, { 0x01, 0xC0, 'P', 'Q' });
			Assert::IsTrue(bus.WriteWord(0x02000048, 0x60000000));
			cpu.Registers[0] = 0x02000040;
			cpu.Registers[1] = 0x03000040;
			CallBios(cpu, bus, 0x13);
			Assert::AreEqual(std::string("PQQP"), text(0x03000040, 4));
		}

		TEST_METHOD(Execute_BitUnPackWidensUnitsAndAddsTheOffset)
		{
			Bus bus;
			Cpu cpu;
			cpu.ProgramCounter = RomBase;
			Assert::IsTrue(bus.WriteByte(0x02000000, 0xB1));
			// One source byte of 1-bit units to 4-bit units.
			Assert::IsTrue(bus.WriteHalfword(0x02000010, 1));
			WriteBytes(bus, 0x02000012, { 1, 4 });
			Assert::IsTrue(bus.WriteWord(0x02000014, 0));
			cpu.Registers[0] = 0x02000000;
			cpu.Registers[1] = 0x03000000;
			cpu.Registers[2] = 0x02000010;
			CallBios(cpu, bus, 0x10);
			Assert::AreEqual(0x10110001u, bus.ReadWord(0x03000000).value());

			// The offset goes on non-zero units, or on all of them with bit 31.
			Assert::IsTrue(bus.WriteWord(0x02000014, 2));
			CallBios(cpu, bus, 0x10);
			Assert::AreEqual(0x30330003u, bus.ReadWord(0x03000000).value());
			Assert::IsTrue(bus.WriteWord(0x02000014, 0x80000002));
			CallBios(cpu, bus, 0x10);
			Assert::AreEqual(0x32332223u, bus.ReadWord(0x03000000).value());
		}

		TEST_METHOD(Execute_AffineSetsScaleAndRotate)
		{
			Bus bus;
			Cpu cpu;
			cpu.ProgramCounter = RomBase;
			const auto half = [&bus](uint32_t address) { return static_cast<int16_t>(bus.ReadHalfword(address).value()); };

			// ObjAffineSet: scale 1 at angle 0, then scale 1 a quarter turn
			// round, into OAM's parameters 8 bytes apart.
			for (const auto [address, value] : { std::pair{ 0x02000000u, 0x100 }, { 0x02000002u, 0x100 }, { 0x02000004u, 0 },
				{ 0x02000008u, 0x100 }, { 0x0200000Au, 0x100 }, { 0x0200000Cu, 0x4000 } })
			{
				Assert::IsTrue(bus.WriteHalfword(address, static_cast<uint16_t>(value)));
			}
			cpu.Registers[0] = 0x02000000;
			cpu.Registers[1] = 0x07000006;
			cpu.Registers[2] = 2;
			cpu.Registers[3] = 8;
			CallBios(cpu, bus, 0x0F);
			Assert::AreEqual(int16_t(0x100), half(0x07000006));
			Assert::AreEqual(int16_t(0), half(0x0700000E));
			Assert::AreEqual(int16_t(0), half(0x07000016));
			Assert::AreEqual(int16_t(0x100), half(0x0700001E));
			Assert::AreEqual(int16_t(0), half(0x07000026));
			Assert::AreEqual(int16_t(-0x100), half(0x0700002E));
			Assert::AreEqual(int16_t(0x100), half(0x07000036));
			Assert::AreEqual(int16_t(0), half(0x0700003E));

			// BgAffineSet: texture point (64, 32) at screen (10, 20), scale 2.
			Assert::IsTrue(bus.WriteWord(0x02000020, 0x4000));
			Assert::IsTrue(bus.WriteWord(0x02000024, 0x2000));
			for (const auto [address, value] : { std::pair{ 0x02000028u, 10 }, { 0x0200002Au, 20 },
				{ 0x0200002Cu, 0x200 }, { 0x0200002Eu, 0x200 }, { 0x02000030u, 0 } })
			{
				Assert::IsTrue(bus.WriteHalfword(address, static_cast<uint16_t>(value)));
			}
			cpu.Registers[0] = 0x02000020;
			cpu.Registers[1] = 0x03000000;
			cpu.Registers[2] = 1;
			CallBios(cpu, bus, 0x0E);
			Assert::AreEqual(int16_t(0x200), half(0x03000000));
			Assert::AreEqual(int16_t(0), half(0x03000002));
			Assert::AreEqual(int16_t(0), half(0x03000004));
			Assert::AreEqual(int16_t(0x200), half(0x03000006));
			Assert::AreEqual(0x2C00u, bus.ReadWord(0x03000008).value());
			Assert::AreEqual(static_cast<uint32_t>(-0x800), bus.ReadWord(0x0300000C).value());
		}

		TEST_METHOD(Execute_SoundBiasCentresOrZeroesTheBiasLevel)
		{
			Bus bus;
			Cpu cpu;
			cpu.ProgramCounter = RomBase;
			Assert::IsTrue(bus.WriteHalfword(0x04000088, 0x4200));
			cpu.Registers[0] = 0;
			CallBios(cpu, bus, 0x19);
			Assert::AreEqual(0x4000u, uint32_t(bus.ReadHalfword(0x04000088).value()));
			cpu.Registers[0] = 1;
			CallBios(cpu, bus, 0x19);
			Assert::AreEqual(0x4200u, uint32_t(bus.ReadHalfword(0x04000088).value()));
		}

		TEST_METHOD(Execute_DivArmTakesTheDenominatorFirst)
		{
			Bus bus;
			Cpu cpu;
			cpu.ProgramCounter = RomBase;
			cpu.Registers[0] = 2;
			cpu.Registers[1] = static_cast<uint32_t>(-7);
			CallBios(cpu, bus, 0x07);
			Assert::AreEqual(static_cast<uint32_t>(-3), cpu.Registers[0]);
			Assert::AreEqual(static_cast<uint32_t>(-1), cpu.Registers[1]);
			Assert::AreEqual(3u, cpu.Registers[3]);
		}

		TEST_METHOD(Execute_MidiKey2FreqScalesTheFrequencyByTheKey)
		{
			Bus bus;
			Cpu cpu;
			cpu.ProgramCounter = RomBase;
			// A sound header, with the frequency for key 180 at offset 4.
			constexpr uint32_t Header = 0x03000000;
			Assert::IsTrue(bus.WriteWord(Header + 4, 13379 * 1024));
			const auto frequency = [&](uint32_t key, uint32_t fraction)
			{
				cpu.Registers[0] = Header;
				cpu.Registers[1] = key;
				cpu.Registers[2] = fraction;
				CallBios(cpu, bus, 0x1F);
				return cpu.Registers[0];
			};
			// An octave down halves it, so key 60 is 2^10 lower.
			Assert::AreEqual(13379u * 512, frequency(168, 0));
			Assert::AreEqual(13379u, frequency(60, 0));
			// Nine semitones up, then half a semitone more.
			Assert::AreEqual(22500u, frequency(69, 0));
			Assert::AreEqual(23169u, frequency(69, 128));
			// Keys past 178 play the highest pitch.
			Assert::AreEqual(12928333u, frequency(178, 255));
			Assert::AreEqual(12928333u, frequency(255, 0));
		}

		TEST_METHOD(BiosGba_PassesIrqOpenBusCheck3)
		{
			VerifyBiosChecksBefore(0x21C, L"IRQ open bus");
		}

		TEST_METHOD(BiosGba_DisplaysAllTestsPassed)
		{
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(BiosRomPath()));
			VerifyResultFrame(emulator, "All tests passed", BiosResult);
			Assert::AreEqual(0u, emulator.GetRegister(12));
		}

		TEST_METHOD(BiosGba_InvertingFinalConditionReportsFailure4)
		{
			std::ifstream file(BiosRomPath(), std::ios::binary);
			Assert::IsTrue(file.is_open());
			std::vector<uint8_t> rom(std::istreambuf_iterator<char>{file}, {});
			// Invert the BNE in check 4 to BEQ so the ROM reports it as failed.
			Assert::IsTrue(rom.at(0x23B) == 0x1A);
			rom[0x23B] = 0x0A;
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(rom));
			VerifyResultFrame(emulator, "Failed test 004", BiosResult);
			Assert::AreEqual(4u, emulator.GetRegister(12));
		}

		TEST_METHOD(Execute_IrqEntryBanksStateAndSubsReturnRestoresThumb)
		{
			Bus bus;
			Cpu cpu;
			cpu.SkipBios();
			cpu.ProgramCounter = RomBase + 0x102;
			cpu.SetThumb(true);
			cpu.SetFlag(CpuFlag::Carry, true);
			Assert::IsFalse(cpu.IrqDisabled());

			// IRQ mode in ARM state with IRQs off, on the stack the BIOS set up.
			cpu.EnterIrq();
			Assert::AreEqual(0x20000092u, cpu.GetCpsr());
			Assert::AreEqual(0x2000003Fu, cpu.GetSpsr());
			Assert::AreEqual(RomBase + 0x106, cpu.LinkRegister);
			Assert::AreEqual(0x03007FA0u, cpu.StackPointer);
			Assert::AreEqual(0x18u, cpu.ProgramCounter);
			Assert::IsTrue(cpu.IrqDisabled());

			cpu.ProgramCounter = 0x13C;
			Assert::IsTrue(cpu.Execute(bus, 0xE25EF004)); // SUBS PC, LR, #4
			Assert::AreEqual(0x2000003Fu, cpu.GetCpsr());
			Assert::AreEqual(RomBase + 0x102, cpu.ProgramCounter);
			Assert::AreEqual(0x03007F00u, cpu.StackPointer);
		}

		TEST_METHOD(Bus_InterruptPendingNeedsImeAndAnEnabledRequest)
		{
			Bus bus;
			Assert::IsTrue(bus.WriteHalfword(0x04000004, 8));
			bus.Tick(Display::Height * Ppu::CyclesPerLine);
			Assert::IsFalse(bus.InterruptPending());
			Assert::IsTrue(bus.WriteHalfword(0x04000200, 1));
			Assert::IsFalse(bus.InterruptPending());
			Assert::IsTrue(bus.WriteHalfword(0x04000208, 1));
			Assert::IsTrue(bus.InterruptPending());
			Assert::IsTrue(bus.WriteHalfword(0x04000202, 1));
			Assert::IsFalse(bus.InterruptPending());
		}

		TEST_METHOD(Bus_InterruptRegistersRequestVBlankAndAcknowledgeWithOnes)
		{
			Bus bus;
			Assert::IsTrue(bus.WriteHalfword(0x04000200, 0xFFFF));
			Assert::IsTrue(bus.WriteHalfword(0x04000208, 0xFFFF));
			Assert::AreEqual(0x3FFFu, uint32_t(bus.ReadHalfword(0x04000200).value()));
			Assert::AreEqual(1u, bus.ReadWord(0x04000208).value());

			// VBlank is requested at line 160 only while DISPSTAT enables it.
			bus.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000202).value()));
			Assert::IsTrue(bus.WriteHalfword(0x04000004, 8));
			bus.Tick(159 * Ppu::CyclesPerLine);
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000202).value()));
			bus.Tick(Ppu::CyclesPerLine);
			Assert::AreEqual(0x00013FFFu, bus.ReadWord(0x04000200).value());
			Assert::AreEqual(uint8_t(1), bus.ReadByte(0x04000202).value());

			// Writing a 1 to IF clears that request. A word write to IE also writes IF.
			Assert::IsTrue(bus.WriteHalfword(0x04000202, 0));
			Assert::AreEqual(1u, uint32_t(bus.ReadHalfword(0x04000202).value()));
			Assert::IsTrue(bus.WriteWord(0x04000200, 0x00010001));
			Assert::AreEqual(0x00000001u, bus.ReadWord(0x04000200).value());

			// VCOUNT ignores the upper half of a word write to DISPSTAT.
			Assert::IsTrue(bus.WriteWord(0x04000004, 0x00FF0008));
			Assert::AreEqual(160u, uint32_t(bus.ReadHalfword(0x04000006).value()));
			bus.Reset();
			Assert::AreEqual(0u, bus.ReadWord(0x04000200).value());
			Assert::AreEqual(0u, bus.ReadWord(0x04000208).value());
		}

		TEST_METHOD(Bus_SerialModeKeepsItsBitsAndKeyInputShowsNoKeysHeld)
		{
			Bus bus;
			// RCNT bits 9-13 are unused.
			Assert::IsTrue(bus.WriteHalfword(0x04000134, 0xFFFF));
			Assert::AreEqual(0xC1FFu, uint32_t(bus.ReadHalfword(0x04000134).value()));
			// KEYINPUT is read-only, and a clear bit means the key is held.
			Assert::IsTrue(bus.WriteHalfword(0x04000130, 0));
			Assert::AreEqual(0x03FFu, uint32_t(bus.ReadHalfword(0x04000130).value()));
			bus.Reset();
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000134).value()));
		}

		TEST_METHOD(Bus_UnusedIoIgnoresWritesAndReadsThePrefetchedOpcodes)
		{
			std::vector<uint8_t> rom(0x400);
			for (size_t i = 0; i < rom.size(); i += 2) rom[i] = static_cast<uint8_t>(i), rom[i + 1] = 0xA0;
			Bus bus;
			bus.LoadRom(rom);
			Assert::IsTrue(bus.WriteHalfword(0x04001000, 0xC0DE));
			Assert::IsTrue(bus.WriteByte(0x04FFF600, 0x41));
			Assert::IsTrue(bus.WriteWord(0x04000400, 0x12345678));

			// ARM sees the word two instructions ahead.
			bus.BeginInstruction(RomBase + 0x10, 4);
			Assert::AreEqual(0xA01AA018u, bus.ReadWord(0x04001000).value());
			// Thumb in ROM repeats the halfword two instructions ahead.
			bus.BeginInstruction(RomBase + 0x10, 2);
			Assert::AreEqual(0xA014A014u, bus.ReadWord(0x04000400).value());
			Assert::AreEqual(0xA014u, uint32_t(bus.ReadHalfword(0x04001000).value()));
			Assert::AreEqual(uint8_t(0xA0), bus.ReadByte(0x04001003).value());

			// Thumb in IWRAM fills the word from the aligned pair around it.
			for (uint32_t i = 0; i < 8; i += 2) Assert::IsTrue(bus.WriteHalfword(0x03000000 + i, static_cast<uint16_t>(0xB000 + i)));
			bus.BeginInstruction(0x03000000, 2);
			Assert::AreEqual(0xB006B004u, bus.ReadWord(0x04001000).value());
			bus.BeginInstruction(0x03000002, 2);
			Assert::AreEqual(0xB006B004u, bus.ReadWord(0x04001000).value());
		}

		TEST_METHOD(Execute_HaltAndIntrWaitStopTheCpuUntilAnInterrupt)
		{
			constexpr uint32_t BiosFlags = 0x03007FF8;
			Bus bus;
			Cpu cpu;
			cpu.ProgramCounter = RomBase;

			// Halt waits for IE & IF even with IME clear.
			Assert::IsTrue(cpu.Execute(bus, 0xEF020000)); // SWI 02h (Halt)
			Assert::AreEqual(RomBase + 4, cpu.ProgramCounter);
			Assert::IsTrue(bus.IsHalted());
			Assert::IsTrue(bus.WriteHalfword(0x04000004, 8));
			Assert::IsTrue(bus.WriteHalfword(0x04000200, 1));
			bus.Tick(Display::Height * Ppu::CyclesPerLine);
			Assert::IsFalse(bus.IsHalted());

			// IntrWait(0, mask) returns at once if the BIOS flags already hold a request.
			Assert::IsTrue(bus.WriteHalfword(BiosFlags, 5));
			cpu.Registers[0] = 0;
			cpu.Registers[1] = 4;
			Assert::IsTrue(cpu.Execute(bus, 0xEF040000)); // SWI 04h (IntrWait)
			Assert::AreEqual(RomBase + 8, cpu.ProgramCounter);
			Assert::AreEqual(1u, uint32_t(bus.ReadHalfword(BiosFlags).value()));
			Assert::AreEqual(1u, uint32_t(bus.ReadHalfword(0x04000208).value()));
			Assert::IsFalse(bus.IsHalted());

			// IntrWait(1, mask) discards old requests, then halts on the SWI.
			Assert::IsTrue(bus.WriteHalfword(BiosFlags, 4));
			cpu.Registers[0] = 1;
			Assert::IsTrue(cpu.Execute(bus, 0xEF040000));
			Assert::AreEqual(RomBase + 8, cpu.ProgramCounter);
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(BiosFlags).value()));
			Assert::IsTrue(bus.IsHalted());

			// Run again after an IRQ, it keeps the new request it was waiting for.
			Assert::IsTrue(bus.WriteHalfword(BiosFlags, 4));
			Assert::IsTrue(cpu.Execute(bus, 0xEF040000));
			Assert::AreEqual(RomBase + 12, cpu.ProgramCounter);
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(BiosFlags).value()));
			Assert::AreEqual(uint16_t(0), bus.IntrWaitMask);
		}

		TEST_METHOD(Tick_VBlankIntrWaitReturnsAfterTheVBlankIrq)
		{
			// Enable the VBlank IRQ, set an old request in the BIOS flags and
			// wait. The handler acknowledges IF, sets the BIOS flag and counts in R6.
			const uint32_t program[] = {
				0xE3A00301, // MOV R0, #0x04000000
				0xE3A01008, // MOV R1, #8
				0xE1C010B4, // STRH R1, [R0, #4] (DISPSTAT)
				0xE3A01001, // MOV R1, #1
				0xE2802C02, // ADD R2, R0, #0x200
				0xE1C210B0, // STRH R1, [R2] (IE)
				0xE3A03302, // MOV R3, #0x08000000
				0xE3833C02, // ORR R3, R3, #0x200
				0xE5003004, // STR R3, [R0, #-4] (handler at 0x03007FFC)
				0xE14010B8, // STRH R1, [R0, #-8] (BIOS flags)
				0xEF050000, // SWI 05h (VBlankIntrWait)
				0xE2877001, // ADD R7, R7, #1
				0xEAFFFFFE, // B .
			};
			const uint32_t handler[] = {
				0xE3A00301, // MOV R0, #0x04000000
				0xE3A01001, // MOV R1, #1
				0xE2802C02, // ADD R2, R0, #0x200
				0xE1C210B2, // STRH R1, [R2, #2] (IF)
				0xE14010B8, // STRH R1, [R0, #-8] (BIOS flags)
				0xE2866001, // ADD R6, R6, #1
				0xE12FFF1E, // BX LR
			};
			std::vector<uint8_t> rom(0x400);
			const auto place = [&rom](uint32_t offset, std::initializer_list<uint32_t> words)
			{
				for (uint32_t word : words)
				{
					std::memcpy(&rom[offset], &word, 4);
					offset += 4;
				}
			};
			place(0, { 0xEA00002E }); // B 0xC0
			for (size_t i = 0; i < std::size(program); ++i) place(0xC0 + 4 * static_cast<uint32_t>(i), { program[i] });
			for (size_t i = 0; i < std::size(handler); ++i) place(0x200 + 4 * static_cast<uint32_t>(i), { handler[i] });

			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(rom));
			const uint32_t loop = RomBase + 0xC0 + 4 * (static_cast<uint32_t>(std::size(program)) - 1);
			for (int steps = 0; steps < 100000 && emulator.GetPC() != loop; ++steps)
			{
				Assert::IsTrue(emulator.Tick().has_value());
			}
			Assert::AreEqual(loop, emulator.GetPC());
			Assert::AreEqual(1u, emulator.GetRegister(6));
			Assert::AreEqual(1u, emulator.GetRegister(7));
			Assert::AreEqual(160u, uint32_t(emulator.ReadHalfword(0x04000006).value()));
			Assert::AreEqual(0x1Fu, emulator.GetCpsr() & 0x1F);
		}

		TEST_METHOD(Bus_VramByteStoresSkipObjectTilesForTheDisplayMode)
		{
			Bus bus;
			// Tiled modes: BG data ends at 0x10000.
			Assert::IsTrue(bus.WriteByte(0x0600FFFF, 0x12));
			Assert::AreEqual(0x1212u, uint32_t(bus.ReadHalfword(0x0600FFFE).value()));
			Assert::IsTrue(bus.WriteByte(0x06010000, 0x34));
			Assert::AreEqual(0u, bus.ReadWord(0x06010000).value());
			// Bitmap modes: BG data ends at 0x14000, including its mirror above 0x18000.
			Assert::IsTrue(bus.WriteHalfword(0x04000000, 3));
			Assert::IsTrue(bus.WriteByte(0x06018001, 0x56));
			Assert::AreEqual(0x5656u, uint32_t(bus.ReadHalfword(0x06010000).value()));
			Assert::IsTrue(bus.WriteByte(0x06014000, 0x78));
			Assert::AreEqual(0u, bus.ReadWord(0x06014000).value());
		}

		// BG0 drawn in one colour over a backdrop of another, with DISPCNT
		// written at exact cycles, to see which lines BG0 shows on.
		struct BackgroundToggles
		{
			Bus bus;
			uint32_t position = 0;

			BackgroundToggles()
			{
				bus.WriteHalfword(0x05000000, 0x7C00);
				bus.WriteHalfword(0x05000002, 0x001F);
				// BG0: 4bpp tiles at 0, map at 0x800, every entry tile 1 in colour 1.
				bus.WriteHalfword(0x04000008, 0x0100);
				for (uint32_t i = 0; i < 32; i += 4) bus.WriteWord(0x06000020 + i, 0x11111111);
				for (uint32_t i = 0; i < 0x800; i += 2) bus.WriteHalfword(0x06000800 + i, 1);
			}

			// Run to a cycle of a line, counted from the first frame's line 0
			// (line 228 is the next frame's line 0), and write DISPCNT there.
			void Write(unsigned line, unsigned cycle, uint16_t control)
			{
				RunTo(line * Ppu::CyclesPerLine + cycle);
				Assert::IsTrue(bus.WriteHalfword(0x04000000, control));
			}

			// Draw the rest of the frame starting at the given line, and list
			// the lines BG0 shows on.
			std::vector<int> ShownLines(unsigned frameStart = 0)
			{
				RunTo((frameStart + Display::Height) * Ppu::CyclesPerLine);
				std::vector<int> lines;
				for (int y = 0; y < Display::Height; ++y)
				{
					if (PixelAt(bus, 0, y) == Rgba(0x001F)) lines.push_back(y);
				}
				return lines;
			}

			void RunTo(uint32_t target)
			{
				Assert::IsTrue(target >= position);
				bus.Video.Tick(target - position);
				position = target;
			}
		};

		// The lines in the given inclusive ranges.
		static std::vector<int> Lines(std::initializer_list<std::pair<int, int>> ranges)
		{
			std::vector<int> lines;
			for (auto [first, last] : ranges)
			{
				for (int y = first; y <= last; ++y) lines.push_back(y);
			}
			return lines;
		}

		static void AssertLines(const std::vector<int>& expected, const std::vector<int>& actual)
		{
			const auto text = [](const std::vector<int>& lines)
			{
				std::wstring result;
				for (int y : lines) result += std::to_wstring(y) + L" ";
				return result;
			};
			Assert::AreEqual(text(expected), text(actual));
		}

		TEST_METHOD(Ppu_BackgroundTurnedOnShowsFromThreeLinesAfterTheWrite)
		{
			// Written in HBlank, after line 10 is drawn: lines 11 and 12 wait.
			BackgroundToggles hblank;
			hblank.Write(10, Ppu::HBlankStart + 10, 0x100);
			AssertLines(Lines({ { 13, 159 } }), hblank.ShownLines());

			// Written in line 11 before it is drawn: lines 11 to 13 wait.
			BackgroundToggles line;
			line.Write(11, 20, 0x100);
			AssertLines(Lines({ { 14, 159 } }), line.ShownLines());
		}

		TEST_METHOD(Ppu_BackgroundTurnedOnBeforeTheFrameShowsAtOnce)
		{
			// Before line 0 is drawn.
			BackgroundToggles start;
			start.Write(0, 20, 0x100);
			AssertLines(Lines({ { 0, 159 } }), start.ShownLines());

			// Turned on late in the frame: the rest of it waits, the next
			// frame shows it from the top.
			BackgroundToggles late;
			late.Write(150, 20, 0x100);
			AssertLines(Lines({ { 153, 159 } }), late.ShownLines());
			AssertLines(Lines({ { 0, 159 } }), late.ShownLines(228));

			// Turned on in VBlank.
			BackgroundToggles vblank;
			vblank.Write(200, 20, 0x100);
			AssertLines(Lines({ { 0, 159 } }), vblank.ShownLines(228));
		}

		TEST_METHOD(Ppu_BackgroundTurnedOffIsGoneFromTheNextLineDrawn)
		{
			BackgroundToggles hblank;
			hblank.Write(0, 0, 0x100);
			hblank.Write(20, Ppu::HBlankStart + 10, 0);
			AssertLines(Lines({ { 0, 20 } }), hblank.ShownLines());

			BackgroundToggles line;
			line.Write(0, 0, 0x100);
			line.Write(21, 20, 0);
			AssertLines(Lines({ { 0, 20 } }), line.ShownLines());
		}

		TEST_METHOD(Ppu_BackgroundTurnedBackOnSoonAfterShowsOnTheLineItIsWrittenIn)
		{
			// As the mGBA suite's Layer toggle 2 test shows on hardware: off
			// in line 63's HBlank, back on at the start of line 65. Line 65
			// shows, then the usual delay hides 66 and 67.
			BackgroundToggles soon;
			soon.Write(0, 0, 0x100);
			soon.Write(63, Ppu::HBlankStart + 10, 0);
			soon.Write(65, 20, 0x100);
			AssertLines(Lines({ { 0, 63 }, { 65, 65 }, { 68, 159 } }), soon.ShownLines());

			// Three lines later, as for 71 and 74 in the same test, it doesn't.
			BackgroundToggles later;
			later.Write(0, 0, 0x100);
			later.Write(71, Ppu::HBlankStart + 10, 0);
			later.Write(74, 20, 0x100);
			AssertLines(Lines({ { 0, 71 }, { 77, 159 } }), later.ShownLines());

			// Back on in HBlank, after the next line is drawn, it doesn't either.
			BackgroundToggles hblank;
			hblank.Write(0, 0, 0x100);
			hblank.Write(7, Ppu::HBlankStart + 10, 0);
			hblank.Write(9, Ppu::HBlankStart + 10, 0x100);
			AssertLines(Lines({ { 0, 7 }, { 12, 159 } }), hblank.ShownLines());

			// Turned off while still waiting to show, it doesn't.
			BackgroundToggles waiting;
			waiting.Write(10, Ppu::HBlankStart + 10, 0x100);
			waiting.Write(11, Ppu::HBlankStart + 10, 0);
			waiting.Write(12, 20, 0x100);
			AssertLines(Lines({ { 15, 159 } }), waiting.ShownLines());
		}

		TEST_METHOD(Ppu_BackgroundEnableDelayAppliesToBitmapModes)
		{
			BackgroundToggles toggles;
			auto& bus = toggles.bus;
			for (uint32_t i = 0; i < Display::Width * Display::Height * 2; i += 2) bus.WriteHalfword(0x06000000 + i, 0x001F);
			toggles.Write(10, Ppu::HBlankStart + 10, 0x403);
			AssertLines(Lines({ { 13, 159 } }), toggles.ShownLines());
		}

		TEST_METHOD(Ppu_BackgroundEnableDelaySurvivesASaveState)
		{
			BackgroundToggles original;
			original.Write(0, 0, 0x100);
			original.Write(63, Ppu::HBlankStart + 10, 0);
			original.Write(65, 20, 0x100);

			std::stringstream stream;
			State::Writer writer(stream);
			original.bus.Video.SaveState(writer);
			BackgroundToggles copy;
			State::Reader reader(stream);
			copy.bus.Video.LoadState(reader);
			copy.position = original.position;
			AssertLines(original.ShownLines(), copy.ShownLines());
		}

		TEST_METHOD(Ppu_StatusAndVCountFollowScanlines)
		{
			Bus bus;
			bus.Video.Tick(159 * Ppu::CyclesPerLine);
			Assert::AreEqual(159u << 16, bus.ReadWord(0x04000004).value());
			bus.Video.Tick(Ppu::CyclesPerLine);
			Assert::AreEqual((160u << 16) | 1u, bus.ReadWord(0x04000004).value());
			bus.Video.Tick(67 * Ppu::CyclesPerLine);
			Assert::AreEqual(227u << 16, bus.ReadWord(0x04000004).value());
			bus.Video.Tick(Ppu::CyclesPerLine);
			Assert::AreEqual(4u, bus.ReadWord(0x04000004).value());
		}

		TEST_METHOD(Ppu_Mode4UsesPaletteAndSelectedPage)
		{
			Bus bus;
			bus.WriteHalfword(0x04000000, 0x404);
			bus.WriteWord(0x05000000, 0x001F7C00);
			bus.WriteHalfword(0x06000000, 0x0001);
			bus.WriteByte(0x0600A000, 1);
			bus.Video.Tick(Ppu::CyclesPerLine);
			const auto& pixels = bus.Video.GetDisplay().pixels;
			Assert::AreEqual(0xFF0000FFu, pixels[0]);
			Assert::AreEqual(0xFFFF0000u, pixels[1]);
			bus.WriteHalfword(0x04000000, 0x414);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(0xFF0000FFu, pixels[1]);
			bus.Reset();
			Assert::AreEqual(0u, bus.ReadWord(0x0600A000).value());
		}

		TEST_METHOD(Ppu_Mode4FollowsTheBg2TransformAndClipsToTheBitmap)
		{
			Bus bus;
			bus.WriteHalfword(0x04000000, 0x404);
			for (unsigned n = 0; n < 256; ++n) bus.Video.Palette[n] = static_cast<uint16_t>(n);
			const auto setPixel = [&](uint32_t page, int x, int y, uint8_t index) { bus.Video.Vram[page + y * Display::Width + x] = index; };
			setPixel(0, 0, 0, 1);
			setPixel(0, 1, 0, 2);
			setPixel(0, 239, 0, 3);
			setPixel(0, 0, 159, 4);
			setPixel(0, 10, 5, 5);
			setPixel(0, 0, 1, 6);
			// Just past the bitmap, before the second page.
			bus.Video.Vram[160 * Display::Width] = 7;
			setPixel(0xA000, 10, 5, 8);

			// PA -1 from X 239 mirrors each line.
			bus.WriteHalfword(0x04000020, 0xFF00);
			WriteReferencePoint(bus, 0x04000028, 239 << 8);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(3), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(2), PixelAt(bus, 238, 0));
			Assert::AreEqual(Rgba(1), PixelAt(bus, 239, 0));

			// PD -1 from Y 159 flips the picture upside down.
			bus.WriteHalfword(0x04000020, 0x100);
			bus.WriteHalfword(0x04000026, 0xFF00);
			WriteReferencePoint(bus, 0x04000028, 0);
			WriteReferencePoint(bus, 0x0400002C, 159 << 8);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(4), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(1), PixelAt(bus, 0, 159));

			// Pixels past the right and bottom edges are transparent, even
			// with BG2CNT bit 13 set, rather than reading the next row.
			bus.WriteHalfword(0x0400000C, 0x2000);
			bus.WriteHalfword(0x04000026, 0x100);
			WriteReferencePoint(bus, 0x04000028, 1 << 8);
			WriteReferencePoint(bus, 0x0400002C, 0);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(2), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(0), PixelAt(bus, 239, 0));
			WriteReferencePoint(bus, 0x04000028, 0);
			WriteReferencePoint(bus, 0x0400002C, 1 << 8);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(6), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(0), PixelAt(bus, 0, 159));

			// The reference point moves both pages.
			WriteReferencePoint(bus, 0x04000028, 10 << 8);
			WriteReferencePoint(bus, 0x0400002C, 5 << 8);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(5), PixelAt(bus, 0, 0));
			bus.WriteHalfword(0x04000000, 0x414);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(8), PixelAt(bus, 0, 0));
		}

		TEST_METHOD(Ppu_Mode3DrawsEveryColourWithBit15Ignored)
		{
			Bus bus;
			bus.WriteHalfword(0x05000000, 0x03E0);
			bus.WriteHalfword(0x06000000, 0xFC00);
			bus.WriteHalfword(0x06000002, 0x0000);
			bus.WriteHalfword(0x06000004, 0x001F);
			// The last pixel sits past the 64 KB of tiled BG data.
			bus.WriteHalfword(0x06012BFE, 0x7FFF);
			bus.WriteHalfword(0x04000000, 0x403);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(0x7C00), PixelAt(bus, 0, 0));
			// Black is a colour, not transparent, so the backdrop doesn't show.
			Assert::AreEqual(Rgba(0x0000), PixelAt(bus, 1, 0));
			Assert::AreEqual(Rgba(0x001F), PixelAt(bus, 2, 0));
			Assert::AreEqual(Rgba(0x7FFF), PixelAt(bus, 239, 159));

			// Mode 3 has one page, so the page select bit changes nothing.
			bus.WriteHalfword(0x0600A000, 0x001F);
			bus.WriteHalfword(0x04000000, 0x413);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(0x7C00), PixelAt(bus, 0, 0));

			// With BG2 off only the backdrop shows.
			bus.WriteHalfword(0x04000000, 0x003);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(0x03E0), PixelAt(bus, 0, 0));
		}

		TEST_METHOD(Ppu_Mode3FollowsTheBg2TransformAndClipsToTheBitmap)
		{
			Bus bus;
			bus.WriteHalfword(0x05000000, 0x03E0);
			bus.WriteHalfword(0x04000000, 0x403);
			const auto setPixel = [&](int x, int y, uint16_t colour) { bus.WriteHalfword(0x06000000 + (y * Display::Width + x) * 2, colour); };
			setPixel(0, 0, 1);
			setPixel(1, 0, 2);
			setPixel(239, 0, 3);
			setPixel(0, 1, 4);
			setPixel(0, 159, 5);

			// PA -1 from X 239 mirrors each line.
			bus.WriteHalfword(0x04000020, 0xFF00);
			WriteReferencePoint(bus, 0x04000028, 239 << 8);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(3), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(2), PixelAt(bus, 238, 0));
			Assert::AreEqual(Rgba(1), PixelAt(bus, 239, 0));

			// Pixels past the right and bottom edges show the backdrop, even
			// with BG2CNT bit 13 set, rather than reading the next row.
			bus.WriteHalfword(0x0400000C, 0x2000);
			bus.WriteHalfword(0x04000020, 0x100);
			WriteReferencePoint(bus, 0x04000028, 1 << 8);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(2), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(0x03E0), PixelAt(bus, 239, 0));
			WriteReferencePoint(bus, 0x04000028, 0);
			WriteReferencePoint(bus, 0x0400002C, 1 << 8);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(4), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(0x03E0), PixelAt(bus, 0, 159));
		}

		TEST_METHOD(Ppu_Mode5Draws160By128ColoursFromTheSelectedPage)
		{
			Bus bus;
			bus.WriteHalfword(0x05000000, 0x03E0);
			const auto setPixel = [&](uint32_t page, int x, int y, uint16_t colour) { bus.WriteHalfword(0x06000000 + page + (y * 160 + x) * 2, colour); };
			setPixel(0, 0, 0, 0x7C00);
			setPixel(0, 1, 0, 0x0000);
			// A row is 160 pixels, so this is the start of the second line.
			setPixel(0, 0, 1, 0x001F);
			setPixel(0, 159, 127, 0xFFFF);
			setPixel(0xA000, 0, 0, 0x0010);
			setPixel(0xA000, 159, 127, 0x0200);
			bus.WriteHalfword(0x04000000, 0x405);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(0x7C00), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(0x0000), PixelAt(bus, 1, 0));
			Assert::AreEqual(Rgba(0x001F), PixelAt(bus, 0, 1));
			Assert::AreEqual(Rgba(0x7FFF), PixelAt(bus, 159, 127));
			// Right of and below the bitmap, the backdrop shows.
			Assert::AreEqual(Rgba(0x03E0), PixelAt(bus, 160, 0));
			Assert::AreEqual(Rgba(0x03E0), PixelAt(bus, 0, 128));
			Assert::AreEqual(Rgba(0x03E0), PixelAt(bus, 239, 159));

			// DISPCNT bit 4 shows the second page at 0xA000.
			bus.WriteHalfword(0x04000000, 0x415);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(0x0010), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(0x0200), PixelAt(bus, 159, 127));
		}

		TEST_METHOD(Ppu_Mode5ScalesThroughTheBg2Transform)
		{
			Bus bus;
			bus.WriteHalfword(0x05000000, 0x03E0);
			for (int x = 0; x < 160; ++x) bus.WriteHalfword(0x06000000 + x * 2, static_cast<uint16_t>(x));
			bus.WriteHalfword(0x06000000 + 127 * 320, 0x1234);
			// Stretch 160 x 128 over the screen: PA = 160/240, PD = 128/160.
			bus.WriteHalfword(0x04000020, 0xAB);
			bus.WriteHalfword(0x04000026, 0xCD);
			bus.WriteHalfword(0x04000000, 0x405);
			bus.Video.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(Rgba(0), PixelAt(bus, 0, 0));
			Assert::AreEqual(Rgba(66), PixelAt(bus, 99, 0));
			Assert::AreEqual(Rgba(159), PixelAt(bus, 239, 0));
			Assert::AreEqual(Rgba(0x1234), PixelAt(bus, 0, 159));
		}

		// mode5.gba, built by make_mode5.py next to it, draws a gradient on
		// page 1 and a checkerboard on page 2. A shows page 2, B stretches
		// the page over the screen.
		// effects.gba, built by make_effects.py next to it, has 9 window and
		// blending cases. Each draws its Actual picture with the PPU, and
		// holding A shows its Expected picture, worked out by the script, as a
		// mode 3 bitmap. Right and Left step through the cases.
		struct EffectsRom
		{
			GbaEmulator emulator;
			static constexpr int Cases = 9;

			EffectsRom()
			{
				const auto path = ArmRomPath().parent_path().parent_path().parent_path() / "retrogbm/effects.gba";
				Assert::IsTrue(emulator.LoadRom(path));
				Hold(10, 0);
			}

			void Hold(int frames, uint16_t keys)
			{
				emulator.SetKeys(keys);
				for (int i = 0; i < frames; ++i) Assert::IsTrue(emulator.RunUntilVBlank());
			}

			void Press(uint16_t key)
			{
				Hold(2, key);
				Hold(10, 0);
			}

			std::vector<uint32_t> Actual() const { return emulator.GetDisplay().pixels; }

			std::vector<uint32_t> Expected()
			{
				Hold(12, Key::A);
				auto pixels = emulator.GetDisplay().pixels;
				Hold(10, 0);
				return pixels;
			}
		};

		TEST_METHOD(EffectsGba_StepsThroughItsCasesAndShowsEachPicture)
		{
			EffectsRom rom;
			std::vector<std::vector<uint32_t>> expected;
			for (int n = 0; n < EffectsRom::Cases; ++n)
			{
				if (n) rom.Press(Key::Right);
				const auto actual = rom.Actual();
				expected.push_back(rom.Expected());
				// Letting go of A draws the case's Actual picture again.
				Assert::IsTrue(actual == rom.Actual(), std::format(L"case {} Actual after Expected", n + 1).c_str());
			}
			for (int n = 0; n < EffectsRom::Cases; ++n)
			{
				for (int m = 0; m < n; ++m)
				{
					Assert::IsFalse(expected[n] == expected[m], std::format(L"cases {} and {} look the same", m + 1, n + 1).c_str());
				}
			}

			// Right from the last case wraps to the first, Left from the first to the last.
			rom.Press(Key::Right);
			Assert::IsTrue(expected[0] == rom.Expected());
			rom.Press(Key::Left);
			Assert::IsTrue(expected[EffectsRom::Cases - 1] == rom.Expected());
		}

		// Shows each listed case (numbered from 1, as in make_effects.py) and
		// checks its Actual picture matches its Expected one pixel by pixel.
		static void VerifyEffectsCases(std::initializer_list<int> cases)
		{
			EffectsRom rom;
			int shown = 1;
			for (int number : cases)
			{
				for (; shown < number; ++shown) rom.Press(Key::Right);
				const auto actual = rom.Actual();
				const auto expected = rom.Expected();
				for (size_t i = 0; i < actual.size(); ++i)
				{
					if (actual[i] == expected[i]) continue;
					Assert::Fail(std::format(L"effects.gba case {}: pixel ({}, {}) is 0x{:08X}, expected 0x{:08X}",
						number, i % Display::Width, i / Display::Width, actual[i], expected[i]).c_str());
				}
			}
		}

		TEST_METHOD(EffectsGba_WindowsMatchExpected)
		{
			// WIN0, WIN0 over WIN1, window edges that wrap or run off the
			// screen, and the OBJ window.
			VerifyEffectsCases({ 1, 2, 3, 4 });
		}

		TEST_METHOD(EffectsGba_BlendingMatchesExpected)
		{
			// Alpha blending, brightness up and down, a semi-transparent
			// sprite, and effects turned off inside a window.
			VerifyEffectsCases({ 5, 6, 7, 8, 9 });
		}

		TEST_METHOD(Mode5Gba_ShowsEachPageAndFillsTheScreenWithB)
		{
			const auto path = ArmRomPath().parent_path().parent_path().parent_path() / "retrogbm/mode5.gba";
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(path));
			const auto show = [&](uint16_t keys)
			{
				emulator.SetKeys(keys);
				for (int i = 0; i < 4; ++i) Assert::IsTrue(emulator.RunUntilVBlank());
			};
			const auto pixel = [&](int x, int y) { return emulator.GetDisplay().pixels[y * Display::Width + x]; };
			const uint32_t white = Rgba(0x7FFF), backdrop = Rgba(0x294A), blue = Rgba(0x7C00), yellow = Rgba(0x03FF);

			// Page 1: white border, red rising to the right, green downwards.
			show(0);
			Assert::AreEqual(white, pixel(0, 0));
			Assert::AreEqual(white, pixel(159, 127));
			Assert::AreEqual(Rgba(0x0000), pixel(1, 1));
			Assert::AreEqual(Rgba(31 * 158 / 159 | (31 * 126 / 127) << 5), pixel(158, 126));
			Assert::AreEqual(backdrop, pixel(160, 0));
			Assert::AreEqual(backdrop, pixel(0, 128));

			// Page 2: an 8 x 8 checkerboard, blue in the top left.
			show(Key::A);
			Assert::AreEqual(white, pixel(0, 0));
			Assert::AreEqual(blue, pixel(1, 1));
			Assert::AreEqual(yellow, pixel(8, 1));
			Assert::AreEqual(backdrop, pixel(239, 159));

			// B stretches the page over the whole screen.
			show(Key::A | Key::B);
			Assert::AreEqual(white, pixel(239, 159));
			Assert::AreEqual(blue, pixel(2, 2));
			Assert::AreEqual(yellow, pixel(12, 2));
		}

		TEST_METHOD(ArmGba_AllCpuChecksPass)
		{
			GbaEmulator emulator;
			LoadArmRom(emulator);
			const uint32_t failed = RunArmChecks(emulator);
			Assert::AreEqual(0u, failed, std::format(L"arm.gba failed test {}", failed).c_str());
		}

		TEST_METHOD(ArmGba_InvertingFinalConditionReportsFailure532)
		{
			std::ifstream file(ArmRomPath(), std::ios::binary);
			Assert::IsTrue(file.is_open());
			std::vector<uint8_t> rom(std::istreambuf_iterator<char>{file}, {});
			// Invert the final BNE to BEQ in memory. Both paths reach the same
			// VBlank wait, but only the failure path sets R12 to 532.
			Assert::IsTrue(rom.at(0x1D2B) == 0x1A);
			rom[0x1D2B] = 0x0A;
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(rom));
			Assert::AreEqual(532u, RunArmChecks(emulator));
			VerifyResultFrame(emulator, "Failed test 532");
		}

		TEST_METHOD(ArmGba_SetupReachesFirstCheck)
		{
			GbaEmulator emulator;
			LoadArmRom(emulator);
			for (int i = 0; i < 64 && emulator.GetPC() != RomBase + 0xF8; ++i)
			{
				Assert::IsTrue(emulator.Tick().has_value());
			}
			Assert::AreEqual(RomBase + 0xF8, emulator.GetPC());
			Assert::AreEqual(0x03007F00u, emulator.GetSP());
			Assert::AreEqual(0u, emulator.GetRegister(12));
			Assert::AreEqual(0x404u, uint32_t(emulator.ReadHalfword(0x04000000).value()));
			Assert::AreEqual(0xFFFFu, uint32_t(emulator.ReadHalfword(0x05000000).value()));
			Assert::AreEqual(0u, uint32_t(emulator.ReadHalfword(0x05000002).value()));
			Assert::AreEqual(0xFFFFu, uint32_t(emulator.ReadHalfword(0x05000004).value()));
		}

		TEST_METHOD(ArmGba_PassesConditionChecks1Through20)
		{
			GbaEmulator emulator;
			LoadArmRom(emulator);
			for (int i = 0; i < 64 && emulator.GetPC() != RomBase + 0xF8; ++i)
			{
				Assert::IsTrue(emulator.Tick().has_value());
			}

			// Each successful branch skips the three instructions that report failure.
			for (int test = 1; test <= 20; ++test)
			{
				if (test < 20)
				{
					Assert::IsTrue(emulator.Tick().has_value()); // MSR CPSR_f
				}
				const uint32_t branch = emulator.GetPC();
				Assert::AreEqual(0x080000FCu + 20u * (test - 1) - (test == 20 ? 4u : 0u), branch);
				Assert::IsTrue(emulator.Tick().has_value());
				Assert::AreEqual(branch + 16, emulator.GetPC(), std::format(L"Condition check {}", test).c_str());
			}
			Assert::AreEqual(0x08000284u, emulator.GetPC());
			Assert::AreEqual(0u, emulator.GetRegister(12));
		}

		TEST_METHOD(ArmGba_SwitchesToThumbAndReturnsThroughBranchChecks)
		{
			GbaEmulator emulator;
			LoadArmRom(emulator);
			for (int i = 0; i < 100 && emulator.GetPC() != RomBase + 0x288; ++i)
			{
				Assert::IsTrue(emulator.Tick().has_value());
			}
			Assert::AreEqual(RomBase + 0x288, emulator.GetPC());
			Assert::AreEqual(0xE28F0001u, emulator.Tick().value()); // ADD r0, pc, #1
			Assert::AreEqual(RomBase + 0x291, emulator.GetRegister(0));
			Assert::AreEqual(0xE12FFF10u, emulator.Tick().value());
			Assert::IsTrue(emulator.IsThumb());
			Assert::AreEqual(RomBase + 0x290, emulator.GetPC());

			Assert::AreEqual(0x2033u, emulator.Tick().value());
			Assert::AreEqual(0x4684u, emulator.Tick().value());
			Assert::AreEqual(51u, emulator.GetRegister(12));
			Assert::AreEqual(0xA000u, emulator.Tick().value());
			Assert::AreEqual(RomBase + 0x298, emulator.GetRegister(0));
			Assert::AreEqual(0x4700u, emulator.Tick().value());
			Assert::IsFalse(emulator.IsThumb());

			// Follow the ROM's ARM BX, forward/backward B, BL and MOV pc, lr.
			for (uint32_t offset : { 0x298, 0x29C, 0x2A0, 0x2A4, 0x2A8, 0x2B4, 0x2B8,
				0x2AC, 0x2B0, 0x2C4, 0x2C8, 0x2BC, 0x2C0, 0x2CC })
			{
				Assert::AreEqual(RomBase + offset, emulator.GetPC());
				Assert::IsTrue(emulator.Tick().has_value());
			}
			Assert::AreEqual(RomBase + 0x2D0, emulator.GetPC());
			Assert::AreEqual(0u, emulator.GetRegister(12));
		}

		TEST_METHOD(Tick_ThumbFetchUsesLastHalfwordAndRestartRestoresArm)
		{
			GbaEmulator emulator;
			std::vector<uint8_t> rom(CartridgeHeaderEnd);
			// ADD r0, pc, #0xB7 points to the final halfword with bit 0 set.
			rom[0] = 0xB7;
			rom[2] = 0x8F;
			rom[3] = 0xE2;
			rom[4] = 0x10;
			rom[5] = 0xFF;
			rom[6] = 0x2F;
			rom[7] = 0xE1;
			rom[0xBE] = 0x42;
			rom[0xBF] = 0x21;
			Assert::IsTrue(emulator.LoadRom(rom));
			emulator.Tick();
			emulator.Tick();
			Assert::IsTrue(emulator.IsRunning());
			Assert::AreEqual(0x2142u, emulator.Tick().value());
			Assert::AreEqual(0x42u, emulator.GetRegister(1));
			// Past the end of the ROM the fetch sees the halfword offset.
			Assert::AreEqual(0x0060u, emulator.FetchOpcode().value());
			emulator.Restart();
			Assert::IsFalse(emulator.IsThumb());
			Assert::AreEqual(0xE28F00B7u, emulator.FetchOpcode().value());
		}

		TEST_METHOD(Execute_ThumbAddressAlignmentAndFlags)
		{
			Cpu cpu;
			Bus bus;
			cpu.ProgramCounter = RomBase;
			cpu.Registers[0] = RomBase + 3;
			cpu.SetFlag(CpuFlag::Carry, true);
			cpu.SetFlag(CpuFlag::Overflow, true);
			cpu.SetFlag(CpuFlag::Negative, true);
			Assert::IsTrue(cpu.Execute(bus, 0xE12FFF10));
			Assert::AreEqual(RomBase + 2, cpu.ProgramCounter);
			Assert::IsTrue(cpu.Execute(bus, 0xA101)); // ADD r1, pc, #4
			Assert::AreEqual(RomBase + 8, cpu.Registers[1]);
			Assert::IsTrue(cpu.Execute(bus, 0x2000));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Zero));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Negative));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Overflow));
			Assert::IsFalse(cpu.Execute(bus, 0x4780)); // BLX is not ARMv4T
			Assert::AreEqual(RomBase + 6, cpu.ProgramCounter);
		}

		TEST_METHOD(ThumbGba_PassesLogicalChecks1Through13)
		{
			VerifyThumbSection(L"logical", 0x1D4);
		}

		TEST_METHOD(ThumbGba_PassesShiftChecks50Through69)
		{
			VerifyThumbSection(L"shift", 0x38A);
		}

		TEST_METHOD(ThumbGba_PassesArithmeticChecks100Through121)
		{
			VerifyThumbSection(L"arithmetic", 0x53C);
		}

		TEST_METHOD(ThumbGba_PassesBranchChecks150Through169)
		{
			// The branch checks record progress in R7. The last one leaves 169
			// and the memory section clears it at 5E0.
			VerifyThumbSection(L"branch", 0x5E0, 169);
		}

		TEST_METHOD(Execute_ThumbBranchWithLinkCombinesBothHalvesAndSetsThumbReturn)
		{
			Cpu cpu;
			Bus bus;
			cpu.SetThumb(true);
			cpu.ProgramCounter = RomBase + 0x100;
			Assert::IsTrue(cpu.Execute(bus, 0xF000)); // BL +4, first half
			Assert::AreEqual(RomBase + 0x104, cpu.LinkRegister);
			Assert::AreEqual(RomBase + 0x102, cpu.ProgramCounter);
			Assert::IsTrue(cpu.Execute(bus, 0xF802));
			Assert::AreEqual(RomBase + 0x108, cpu.ProgramCounter);
			Assert::AreEqual(RomBase + 0x105, cpu.LinkRegister);

			// BL to its own first half uses the largest negative offsets.
			cpu.ProgramCounter = RomBase + 0x2000;
			Assert::IsTrue(cpu.Execute(bus, 0xF7FF));
			Assert::AreEqual(RomBase + 0x2004 - 0x1000, cpu.LinkRegister);
			Assert::IsTrue(cpu.Execute(bus, 0xFFFE));
			Assert::AreEqual(RomBase + 0x2000, cpu.ProgramCounter);
			Assert::AreEqual(RomBase + 0x2005, cpu.LinkRegister);
			Assert::IsTrue(cpu.IsThumb());
		}

		TEST_METHOD(ThumbGba_PassesMemoryChecks200Through221)
		{
			VerifyThumbSection(L"single transfer", 0x816);
		}

		TEST_METHOD(ThumbGba_PassesStackAndBlockChecks222Through233)
		{
			// The memory section ends at tmain_end, which shows the result.
			VerifyThumbSection(L"stack and block transfer", 0x930);
		}

		TEST_METHOD(Execute_ThumbPopPCStaysInThumbAndEmptyStoreWritesPCPlusSix)
		{
			Cpu cpu;
			Bus bus;
			cpu.SetThumb(true);
			cpu.ProgramCounter = RomBase;
			cpu.StackPointer = 0x03007F00;
			cpu.Registers[0] = 0x11;
			cpu.LinkRegister = RomBase + 0x201;
			Assert::IsTrue(cpu.Execute(bus, 0xB501)); // PUSH {r0, lr}
			Assert::AreEqual(0x03007EF8u, cpu.StackPointer);
			Assert::AreEqual(0x11u, bus.ReadWord(0x03007EF8).value());
			Assert::AreEqual(RomBase + 0x201, bus.ReadWord(0x03007EFC).value());
			Assert::IsTrue(cpu.Execute(bus, 0xBD02)); // POP {r1, pc}
			Assert::AreEqual(0x11u, cpu.Registers[1]);
			Assert::AreEqual(RomBase + 0x200, cpu.ProgramCounter);
			Assert::AreEqual(0x03007F00u, cpu.StackPointer);
			Assert::IsTrue(cpu.IsThumb());

			cpu.Registers[2] = 0x02000000;
			Assert::IsTrue(cpu.Execute(bus, 0xC200)); // STMIA r2!, {}
			Assert::AreEqual(RomBase + 0x206, bus.ReadWord(0x02000000).value());
			Assert::AreEqual(0x02000040u, cpu.Registers[2]);
			Assert::AreEqual(RomBase + 0x202, cpu.ProgramCounter);
		}

		TEST_METHOD(Bus_EwramHoldsDataUntilResetAndMirrorsEvery256KB)
		{
			Bus bus;
			Assert::IsTrue(bus.WriteWord(0x02000000, 0x12345678));
			Assert::IsTrue(bus.WriteByte(0x0203FFFF, 0xAB));
			Assert::AreEqual(0x5678u, uint32_t(bus.ReadHalfword(0x02000000).value()));
			Assert::AreEqual(0xAB000000u, bus.ReadWord(0x0203FFFC).value());
			// An access that runs past the end of the region is not supported.
			Assert::IsFalse(bus.ReadWord(0x0203FFFE).has_value());
			Assert::AreEqual(0x12345678u, bus.ReadWord(0x02040000).value());
			Assert::AreEqual(uint8_t(0xAB), bus.ReadByte(0x02FFFFFF).value());
			Assert::IsTrue(bus.WriteWord(0x02FC0004, 0x9ABCDEF0));
			Assert::AreEqual(0x9ABCDEF0u, bus.ReadWord(0x02000004).value());
			bus.Reset();
			Assert::AreEqual(0u, bus.ReadWord(0x02000000).value());
		}

		TEST_METHOD(Execute_ThumbTransfersUseAlignedPCAndArmMisalignment)
		{
			Cpu cpu;
			Bus bus;
			std::vector<uint8_t> rom(0x100);
			rom[8] = 0x78;
			rom[9] = 0x86;
			rom[10] = 0x34;
			rom[11] = 0x12;
			bus.LoadRom(rom);
			cpu.SetThumb(true);
			cpu.ProgramCounter = RomBase + 2;
			cpu.Registers[1] = 0x02000000;
			cpu.Registers[2] = 1;
			cpu.StackPointer = 0x02000010;
			Assert::IsTrue(cpu.Execute(bus, 0x4801)); // LDR r0, [pc, #4] from (PC + 4) & ~3
			Assert::AreEqual(0x12348678u, cpu.Registers[0]);
			Assert::IsTrue(cpu.Execute(bus, 0x6008)); // STR r0, [r1]
			Assert::IsTrue(cpu.Execute(bus, 0x588B)); // LDR r3, [r1, r2] rotates
			Assert::AreEqual(0x78123486u, cpu.Registers[3]);
			Assert::IsTrue(cpu.Execute(bus, 0x5E8C)); // LDSH r4, [r1, r2] reads a signed byte
			Assert::AreEqual(0xFFFFFF86u, cpu.Registers[4]);
			Assert::IsTrue(cpu.Execute(bus, 0x8048)); // STRH r0, [r1, #2]
			Assert::IsTrue(cpu.Execute(bus, 0x680D)); // LDR r5, [r1]
			Assert::AreEqual(0x86788678u, cpu.Registers[5]);
			Assert::IsTrue(cpu.Execute(bus, 0x9001)); // STR r0, [sp, #4]
			Assert::IsTrue(cpu.Execute(bus, 0x9E01)); // LDR r6, [sp, #4]
			Assert::AreEqual(0x12348678u, cpu.Registers[6]);
			Assert::AreEqual(0x12348678u, bus.ReadWord(0x02000014).value());
			Assert::AreEqual(RomBase + 18, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_ThumbStackAdjustAndMultiplyKeepOrSetFlags)
		{
			Cpu cpu;
			Bus bus;
			cpu.SetThumb(true);
			cpu.ProgramCounter = RomBase;
			cpu.StackPointer = 0x03007F00;
			cpu.SetFlag(CpuFlag::Zero, true);
			Assert::IsTrue(cpu.Execute(bus, 0xB001)); // ADD sp, #4
			Assert::AreEqual(0x03007F04u, cpu.StackPointer);
			Assert::IsTrue(cpu.Execute(bus, 0xB0FF)); // SUB sp, #508
			Assert::AreEqual(0x03007F04u - 508, cpu.StackPointer);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Zero));
			cpu.Registers[0] = 7;
			cpu.Registers[1] = static_cast<uint32_t>(-3);
			Assert::IsTrue(cpu.Execute(bus, 0x4348)); // MUL r0, r1
			Assert::AreEqual(static_cast<uint32_t>(-21), cpu.Registers[0]);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Negative));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Zero));
			Assert::AreEqual(RomBase + 6, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_ThumbAluUsesShifterCarryAndSignedOverflow)
		{
			Cpu cpu;
			Bus bus;
			cpu.SetThumb(true);
			cpu.ProgramCounter = RomBase;
			cpu.SetFlag(CpuFlag::Carry, true);
			Assert::IsTrue(cpu.Execute(bus, 0x2080)); // MOV r0, #0x80
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsTrue(cpu.Execute(bus, 0x0600)); // LSL r0, r0, #24
			Assert::AreEqual(0x80000000u, cpu.Registers[0]);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Negative));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsTrue(cpu.Execute(bus, 0x4241)); // NEG r1, r0
			Assert::AreEqual(0x80000000u, cpu.Registers[1]);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Overflow));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsTrue(cpu.Execute(bus, 0x1002)); // ASR r2, r0, #32
			Assert::AreEqual(0xFFFFFFFFu, cpu.Registers[2]);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			Assert::AreEqual(RomBase + 8, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_ThumbHighRegisterOperationsAlignPCAndOnlyCompareSetsFlags)
		{
			Cpu cpu;
			Bus bus;
			cpu.SetThumb(true);
			cpu.ProgramCounter = RomBase;
			cpu.Registers[0] = 5;
			cpu.Registers[8] = 5;
			Assert::IsTrue(cpu.Execute(bus, 0x4580)); // CMP r8, r0
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Zero));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsTrue(cpu.Execute(bus, 0x4440)); // ADD r0, r8
			Assert::AreEqual(10u, cpu.Registers[0]);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Zero));
			cpu.Registers[0] = 3;
			Assert::IsTrue(cpu.Execute(bus, 0x4487)); // ADD pc, r0
			Assert::AreEqual(RomBase + 4 + 4 + 2, cpu.ProgramCounter);
			Assert::IsFalse(cpu.Execute(bus, 0x4401)); // ADD with two low registers
			Assert::AreEqual(RomBase + 10, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_ThumbBranchesUseHalfwordOffsetsFromPCPlusFour)
		{
			Cpu cpu;
			Bus bus;
			cpu.SetThumb(true);
			cpu.ProgramCounter = RomBase + 0x100;
			Assert::IsTrue(cpu.Execute(bus, 0xD001)); // BEQ +2, not taken
			Assert::AreEqual(RomBase + 0x102, cpu.ProgramCounter);
			cpu.SetFlag(CpuFlag::Zero, true);
			Assert::IsTrue(cpu.Execute(bus, 0xD0FE)); // BEQ -4
			Assert::AreEqual(RomBase + 0x102, cpu.ProgramCounter);
			Assert::IsTrue(cpu.Execute(bus, 0xE400)); // B -2048
			Assert::AreEqual(RomBase + 0x106 - 0x800, cpu.ProgramCounter);
			Assert::IsTrue(cpu.Execute(bus, 0xE3FF)); // B +2046
			Assert::AreEqual(RomBase + 0x108, cpu.ProgramCounter);
			Assert::IsFalse(cpu.Execute(bus, 0xDE00)); // Undefined condition
			Assert::AreEqual(RomBase + 0x108, cpu.ProgramCounter);
		}

	private:
		// Run thumb.gba (jsmolka/gba-tests a7113b67) from reset to the end of a
		// test section. A failed check sets R7 to its number and calls
		// tmain_end at 930, which switches to ARM to show the result.
		static void VerifyThumbSection(std::wstring_view section, uint32_t end, uint32_t expectedR7 = 0)
		{
			constexpr uint32_t tmainEnd = RomBase + 0x930;
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(ThumbRomPath()));
			for (int steps = 0; steps < 20000; ++steps)
			{
				const uint32_t pc = emulator.GetPC();
				if (pc == RomBase + end)
				{
					Assert::IsTrue(emulator.IsThumb());
					Assert::AreEqual(expectedR7, emulator.GetRegister(7), std::format(L"thumb.gba {} checks", section).c_str());
					return;
				}
				if (pc == tmainEnd)
				{
					Assert::Fail(std::format(L"thumb.gba failed test {}", emulator.GetRegister(7)).c_str());
				}
				if (!emulator.Tick())
				{
					Assert::Fail(std::format(L"INCOMPLETE - thumb.gba stopped in the {} checks after {} instructions at PC 0x{:08X}, opcode 0x{:04X}, R7 = {}",
						section, steps, pc, emulator.FetchOpcode().value_or(0), emulator.GetRegister(7)).c_str());
				}
			}
			Assert::Fail(std::format(L"thumb.gba exceeded the instruction budget at PC 0x{:08X}", emulator.GetPC()).c_str());
		}

		static void VerifyArmChecks(int check, std::initializer_list<uint32_t> branches)
		{
			GbaEmulator emulator;
			LoadArmRom(emulator);

			// Each success branch skips the three words that report a failed check.
			int remaining = 4096;
			for (uint32_t offset : branches)
			{
				const auto message = std::format(L"arm.gba check {} at PC 0x{:08X}", check, RomBase + offset);
				while (emulator.GetPC() != RomBase + offset)
				{
					Assert::IsTrue(remaining-- > 0 && emulator.Tick().has_value(), message.c_str());
				}
				Assert::AreEqual(0xEA000002u, emulator.Tick().value(), message.c_str());
				Assert::AreEqual(RomBase + offset + 16, emulator.GetPC(), message.c_str());
				Assert::AreEqual(0u, emulator.GetRegister(12), message.c_str());
				++check;
			}
		}

	public:
		TEST_METHOD(ArmGba_PassesFlagChecks100Through109)
		{
			VerifyArmChecks(100, {
				0x2E0, 0x300, 0x328, 0x35C, 0x390, 0x3D0, 0x404, 0x440, 0x468, 0x4A4
			});
		}

		TEST_METHOD(ArmGba_PassesShiftChecks150Through168)
		{
			VerifyArmChecks(150, {
				0x4C4, 0x4EC, 0x510, 0x534, 0x554, 0x57C, 0x5AC, 0x5D0, 0x604, 0x62C,
				0x664, 0x684, 0x6AC, 0x6E4, 0x70C, 0x730, 0x768, 0x78C, 0x7AC
			});
		}

		TEST_METHOD(ArmGba_PassesDataProcessingChecks200Through221)
		{
			VerifyArmChecks(200, {
				0x7C8, 0x7E4, 0x804, 0x824, 0x844, 0x864, 0x884, 0x8BC, 0x8DC, 0x8FC,
				0x934, 0x96C, 0x988, 0x9A4, 0x9C0, 0x9DC, 0xA00, 0xA20, 0xA50, 0xA78,
				0xAA0, 0xABC
			});
		}

		TEST_METHOD(ArmGba_Check222MovesIntoPC)
		{
			GbaEmulator emulator;
			LoadArmRom(emulator);
			for (int i = 0; i < 512 && emulator.GetPC() != RomBase + 0xAD0; ++i)
			{
				Assert::IsTrue(emulator.Tick().has_value());
			}
			Assert::AreEqual(RomBase + 0xAD0, emulator.GetPC());
			Assert::AreEqual(0xE1A0F000u, emulator.Tick().value());
			Assert::AreEqual(RomBase + 0xAE0, emulator.GetPC());
			Assert::AreEqual(0u, emulator.GetRegister(12));
		}

		TEST_METHOD(Execute_TestOperationsUpdateFlagsWithoutWritingRegisters)
		{
			Cpu cpu;
			Bus bus;
			cpu.Registers[0] = 0x12345678;
			cpu.Registers[1] = 0x80000000;
			cpu.Registers[2] = 1;
			Assert::IsTrue(cpu.Execute(bus, 0xE1710001)); // CMN r1, r1
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Zero));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Overflow));
			Assert::IsTrue(cpu.Execute(bus, 0xE1110F82)); // TST r1, r2, LSL #31
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Negative));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Zero));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Overflow));
			Assert::IsTrue(cpu.Execute(bus, 0xE3310102)); // TEQ r1, #0x80000000
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Zero));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Overflow));
			Assert::AreEqual(0x12345678u, cpu.Registers[0]);
			Assert::AreEqual(0x80000000u, cpu.Registers[1]);
			Assert::AreEqual(12u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_ReverseSubtractUsesCorrectBorrowAndOverflow)
		{
			Cpu cpu;
			Bus bus;
			cpu.Registers[1] = 0x80000000;
			Assert::IsTrue(cpu.Execute(bus, 0xE2710000)); // RSBS r0, r1, #0
			Assert::AreEqual(0x80000000u, cpu.Registers[0]);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Overflow));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsTrue(cpu.Execute(bus, 0xE0F10001)); // RSCS r0, r1, r1 with borrow
			Assert::AreEqual(0xFFFFFFFFu, cpu.Registers[0]);
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Overflow));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Carry));
			cpu.SetFlag(CpuFlag::Carry, true);
			Assert::IsTrue(cpu.Execute(bus, 0xE0F10001));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Zero));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
		}

		TEST_METHOD(ArmGba_PassesModeAndPipelineChecks223Through235)
		{
			VerifyArmChecks(223, {
				0xAFC, 0xB1C, 0xB3C, 0xB70, 0xB90, 0xBC8, 0xBEC,
				0xC2C, 0xC54, 0xC9C, 0xCC4, 0xCFC, 0xD24
			});
		}

		TEST_METHOD(ArmGba_PassesStatusRegisterChecks250Through254)
		{
			VerifyArmChecks(250, { 0xD50, 0xD74, 0xD9C, 0xDD4, 0xE00 });
		}

		TEST_METHOD(ArmGba_PassesMultiplyChecks300Through319)
		{
			VerifyArmChecks(300, {
				0xE24, 0xE48, 0xE6C, 0xE94, 0xEBC, 0xEE8, 0xF14, 0xF40, 0xF74, 0xFA8,
				0xFD4, 0x1000, 0x102C, 0x1060, 0x1094, 0x10C4, 0x10EC, 0x1114, 0x113C, 0x1164
			});
		}

		TEST_METHOD(ArmGba_PassesWordAndByteChecks350Through356)
		{
			VerifyArmChecks(350, { 0x1190, 0x11B8, 0x11E0, 0x1218, 0x1240, 0x1268, 0x1290 });
		}

		TEST_METHOD(ArmGba_Check357LoadsPCWithPostIndexWriteback)
		{
			GbaEmulator emulator;
			LoadArmRom(emulator);
			for (int i = 0; i < 1024 && emulator.GetPC() != RomBase + 0x12A8; ++i)
			{
				Assert::IsTrue(emulator.Tick().has_value());
			}
			Assert::AreEqual(RomBase + 0x12A8, emulator.GetPC());
			const uint32_t base = emulator.GetRegister(11);
			Assert::AreEqual(0xE49BF020u, emulator.Tick().value());
			Assert::AreEqual(RomBase + 0x12B8, emulator.GetPC());
			Assert::AreEqual(base + 32, emulator.GetRegister(11));
		}

		TEST_METHOD(ArmGba_PassesTransferWritebackAndPCChecks358Through363)
		{
			VerifyArmChecks(358, { 0x12DC, 0x1310, 0x133C, 0x1368, 0x1398, 0x13C4 });
		}

		TEST_METHOD(ArmGba_PassesHalfwordAndSignedChecks400Through413)
		{
			VerifyArmChecks(400, {
				0x13F8, 0x1424, 0x144C, 0x1478, 0x14A0, 0x14CC, 0x1504,
				0x152C, 0x1554, 0x1580, 0x15C0, 0x1600, 0x162C, 0x1658
			});
		}

		TEST_METHOD(ArmGba_PassesSwapChecks450Through453)
		{
			VerifyArmChecks(450, { 0x1694, 0x16C8, 0x1704, 0x1738 });
		}

		TEST_METHOD(ArmGba_PassesBlockChecks500Through508)
		{
			VerifyArmChecks(500, {
				0x1774, 0x17A8, 0x17DC, 0x1810, 0x1838, 0x1860, 0x1888, 0x18B0, 0x18F4
			});
		}

		TEST_METHOD(ArmGba_BlockChecks509And513LoadPC)
		{
			GbaEmulator emulator;
			LoadArmRom(emulator);
			for (uint32_t offset : { 0x190C, 0x19CC })
			{
				for (int i = 0; i < 4096 && emulator.GetPC() != RomBase + offset; ++i)
				{
					Assert::IsTrue(emulator.Tick().has_value());
				}
				Assert::AreEqual(RomBase + offset, emulator.GetPC());
				Assert::IsTrue(emulator.Tick().has_value());
				Assert::AreEqual(RomBase + offset + 16, emulator.GetPC());
				Assert::AreEqual(0u, emulator.GetRegister(12));
			}
		}

		TEST_METHOD(ArmGba_PassesBlockChecks510Through512)
		{
			VerifyArmChecks(510, { 0x1934, 0x1970, 0x19B0 });
		}

		TEST_METHOD(ArmGba_PassesBlockChecks514Through532)
		{
			VerifyArmChecks(514, {
				0x19EC, 0x1A24, 0x1A50, 0x1A7C, 0x1AA4, 0x1ACC, 0x1AF4, 0x1B1C,
				0x1B48, 0x1B74, 0x1BA0, 0x1BCC, 0x1BF8, 0x1C24, 0x1C50, 0x1C7C,
				0x1CBC, 0x1CFC, 0x1D3C
			});
		}

		TEST_METHOD(Execute_BlockedBlockTransferDoesNotPartiallyCommit)
		{
			Bus bus;
			Cpu cpu;
			// IME is followed by I/O the bus doesn't support yet.
			cpu.Registers[0] = 0x04000208;
			cpu.Registers[1] = 42;
			cpu.Registers[2] = 1;
			Assert::IsFalse(cpu.Execute(bus, 0xE8A00006)); // STMIA r0!, {r1,r2}
			Assert::AreEqual(0u, bus.ReadWord(0x04000208).value());
			Assert::IsTrue(bus.WriteWord(0x04000208, 1));
			Assert::IsFalse(cpu.Execute(bus, 0xE8B00006)); // LDMIA r0!, {r1,r2}
			Assert::AreEqual(42u, cpu.Registers[1]);
			Assert::AreEqual(0x04000208u, cpu.Registers[0]);
			Assert::AreEqual(0u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_BlockReturnRestoresStatusAfterLoadingBankedRegisters)
		{
			Bus bus;
			Cpu cpu;
			cpu.StackPointer = 0x03007F00;
			Assert::IsTrue(cpu.Execute(bus, 0xE321F012)); // IRQ
			cpu.StackPointer = 0x03007000;
			cpu.Registers[0] = 0x3F; // Thumb, System
			Assert::IsTrue(cpu.Execute(bus, 0xE169F000));
			bus.WriteWord(0x03007000, 0x12345678);
			bus.WriteWord(0x03007004, RomBase + 3);
			Assert::IsTrue(cpu.Execute(bus, 0xE8FDC000)); // LDMIA sp!, {lr,pc}^
			Assert::AreEqual(RomBase + 2, cpu.ProgramCounter);
			Assert::IsTrue(cpu.IsThumb());
			Assert::AreEqual(0x03007F00u, cpu.StackPointer);
			Assert::AreEqual(0u, cpu.LinkRegister);
			cpu.SetThumb(false);
			Assert::IsTrue(cpu.Execute(bus, 0xE321F012));
			Assert::AreEqual(0x03007008u, cpu.StackPointer);
			Assert::AreEqual(0x12345678u, cpu.LinkRegister);
		}

		TEST_METHOD(Execute_SwapByteWithSameSourceAndDestinationPreservesOtherBytes)
		{
			Cpu cpu;
			Bus bus;
			bus.WriteWord(0x03000000, 0x11223344);
			cpu.Registers[0] = 0x03000001;
			cpu.Registers[1] = 0xABCDEF89;
			Assert::IsTrue(cpu.Execute(bus, 0xE1401091)); // SWPB r1, r1, [r0]
			Assert::AreEqual(0x33u, cpu.Registers[1]);
			Assert::AreEqual(0x11228944u, bus.ReadWord(0x03000000).value());
			Assert::AreEqual(4u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_HalfwordAlignmentAndSignExtension)
		{
			Cpu cpu;
			Bus bus;
			cpu.Registers[0] = 0x03000000;
			cpu.Registers[1] = 0xDEAD807F;
			Assert::IsTrue(cpu.Execute(bus, 0xE1C010B1)); // STRH at odd address
			Assert::AreEqual(0x807Fu, bus.ReadWord(cpu.Registers[0]).value());
			Assert::IsTrue(cpu.Execute(bus, 0xE1D020B1)); // LDRH rotates the aligned halfword
			Assert::AreEqual(0x7F000080u, cpu.Registers[2]);
			Assert::IsTrue(cpu.Execute(bus, 0xE1D020F1)); // LDRSH reads just the signed high byte
			Assert::AreEqual(0xFFFFFF80u, cpu.Registers[2]);
			Assert::IsTrue(cpu.Execute(bus, 0xE0D020F2)); // LDRSH post-indexed
			Assert::AreEqual(0xFFFF807Fu, cpu.Registers[2]);
			Assert::AreEqual(0x03000002u, cpu.Registers[0]);
		}

		TEST_METHOD(Execute_UnalignedWordAndByteTransfersPreserveAdjacentBytes)
		{
			Cpu cpu;
			Bus bus;
			cpu.Registers[0] = 0x03000000;
			cpu.Registers[1] = 0x12345678;
			Assert::IsTrue(cpu.Execute(bus, 0xE5801003)); // STR r1, [r0, #3]
			Assert::AreEqual(0x12345678u, bus.ReadWord(0x03000000).value());
			Assert::IsTrue(cpu.Execute(bus, 0xE5902001)); // LDR r2, [r0, #1]
			Assert::AreEqual(0x78123456u, cpu.Registers[2]);
			cpu.Registers[1] = 0xFFFFFFAB;
			Assert::IsTrue(cpu.Execute(bus, 0xE5C01002)); // STRB r1, [r0, #2]
			Assert::AreEqual(0x12AB5678u, bus.ReadWord(0x03000000).value());
			Assert::IsTrue(cpu.Execute(bus, 0xE5D02002)); // LDRB r2, [r0, #2]
			Assert::AreEqual(0xABu, cpu.Registers[2]);
			Assert::AreEqual(16u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_RrxAddressUsesCarryAndUnusedMemoryReadsPrefetchedWord)
		{
			Cpu cpu;
			Bus bus;
			cpu.ProgramCounter = 0x03000000;
			bus.WriteWord(cpu.ProgramCounter + 8, 0x11223344);
			cpu.SetFlag(CpuFlag::Carry, true);
			Assert::IsTrue(cpu.Execute(bus, 0xE7B12060)); // LDR r2, [r1, r0, RRX]!
			Assert::AreEqual(0x80000000u, cpu.Registers[1]);
			Assert::AreEqual(0x11223344u, cpu.Registers[2]);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
		}

		TEST_METHOD(Execute_RomIgnoresStoresAndBlockedTransfersLeaveRegistersIntact)
		{
			Cpu cpu;
			Bus bus;
			bus.LoadRom(std::vector<uint8_t>(CartridgeHeaderEnd, 0xAB));
			cpu.Registers[0] = RomBase;
			Assert::IsTrue(cpu.Execute(bus, 0xE4801004)); // STR r1, [r0], #4
			Assert::AreEqual(RomBase + 4, cpu.Registers[0]);
			Assert::AreEqual(0xABABABABu, bus.ReadWord(RomBase).value());
			// Past the ROM's end, halfwords read as their offset in halfwords.
			Assert::IsTrue(cpu.Execute(bus, 0xE5B01100)); // LDR r1, [r0, #256]!
			Assert::AreEqual(RomBase + 0x104, cpu.Registers[0]);
			Assert::AreEqual(0x00830082u, cpu.Registers[1]);

			// An unsupported I/O register stops the transfer before writeback.
			cpu.Registers[0] = 0x0400020C;
			Assert::IsFalse(cpu.Execute(bus, 0xE4801004)); // STR r1, [r0], #4
			Assert::IsFalse(cpu.Execute(bus, 0xE4902004)); // LDR r2, [r0], #4
			Assert::AreEqual(0x0400020Cu, cpu.Registers[0]);
			Assert::AreEqual(0u, cpu.Registers[2]);
			Assert::AreEqual(8u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_MultiplyReadsSourcesBeforeWritebackAndWrapsAt32Bits)
		{
			Bus bus;
			Cpu cpu;
			cpu.Registers[0] = 0x80000000;
			cpu.Registers[1] = 2;
			cpu.Registers[2] = 0xFFFFFFFF;
			Assert::IsTrue(cpu.Execute(bus, 0xE0302091)); // MLAS r0, r1, r0, r2
			Assert::AreEqual(0xFFFFFFFFu, cpu.Registers[0]);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Negative));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Zero));
			cpu.Registers[0] = 0x80000000;
			Assert::IsTrue(cpu.Execute(bus, 0xE0100091)); // MULS r0, r1, r0
			Assert::AreEqual(0u, cpu.Registers[0]);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Zero));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Negative));
			Assert::AreEqual(8u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_LongMultiplyFlagsUseBothWordsAndAccumulationWraps)
		{
			Bus bus;
			Cpu cpu;
			cpu.Registers[0] = 0x80000000;
			cpu.Registers[1] = 2;
			Assert::IsTrue(cpu.Execute(bus, 0xE0932190)); // UMULLS r2, r3, r0, r1
			Assert::AreEqual(0u, cpu.Registers[2]);
			Assert::AreEqual(1u, cpu.Registers[3]);
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Zero));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Negative));
			Assert::IsTrue(cpu.Execute(bus, 0xE0F32190)); // SMLALS adds -2^32
			Assert::AreEqual(0u, cpu.Registers[2]);
			Assert::AreEqual(0u, cpu.Registers[3]);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Zero));
			Assert::IsTrue(cpu.Execute(bus, 0xE0D32190)); // SMULLS
			Assert::AreEqual(0xFFFFFFFFu, cpu.Registers[3]);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Negative));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Zero));
			Assert::AreEqual(12u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_MultiplyHonoursConditionAndRejectsInvalidRegisters)
		{
			Bus bus;
			Cpu cpu;
			cpu.Registers[0] = 42;
			Assert::IsTrue(cpu.Execute(bus, 0x00100291)); // MULSEQ with Z clear
			Assert::AreEqual(42u, cpu.Registers[0]);
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Zero));
			Assert::IsFalse(cpu.Execute(bus, 0xE000029F)); // PC as multiplicand
			Assert::IsFalse(cpu.Execute(bus, 0xE0833190)); // RdHi aliases RdLo
			Assert::IsFalse(cpu.Execute(bus, 0xE0832F90)); // PC as multiplier
			Assert::AreEqual(4u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_LegacyCompareRestoresStatusAndContinuesSequentially)
		{
			Cpu cpu;
			Bus bus;
			Assert::IsTrue(cpu.Execute(bus, 0xE329F011)); // Enter FIQ.
			Assert::IsTrue(cpu.Execute(bus, 0xE369F01F)); // Save System mode with Z clear.
			Assert::IsTrue(cpu.Execute(bus, 0xE15FF000));
			Assert::AreEqual(0x1Fu, cpu.GetCpsr());
			Assert::AreEqual(12u, cpu.ProgramCounter);
			Assert::IsTrue(cpu.Execute(bus, 0xE15FF000)); // System has no SPSR.
			Assert::AreEqual(16u, cpu.ProgramCounter);
			Assert::AreEqual(0x1Fu, cpu.GetCpsr());
		}

		TEST_METHOD(Execute_ExceptionBanksPreserveStackLinkAndSavedStatus)
		{
			Cpu cpu;
			Bus bus;
			cpu.StackPointer = 0x03007F00;
			cpu.LinkRegister = RomBase;
			cpu.Registers[8] = 8;
			cpu.Registers[12] = 12;
			for (const uint32_t mode : { 0x11u, 0x12u, 0x13u, 0x17u, 0x1Bu })
			{
				Assert::IsTrue(cpu.Execute(bus, 0xE321F000 | mode));
				if (mode == 0x11)
				{
					cpu.Registers[8] = 80;
					cpu.Registers[12] = 120;
				}
				cpu.StackPointer = 0x03007000 + mode;
				cpu.LinkRegister = RomBase + mode;
				cpu.Registers[0] = 0xA0000000 | mode;
				Assert::IsTrue(cpu.Execute(bus, 0xE169F000)); // MSR SPSR_fc, r0
			}
			for (const uint32_t mode : { 0x13u, 0x11u, 0x1Bu, 0x12u, 0x17u })
			{
				Assert::IsTrue(cpu.Execute(bus, 0xE321F000 | mode));
				Assert::AreEqual(mode == 0x11 ? 80u : 8u, cpu.Registers[8]);
				Assert::AreEqual(mode == 0x11 ? 120u : 12u, cpu.Registers[12]);
				Assert::AreEqual(0x03007000u + mode, cpu.StackPointer);
				Assert::AreEqual(RomBase + mode, cpu.LinkRegister);
				Assert::IsTrue(cpu.Execute(bus, 0xE14F1000)); // MRS r1, SPSR
				Assert::AreEqual(0xA0000000u | mode, cpu.Registers[1]);
			}
			Assert::IsTrue(cpu.Execute(bus, 0xE321F010)); // User shares System's SP and LR.
			Assert::AreEqual(0x03007F00u, cpu.StackPointer);
			Assert::AreEqual(RomBase, cpu.LinkRegister);
			Assert::IsFalse(cpu.HasSpsr());
			Assert::IsTrue(cpu.Execute(bus, 0xE321F011)); // User can't switch to FIQ.
			Assert::AreEqual(0x10u, cpu.GetCpsr());
		}

		TEST_METHOD(Execute_ExceptionReturnUsesBankedLRAndRestoresThumbBeforePC)
		{
			Cpu cpu;
			Bus bus;
			cpu.LinkRegister = 0x1234;
			Assert::IsTrue(cpu.Execute(bus, 0xE329F011)); // FIQ
			cpu.LinkRegister = RomBase + 7;
			cpu.Registers[0] = 0xB00000FF; // NZCV, IRQ/FIQ masks, Thumb, System
			Assert::IsTrue(cpu.Execute(bus, 0xE169F000));
			Assert::IsTrue(cpu.Execute(bus, 0xE25EF004)); // SUBS pc, lr, #4
			Assert::AreEqual(RomBase + 2, cpu.ProgramCounter);
			Assert::AreEqual(0x1234u, cpu.LinkRegister);
			Assert::AreEqual(0xB00000FFu, cpu.GetCpsr());
			Assert::IsTrue(cpu.IsThumb());
		}

		TEST_METHOD(Execute_DataProcessingRejectsOverlappingEncodings)
		{
			Cpu cpu;
			Bus bus;
			Assert::IsFalse(cpu.Execute(bus, 0xE329F000)); // Invalid processor mode
			Assert::IsFalse(cpu.Execute(bus, 0xE14F0000)); // No SPSR in System mode
			Assert::IsFalse(cpu.Execute(bus, 0xE369F01F)); // MSR SPSR_fc, #0x1F
			Assert::IsFalse(cpu.Execute(bus, 0xE25FF004)); // SUBS pc, pc, #4
			Assert::AreEqual(0u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_RegisterShiftsHandleWordBoundariesAndUseOnlyLowByte)
		{
			Bus bus;
			struct ShiftCase
			{
				uint32_t opcode, count, result;
				bool carry;
			};
			// MOVS r2, r0, <shift> r1 with both end bits of r0 set.
			const ShiftCase cases[] = {
				{ 0xE1B02110, 31, 0x80000000, false },
				{ 0xE1B02110, 32, 0, true },
				{ 0xE1B02110, 33, 0, false },
				{ 0xE1B02130, 32, 0, true },
				{ 0xE1B02130, 255, 0, false },
				{ 0xE1B02150, 1, 0xC0000000, true },
				{ 0xE1B02150, 32, 0xFFFFFFFF, true },
				{ 0xE1B02150, 255, 0xFFFFFFFF, true },
				{ 0xE1B02170, 64, 0x80000001, true },
				{ 0xE1B02170, 256, 0x80000001, false },
				{ 0xE1B02170, 258, 0x60000000, false }
			};
			for (const auto& test : cases)
			{
				Cpu cpu;
				cpu.Registers[0] = 0x80000001;
				cpu.Registers[1] = test.count;
				cpu.SetFlag(CpuFlag::Overflow, true);
				Assert::IsTrue(cpu.Execute(bus, test.opcode));
				Assert::AreEqual(test.result, cpu.Registers[2]);
				Assert::AreEqual(test.carry, cpu.GetFlag(CpuFlag::Carry));
				Assert::AreEqual(test.result == 0, cpu.GetFlag(CpuFlag::Zero));
				Assert::AreEqual((test.result >> 31) != 0, cpu.GetFlag(CpuFlag::Negative));
				Assert::IsTrue(cpu.GetFlag(CpuFlag::Overflow));
			}
		}

		TEST_METHOD(Execute_RrxConsumesCarryAndCompareUsesSubtractionCarry)
		{
			Bus bus;
			Cpu cpu;
			cpu.SetFlag(CpuFlag::Carry, true);
			cpu.Registers[0] = 2;
			Assert::IsTrue(cpu.Execute(bus, 0xE1A01060)); // MOV r1, r0, RRX
			Assert::AreEqual(0x80000001u, cpu.Registers[1]);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsTrue(cpu.Execute(bus, 0xE1B01060)); // MOVS updates carry from bit 0
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsTrue(cpu.Execute(bus, 0xE15000A0)); // CMP r0, r0, LSR #1
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Zero));
			Assert::AreEqual(2u, cpu.Registers[0]);
			Assert::AreEqual(12u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_AdcAndSbcUseIncomingCarryAtWordBoundaries)
		{
			Bus bus;
			Cpu cpu;
			cpu.Registers[1] = 0xFFFFFFFF;
			cpu.SetFlag(CpuFlag::Carry, true);
			Assert::IsTrue(cpu.Execute(bus, 0xE2B12000)); // ADCS r2, r1, #0
			Assert::AreEqual(0u, cpu.Registers[2]);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Zero));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Overflow));

			Assert::IsTrue(cpu.Execute(bus, 0xE2D23000)); // SBCS r3, r2, #0, no borrow
			Assert::AreEqual(0u, cpu.Registers[3]);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			cpu.SetFlag(CpuFlag::Carry, false);
			Assert::IsTrue(cpu.Execute(bus, 0xE2D23000)); // With borrow
			Assert::AreEqual(0xFFFFFFFFu, cpu.Registers[3]);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Negative));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Zero));
			Assert::IsTrue(cpu.Execute(bus, 0xE2B12000)); // ADCS with carry clear
			Assert::AreEqual(0xFFFFFFFFu, cpu.Registers[2]);
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Carry));
		}

		TEST_METHOD(Execute_ArithmeticWithoutSLeavesFlagsIntact)
		{
			Bus bus;
			Cpu cpu;
			cpu.SetFlag(CpuFlag::Carry, true);
			cpu.SetFlag(CpuFlag::Overflow, true);
			Assert::IsTrue(cpu.Execute(bus, 0xE2400001)); // SUB r0, r0, #1
			Assert::AreEqual(0xFFFFFFFFu, cpu.Registers[0]);
			Assert::IsTrue(cpu.Execute(bus, 0xE2A00000)); // ADC r0, r0, #0
			Assert::AreEqual(0u, cpu.Registers[0]);
			Assert::IsTrue(cpu.Execute(bus, 0xE2C00001)); // SBC r0, r0, #1
			Assert::AreEqual(0xFFFFFFFFu, cpu.Registers[0]);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Overflow));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Negative));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Zero));
			Assert::AreEqual(12u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_CompareUpdatesFlagsWithoutWritingRegisters)
		{
			Bus bus;
			Cpu cpu;
			cpu.Registers[0] = 42;
			cpu.Registers[1] = 0x80000000;
			Assert::IsTrue(cpu.Execute(bus, 0xE3510001)); // CMP r1, #1
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Overflow));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Negative));
			Assert::IsTrue(cpu.Execute(bus, 0xE3510102)); // CMP r1, #0x80000000
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Zero));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Overflow));
			Assert::AreEqual(42u, cpu.Registers[0]);
			Assert::AreEqual(0x80000000u, cpu.Registers[1]);
			Assert::AreEqual(8u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_MvnUsesCarryBeforeInversion)
		{
			Bus bus;
			Cpu cpu;
			cpu.SetFlag(CpuFlag::Overflow, true);
			Assert::IsTrue(cpu.Execute(bus, 0xE3E00000)); // MVN r0, #0
			Assert::AreEqual(0xFFFFFFFFu, cpu.Registers[0]);
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Negative));
			Assert::IsTrue(cpu.Execute(bus, 0xE3F01102)); // MVNS r1, #0x80000000
			Assert::AreEqual(0x7FFFFFFFu, cpu.Registers[1]);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Overflow));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Negative));
		}

		TEST_METHOD(Execute_AddImmediateDistinguishesCarryAndOverflow)
		{
			Cpu cpu;
			Bus bus;
			cpu.Registers[0] = 0x7FFFFFFF;
			Assert::IsTrue(cpu.Execute(bus, 0xE2900001));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Negative));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Overflow));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsTrue(cpu.Execute(bus, 0xE2900102)); // ADDS r0, r0, #0x80000000
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Zero));
			cpu.Registers[0] = 0xFFFFFFFF;
			Assert::IsTrue(cpu.Execute(bus, 0xE2900001));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Overflow));
			Assert::IsTrue(cpu.Execute(bus, 0xE2800001)); // ADD preserves flags
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Zero));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
		}

		TEST_METHOD(Tick_BundledArmRomBranchesToEntryPointAndCallsSubroutine)
		{
			GbaEmulator emulator;
			LoadArmRom(emulator);

			Assert::AreEqual(0x08000000u, emulator.GetPC());
			Assert::AreEqual(0xEA00002Eu, emulator.Tick().value());
			Assert::AreEqual(0x080000C0u, emulator.GetPC());
			Assert::AreEqual(0u, emulator.GetLR());

			Assert::AreEqual(0xEB000780u, emulator.Tick().value());
			Assert::AreEqual(0x080000C4u, emulator.GetLR());
			Assert::AreEqual(0x08001EC8u, emulator.GetPC());
			Assert::AreEqual(0x03007F00u, emulator.GetSP());
			Assert::AreEqual(0xE92D4003u, emulator.Tick().value());
			Assert::AreEqual(0x08001ECCu, emulator.GetPC());
			Assert::AreEqual(0x03007EF4u, emulator.GetSP());
			Assert::AreEqual(0x080000C4u, emulator.ReadWord(0x03007EFC).value());
			Assert::AreEqual(0xE3A00004u, emulator.Tick().value());
			Assert::AreEqual(4u, emulator.GetRegister(0));
			Assert::AreEqual(0x08001ED0u, emulator.GetPC());
			Assert::AreEqual(0xE3800B01u, emulator.ReadWord(emulator.GetPC()).value());

			emulator.Restart();
			Assert::AreEqual(0u, emulator.GetRegister(0));
			Assert::AreEqual(0x03007F00u, emulator.GetSP());
			Assert::AreEqual(0u, emulator.ReadWord(0x03007EFC).value());
			Assert::AreEqual(RomBase, emulator.GetPC());
			Assert::AreEqual(0u, emulator.GetLR());
		}

		TEST_METHOD(Execute_MoveImmediateRotatesAndReplacesDestination)
		{
			Bus bus;
			Cpu cpu;
			cpu.Registers[0] = 4;
			cpu.Registers[1] = 0xFFFFFFFF;
			cpu.Execute(bus, 0xE3A01301); // MOV r1, #0x04000000
			Assert::AreEqual(0x04000000u, cpu.Registers[1]);
			Assert::AreEqual(4u, cpu.Registers[0]);
			cpu.Execute(bus, 0xE3A0C1FF); // Rotate 0xFF right by two bits.
			Assert::AreEqual(0xC000003Fu, cpu.Registers[12]);
			Assert::AreEqual(8u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_MoveImmediateWritesSpecialRegisters)
		{
			Bus bus;
			Cpu cpu;
			cpu.Execute(bus, 0xE3A0D403);
			cpu.Execute(bus, 0xE3A0E080);
			Assert::AreEqual(0x03000000u, cpu.StackPointer);
			Assert::AreEqual(0x80u, cpu.LinkRegister);
			cpu.Execute(bus, 0xE3A0F043);
			Assert::AreEqual(0x40u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_ConditionCodesGateMovesForEveryFlagCombination)
		{
			Bus bus;
			for (uint32_t flags = 0; flags < 16; ++flags)
			{
				Cpu cpu;
				// Rotate the four-bit NZCV value right by four into CPSR bits 31-28.
				Assert::IsTrue(cpu.Execute(bus, 0xE328F200u | flags));
				const bool n = (flags & 8) != 0, z = (flags & 4) != 0;
				const bool c = (flags & 2) != 0, v = (flags & 1) != 0;
				const bool expected[] = {
					z, !z, c, !c, n, !n, v, !v, c && !z, !c || z,
					n == v, n != v, !z && n == v, z || n != v, true
				};
				for (uint32_t condition = 0; condition < 15; ++condition)
				{
					cpu.Registers[0] = 0;
					const uint32_t pc = cpu.ProgramCounter;
					Assert::IsTrue(cpu.Execute(bus, (condition << 28) | 0x03A00001u));
					Assert::AreEqual(expected[condition] ? 1u : 0u, cpu.Registers[0]);
					Assert::AreEqual(pc + 4, cpu.ProgramCounter);
				}
			}
		}

		TEST_METHOD(Execute_LogicalFlagsUseShifterCarryAndPreserveOverflow)
		{
			Bus bus;
			Cpu cpu;
			Assert::IsTrue(cpu.Execute(bus, 0xE328F203)); // C and V
			Assert::IsTrue(cpu.Execute(bus, 0xE3B00000)); // MOVS r0, #0
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Zero));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsTrue(cpu.Execute(bus, 0xE3B00102)); // MOVS r0, #0x80000000
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Negative));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Zero));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsTrue(cpu.Execute(bus, 0xE3901101)); // ORRS r1, r0, #0x40000000
			Assert::AreEqual(0xC0000000u, cpu.Registers[1]);
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Negative));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsTrue(cpu.Execute(bus, 0xE1B00080)); // MOVS r0, r0, LSL #1
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Zero));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Negative));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsTrue(cpu.GetFlag(CpuFlag::Overflow));
			Assert::IsTrue(cpu.Execute(bus, 0xE328F000)); // Clear NZCV
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Overflow));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Carry));
			Assert::IsFalse(cpu.GetFlag(CpuFlag::Zero));
		}

		TEST_METHOD(Execute_PushStoresSelectedRegistersInOrderAndWritesBackSP)
		{
			Bus bus;
			Cpu cpu;
			cpu.ProgramCounter = RomBase;
			cpu.StackPointer = 0x03008000;
			cpu.Registers[0] = 0x12345678;
			cpu.Registers[1] = 0xABCDEF01;
			cpu.Registers[12] = 0xDEADBEEF;
			cpu.LinkRegister = 0x080000C4;

			cpu.Execute(bus, 0xE92D4003); // PUSH {r0, r1, lr}
			Assert::AreEqual(0x03007FF4u, cpu.StackPointer);
			Assert::AreEqual(0x12345678u, bus.ReadWord(cpu.StackPointer).value());
			Assert::AreEqual(0xABCDEF01u, bus.ReadWord(cpu.StackPointer + 4).value());
			Assert::AreEqual(0x080000C4u, bus.ReadWord(cpu.StackPointer + 8).value());
			Assert::AreEqual(0x080000C4u, cpu.LinkRegister);

			cpu.Execute(bus, 0xE92D1002); // PUSH {r1, r12}
			Assert::AreEqual(0x03007FECu, cpu.StackPointer);
			Assert::AreEqual(0xABCDEF01u, bus.ReadWord(cpu.StackPointer).value());
			Assert::AreEqual(0xDEADBEEFu, bus.ReadWord(cpu.StackPointer + 4).value());
			Assert::AreEqual(RomBase + 8, cpu.ProgramCounter);
		}

		TEST_METHOD(Bus_WritesOnlyCompleteWordsInInternalRam)
		{
			Bus bus;
			bus.LoadRom(std::vector<uint8_t>(CartridgeHeaderEnd, 0xAB));
			bus.WriteWord(RomBase, 0);
			Assert::AreEqual(0xABABABABu, bus.ReadWord(RomBase).value());
			bus.WriteWord(0x03000000, 0x11223344);
			Assert::AreEqual(0x00112233u, bus.ReadWord(0x03000001).value());
			bus.WriteWord(0x03007FFD, 0xFFFFFFFF);
			Assert::AreEqual(0u, bus.ReadWord(0x03007FFC).value());
			Assert::IsFalse(bus.ReadWord(0x03007FFD).has_value());
			Assert::IsFalse(bus.ReadWord(0x02FFFFFF).has_value());
		}

		TEST_METHOD(Execute_BlockStoreWithoutWritebackPreservesStackPointer)
		{
			Bus bus;
			Cpu cpu;
			cpu.StackPointer = 0x03007F00;
			cpu.Registers[0] = 0xFF;
			Assert::IsTrue(cpu.Execute(bus, 0x092D0001)); // PUSHEQ skipped with Z clear
			Assert::AreEqual(0u, bus.ReadWord(0x03007EFC).value());
			cpu.Registers[12] = 0x04000210;
			Assert::IsFalse(cpu.Execute(bus, 0xE92C0001)); // STMDB r12, {r0} to unsupported I/O
			Assert::IsTrue(cpu.Execute(bus, 0xE90D0001)); // STMDB sp, {r0}
			Assert::AreEqual(0x03007F00u, cpu.StackPointer);
			Assert::AreEqual(0xFFu, bus.ReadWord(0x03007EFC).value());
			Assert::AreEqual(8u, cpu.ProgramCounter);
		}

		TEST_METHOD(Execute_BackwardBranchWithLinkReplacesLRAndPlainBranchPreservesIt)
		{
			Bus bus;
			Cpu cpu;
			cpu.ProgramCounter = RomBase + 8;
			cpu.LinkRegister = 0x12345678;

			cpu.Execute(bus, 0xEBFFFFFC);
			Assert::AreEqual(RomBase, cpu.ProgramCounter);
			Assert::AreEqual(RomBase + 12, cpu.LinkRegister);

			cpu.Execute(bus, 0xEA000000);
			Assert::AreEqual(RomBase + 8, cpu.ProgramCounter);
			Assert::AreEqual(RomBase + 12, cpu.LinkRegister);
		}

		TEST_METHOD(Tick_BranchesRelativeToCurrentInstructionInBothDirections)
		{
			GbaEmulator emulator;
			std::vector<uint8_t> rom(CartridgeHeaderEnd);
			rom[3] = 0xEA;  // B +0 at offset 0 targets offset 8.
			rom[8] = 0xFC;
			rom[9] = 0xFF;
			rom[10] = 0xFF;
			rom[11] = 0xEA; // B -4 words at offset 8 targets offset 0.
			Assert::IsTrue(emulator.LoadRom(rom));

			emulator.Tick();
			Assert::AreEqual(RomBase + 8, emulator.GetPC());
			emulator.Tick();
			Assert::AreEqual(RomBase, emulator.GetPC());
			Assert::IsTrue(emulator.IsRunning());
		}

		TEST_METHOD(NesGba_PassesPipelineCheck1)
		{
			VerifyNesChecksBefore(0x170, L"pipeline");
		}

		TEST_METHOD(NoneGba_DisplaysAllTestsPassed)
		{
			VerifySaveRom(NoneSave, false);
		}

		TEST_METHOD(NoneGba_InvertingFinalConditionReportsFailure2)
		{
			VerifySaveRom(NoneSave, true);
		}

		TEST_METHOD(SramGba_DisplaysAllTestsPassed)
		{
			VerifySaveRom(SramSave, false);
		}

		TEST_METHOD(SramGba_InvertingFinalConditionReportsFailure9)
		{
			VerifySaveRom(SramSave, true);
		}

		TEST_METHOD(Flash64Gba_DisplaysAllTestsPassed)
		{
			VerifySaveRom(Flash64Save, false);
		}

		TEST_METHOD(Flash64Gba_InvertingFinalConditionReportsFailure11)
		{
			VerifySaveRom(Flash64Save, true);
		}

		TEST_METHOD(Flash128Gba_DisplaysAllTestsPassed)
		{
			VerifySaveRom(Flash128Save, false);
		}

		TEST_METHOD(Flash128Gba_InvertingFinalConditionReportsFailure12)
		{
			VerifySaveRom(Flash128Save, true);
		}

		TEST_METHOD(Bus_Flash128SwitchesBetweenTwo64KBBanks)
		{
			Bus bus = FlashBus("FLASH1M_V103");
			Assert::IsTrue(bus.Save.Type() == SaveType::Flash128);
			SendFlashCommand(bus, 0x90);
			Assert::AreEqual(0x62u, uint32_t(bus.ReadByte(0x0E000000).value()));
			Assert::AreEqual(0x13u, uint32_t(bus.ReadByte(0x0E000001).value()));
			SendFlashCommand(bus, 0xF0);

			SendFlashCommand(bus, 0xA0);
			Assert::IsTrue(bus.WriteByte(0x0E001234, 0x11));
			SendFlashCommand(bus, 0xB0);
			Assert::IsTrue(bus.WriteByte(0x0E000000, 1));
			Assert::AreEqual(0xFFu, uint32_t(bus.ReadByte(0x0E001234).value()));
			SendFlashCommand(bus, 0xA0);
			Assert::IsTrue(bus.WriteByte(0x0E001234, 0x22));

			// Sector erase stays in the selected bank. Chip erase clears both.
			SendFlashCommand(bus, 0xB0);
			Assert::IsTrue(bus.WriteByte(0x0E000000, 0));
			Assert::AreEqual(0x11u, uint32_t(bus.ReadByte(0x0E001234).value()));
			SendFlashCommand(bus, 0x80);
			SendFlashCommand(bus, 0x30, 0x0E001000);
			Assert::AreEqual(0xFFu, uint32_t(bus.ReadByte(0x0E001234).value()));
			SendFlashCommand(bus, 0xB0);
			Assert::IsTrue(bus.WriteByte(0x0E000000, 1));
			Assert::AreEqual(0x22u, uint32_t(bus.ReadByte(0x0E001234).value()));

			// A restart selects bank 0 again.
			bus.Reset();
			Assert::AreEqual(0xFFu, uint32_t(bus.ReadByte(0x0E001234).value()));
			SendFlashCommand(bus, 0x80);
			SendFlashCommand(bus, 0x10);
			SendFlashCommand(bus, 0xB0);
			Assert::IsTrue(bus.WriteByte(0x0E000000, 1));
			Assert::AreEqual(0xFFu, uint32_t(bus.ReadByte(0x0E001234).value()));

			// 64 KB flash has one bank and ignores 0xB0.
			Bus small = FlashBus("FLASH_V126");
			SendFlashCommand(small, 0xB0);
			Assert::IsTrue(small.WriteByte(0x0E000000, 1));
			SendFlashCommand(small, 0xA0);
			Assert::IsTrue(small.WriteByte(0x0E000000, 0x33));
			Assert::AreEqual(0x33u, uint32_t(small.ReadByte(0x0E000000).value()));
		}

		static void SendFlashCommand(Bus& bus, uint8_t command, uint32_t address = 0x0E005555)
		{
			Assert::IsTrue(bus.WriteByte(0x0E005555, 0xAA));
			Assert::IsTrue(bus.WriteByte(0x0E002AAA, 0x55));
			Assert::IsTrue(bus.WriteByte(address, command));
		}

		static Bus FlashBus(const char* library)
		{
			std::vector<uint8_t> rom(CartridgeHeaderEnd + 16);
			std::memcpy(rom.data() + CartridgeHeaderEnd, library, std::strlen(library));
			Bus bus;
			bus.LoadRom(rom);
			return bus;
		}

		TEST_METHOD(Bus_FlashWritesOnlyAfterTheCommandSequence)
		{
			Bus bus = FlashBus("FLASH512_V131");
			Assert::IsTrue(bus.Save.Type() == SaveType::Flash64);

			// A plain write, or a broken sequence, changes nothing.
			Assert::IsTrue(bus.WriteByte(0x0E000010, 0x12));
			Assert::IsTrue(bus.WriteByte(0x0E005555, 0xAA));
			Assert::IsTrue(bus.WriteByte(0x0E002AAB, 0x55));
			Assert::IsTrue(bus.WriteByte(0x0E005555, 0xA0));
			Assert::IsTrue(bus.WriteByte(0x0E000010, 0x12));
			Assert::AreEqual(uint8_t(0xFF), bus.ReadByte(0x0E000010).value());

			// 0xA0 programs exactly one byte, anywhere in the 64 KB window.
			SendFlashCommand(bus, 0xA0);
			Assert::IsTrue(bus.WriteByte(0x0F01FFFF, 0x34));
			Assert::IsTrue(bus.WriteByte(0x0E000010, 0x56));
			Assert::AreEqual(uint8_t(0x34), bus.ReadByte(0x0E00FFFF).value());
			Assert::AreEqual(uint8_t(0xFF), bus.ReadByte(0x0E000010).value());
		}

		TEST_METHOD(Bus_FlashIdentifiesItselfAndErasesSectorsOrTheChip)
		{
			Bus bus = FlashBus("FLASH_V126");
			for (uint32_t offset : { 0x0000u, 0x0FFFu, 0x1000u, 0xFFFFu })
			{
				SendFlashCommand(bus, 0xA0);
				Assert::IsTrue(bus.WriteByte(0x0E000000 + offset, 0x00));
			}

			// ID mode shows the Panasonic chip at offsets 0 and 1.
			SendFlashCommand(bus, 0x90);
			Assert::AreEqual(0x32u, uint32_t(bus.ReadByte(0x0E000000).value()));
			Assert::AreEqual(0x1Bu, uint32_t(bus.ReadByte(0x0E000001).value()));
			SendFlashCommand(bus, 0xF0);
			Assert::AreEqual(0u, uint32_t(bus.ReadByte(0x0E000000).value()));

			// Erase needs 0x80 first. Sector erase clears the 4 KB around its address.
			SendFlashCommand(bus, 0x30, 0x0E000123);
			Assert::AreEqual(0u, uint32_t(bus.ReadByte(0x0E000000).value()));
			SendFlashCommand(bus, 0x80);
			SendFlashCommand(bus, 0x30, 0x0E000123);
			Assert::AreEqual(0xFFu, uint32_t(bus.ReadByte(0x0E000000).value()));
			Assert::AreEqual(0xFFu, uint32_t(bus.ReadByte(0x0E000FFF).value()));
			Assert::AreEqual(0u, uint32_t(bus.ReadByte(0x0E001000).value()));

			// A restart leaves ID mode and keeps the data.
			SendFlashCommand(bus, 0x90);
			bus.Reset();
			Assert::AreEqual(0u, uint32_t(bus.ReadByte(0x0E001000).value()));

			SendFlashCommand(bus, 0x10);
			Assert::AreEqual(0u, uint32_t(bus.ReadByte(0x0E00FFFF).value()));
			SendFlashCommand(bus, 0x80);
			SendFlashCommand(bus, 0x10);
			Assert::AreEqual(0xFFu, uint32_t(bus.ReadByte(0x0E001000).value()));
			Assert::AreEqual(0xFFu, uint32_t(bus.ReadByte(0x0E00FFFF).value()));
		}

		TEST_METHOD(Bus_SramHolds32KBOnAnEightBitBusAndKeepsItOnRestart)
		{
			std::vector<uint8_t> rom(CartridgeHeaderEnd + 16);
			std::memcpy(rom.data() + CartridgeHeaderEnd, "SRAM_V113", 9);
			Bus bus;
			bus.LoadRom(rom);
			Assert::IsTrue(bus.Save.Type() == SaveType::Sram);
			Assert::AreEqual(uint8_t(0xFF), bus.ReadByte(0x0E000000).value());

			// Stores write the byte that lines up with the address.
			Assert::IsTrue(bus.StoreWord(0x0E000001, 0xAABBCCDD));
			Assert::IsTrue(bus.StoreHalfword(0x0E000003, 0xAABB));
			Assert::AreEqual(uint8_t(0xFF), bus.ReadByte(0x0E000000).value());
			Assert::AreEqual(uint8_t(0xCC), bus.ReadByte(0x0E000001).value());
			Assert::AreEqual(uint8_t(0xFF), bus.ReadByte(0x0E000002).value());
			Assert::AreEqual(uint8_t(0xAA), bus.ReadByte(0x0E000003).value());

			// 32 KB repeats every 32 KB and in 0x0F. Loads repeat the byte.
			Assert::AreEqual(0xCCCCCCCCu, bus.ReadArmData(0x0E008001, false, RomBase).value());
			Assert::AreEqual(0xAAAAu, uint32_t(bus.LoadHalfword(0x0F010003).value()));
			Assert::IsTrue(bus.WriteByte(0x0FFFFFFF, 0x42));
			Assert::AreEqual(uint8_t(0x42), bus.ReadByte(0x0E007FFF).value());

			// SRAM is battery backed: a restart keeps it, a new ROM starts erased.
			bus.Reset();
			Assert::AreEqual(uint8_t(0x42), bus.ReadByte(0x0E007FFF).value());
			bus.LoadRom(rom);
			Assert::AreEqual(uint8_t(0xFF), bus.ReadByte(0x0E007FFF).value());
		}

		TEST_METHOD(SaveMemory_TracksChangesTheGameMakes)
		{
			Bus sram = FlashBus("SRAM_V113");
			Assert::IsFalse(sram.Save.Changed());
			Assert::IsTrue(sram.WriteByte(0x0E000010, 0x12));
			Assert::IsTrue(sram.Save.Changed());
			sram.Save.ClearChanged();
			Assert::IsFalse(sram.Save.Changed());

			// Flash commands that leave the data alone are not changes.
			Bus flash = FlashBus("FLASH1M_V103");
			SendFlashCommand(flash, 0x90);
			SendFlashCommand(flash, 0xF0);
			SendFlashCommand(flash, 0xB0);
			Assert::IsTrue(flash.WriteByte(0x0E000000, 1));
			Assert::IsFalse(flash.Save.Changed());

			SendFlashCommand(flash, 0xA0);
			Assert::IsTrue(flash.WriteByte(0x0E000010, 0x34));
			Assert::IsTrue(flash.Save.Changed());
			Assert::AreEqual(uint8_t(0x34), flash.Save.Data()[0x10010]);

			flash.Save.ClearChanged();
			SendFlashCommand(flash, 0x80);
			SendFlashCommand(flash, 0x30, 0x0E000000);
			Assert::IsTrue(flash.Save.Changed());

			flash.Save.ClearChanged();
			SendFlashCommand(flash, 0x80);
			SendFlashCommand(flash, 0x10);
			Assert::IsTrue(flash.Save.Changed());
		}

		TEST_METHOD(SaveMemory_LoadFillsFromTheStartAndLeavesTheRestErased)
		{
			Bus bus = FlashBus("FLASH512_V131");
			Assert::IsTrue(bus.WriteByte(0x0E005555, 0xAA)); // Leaves the unlock sequence started.
			const std::vector<uint8_t> partial = { 1, 2, 3 };
			bus.Save.Load(partial);
			Assert::AreEqual(size_t(64 * 1024), bus.Save.Data().size());
			Assert::AreEqual(uint8_t(3), bus.ReadByte(0x0E000002).value());
			Assert::AreEqual(uint8_t(0xFF), bus.ReadByte(0x0E000003).value());
			Assert::IsFalse(bus.Save.Changed());

			// A longer file fills the memory and the rest is ignored.
			std::vector<uint8_t> longer(64 * 1024 + 16, 0x5A);
			bus.Save.Load(longer);
			Assert::AreEqual(size_t(64 * 1024), bus.Save.Data().size());
			Assert::AreEqual(uint8_t(0x5A), bus.ReadByte(0x0E00FFFF).value());

			// Loading into a cartridge with no save memory does nothing.
			Bus none = FlashBus("NONE");
			none.Save.Load(partial);
			Assert::IsTrue(none.Save.Data().empty());
			Assert::AreEqual(uint8_t(0xFF), none.ReadByte(0x0E000000).value());
		}

		static std::vector<uint8_t> RomWithLibrary(const char* library)
		{
			std::vector<uint8_t> rom(CartridgeHeaderEnd + 16);
			std::memcpy(rom.data() + CartridgeHeaderEnd, library, std::strlen(library));
			return rom;
		}

		static std::filesystem::path TemporarySavePath(std::wstring_view name)
		{
			auto path = std::filesystem::temp_directory_path() / std::format(L"RetroGBm-{}.sav", name);
			std::filesystem::remove(path);
			return path;
		}

		TEST_METHOD(GbaEmulator_SaveFileRoundTripsAndClearsChanged)
		{
			const auto path = TemporarySavePath(L"RoundTrip");
			std::vector<uint8_t> data(128 * 1024);
			for (size_t i = 0; i < data.size(); ++i) data[i] = static_cast<uint8_t>(i * 7);

			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(RomWithLibrary("FLASH1M_V103")));
			Assert::IsTrue(emulator.GetSaveType() == SaveType::Flash128);
			// No file yet: the memory stays erased.
			Assert::IsFalse(emulator.LoadSaveFile(path));
			Assert::AreEqual(uint8_t(0xFF), emulator.SaveData()[0]);

			emulator.LoadSaveData(data);
			Assert::IsTrue(emulator.WriteSaveFile(path));
			Assert::IsFalse(emulator.SaveChanged());
			Assert::AreEqual(uintmax_t(data.size()), std::filesystem::file_size(path));
			Assert::IsFalse(std::filesystem::exists(std::filesystem::path(path) += ".tmp"));

			// A new session reads it back, and a restart keeps it.
			GbaEmulator next;
			Assert::IsTrue(next.LoadRom(RomWithLibrary("FLASH1M_V103")));
			Assert::IsTrue(next.LoadSaveFile(path));
			next.Restart();
			Assert::IsTrue(std::ranges::equal(data, next.SaveData()));
			Assert::IsFalse(next.SaveChanged());

			// Writing again replaces the old file.
			data[0] = 0x42;
			next.LoadSaveData(data);
			Assert::IsTrue(next.WriteSaveFile(path));
			std::ifstream file(path, std::ios::binary);
			Assert::AreEqual(0x42, file.get());
			file.close();
			std::filesystem::remove(path);
		}

		TEST_METHOD(GbaEmulator_NoSaveMemoryReadsAndWritesNoFile)
		{
			const auto path = TemporarySavePath(L"NoSave");
			std::ofstream(path, std::ios::binary).put(0x12);

			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(RomWithLibrary("NONE")));
			Assert::IsFalse(emulator.LoadSaveFile(path));
			std::filesystem::remove(path);
			Assert::IsFalse(emulator.WriteSaveFile(path));
			Assert::IsFalse(std::filesystem::exists(path));
		}

		static void SendEepromBits(Bus& bus, uint64_t bits, int count, uint32_t address = 0x0D000000)
		{
			for (int i = count - 1; i >= 0; --i)
			{
				Assert::IsTrue(bus.WriteHalfword(address, static_cast<uint16_t>((bits >> i) & 1)));
			}
		}

		static void WriteEepromBlock(Bus& bus, int addressBits, uint32_t block, uint64_t data, uint32_t address = 0x0D000000)
		{
			SendEepromBits(bus, 0b10, 2, address);
			SendEepromBits(bus, block, addressBits, address);
			SendEepromBits(bus, data, 64, address);
			SendEepromBits(bus, 0, 1, address);
		}

		static uint64_t ReadEepromBlock(Bus& bus, int addressBits, uint32_t block, uint32_t address = 0x0D000000)
		{
			SendEepromBits(bus, 0b11, 2, address);
			SendEepromBits(bus, block, addressBits, address);
			SendEepromBits(bus, 0, 1, address);
			// 4 unused bits come first, then the block's 64 bits.
			for (int i = 0; i < 4; ++i) Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(address).value()));
			uint64_t data = 0;
			for (int i = 0; i < 64; ++i) data = (data << 1) | bus.ReadHalfword(address).value();
			return data;
		}

		TEST_METHOD(Eeprom_512BytesWritesAndReadsBlocksBitByBit)
		{
			Bus bus = FlashBus("EEPROM_V124");
			Assert::IsTrue(bus.Save.Type() == SaveType::Eeprom);
			// The size is unknown until a request's length shows it.
			Assert::IsTrue(bus.Save.Data().empty());
			Assert::AreEqual(size_t(8 * 1024), bus.Save.Capacity());
			bus.Save.BeginEepromTransfer(73);
			Assert::AreEqual(size_t(512), bus.Save.Data().size());

			// Idle zeros before a request are ignored.
			SendEepromBits(bus, 0, 3);
			WriteEepromBlock(bus, 6, 5, 0x0123456789ABCDEF);
			Assert::IsTrue(bus.Save.Changed());
			// Writes finish at once: the status reads ready.
			Assert::AreEqual(1u, uint32_t(bus.ReadHalfword(0x0D000000).value()));
			const auto data = bus.Save.Data();
			Assert::AreEqual(uint8_t(0x01), data[5 * 8]);
			Assert::AreEqual(uint8_t(0xEF), data[5 * 8 + 7]);
			Assert::AreEqual(uint8_t(0xFF), data[4 * 8 + 7]);

			// Anywhere in 0x0D reaches it, and the reply ends in ready bits.
			Assert::AreEqual(0x0123456789ABCDEFull, ReadEepromBlock(bus, 6, 5, 0x0DABCDE0));
			Assert::AreEqual(1u, uint32_t(bus.ReadHalfword(0x0D000000).value()));
			Assert::AreEqual(0xFFFFFFFFFFFFFFFFull, ReadEepromBlock(bus, 6, 63));

			// Bytes don't reach it. A restart drops a half-sent request and keeps the data.
			Assert::IsTrue(bus.WriteByte(0x0D000000, 1));
			SendEepromBits(bus, 0b10, 2);
			bus.Reset();
			Assert::AreEqual(0x0123456789ABCDEFull, ReadEepromBlock(bus, 6, 5));
		}

		TEST_METHOD(Eeprom_8KBUsesTheLow10Of14AddressBits)
		{
			Bus bus = FlashBus("EEPROM_V124");
			bus.Save.BeginEepromTransfer(17);
			Assert::AreEqual(size_t(8 * 1024), bus.Save.Data().size());
			// Once known, later lengths don't change the size.
			bus.Save.BeginEepromTransfer(9);
			Assert::AreEqual(size_t(8 * 1024), bus.Save.Data().size());

			WriteEepromBlock(bus, 14, 0x3FFF, 0xFEDCBA9876543210);
			Assert::AreEqual(uint8_t(0xFE), bus.Save.Data()[0x3FF * 8]);
			Assert::AreEqual(0xFEDCBA9876543210ull, ReadEepromBlock(bus, 14, 0x03FF));
		}

		TEST_METHOD(Eeprom_WithoutAnyLengthToGoByAssumes512Bytes)
		{
			Bus bus = FlashBus("EEPROM_V122");
			WriteEepromBlock(bus, 6, 1, 0x1122334455667788);
			Assert::AreEqual(size_t(512), bus.Save.Data().size());
			Assert::AreEqual(uint8_t(0x11), bus.Save.Data()[8]);
		}

		TEST_METHOD(Eeprom_Dma3RequestLengthSetsTheSize)
		{
			Bus bus = FlashBus("EEPROM_V124");
			// A write request for block 2 as DMA3 sends it, one halfword per bit.
			std::vector<uint16_t> request = { 1, 0 };
			for (int i = 13; i >= 0; --i) request.push_back((2 >> i) & 1);
			for (int i = 63; i >= 0; --i) request.push_back(static_cast<uint16_t>((0xA5A5A5A55A5A5A5Aull >> i) & 1));
			request.push_back(0);
			Assert::AreEqual(size_t(81), request.size());
			for (size_t i = 0; i < request.size(); ++i) Assert::IsTrue(bus.WriteHalfword(0x02000000 + 2 * uint32_t(i), request[i]));

			const auto dma3 = [&bus](uint32_t source, uint32_t destination, uint16_t count)
			{
				Assert::IsTrue(bus.WriteWord(0x040000D4, source));
				Assert::IsTrue(bus.WriteWord(0x040000D8, destination));
				Assert::IsTrue(bus.WriteHalfword(0x040000DC, count));
				Assert::IsTrue(bus.WriteHalfword(0x040000DE, 0x8000)); // Now, halfwords, both incrementing
			};
			dma3(0x02000000, 0x0D000000, 81);
			Assert::AreEqual(size_t(8 * 1024), bus.Save.Data().size());
			Assert::AreEqual(uint8_t(0xA5), bus.Save.Data()[2 * 8]);

			// Read it back the same way: a 17-bit request, then 68 halfwords.
			std::vector<uint16_t> read = { 1, 1 };
			for (int i = 13; i >= 0; --i) read.push_back((2 >> i) & 1);
			read.push_back(0);
			for (size_t i = 0; i < read.size(); ++i) Assert::IsTrue(bus.WriteHalfword(0x02001000 + 2 * uint32_t(i), read[i]));
			dma3(0x02001000, 0x0D000000, 17);
			dma3(0x0D000000, 0x02002000, 68);
			uint64_t data = 0;
			for (uint32_t i = 4; i < 68; ++i) data = (data << 1) | bus.ReadHalfword(0x02002000 + 2 * i).value();
			Assert::AreEqual(0xA5A5A5A55A5A5A5Aull, data);
		}

		TEST_METHOD(Eeprom_LargeRomsLeaveOnlyTheTop256BytesOf0x0D)
		{
			std::vector<uint8_t> rom(16 * 1024 * 1024 + 0x200);
			std::memcpy(rom.data() + CartridgeHeaderEnd, "EEPROM_V124", 11);
			rom[16 * 1024 * 1024] = 0x34;
			Bus bus;
			bus.LoadRom(rom);
			Assert::AreEqual(0x34u, uint32_t(bus.ReadHalfword(0x0D000000).value()));
			WriteEepromBlock(bus, 6, 0, 0x8000000000000001, 0x0DFFFF00);
			Assert::AreEqual(0x8000000000000001ull, ReadEepromBlock(bus, 6, 0, 0x0DFFFFFE));
		}

		TEST_METHOD(Eeprom_SaveFileSetsTheSize)
		{
			Bus small = FlashBus("EEPROM_V124");
			std::vector<uint8_t> data(512, 0x00);
			data[8] = 0x80;
			small.Save.Load(data);
			Assert::AreEqual(size_t(512), small.Save.Data().size());
			Assert::AreEqual(0x8000000000000000ull, ReadEepromBlock(small, 6, 1));

			Bus large = FlashBus("EEPROM_V124");
			data.resize(8 * 1024, 0x11);
			large.Save.Load(data);
			Assert::AreEqual(size_t(8 * 1024), large.Save.Data().size());
			Assert::AreEqual(0x1111111111111111ull, ReadEepromBlock(large, 14, 1023));

			// No file data leaves the size to the game.
			Bus none = FlashBus("EEPROM_V124");
			none.Save.Load({});
			Assert::IsTrue(none.Save.Data().empty());
		}

		TEST_METHOD(GbaEmulator_EepromSaveFileKeepsItsSize)
		{
			const auto path = TemporarySavePath(L"Eeprom");
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(RomWithLibrary("EEPROM_V124")));
			// Nothing to write until the size is known.
			Assert::IsFalse(emulator.WriteSaveFile(path));
			Assert::IsFalse(std::filesystem::exists(path));

			std::vector<uint8_t> data(8 * 1024, 0x5A);
			emulator.LoadSaveData(data);
			Assert::IsTrue(emulator.WriteSaveFile(path));
			Assert::AreEqual(uintmax_t(8 * 1024), std::filesystem::file_size(path));

			GbaEmulator next;
			Assert::IsTrue(next.LoadRom(RomWithLibrary("EEPROM_V124")));
			Assert::IsTrue(next.LoadSaveFile(path));
			Assert::IsTrue(std::ranges::equal(data, next.SaveData()));
			std::filesystem::remove(path);
		}

		static std::vector<uint8_t> ClockRom(const char* save = "FLASH1M_V103")
		{
			std::vector<uint8_t> rom(0x200);
			rom[0xC4] = 0xCD;
			rom[0xC5] = 0xAB;
			std::memcpy(rom.data() + 0x100, save, std::strlen(save));
			std::memcpy(rom.data() + 0x120, "SIIRTC_V001", 11);
			return rom;
		}

		// 2024-01-15 12:00:00 UTC, away from any daylight saving change.
		static std::chrono::system_clock::time_point ClockTime(int64_t seconds = 0)
		{
			return std::chrono::system_clock::from_time_t(static_cast<std::time_t>(1705320000 + seconds));
		}

		static Bus ClockBus(int64_t* seconds)
		{
			Bus bus;
			bus.LoadRom(ClockRom());
			bus.Clock.Now = [seconds] { return ClockTime(*seconds); };
			return bus;
		}

		// Drives the clock's pins as games do: SCK is bit 0, SIO bit 1, CS bit 2.
		struct RtcPins
		{
			Bus& bus;
			void Pins(uint16_t pins) { Assert::IsTrue(bus.WriteHalfword(0x080000C4, pins)); }
			void Begin()
			{
				Assert::IsTrue(bus.WriteHalfword(0x080000C8, 1));
				Assert::IsTrue(bus.WriteHalfword(0x080000C6, 7));
				Pins(1);
				Pins(5);
			}
			void End() { Pins(1); }
			void Send(uint8_t value)
			{
				for (int i = 0; i < 8; ++i)
				{
					const uint16_t sio = static_cast<uint16_t>(((value >> i) & 1) << 1);
					Pins(4 | sio);
					Pins(5 | sio);
				}
			}
			uint8_t Receive()
			{
				Assert::IsTrue(bus.WriteHalfword(0x080000C6, 5)); // SIO is the chip's
				uint8_t value = 0;
				for (int i = 0; i < 8; ++i)
				{
					Pins(4);
					Pins(5);
					value |= static_cast<uint8_t>(((bus.ReadHalfword(0x080000C4).value() >> 1) & 1) << i);
				}
				Assert::IsTrue(bus.WriteHalfword(0x080000C6, 7));
				return value;
			}
			std::array<uint8_t, 7> ReadDateTime()
			{
				Begin();
				Send(0xA6);
				std::array<uint8_t, 7> time = {};
				for (auto& byte : time) byte = Receive();
				End();
				return time;
			}
			void Command(uint8_t command, std::initializer_list<uint8_t> bytes = {})
			{
				Begin();
				Send(command);
				for (uint8_t byte : bytes) Send(byte);
				End();
			}
			uint8_t ReadControl()
			{
				Begin();
				Send(0xC6);
				const uint8_t value = Receive();
				End();
				return value;
			}
		};

		static uint8_t Bcd(int value) { return static_cast<uint8_t>((value / 10) << 4 | (value % 10)); }

		TEST_METHOD(Rtc_ReadsTheHostsLocalTimeInBcd)
		{
			int64_t seconds = 0;
			Bus bus = ClockBus(&seconds);
			Assert::IsTrue(bus.Clock.Present());
			const std::time_t unix = std::chrono::system_clock::to_time_t(ClockTime());
			std::tm local = {};
			localtime_s(&local, &unix);
			const std::array<uint8_t, 7> expected = {
				Bcd(local.tm_year - 100), Bcd(local.tm_mon + 1), Bcd(local.tm_mday), Bcd(local.tm_wday),
				Bcd(local.tm_hour), Bcd(local.tm_min), Bcd(local.tm_sec) };

			RtcPins rtc{ bus };
			Assert::IsTrue(expected == rtc.ReadDateTime());
			Assert::AreEqual(0x40u, uint32_t(rtc.ReadControl()));

			// The time command gives the last three.
			rtc.Begin();
			rtc.Send(0xE6);
			for (int i = 4; i < 7; ++i) Assert::AreEqual(uint32_t(expected[i]), uint32_t(rtc.Receive()));
			rtc.End();
		}

		TEST_METHOD(Rtc_GameSetsTheTimeAndItKeepsRunning)
		{
			int64_t seconds = 0;
			Bus bus = ClockBus(&seconds);
			RtcPins rtc{ bus };
			// 2024-02-29 13:45:30. The weekday sent is ignored: it's a Thursday.
			rtc.Command(0x26, { 0x24, 0x02, 0x29, 0x00, 0x13, 0x45, 0x30 });
			Assert::IsTrue(bus.Clock.Changed());
			const std::array<uint8_t, 7> set = { 0x24, 0x02, 0x29, 0x04, 0x13, 0x45, 0x30 };
			Assert::IsTrue(set == rtc.ReadDateTime());

			seconds = 90;
			const std::array<uint8_t, 7> later = { 0x24, 0x02, 0x29, 0x04, 0x13, 0x47, 0x00 };
			Assert::IsTrue(later == rtc.ReadDateTime());

			// The time command keeps the date. Invalid times are ignored.
			rtc.Command(0x66, { 0x23, 0x59, 0x58 });
			rtc.Command(0x26, { 0x24, 0x13, 0x01, 0x00, 0x00, 0x00, 0x00 });
			rtc.Command(0x26, { 0x23, 0x02, 0x29, 0x00, 0x00, 0x00, 0x00 });
			seconds = 93;
			const std::array<uint8_t, 7> midnight = { 0x24, 0x03, 0x01, 0x05, 0x00, 0x00, 0x01 };
			Assert::IsTrue(midnight == rtc.ReadDateTime());
		}

		TEST_METHOD(Rtc_ControlPicks12Or24HourModeAndResetClearsIt)
		{
			int64_t seconds = 0;
			Bus bus = ClockBus(&seconds);
			RtcPins rtc{ bus };
			rtc.Command(0x26, { 0x24, 0x01, 0x15, 0x00, 0x13, 0x00, 0x00 });

			// Bit 7 is the chip's power flag, which writes can't set.
			rtc.Command(0x46, { 0x80 });
			Assert::AreEqual(0u, uint32_t(rtc.ReadControl()));
			Assert::AreEqual(0x01u, uint32_t(rtc.ReadDateTime()[4]));
			rtc.Command(0x46, { 0x40 });
			Assert::AreEqual(0x13u, uint32_t(rtc.ReadDateTime()[4]));

			// Reset clears the control register and, as in mGBA, keeps the time.
			rtc.Command(0x06);
			Assert::AreEqual(0u, uint32_t(rtc.ReadControl()));
			Assert::AreEqual(0x15u, uint32_t(rtc.ReadDateTime()[2]));

			// Bytes that aren't commands do nothing.
			rtc.Command(0x27, { 0x00 });
			Assert::AreEqual(0u, uint32_t(rtc.ReadControl()));
		}

		TEST_METHOD(Rtc_PortReadsAsRomUntilMadeReadable)
		{
			int64_t seconds = 0;
			Bus bus = ClockBus(&seconds);
			Assert::AreEqual(0xABCDu, uint32_t(bus.ReadHalfword(0x080000C4).value()));
			Assert::IsTrue(bus.WriteHalfword(0x080000C6, 5));
			Assert::IsTrue(bus.WriteHalfword(0x080000C4, 0xF));
			Assert::AreEqual(0xABCDu, uint32_t(bus.ReadHalfword(0x080000C4).value()));

			// Readable: data shows the driven pins, direction reads back. A word
			// store sets data and direction together.
			Assert::IsTrue(bus.WriteWord(0x080000C8, 1));
			Assert::AreEqual(5u, uint32_t(bus.ReadHalfword(0x080000C4).value()));
			Assert::AreEqual(5u, uint32_t(bus.ReadHalfword(0x080000C6).value()));
			Assert::AreEqual(1u, uint32_t(bus.ReadHalfword(0x080000C8).value()));
			Assert::IsTrue(bus.WriteWord(0x080000C4, 0x00070001));
			Assert::AreEqual(7u, uint32_t(bus.ReadHalfword(0x080000C6).value()));
			Assert::AreEqual(1u, uint32_t(bus.ReadHalfword(0x080000C4).value()));

			// A restart makes it unreadable again.
			bus.Reset();
			Assert::AreEqual(0xABCDu, uint32_t(bus.ReadHalfword(0x080000C4).value()));

			// A cartridge without a clock has no port.
			std::vector<uint8_t> rom = ClockRom();
			std::fill_n(rom.begin() + 0x120, 11, uint8_t(0));
			Bus plain;
			plain.LoadRom(rom);
			Assert::IsFalse(plain.Clock.Present());
			Assert::IsTrue(plain.WriteHalfword(0x080000C8, 1));
			Assert::AreEqual(0xABCDu, uint32_t(plain.ReadHalfword(0x080000C4).value()));
		}

		TEST_METHOD(Rtc_SaveKeepsMgbasLayoutAndCatchesUpOnLoad)
		{
			int64_t seconds = 0;
			Bus bus = ClockBus(&seconds);
			RtcPins rtc{ bus };
			rtc.Command(0x26, { 0x24, 0x02, 0x29, 0x00, 0x13, 0x45, 0x30 });
			rtc.Command(0x46, { 0x00 });
			const auto saved = bus.Clock.Save();
			// The time with a 24-hour hour, the control byte, then the Unix time.
			const std::array<uint8_t, 8> time = { 0x24, 0x02, 0x29, 0x04, 0x13, 0x45, 0x30, 0x00 };
			Assert::IsTrue(std::equal(time.begin(), time.end(), saved.begin()));
			uint64_t unix = 0;
			for (int i = 0; i < 8; ++i) unix |= uint64_t(saved[8 + i]) << (8 * i);
			Assert::AreEqual(uint64_t(1705320000), unix);

			// A day and a minute later, the loaded clock has run on.
			int64_t later = 24 * 60 * 60 + 60;
			Bus next = ClockBus(&later);
			next.Clock.Load(saved);
			Assert::IsFalse(next.Clock.Changed());
			Assert::AreEqual(0u, uint32_t(next.Clock.Control()));
			RtcPins{ next }.Command(0x46, { 0x40 });
			const std::array<uint8_t, 7> expected = { 0x24, 0x03, 0x01, 0x05, 0x13, 0x46, 0x30 };
			Assert::IsTrue(expected == next.Clock.DateTime());
		}

		TEST_METHOD(Rtc_IgnoresShortOrInvalidSavesAndFlashGbxControl)
		{
			int64_t seconds = 0;
			Bus bus = ClockBus(&seconds);
			const auto host = bus.Clock.DateTime();
			std::array<uint8_t, 16> data = { 0x24, 0x13, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00 };
			bus.Clock.Load(data);
			Assert::IsTrue(host == bus.Clock.DateTime());
			bus.Clock.Load(std::span(data).first(15));
			Assert::IsTrue(host == bus.Clock.DateTime());

			// A control byte of 1 is FlashGBX's filler and keeps 24-hour mode.
			data = bus.Clock.Save();
			data[7] = 1;
			bus.Clock.Load(data);
			Assert::AreEqual(0x40u, uint32_t(bus.Clock.Control()));
		}

		TEST_METHOD(GbaEmulator_SaveFileCarriesTheClockAfterTheData)
		{
			const auto path = TemporarySavePath(L"Clock");
			int64_t seconds = 0;
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(ClockRom()));
			Assert::IsTrue(emulator.HasClock());
			emulator.SetClockSource([&seconds] { return ClockTime(seconds); });
			std::vector<uint8_t> data(128 * 1024, 0x42);
			emulator.LoadSaveData(data);
			Assert::IsTrue(emulator.WriteSaveFile(path));
			Assert::AreEqual(uintmax_t(128 * 1024 + 16), std::filesystem::file_size(path));
			{
				// The clock follows the data: the time now, 24-hour mode, then the Unix time.
				std::ifstream file(path, std::ios::binary);
				file.seekg(128 * 1024);
				std::array<char, 16> clock = {};
				file.read(clock.data(), clock.size());
				const auto now = emulator.ClockDateTime();
				Assert::IsTrue(std::equal(now.begin(), now.end(), clock.begin(), [](uint8_t a, char b) { return a == uint8_t(b); }));
				Assert::AreEqual(0x40, int(clock[7]));
			}
			{
				// Put 2024-02-29 13:45:30 in it, taken at the test's host time.
				std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
				file.seekp(128 * 1024);
				const std::array<char, 7> time = { 0x24, 0x02, 0x29, 0x04, 0x13, 0x45, 0x30 };
				file.write(time.data(), time.size());
			}

			// Reopened an hour later, the save loads and the clock has run on an hour.
			int64_t later = 3600;
			GbaEmulator next;
			Assert::IsTrue(next.LoadRom(ClockRom()));
			next.SetClockSource([&later] { return ClockTime(later); });
			Assert::IsTrue(next.LoadSaveFile(path));
			Assert::IsTrue(std::ranges::equal(data, next.SaveData()));
			const std::array<uint8_t, 7> expected = { 0x24, 0x02, 0x29, 0x04, 0x14, 0x45, 0x30 };
			Assert::IsTrue(expected == next.ClockDateTime());
			Assert::IsFalse(next.SaveChanged());

			// EEPROM keeps its small size with a clock after it.
			GbaEmulator eeprom;
			Assert::IsTrue(eeprom.LoadRom(ClockRom("EEPROM_V124")));
			eeprom.LoadSaveData(std::vector<uint8_t>(512, 0));
			Assert::IsTrue(eeprom.WriteSaveFile(path));
			Assert::AreEqual(uintmax_t(512 + 16), std::filesystem::file_size(path));
			GbaEmulator eepromNext;
			Assert::IsTrue(eepromNext.LoadRom(ClockRom("EEPROM_V124")));
			Assert::IsTrue(eepromNext.LoadSaveFile(path));
			Assert::AreEqual(size_t(512), eepromNext.SaveData().size());

			// A file with no clock after it still loads, and the clock follows the host.
			std::filesystem::resize_file(path, 512);
			GbaEmulator noClock;
			Assert::IsTrue(noClock.LoadRom(ClockRom("EEPROM_V124")));
			Assert::IsTrue(noClock.LoadSaveFile(path));
			std::filesystem::remove(path);
		}

		TEST_METHOD(Bus_SaveTypeComesFromTheRomAndEmptySaveMemoryReadsErased)
		{
			std::vector<uint8_t> rom(CartridgeHeaderEnd + 16);
			Bus bus;
			bus.LoadRom(rom);
			Assert::IsTrue(bus.Save.Type() == SaveType::None);
			std::memcpy(rom.data() + CartridgeHeaderEnd, "FLASH1M_V103", 12);
			bus.LoadRom(rom);
			Assert::IsTrue(bus.Save.Type() == SaveType::Flash128);

			// Every access width reads as erased, in both 0x0E and 0x0F.
			Assert::IsTrue(bus.WriteByte(0x0E000000, 0x12));
			Assert::IsTrue(bus.StoreWord(0x0F00FFFD, 0x12345678));
			Assert::IsTrue(bus.StoreHalfword(0x0E000001, 0x1234));
			Assert::AreEqual(uint8_t(0xFF), bus.ReadByte(0x0E000000).value());
			Assert::AreEqual(0xFFFFu, uint32_t(bus.LoadHalfword(0x0E000001).value()));
			Assert::AreEqual(0xFFFFFFFFu, bus.ReadWord(0x0FFFFFFC).value());
			Assert::AreEqual(0xFFFFFFFFu, bus.ReadArmData(0x0E000003, false, RomBase).value());
			// Past save memory is the open bus.
			Assert::IsTrue(bus.WriteWord(0x03000008, 0x11223344));
			bus.BeginInstruction(0x03000000, 4);
			Assert::AreEqual(uint8_t(0x44), bus.ReadByte(0x10000000).value());
		}

		TEST_METHOD(NesGba_DisplaysAllTestsPassed)
		{
			// The STMDA writes the DMA addresses before the control word that
			// starts the transfer, so the data goes to the pass word.
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(NesRomPath()));
			VerifyResultFrame(emulator, "All tests passed", NesResult);
			Assert::AreEqual(0u, emulator.GetRegister(12));
		}

		TEST_METHOD(NesGba_InvertingFinalConditionReportsFailure2)
		{
			std::ifstream file(NesRomPath(), std::ios::binary);
			Assert::IsTrue(file.is_open());
			std::vector<uint8_t> rom(std::istreambuf_iterator<char>{file}, {});
			// Invert the BNE in check 2 to BEQ so the ROM reports it as failed.
			Assert::IsTrue(rom.at(0x1CB) == 0x1A);
			rom[0x1CB] = 0x0A;
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(rom));
			VerifyResultFrame(emulator, "Failed test 002", NesResult);
			Assert::AreEqual(2u, emulator.GetRegister(12));
		}

		TEST_METHOD(Bus_ImmediateDmaCopiesWithAddressControlAndRequestsIrq)
		{
			Bus bus;
			for (uint32_t i = 0; i < 4; ++i)
			{
				Assert::IsTrue(bus.WriteWord(0x02000000 + i * 4, 0x11111111 * (i + 1)));
			}

			// DMA3: two words, both addresses incrementing, then an IRQ.
			Assert::IsTrue(bus.WriteWord(0x040000D4, 0x02000000));
			Assert::IsTrue(bus.WriteWord(0x040000D8, 0x03000000));
			Assert::IsTrue(bus.WriteWord(0x040000DC, 0xC4000002));
			Assert::AreEqual(0x11111111u, bus.ReadWord(0x03000000).value());
			Assert::AreEqual(0x22222222u, bus.ReadWord(0x03000004).value());
			Assert::AreEqual(0u, bus.ReadWord(0x03000008).value());
			Assert::AreEqual(0x4400u, uint32_t(bus.Dma(3).Control));
			Assert::AreEqual(0x800u, uint32_t(bus.ReadHalfword(0x04000202).value()));

			// DMA1: halfwords from a decrementing source to a fixed destination.
			Assert::IsTrue(bus.WriteWord(0x040000BC, 0x0200000E));
			Assert::IsTrue(bus.WriteWord(0x040000C0, 0x03000010));
			Assert::IsTrue(bus.WriteWord(0x040000C4, 0x80C00003));
			Assert::AreEqual(0x3333u, uint32_t(bus.ReadHalfword(0x03000010).value()));
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x03000012).value()));
			Assert::AreEqual(0u, uint32_t(bus.Dma(1).Control & 0x8000));

			// A count of zero is the channel's largest: 0x4000 halfwords for DMA0.
			Assert::IsTrue(bus.WriteHalfword(0x02007FFE, 0xABCD));
			Assert::IsTrue(bus.WriteHalfword(0x02008000, 0xEF01));
			Assert::IsTrue(bus.WriteWord(0x040000B0, 0x02000000));
			Assert::IsTrue(bus.WriteWord(0x040000B4, 0x06000000));
			Assert::IsTrue(bus.WriteWord(0x040000B8, 0x80000000));
			Assert::AreEqual(0x1111u, uint32_t(bus.ReadHalfword(0x06000000).value()));
			Assert::AreEqual(0x4444u, uint32_t(bus.ReadHalfword(0x0600000E).value()));
			Assert::AreEqual(0xABCDu, uint32_t(bus.ReadHalfword(0x06007FFE).value()));
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x06008000).value()));

			// A VBlank-timed transfer waits.
			Assert::IsTrue(bus.WriteWord(0x040000C8, 0x02000000));
			Assert::IsTrue(bus.WriteWord(0x040000CC, 0x03000100));
			Assert::IsTrue(bus.WriteWord(0x040000D0, 0x90000001));
			Assert::AreEqual(0u, bus.ReadWord(0x03000100).value());
			Assert::AreEqual(0x9000u, uint32_t(bus.Dma(2).Control));
		}

		TEST_METHOD(Bus_DmaRepeatsItsLastValueForTheBiosAndUnusedMemory)
		{
			Bus bus;
			Assert::IsTrue(bus.WriteWord(0x02000000, 0x12345678));

			// DMA0 moves a halfword, which fills both halves of the latch.
			Assert::IsTrue(bus.WriteWord(0x040000B0, 0x02000000));
			Assert::IsTrue(bus.WriteWord(0x040000B4, 0x03000000));
			Assert::IsTrue(bus.WriteWord(0x040000B8, 0x80000001));
			Assert::AreEqual(0x5678u, uint32_t(bus.ReadHalfword(0x03000000).value()));

			// DMA1 can't read the BIOS or the space after it, so both copy the latch.
			Assert::IsTrue(bus.WriteWord(0x040000BC, 0x00000000));
			Assert::IsTrue(bus.WriteWord(0x040000C0, 0x03000010));
			Assert::IsTrue(bus.WriteWord(0x040000C4, 0x84000001));
			Assert::AreEqual(0x56785678u, bus.ReadWord(0x03000010).value());
			Assert::IsTrue(bus.WriteWord(0x040000BC, 0x01000000));
			Assert::IsTrue(bus.WriteWord(0x040000C0, 0x03000014));
			Assert::IsTrue(bus.WriteWord(0x040000C4, 0x84000001));
			Assert::AreEqual(0x56785678u, bus.ReadWord(0x03000014).value());
		}

		TEST_METHOD(Bus_HBlankAndVCountRequestInterruptsWhenEnabled)
		{
			Bus bus;
			const auto flags = [&bus] { return uint32_t(bus.ReadHalfword(0x04000202).value()); };
			// HBlank starts 1006 cycles into each line.
			bus.Tick(Ppu::HBlankStart - 1);
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000004).value() & 2));
			Assert::IsTrue(bus.WriteHalfword(0x04000004, 0x10));
			bus.Tick(1);
			Assert::AreEqual(2u, uint32_t(bus.ReadHalfword(0x04000004).value() & 2));
			Assert::AreEqual(2u, flags());

			// The HBlank IRQ comes in VBlank lines too.
			bus.Tick(Ppu::CyclesPerLine * Display::Height);
			Assert::IsTrue(bus.WriteHalfword(0x04000202, 0xFFFF));
			bus.Tick(Ppu::CyclesPerLine);
			Assert::AreEqual(161u, uint32_t(bus.ReadHalfword(0x04000006).value()));
			Assert::AreEqual(2u, flags());
			Assert::IsTrue(bus.WriteHalfword(0x04000202, 0xFFFF));
			Assert::IsTrue(bus.WriteHalfword(0x04000004, 0));
			bus.Tick(Ppu::CyclesPerLine);
			Assert::AreEqual(0u, flags());

			// VCount match, at the start of the line DISPSTAT's top byte names.
			Assert::IsTrue(bus.WriteHalfword(0x04000004, 0xA520));
			while (bus.ReadHalfword(0x04000006).value() != 0xA4) bus.Tick(Ppu::CyclesPerLine);
			Assert::AreEqual(0u, flags());
			bus.Tick(Ppu::CyclesPerLine - Ppu::HBlankStart - 1);
			Assert::AreEqual(0u, flags());
			bus.Tick(1);
			Assert::AreEqual(0xA5u, uint32_t(bus.ReadHalfword(0x04000006).value()));
			Assert::AreEqual(4u, uint32_t(bus.ReadHalfword(0x04000004).value() & 4));
			Assert::AreEqual(4u, flags());
		}

		TEST_METHOD(Bus_HBlankDmaRepeatsOnEachVisibleLine)
		{
			Bus bus;
			for (uint32_t line = 0; line < 228; ++line)
			{
				Assert::IsTrue(bus.WriteHalfword(0x02000000 + line * 2, static_cast<uint16_t>(line + 1)));
			}
			// DMA0: one halfword a line from a table into BG0HOFS, repeating.
			Assert::IsTrue(bus.WriteWord(0x040000B0, 0x02000000));
			Assert::IsTrue(bus.WriteWord(0x040000B4, 0x04000010));
			Assert::IsTrue(bus.WriteWord(0x040000B8, 0xA2400001));
			Assert::AreEqual(0u, uint32_t(bus.Video.HorizontalOffset[0]));

			bus.Tick(Ppu::HBlankStart);
			Assert::AreEqual(1u, uint32_t(bus.Video.HorizontalOffset[0]));
			bus.Tick(Ppu::CyclesPerLine);
			Assert::AreEqual(2u, uint32_t(bus.Video.HorizontalOffset[0]));
			Assert::AreEqual(0xA240u, uint32_t(bus.Dma(0).Control));

			// No transfers in VBlank lines.
			bus.Tick(Ppu::CyclesPerFrame - 2 * Ppu::CyclesPerLine);
			Assert::AreEqual(160u, uint32_t(bus.Video.HorizontalOffset[0]));
			Assert::AreEqual(0x02000000u + 160 * 2, bus.Dma(0).CurrentSource);

			// Without repeat the channel turns off after one line.
			Assert::IsTrue(bus.WriteHalfword(0x040000BA, 0));
			Assert::IsTrue(bus.WriteWord(0x040000B0, 0x02000010));
			Assert::IsTrue(bus.WriteHalfword(0x040000BA, 0xA040));
			bus.Tick(2 * Ppu::CyclesPerLine);
			Assert::AreEqual(9u, uint32_t(bus.Video.HorizontalOffset[0]));
			Assert::AreEqual(0x2040u, uint32_t(bus.Dma(0).Control));
		}

		TEST_METHOD(Bus_VBlankDmaRunsAtLine160AndCanReloadItsDestination)
		{
			Bus bus;
			for (uint32_t i = 0; i < 8; ++i)
			{
				Assert::IsTrue(bus.WriteWord(0x02000000 + i * 4, 0x11111111 * (i + 1)));
			}
			// DMA1: two words each VBlank, repeating, with the destination reloaded.
			Assert::IsTrue(bus.WriteWord(0x040000BC, 0x02000000));
			Assert::IsTrue(bus.WriteWord(0x040000C0, 0x03000000));
			Assert::IsTrue(bus.WriteWord(0x040000C4, 0xD6600002));
			bus.Tick(Ppu::CyclesPerLine * Display::Height - 1);
			Assert::AreEqual(0u, bus.ReadWord(0x03000000).value());
			bus.Tick(1);
			Assert::AreEqual(0x11111111u, bus.ReadWord(0x03000000).value());
			Assert::AreEqual(0x22222222u, bus.ReadWord(0x03000004).value());
			Assert::AreEqual(0x200u, uint32_t(bus.ReadHalfword(0x04000202).value()));

			bus.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(0x33333333u, bus.ReadWord(0x03000000).value());
			Assert::AreEqual(0x44444444u, bus.ReadWord(0x03000004).value());
			Assert::AreEqual(0u, bus.ReadWord(0x03000008).value());
			Assert::AreEqual(0xD660u, uint32_t(bus.Dma(1).Control));

			// Without repeat it runs once and turns off.
			Assert::IsTrue(bus.WriteHalfword(0x040000C6, 0));
			Assert::IsTrue(bus.WriteWord(0x040000C0, 0x03000010));
			Assert::IsTrue(bus.WriteHalfword(0x040000C6, 0x9400));
			bus.Tick(2 * Ppu::CyclesPerFrame);
			Assert::AreEqual(0x11111111u, bus.ReadWord(0x03000010).value());
			Assert::AreEqual(0u, bus.ReadWord(0x03000018).value());
			Assert::AreEqual(0x1400u, uint32_t(bus.Dma(1).Control));
		}

		TEST_METHOD(Bus_WindowAndBlendRegistersReadBackTheirBitsAndUnusedHalvesReadZero)
		{
			Bus bus;
			Assert::IsTrue(bus.WriteWord(0x04000048, 0xFFFFFFFF)); // WININ, WINOUT
			Assert::IsTrue(bus.WriteWord(0x04000050, 0xFFFFFFFF)); // BLDCNT, BLDALPHA
			Assert::IsTrue(bus.WriteWord(0x04000054, 0xFFFFFFFF)); // BLDY and an unused half
			Assert::IsTrue(bus.WriteWord(0x04000040, 0x12345678)); // WIN0H, WIN1H
			Assert::AreEqual(0x3F3F3F3Fu, bus.ReadWord(0x04000048).value());
			Assert::AreEqual(0x1F1F3FFFu, bus.ReadWord(0x04000050).value());
			Assert::AreEqual(0x1Fu, uint32_t(bus.Video.BlendBrightness));
			Assert::AreEqual(0x1234u, uint32_t(bus.Video.WindowBounds[1]));

			// Some unused halfwords past DMA read as zero and ignore writes.
			for (uint32_t address : { 0x04000136u, 0x04000142u, 0x0400015Au, 0x04000206u, 0x0400020Au, 0x04000302u })
			{
				Assert::IsTrue(bus.WriteHalfword(address, 0xFFFF));
				Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(address).value()));
			}
			// RCNT and the half after it read as a word.
			Assert::IsTrue(bus.WriteWord(0x04000134, 0xFFFFFFFF));
			Assert::AreEqual(0xC1FFu, bus.ReadWord(0x04000134).value());
		}

		TEST_METHOD(Bus_SoundRegistersReadBackTheirBitsWhileSoundIsOn)
		{
			Bus bus;
			// SOUNDBIAS starts centred, as the BIOS leaves it.
			Assert::AreEqual(0x200u, uint32_t(bus.ReadHalfword(0x04000088).value()));

			// While the master enable is clear, the PSG registers ignore writes.
			Assert::IsTrue(bus.WriteHalfword(0x04000062, 0xFFFF));
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000062).value()));

			Assert::IsTrue(bus.WriteHalfword(0x04000084, 0xFFFF));
			Assert::AreEqual(0x80u, uint32_t(bus.ReadHalfword(0x04000084).value()));
			Assert::IsTrue(bus.WriteWord(0x04000060, 0xFFFFFFFF));
			Assert::IsTrue(bus.WriteWord(0x04000064, 0xFFFFFFFF));
			Assert::IsTrue(bus.WriteWord(0x04000080, 0xFFFFFFFF));
			Assert::AreEqual(0xFFC0007Fu, bus.ReadWord(0x04000060).value());
			Assert::AreEqual(0x4000u, bus.ReadWord(0x04000064).value());
			Assert::AreEqual(0x770FFF77u, bus.ReadWord(0x04000080).value());

			// The CPU sees the wave RAM bank that channel 3 isn't playing.
			Assert::IsTrue(bus.WriteHalfword(0x04000090, 0x1234));
			Assert::IsTrue(bus.WriteHalfword(0x04000070, 0x40));
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000090).value()));
			Assert::IsTrue(bus.WriteHalfword(0x04000070, 0));
			Assert::AreEqual(0x1234u, uint32_t(bus.ReadHalfword(0x04000090).value()));

			// The FIFOs are write-only.
			Assert::IsTrue(bus.WriteWord(0x03000008, 0xDEADBEEF));
			bus.BeginInstruction(0x03000000, 4);
			Assert::IsTrue(bus.WriteWord(0x040000A0, 0x01020304));
			Assert::AreEqual(0xDEADBEEFu, bus.ReadWord(0x040000A0).value());

			// Turning sound off clears the PSG registers but keeps wave RAM.
			Assert::IsTrue(bus.WriteHalfword(0x04000084, 0));
			Assert::AreEqual(0u, bus.ReadWord(0x04000060).value());
			Assert::AreEqual(0x1234u, uint32_t(bus.ReadHalfword(0x04000090).value()));
		}

		TEST_METHOD(Bus_DmaRegistersMaskAddressesAndOnlyControlReadsBack)
		{
			Bus bus;
			for (uint32_t channel = 0; channel < 4; ++channel)
			{
				const uint32_t base = 0x040000B0 + channel * 12;
				Assert::IsTrue(bus.WriteWord(base, 0xFFFFFFFF));
				Assert::IsTrue(bus.WriteWord(base + 4, 0xFFFFFFFF));
				Assert::IsTrue(bus.WriteWord(base + 8, 0x7FFFFFFF));
			}
			// Each channel reaches a different part of the address space.
			Assert::AreEqual(0x07FFFFFFu, bus.Dma(0).Source);
			Assert::AreEqual(0x0FFFFFFFu, bus.Dma(1).Source);
			Assert::AreEqual(0x07FFFFFFu, bus.Dma(2).Destination);
			Assert::AreEqual(0x0FFFFFFFu, bus.Dma(3).Destination);
			Assert::AreEqual(0x3FFFu, uint32_t(bus.Dma(2).Count));
			Assert::AreEqual(0xFFFFu, uint32_t(bus.Dma(3).Count));
			// Only DMA3 keeps the Game Pak request bit.
			Assert::AreEqual(0x77E0u, uint32_t(bus.Dma(0).Control));
			Assert::AreEqual(0x7FE0u, uint32_t(bus.Dma(3).Control));

			// Halfword writes set each half of an address.
			Assert::IsTrue(bus.WriteHalfword(0x040000BC, 0x1234));
			Assert::IsTrue(bus.WriteHalfword(0x040000BE, 0x0200));
			Assert::AreEqual(0x02001234u, bus.Dma(1).Source);

			// The word count reads as zero and the addresses read as the open bus.
			Assert::AreEqual(0x77E00000u, bus.ReadWord(0x040000B8).value());
			Assert::AreEqual(uint8_t(0x7F), bus.ReadByte(0x040000DF).value());
			Assert::IsTrue(bus.WriteWord(0x03000008, 0xDEADBEEF));
			bus.BeginInstruction(0x03000000, 4);
			Assert::AreEqual(0xDEADBEEFu, bus.ReadWord(0x040000B0).value());
			Assert::AreEqual(0xDEADu, uint32_t(bus.ReadHalfword(0x040000D6).value()));
			bus.Reset();
			Assert::AreEqual(0u, bus.ReadWord(0x040000DC).value());
			Assert::AreEqual(0u, bus.Dma(3).Source);
		}

		TEST_METHOD(Tick_PrefetchedInstructionsIgnoreStoresUntilAJump)
		{
			const std::vector<uint32_t> words = {
				0xE3A00403, // MOV r0, #0x03000000
				0xE28F100C, // ADD r1, pc, #12
				0xE891003E, // LDMIA r1, {r1-r5}
				0xE880003E, // STMIA r0, {r1-r5}
				0xE3A03000, // MOV r3, #0
				0xE12FFF10, // BX r0
				// Copied to IWRAM:
				0xE5803008, // STR r3, [r0, #8]
				0xE580300C, // STR r3, [r0, #12]
				0xE3A04001, // MOV r4, #1
				0xE3A05002, // MOV r5, #2
				0xEAFFFFFC, // B 0x03000008
			};
			std::vector<uint8_t> rom(CartridgeHeaderEnd);
			std::memcpy(rom.data(), words.data(), words.size() * 4);
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(rom));
			for (int i = 0; i < 10; ++i)
			{
				Assert::IsTrue(emulator.Tick().has_value());
			}
			// Both MOVs ran from the pipeline after the stores cleared them.
			Assert::AreEqual(0u, emulator.ReadWord(0x03000008).value());
			Assert::AreEqual(1u, emulator.GetRegister(4));
			Assert::AreEqual(2u, emulator.GetRegister(5));
			// The branch refills the pipeline, so the cleared words run next.
			Assert::AreEqual(0x03000010u, emulator.GetPC());
			Assert::IsTrue(emulator.Tick().has_value());
			Assert::AreEqual(0x03000008u, emulator.GetPC());
			Assert::AreEqual(0u, emulator.FetchOpcode().value());
			Assert::AreEqual(0u, emulator.Tick().value());
			Assert::AreEqual(0u, emulator.Tick().value());
			Assert::AreEqual(1u, emulator.GetRegister(4));
		}

		TEST_METHOD(Tick_BranchPastTheRomEndFetchesItsOffset)
		{
			GbaEmulator emulator;
			std::vector<uint8_t> rom(CartridgeHeaderEnd);
			rom[0] = 0x2F;
			rom[3] = 0xEA;
			Assert::IsTrue(emulator.LoadRom(rom));

			emulator.Tick();
			Assert::AreEqual(RomBase + 0xC4, emulator.GetPC());
			Assert::AreEqual(0x00630062u, emulator.FetchOpcode().value());
		}

		TEST_METHOD(Execute_FailedConditionOnlyAdvancesPC)
		{
			Bus bus;
			Cpu cpu;
			cpu.ProgramCounter = RomBase;
			cpu.SetFlag(CpuFlag::Zero, true);
			Assert::IsTrue(cpu.Execute(bus, 0x1328F000)); // MSRNE
			Assert::IsTrue(cpu.Execute(bus, 0x1A00002E));
			Assert::IsTrue(cpu.Execute(bus, 0x1B00002E));
			Assert::AreEqual(RomBase + 12, cpu.ProgramCounter);
			Assert::AreEqual(0u, cpu.LinkRegister);
			Assert::IsTrue(cpu.Execute(bus, 0x0B000001)); // BLEQ
			Assert::AreEqual(RomBase + 16, cpu.LinkRegister);
			Assert::AreEqual(RomBase + 24, cpu.ProgramCounter);
			Assert::IsFalse(cpu.Execute(bus, 0xF3A00001)); // Reserved condition
			Assert::IsFalse(cpu.Execute(bus, 0xE3B0F001)); // MOVS pc requires SPSR
		}

		TEST_METHOD(Tick_IncompleteLastWordReadsPastTheEndAndRestarts)
		{
			GbaEmulator emulator;
			Assert::IsFalse(emulator.Tick().has_value());
			std::vector<uint8_t> rom(CartridgeHeaderEnd + 3);
			for (size_t i = 0; i < CartridgeHeaderEnd; i += 4)
			{
				rom[i + 2] = 0xA0;
				rom[i + 3] = 0xE3; // MOV r0, #0
			}
			Assert::IsTrue(emulator.LoadRom(rom));
			Assert::IsFalse(emulator.ReadWord(RomBase - 1).has_value());
			for (size_t i = 0; i < CartridgeHeaderEnd / 4; ++i)
			{
				Assert::IsTrue(emulator.IsRunning());
				Assert::AreEqual(0xE3A00000u, emulator.Tick().value());
			}

			// The last halfword is incomplete, so it reads as its offset.
			Assert::AreEqual(0x080000C0u, emulator.GetPC());
			Assert::AreEqual(0x00610000u, emulator.FetchOpcode().value());
			emulator.Restart();
			Assert::IsTrue(emulator.IsRunning());
			Assert::AreEqual(RomBase, emulator.GetPC());
		}

		TEST_METHOD(LoadRom_OnlyReplacesMemoryAndResetsPCOnSuccess)
		{
			GbaEmulator emulator;
			std::vector<uint8_t> rom(CartridgeHeaderEnd, 0xEE);
			rom[3] = 0xE3;
			rom[2] = 0xA0;
			Assert::IsTrue(emulator.LoadRom(rom));
			emulator.Tick();
			Assert::IsFalse(emulator.LoadRom(std::vector<uint8_t>(CartridgeHeaderEnd - 1)));
			Assert::AreEqual(RomBase + 4, emulator.GetPC());
			Assert::AreEqual(0xEEEEEEEEu, emulator.ReadWord(emulator.GetPC()).value());
			Assert::IsFalse(emulator.Tick().has_value());
			Assert::IsTrue(emulator.IsBlocked());
			Assert::IsFalse(emulator.IsRunning());
			Assert::AreEqual(RomBase + 4, emulator.GetPC());

			Assert::IsTrue(emulator.LoadRom(std::vector<uint8_t>(CartridgeHeaderEnd, 0xCD)));
			Assert::AreEqual(RomBase, emulator.GetPC());
			Assert::IsTrue(emulator.IsRunning());
			Assert::AreEqual(0xCDCDCDCDu, emulator.ReadWord(RomBase).value());
		}

		// The text the mGBA suite has put on row y of its BG1 map, from column x.
		// Each map entry's tile number is the character minus a space.
		static std::string SuiteText(const GbaEmulator& emulator, int y, int x = 0)
		{
			std::string text;
			for (int column = x; column < 30; ++column)
			{
				const uint16_t entry = emulator.ReadHalfword(0x06000800 + (y * 32 + column) * 2).value();
				text += static_cast<char>(' ' + (entry & 0x3FF));
			}
			return text.substr(0, text.find_last_not_of(' ') + 1);
		}

		TEST_METHOD(SuiteGba_ShowsTheSuiteMenuAndLogsToSram)
		{
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(SuiteRomPath()));
			for (int frame = 0; frame < 10; ++frame)
			{
				if (!emulator.RunUntilVBlank())
				{
					Assert::Fail(std::format(L"INCOMPLETE - suite.gba stopped at PC 0x{:08X}, opcode 0x{:08X}",
						emulator.GetPC(), emulator.FetchOpcode().value_or(0)).c_str());
				}
			}

			const auto expect = [&](int y, std::string_view text)
			{
				const auto actual = SuiteText(emulator, y);
				Assert::AreEqual(std::wstring(text.begin(), text.end()), std::wstring(actual.begin(), actual.end()));
			};
			expect(0, "  Game Boy Advance Test Suite");
			expect(1, "Select suite");
			expect(3, ">Memory tests");
			expect(4, " I/O read tests");
			expect(16, " Video tests");

			// The suite logs to SRAM as well as to mGBA's debug output. Save memory
			// repeats each byte across the bus, so any width reads one byte.
			std::string log;
			for (uint32_t i = 0; i < 32; ++i) log += static_cast<char>(emulator.ReadWord(0x0E000000 + i).value());
			Assert::AreEqual(std::string("Game Boy Advance Test Suite\n===\n"), log.substr(0, 32));
		}


		// Run one of the mGBA suite's test suites, picked from its menu by
		// index, until it logs "END: passes/total" through mGBA's debug output.
		struct SuiteRun
		{
			bool finished = false;
			unsigned passes = 0;
			unsigned total = 0;
			std::wstring stop;
			// The suite's log lines that report a failed check.
			std::vector<std::string> failures;
		};

		static SuiteRun RunSuite(int index, int budget = 600)
		{
			SuiteRun run;
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(SuiteRomPath()));
			emulator.SetDebugOutput([&run](int, std::string_view message)
			{
				if (message.starts_with("END: "))
				{
					run.finished = sscanf_s(std::string(message).c_str(), "END: %u/%u", &run.passes, &run.total) == 2;
				}
				else if (message.starts_with("FAIL") || message.ends_with("FAIL"))
				{
					run.failures.emplace_back(message);
				}
			});

			// The menu acts on a key the frame it is first seen held.
			int frames = 0;
			const auto hold = [&](int count, uint16_t keys)
			{
				emulator.SetKeys(keys);
				for (int i = 0; i < count && !run.finished && run.stop.empty(); ++i, ++frames)
				{
					if (!emulator.RunUntilVBlank())
					{
						run.stop = std::format(L"stopped at PC 0x{:08X}, opcode 0x{:08X}, after {} frames",
							emulator.GetPC(), emulator.FetchOpcode().value_or(0), frames);
					}
				}
			};
			hold(4, 0);
			for (int i = 0; i < index; ++i)
			{
				hold(2, Key::Down);
				hold(2, 0);
			}
			hold(2, Key::A);
			hold(budget, 0);
			if (!run.finished && run.stop.empty())
			{
				run.stop = std::format(L"had no result after {} frames, at PC 0x{:08X}", frames, emulator.GetPC());
			}
			return run;
		}

		// The suite finished with at least the given number of passes.
		static void VerifySuite(int index, std::wstring_view name, unsigned passes, unsigned total)
		{
			const auto run = RunSuite(index);
			if (!run.finished) Assert::Fail(std::format(L"INCOMPLETE - suite.gba {} {}", name, run.stop).c_str());
			Assert::AreEqual(total, run.total, std::format(L"{} total", name).c_str());
			std::wstring failures;
			for (size_t i = 0; i < run.failures.size() && i < 10; ++i)
			{
				failures += L"; " + std::wstring(run.failures[i].begin(), run.failures[i].end());
			}
			Assert::IsTrue(run.passes >= passes, std::format(L"{} passed {}/{}, expected at least {}{}", name, run.passes, run.total, passes, failures).c_str());
		}

		TEST_METHOD(SuiteGba_IoReadTestsPass130Of130)
		{
			VerifySuite(1, L"I/O read", 130, 130);
		}

		TEST_METHOD(SuiteGba_BiosMathTestsPass615Of615)
		{
			VerifySuite(8, L"BIOS math", 615, 615);
		}

		TEST_METHOD(SuiteGba_MemoryTestsPass1552Of1552)
		{
			VerifySuite(0, L"memory", 1552, 1552);
		}

		TEST_METHOD(SuiteGba_ShifterTestsPass140Of140)
		{
			VerifySuite(5, L"shifter", 140, 140);
		}

		TEST_METHOD(SuiteGba_CarryTestsPass93Of93)
		{
			VerifySuite(6, L"carry", 93, 93);
		}

		TEST_METHOD(SuiteGba_MultiplyLongTestsPass72Of72)
		{
			VerifySuite(7, L"multiply long", 72, 72);
		}

		// The DMA suite only reaches its result once VBlank and HBlank DMA run.
		TEST_METHOD(SuiteGba_DmaTestsPassAtLeast1184Of1244)
		{
			VerifySuite(9, L"DMA", 1184, 1244);
		}

		// Prescaled timers still depend on the phase at which the loop starts.
		TEST_METHOD(SuiteGba_TimerCountUpTestsPassAtLeast729Of936)
		{
			VerifySuite(3, L"timer count-up", 729, 936);
		}

		TEST_METHOD(SuiteGba_TimerIrqTestsPass90Of90)
		{
			VerifySuite(4, L"timer IRQ", 90, 90);
		}

		// The video suite has no score: each test draws a picture the
		// hardware's way (Actual) and the same picture a simpler way
		// (Expected), and right switches between them. Open the test from the
		// video suite's list, hide the Actual/Expected label with Start, and
		// check both frames match.
		static void VerifyVideoTest(int index, std::wstring_view name)
		{
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(SuiteRomPath()));
			const auto hold = [&](int count, uint16_t keys)
			{
				emulator.SetKeys(keys);
				for (int i = 0; i < count; ++i)
				{
					if (!emulator.RunUntilVBlank())
					{
						Assert::Fail(std::format(L"INCOMPLETE - suite.gba {} stopped at PC 0x{:08X}, opcode 0x{:08X}",
							name, emulator.GetPC(), emulator.FetchOpcode().value_or(0)).c_str());
					}
				}
			};
			const auto press = [&](uint16_t key, int wait)
			{
				hold(2, key);
				hold(wait, 0);
			};

			hold(4, 0);
			for (int i = 0; i < 13; ++i) press(Key::Down, 2);
			press(Key::A, 10);
			for (int i = 0; i < index; ++i) press(Key::Down, 2);
			press(Key::A, 4);
			press(Key::Start, 10);
			const auto actual = emulator.GetDisplay().pixels;
			press(Key::Right, 10);
			const auto& expected = emulator.GetDisplay().pixels;

			for (int y = 0; y < Display::Height; ++y)
			{
				for (int x = 0; x < Display::Width; ++x)
				{
					const size_t i = y * Display::Width + x;
					if (actual[i] != expected[i])
					{
						Assert::Fail(std::format(L"suite.gba {}: pixel ({}, {}) is 0x{:08X}, expected 0x{:08X}",
							name, x, y, actual[i], expected[i]).c_str());
					}
				}
			}
		}

		TEST_METHOD(SuiteGba_VideoBasicMode3MatchesExpected)
		{
			VerifyVideoTest(0, L"Basic Mode 3");
		}

		TEST_METHOD(SuiteGba_VideoBasicMode4MatchesExpected)
		{
			VerifyVideoTest(1, L"Basic Mode 4");
		}

		TEST_METHOD(SuiteGba_VideoDegenerateObjTransformsMatchExpected)
		{
			VerifyVideoTest(2, L"Degenerate OBJ transforms");
		}

		TEST_METHOD(SuiteGba_VideoLayerToggleMatchesExpected)
		{
			VerifyVideoTest(3, L"Layer toggle");
		}

		TEST_METHOD(SuiteGba_VideoOamUpdateDelayMatchesExpected)
		{
			VerifyVideoTest(5, L"OAM Update Delay");
		}

		// Layer toggle 2 also needs its HBlank IRQ handler to write DISPCNT
		// before HBlank ends, which needs cycle timing: with 4 cycles for every
		// instruction the writes land in the next line.

		TEST_METHOD(SuiteGba_VideoWindowOffscreenResetMatchesExpected)
		{
			VerifyVideoTest(6, L"Window offscreen reset");
		}

		TEST_METHOD(Execute_LongMultiplyCarryFollowsTheMultiplierArray)
		{
			// Hardware results from the mGBA suite. UMULLS R0, R1, R2, R3 and
			// SMULLS, with R2 the multiplicand and R3 the multiplier.
			struct Case { uint32_t multiplicand, multiplier; bool signedCarry, unsignedCarry; };
			const Case cases[] = {
				{ 0xFFFFFFFF, 0xFFFFFFFF, false, true }, // Signed stops after 1 cycle
				{ 0x7FFFFFFF, 0xFFFFFFFF, false, true },
				{ 0x80000000, 0xFFFFFFFF, false, false },
				{ 0xFFFFFFFF, 0x7FFFFFFF, true, true },
				{ 0x7FFFFFFF, 0x7FFFFFFF, false, false },
				{ 0x00000000, 0x80000000, true, false },
				{ 0x80000000, 0x80000000, false, true },
				{ 0x00000001, 0x00000001, false, false },
			};
			for (const auto& test : cases)
			{
				for (bool isSigned : { true, false })
				{
					Bus bus;
					Cpu cpu;
					cpu.ProgramCounter = RomBase;
					cpu.Registers[2] = test.multiplicand;
					cpu.Registers[3] = test.multiplier;
					// The flag is replaced, not combined with the old one.
					cpu.SetFlag(CpuFlag::Carry, !(isSigned ? test.signedCarry : test.unsignedCarry));
					Assert::IsTrue(cpu.Execute(bus, isSigned ? 0xE0D10392 : 0xE0910392));
					const auto message = std::format(L"{} 0x{:08X} * 0x{:08X}", isSigned ? L"SMULLS" : L"UMULLS", test.multiplicand, test.multiplier);
					Assert::AreEqual(isSigned ? test.signedCarry : test.unsignedCarry, cpu.GetFlag(CpuFlag::Carry), message.c_str());
				}
			}
		}

		TEST_METHOD(Bus_MgbaDebugRegistersLogMessagesOnceTurnedOn)
		{
			std::vector<std::pair<int, std::string>> messages;
			Bus bus;
			bus.Debug.Output = [&messages](int level, std::string_view message) { messages.emplace_back(level, message); };
			bus.BeginInstruction(0x03000000, 4);

			// Turned off they are unused I/O: writes are lost and reads see the open bus.
			Assert::IsTrue(bus.WriteByte(0x04FFF600, 'X'));
			Assert::IsTrue(bus.WriteHalfword(0x04FFF700, 0x103));
			Assert::IsTrue(messages.empty());
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04FFF780).value()));

			// 0xC0DE turns them on. A message is sent with its level and bit 8.
			Assert::IsTrue(bus.WriteHalfword(0x04FFF780, 0xC0DE));
			Assert::AreEqual(0x1DEAu, uint32_t(bus.ReadHalfword(0x04FFF780).value()));
			Assert::IsTrue(bus.WriteWord(0x04FFF600, 0x6C6C6548)); // "Hell"
			Assert::IsTrue(bus.WriteByte(0x04FFF604, 'o'));
			Assert::AreEqual(uint8_t('e'), bus.ReadByte(0x04FFF601).value());
			Assert::IsTrue(bus.WriteHalfword(0x04FFF700, 3));
			Assert::IsTrue(messages.empty());
			Assert::IsTrue(bus.WriteHalfword(0x04FFF700, 0x104));
			Assert::AreEqual(size_t(1), messages.size());
			Assert::AreEqual(4, messages[0].first);
			Assert::AreEqual(std::string("Hello"), messages[0].second);
			// Sending clears the buffer.
			Assert::AreEqual(0u, bus.ReadWord(0x04FFF600).value());

			// Any other value turns them off, and so does a reset.
			Assert::IsTrue(bus.WriteHalfword(0x04FFF780, 1));
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04FFF780).value()));
			Assert::IsTrue(bus.WriteHalfword(0x04FFF780, 0xC0DE));
			bus.Reset();
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04FFF780).value()));
		}

		TEST_METHOD(Bus_KeyInputShowsHeldKeysAsClearBits)
		{
			Bus bus;
			bus.SetKeys(Key::A | Key::Down);
			Assert::AreEqual(0x037Eu, uint32_t(bus.ReadHalfword(0x04000130).value()));
			bus.SetKeys(0xFFFF);
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000130).value()));
			// Keys stay held across a reset, as they are on the console.
			bus.Reset();
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000130).value()));
		}

		TEST_METHOD(Bus_ByteStoresToIoRegistersKeepTheOtherByte)
		{
			Bus bus;
			Assert::IsTrue(bus.WriteHalfword(0x04000000, 0x1234));
			Assert::IsTrue(bus.WriteByte(0x04000001, 0xAB));
			Assert::AreEqual(0xAB34u, uint32_t(bus.ReadHalfword(0x04000000).value()));
			Assert::IsTrue(bus.WriteByte(0x04000208, 1));
			Assert::AreEqual(1u, uint32_t(bus.ReadHalfword(0x04000208).value()));

			// Write-only registers keep the byte they were last given.
			Assert::IsTrue(bus.WriteHalfword(0x04000010, 0x0155));
			Assert::IsTrue(bus.WriteByte(0x04000010, 0x22));
			Assert::AreEqual(0x0122u, uint32_t(bus.Video.HorizontalOffset[0]));
			Assert::IsTrue(bus.WriteWord(0x040000D4, 0x02001234));
			Assert::IsTrue(bus.WriteByte(0x040000D7, 0x03));
			Assert::AreEqual(0x03001234u, bus.Dma(3).Source);
			Assert::IsTrue(bus.WriteHalfword(0x04000084, 0x80));
			Assert::IsTrue(bus.WriteHalfword(0x04000064, 0x0456));
			Assert::IsTrue(bus.WriteByte(0x04000065, 0x84));
			Assert::IsTrue(bus.WriteByte(0x04000064, 0x78));
			// The restart bit starts channel 1 and isn't kept.
			Assert::AreEqual(0x0478u, uint32_t(bus.Sound.Written(0x04000064)));

			// A byte store to IF acknowledges only the bits it sets.
			Assert::IsTrue(bus.WriteHalfword(0x04000200, 1));
			bus.Tick(Ppu::CyclesPerLine * Display::Height);
			Assert::IsTrue(bus.WriteHalfword(0x04000004, 8));
			Assert::IsTrue(bus.WriteHalfword(0x04000202, 0xFFFF));
			bus.Tick(Ppu::CyclesPerFrame);
			Assert::AreEqual(1u, uint32_t(bus.ReadHalfword(0x04000202).value()));
			Assert::IsTrue(bus.WriteByte(0x04000203, 0xFF));
			Assert::AreEqual(1u, uint32_t(bus.ReadHalfword(0x04000202).value()));
			Assert::IsTrue(bus.WriteByte(0x04000202, 1));
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000202).value()));

			// VCOUNT stays read-only.
			const uint16_t line = bus.ReadHalfword(0x04000006).value();
			Assert::IsTrue(bus.WriteByte(0x04000006, 0x55));
			Assert::AreEqual(uint32_t(line), uint32_t(bus.ReadHalfword(0x04000006).value()));
		}

		TEST_METHOD(Bus_SystemControlRegistersReadBackAndHaltcntHalts)
		{
			Bus bus;
			// WAITCNT bit 15 is read-only and clear for a GBA cartridge.
			Assert::IsTrue(bus.WriteHalfword(0x04000204, 0xFFFF));
			Assert::AreEqual(0x5FFFu, uint32_t(bus.ReadHalfword(0x04000204).value()));
			Assert::IsTrue(bus.WriteHalfword(0x04000132, 0xFFFF));
			Assert::AreEqual(0xC3FFu, uint32_t(bus.ReadHalfword(0x04000132).value()));

			// POSTFLG is set once the BIOS has booted.
			Assert::AreEqual(1u, uint32_t(bus.ReadByte(0x04000300).value()));
			Assert::IsTrue(bus.WriteByte(0x04000300, 0));
			Assert::AreEqual(0u, uint32_t(bus.ReadByte(0x04000300).value()));
			Assert::IsFalse(bus.IsHalted());

			// HALTCNT halts until an enabled interrupt is requested.
			Assert::IsTrue(bus.WriteByte(0x04000301, 0));
			Assert::IsTrue(bus.IsHalted());
			Assert::AreEqual(0u, uint32_t(bus.ReadByte(0x04000300).value()));
			Assert::IsTrue(bus.WriteHalfword(0x04000200, 1));
			Assert::IsTrue(bus.WriteHalfword(0x04000004, 8));
			bus.Tick(Ppu::CyclesPerFrame);
			Assert::IsFalse(bus.IsHalted());

			bus.Reset();
			Assert::AreEqual(1u, uint32_t(bus.ReadByte(0x04000300).value()));
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000204).value()));
		}

		TEST_METHOD(Bus_TimersCountAtTheirPrescalerAndReloadOnOverflow)
		{
			Bus bus;
			// Timer 0 counts every cycle from its reload value and requests IRQ 3.
			Assert::IsTrue(bus.WriteHalfword(0x04000100, 0xFFF0));
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000100).value()));
			Assert::IsTrue(bus.WriteHalfword(0x04000102, 0xC0));
			Assert::AreEqual(0xFFF0u, uint32_t(bus.ReadHalfword(0x04000100).value()));
			Assert::AreEqual(0xC0u, uint32_t(bus.ReadHalfword(0x04000102).value()));
			bus.Tick(1);
			Assert::AreEqual(0xFFF0u, uint32_t(bus.ReadHalfword(0x04000100).value()));
			bus.Tick(15);
			Assert::AreEqual(0xFFFFu, uint32_t(bus.ReadHalfword(0x04000100).value()));
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000202).value()));
			// A new reload value waits for the overflow.
			Assert::IsTrue(bus.WriteHalfword(0x04000100, 0xFF00));
			bus.Tick(1);
			Assert::AreEqual(0xFF00u, uint32_t(bus.ReadHalfword(0x04000100).value()));
			Assert::AreEqual(0x08u, uint32_t(bus.ReadHalfword(0x04000202).value()));

			// Stopping keeps the counter, and starting again reloads it.
			bus.Tick(5);
			Assert::IsTrue(bus.WriteHalfword(0x04000102, 0));
			bus.Tick(5);
			Assert::AreEqual(0xFF05u, uint32_t(bus.ReadHalfword(0x04000100).value()));
			Assert::IsTrue(bus.WriteByte(0x04000101, 0xEE));
			Assert::IsTrue(bus.WriteHalfword(0x04000102, 0x80));
			Assert::AreEqual(0xEE00u, uint32_t(bus.ReadHalfword(0x04000100).value()));

			// Timer 1 counts every 64 cycles.
			Assert::IsTrue(bus.WriteHalfword(0x04000106, 0x81));
			bus.Tick(64);
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000104).value()));
			bus.Tick(1);
			Assert::AreEqual(1u, uint32_t(bus.ReadHalfword(0x04000104).value()));
			bus.Tick(64 * 3);
			Assert::AreEqual(4u, uint32_t(bus.ReadHalfword(0x04000104).value()));
		}

		TEST_METHOD(Bus_TimerIrqDelaySurvivesSaveAndRepeatedOverflows)
		{
			Bus bus;
			Assert::IsTrue(bus.WriteHalfword(0x04000200, 8));
			Assert::IsTrue(bus.WriteHalfword(0x04000208, 1));
			Assert::IsTrue(bus.WriteWord(0x04000100, 0x00C0FFFF));
			bus.Tick(4); // Startup, first overflow, then two more cycles.
			Assert::IsTrue(bus.InterruptPending());
			Assert::IsFalse(bus.IrqReady());
			const auto saved = StateOf(bus);
			bus.Tick(3);
			Assert::IsTrue(bus.IrqReady());
			LoadStateFrom(bus, saved);
			bus.Tick(2);
			Assert::IsFalse(bus.IrqReady());
			bus.Tick(1);
			Assert::IsTrue(bus.IrqReady());
		}

		TEST_METHOD(Bus_CountUpTimersCountTheTimerBeforeOverflowing)
		{
			Bus bus;
			// Timer 0 overflows every 2 cycles. Timer 0 ignores count-up.
			Assert::IsTrue(bus.WriteHalfword(0x04000100, 0xFFFE));
			Assert::IsTrue(bus.WriteHalfword(0x04000102, 0x84));
			// Timer 1 counts its overflows, and overflows itself on the second.
			Assert::IsTrue(bus.WriteHalfword(0x04000104, 0xFFFE));
			Assert::IsTrue(bus.WriteHalfword(0x04000106, 0xC4));
			// Timer 2 counts timer 1's overflows but is stopped.
			Assert::IsTrue(bus.WriteHalfword(0x0400010A, 0x44));
			bus.Tick(1); // Timer 0 starts.
			bus.Tick(2);
			Assert::AreEqual(0xFFFEu, uint32_t(bus.ReadHalfword(0x04000100).value()));
			Assert::AreEqual(0xFFFFu, uint32_t(bus.ReadHalfword(0x04000104).value()));
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000202).value()));
			bus.Tick(2);
			Assert::AreEqual(0xFFFEu, uint32_t(bus.ReadHalfword(0x04000104).value()));
			Assert::AreEqual(0x10u, uint32_t(bus.ReadHalfword(0x04000202).value()));
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000108).value()));

			// Several overflows in one step all count.
			Assert::IsTrue(bus.WriteHalfword(0x04000108, 0));
			Assert::IsTrue(bus.WriteHalfword(0x0400010A, 0x84));
			// Timer 0 overflows 8 times and timer 1, from 0xFFFE, 4 times.
			bus.Tick(16);
			Assert::AreEqual(4u, uint32_t(bus.ReadHalfword(0x04000108).value()));
		}

		TEST_METHOD(Bus_SoundFifosPlayASampleOnEachOverflowOfTheirTimer)
		{
			Bus bus;
			Assert::IsTrue(bus.WriteHalfword(0x04000084, 0x80));
			// FIFO A follows timer 0 and FIFO B timer 1.
			Assert::IsTrue(bus.WriteHalfword(0x04000082, 0x4000));
			Assert::IsTrue(bus.WriteWord(0x040000A0, 0x80FF0201));
			Assert::IsTrue(bus.WriteHalfword(0x040000A4, 0x0605));
			Assert::IsTrue(bus.WriteByte(0x040000A6, 0x07));
			Assert::AreEqual(size_t(4), bus.Sound.FifoSize(0));
			Assert::AreEqual(size_t(3), bus.Sound.FifoSize(1));

			// Timer 0 overflows every 2 cycles, and FIFO A plays its oldest byte.
			Assert::IsTrue(bus.WriteHalfword(0x04000100, 0xFFFE));
			Assert::IsTrue(bus.WriteHalfword(0x04000102, 0x80));
			bus.Tick(1);
			Assert::AreEqual(0, int(bus.Sound.FifoSample(0)));
			bus.Tick(2);
			Assert::AreEqual(1, int(bus.Sound.FifoSample(0)));
			bus.Tick(4);
			Assert::AreEqual(-1, int(bus.Sound.FifoSample(0)));
			Assert::AreEqual(size_t(1), bus.Sound.FifoSize(0));
			Assert::AreEqual(0, int(bus.Sound.FifoSample(1)));
			Assert::AreEqual(size_t(3), bus.Sound.FifoSize(1));
			// Once empty it keeps playing its last sample, which is signed.
			bus.Tick(4);
			Assert::AreEqual(-128, int(bus.Sound.FifoSample(0)));
			Assert::AreEqual(size_t(0), bus.Sound.FifoSize(0));

			// The reset bits empty a FIFO and read back clear.
			Assert::IsTrue(bus.WriteHalfword(0x04000082, 0xC000));
			Assert::AreEqual(size_t(0), bus.Sound.FifoSize(1));
			Assert::AreEqual(0x4000u, uint32_t(bus.ReadHalfword(0x04000082).value()));
			// A byte store to SOUNDCNT_H doesn't empty it again.
			Assert::IsTrue(bus.WriteWord(0x040000A4, 0x04030201));
			Assert::IsTrue(bus.WriteByte(0x04000082, 0));
			Assert::AreEqual(size_t(4), bus.Sound.FifoSize(1));

			// A full FIFO ignores more bytes.
			for (int i = 0; i < 8; ++i) Assert::IsTrue(bus.WriteWord(0x040000A0, 0x11111111));
			Assert::IsTrue(bus.WriteByte(0x040000A0, 0x22));
			Assert::AreEqual(Apu::FifoCapacity, bus.Sound.FifoSize(0));

			// With the master enable clear the FIFOs don't play.
			Assert::IsTrue(bus.WriteHalfword(0x04000084, 0));
			bus.Tick(2);
			Assert::AreEqual(Apu::FifoCapacity, bus.Sound.FifoSize(0));
		}

		TEST_METHOD(Bus_SoundDmaRefillsAFifoWithFourWordsWhenItRunsLow)
		{
			Bus bus;
			for (uint32_t i = 0; i < 16; ++i) Assert::IsTrue(bus.WriteWord(0x02000000 + 4 * i, 0x01010101 * (i + 1)));
			Assert::IsTrue(bus.WriteHalfword(0x04000084, 0x80));
			// FIFO A follows timer 0 and FIFO B timer 1.
			Assert::IsTrue(bus.WriteHalfword(0x04000082, 0x4000));

			// DMA1 on special timing, repeating, to FIFO A. It asks for
			// halfwords and an incrementing destination, which a sound
			// transfer ignores, and doesn't run until the FIFO asks.
			Assert::IsTrue(bus.WriteWord(0x040000BC, 0x02000000));
			Assert::IsTrue(bus.WriteWord(0x040000C0, Apu::FifoA));
			Assert::IsTrue(bus.WriteHalfword(0x040000C4, 1));
			Assert::IsTrue(bus.WriteHalfword(0x040000C6, 0xB200));
			// DMA2 feeds FIFO B, whose timer is stopped.
			Assert::IsTrue(bus.WriteWord(0x040000C8, 0x02000000));
			Assert::IsTrue(bus.WriteWord(0x040000CC, Apu::FifoB));
			Assert::IsTrue(bus.WriteHalfword(0x040000D2, 0xB600));
			Assert::AreEqual(size_t(0), bus.Sound.FifoSize(0));

			// The first overflow finds FIFO A empty, so DMA fills 16 bytes.
			Assert::IsTrue(bus.WriteHalfword(0x04000100, 0xFFFF));
			Assert::IsTrue(bus.WriteHalfword(0x04000102, 0x80));
			bus.Tick(1);
			Assert::AreEqual(size_t(0), bus.Sound.FifoSize(0));
			bus.Tick(1);
			Assert::AreEqual(size_t(16), bus.Sound.FifoSize(0));
			Assert::AreEqual(0x02000010u, bus.Dma(1).CurrentSource);
			Assert::AreEqual(Apu::FifoA, bus.Dma(1).CurrentDestination);
			Assert::AreEqual(size_t(0), bus.Sound.FifoSize(1));

			// The next plays the first byte, leaving 15, and DMA adds 16 more.
			bus.Tick(1);
			Assert::AreEqual(1, int(bus.Sound.FifoSample(0)));
			Assert::AreEqual(size_t(31), bus.Sound.FifoSize(0));
			Assert::AreEqual(0x02000020u, bus.Dma(1).CurrentSource);
			Assert::IsTrue((bus.Dma(1).Control & DmaChannel::Enable) != 0);

			// Above 16 bytes there's no request. The samples come in order.
			bus.Tick(14);
			Assert::AreEqual(17u, uint32_t(bus.Sound.FifoSize(0)));
			Assert::AreEqual(0x02000020u, bus.Dma(1).CurrentSource);
			Assert::AreEqual(4, int(bus.Sound.FifoSample(0)));

			// Without repeat the channel turns off after one refill.
			Assert::IsTrue(bus.WriteHalfword(0x040000C6, 0));
			Assert::IsTrue(bus.WriteHalfword(0x040000C6, 0xB000));
			bus.Tick(1);
			Assert::AreEqual(size_t(32), bus.Sound.FifoSize(0));
			Assert::IsTrue((bus.Dma(1).Control & DmaChannel::Enable) == 0);
		}

		// Give FIFO A and B these samples to play, with SOUNDCNT_H as given.
		static void PlayFifoSamples(Apu& apu, int8_t a, int8_t b, uint16_t control)
		{
			apu.WriteHalfword(0x04000084, 0x80);
			apu.WriteHalfword(0x04000082, 0x4000);
			apu.WriteFifoByte(Apu::FifoA, static_cast<uint8_t>(a));
			apu.WriteFifoByte(Apu::FifoB, static_cast<uint8_t>(b));
			apu.TimerOverflow(0, 1);
			apu.TimerOverflow(1, 1);
			apu.WriteHalfword(0x04000082, control);
		}

		static std::vector<int16_t> TakeOneSample(Apu& apu)
		{
			std::vector<int16_t> samples;
			apu.TakeSamples(samples);
			apu.Tick(Apu::CyclesPerSample);
			samples.clear();
			apu.TakeSamples(samples);
			return samples;
		}

		TEST_METHOD(Apu_MixesTheFifosWithTheirVolumeAndPanning)
		{
			Apu apu;
			// FIFO A at full volume on the left, FIFO B at half on both sides.
			PlayFifoSamples(apu, 64, -32, 0x3204);
			Assert::IsTrue(std::vector<int16_t>{ 12288, -4096 } == TakeOneSample(apu));

			// Nothing routed is silence.
			apu.WriteHalfword(0x04000082, 0x000C);
			Assert::IsTrue(std::vector<int16_t>{ 0, 0 } == TakeOneSample(apu));

			// The sum clips at the top of the 10-bit range.
			Apu loud;
			PlayFifoSamples(loud, 127, 127, 0x330C);
			Assert::IsTrue(std::vector<int16_t>{ 32704, 32704 } == TakeOneSample(loud));

			// A lower bias clips sooner below.
			Apu low;
			PlayFifoSamples(low, -128, 0, 0x0104);
			low.WriteHalfword(0x04000088, 0x100);
			Assert::IsTrue(std::vector<int16_t>{ 0, -16384 } == TakeOneSample(low));

			// With the master enable clear the output is silent.
			apu.WriteHalfword(0x04000082, 0x3304);
			apu.WriteHalfword(0x04000084, 0);
			Assert::IsTrue(std::vector<int16_t>{ 0, 0 } == TakeOneSample(apu));
		}

		TEST_METHOD(Apu_MakesASampleEvery512CyclesAndKeepsUpToASecond)
		{
			Apu apu;
			std::vector<int16_t> samples;
			apu.Tick(Apu::CyclesPerSample - 1);
			apu.TakeSamples(samples);
			Assert::AreEqual(size_t(0), samples.size());
			apu.Tick(1);
			apu.Tick(2 * Apu::CyclesPerSample);
			apu.TakeSamples(samples);
			Assert::AreEqual(size_t(6), samples.size());
			// Taking them empties the buffer.
			apu.TakeSamples(samples);
			Assert::AreEqual(size_t(6), samples.size());

			// Past a second untaken, new samples are dropped.
			apu.Tick(2 * Apu::SampleRate * Apu::CyclesPerSample);
			samples.clear();
			apu.TakeSamples(samples);
			Assert::AreEqual(2 * Apu::MaxBufferedSamples, samples.size());

			// The CPU clock makes 32768 samples a second.
			Assert::AreEqual(16777216u, Apu::CyclesPerSample * Apu::SampleRate);
		}

		// Sound on, the PSG at 100%, and SOUNDCNT_L as given.
		static Apu PsgApu(uint16_t psgControl)
		{
			Apu apu;
			apu.WriteHalfword(0x04000084, 0x80);
			apu.WriteHalfword(0x04000082, 2);
			apu.WriteHalfword(0x04000080, psgControl);
			return apu;
		}

		// The left output of the next count samples.
		static std::vector<int> LeftSamples(Apu& apu, int count)
		{
			std::vector<int> left;
			for (int i = 0; i < count; ++i) left.push_back(TakeOneSample(apu)[0]);
			return left;
		}

		static uint16_t PlayingChannels(const Apu& apu)
		{
			return static_cast<uint16_t>(apu.ReadHalfword(0x04000084).value() & 0xF);
		}

		TEST_METHOD(Apu_SquareChannelPlaysItsDutyAtItsVolume)
		{
			// Channel 1 on the left at volume 8 of 8, so 15 is worth 15 * 8 * 64.
			Apu apu = PsgApu(0x1077);
			// Volume 15, 50% duty, and a duty step every 512 cycles.
			apu.WriteHalfword(0x04000062, 0xF080);
			apu.WriteHalfword(0x04000064, 0x8000 | 2016);
			Assert::AreEqual(uint16_t(1), PlayingChannels(apu));
			Assert::IsTrue(std::vector<int>{ 7680, 7680, -7680, -7680, -7680, -7680, 7680, 7680 } == LeftSamples(apu, 8));
			// Nothing reaches the right side.
			Assert::AreEqual(0, int(TakeOneSample(apu)[1]));

			// 50% PSG volume halves it, and the left volume scales it.
			apu.WriteHalfword(0x04000082, 1);
			apu.WriteHalfword(0x04000080, 0x1037);
			Assert::AreEqual(4 * 15 * 64 / 2, std::abs(LeftSamples(apu, 1)[0]));

			// Turning the DAC off stops the channel.
			apu.WriteHalfword(0x04000062, 0x0080);
			Assert::AreEqual(uint16_t(0), PlayingChannels(apu));
			Assert::AreEqual(0, LeftSamples(apu, 1)[0]);
		}

		TEST_METHOD(Apu_PsgLengthStopsAChannelAndTheEnvelopeFades)
		{
			Apu apu = PsgApu(0x2077);
			// Channel 2 with one length step left and the length enabled.
			apu.WriteHalfword(0x04000068, 0xF03F);
			apu.WriteHalfword(0x0400006C, 0xC000 | 2016);
			Assert::AreEqual(uint16_t(2), PlayingChannels(apu));
			apu.Tick(16777216 / 512);
			Assert::AreEqual(uint16_t(0), PlayingChannels(apu));

			// Without the length enable it plays on. The envelope (step 1,
			// falling) takes a volume off every 8 frame steps.
			apu.WriteHalfword(0x04000068, 0xF100);
			apu.WriteHalfword(0x0400006C, 0x8000 | 2016);
			apu.Tick(64 * (16777216 / 512));
			Assert::AreEqual(uint16_t(2), PlayingChannels(apu));
			Assert::AreEqual(7 * 8 * 64, std::abs(LeftSamples(apu, 1)[0]));
			// It stops falling at zero.
			apu.Tick(128 * (16777216 / 512));
			Assert::AreEqual(0, LeftSamples(apu, 1)[0]);

			// Turning sound off stops every channel.
			apu.WriteHalfword(0x0400006C, 0x8000 | 2016);
			apu.WriteHalfword(0x04000084, 0);
			apu.WriteHalfword(0x04000084, 0x80);
			Assert::AreEqual(uint16_t(0), PlayingChannels(apu));
		}

		TEST_METHOD(Apu_SweepRaisesChannel1AndStopsItOnOverflow)
		{
			Apu apu = PsgApu(0x1077);
			// Sweep every frame sequencer sweep step, by half the frequency.
			apu.WriteHalfword(0x04000060, 0x0011);
			apu.WriteHalfword(0x04000062, 0xF000);
			apu.WriteHalfword(0x04000064, 0x8400);
			apu.Tick(2 * (16777216 / 512));
			Assert::AreEqual(0x400u, apu.Written(0x04000064) & 0x7FFu);
			Assert::AreEqual(uint16_t(1), PlayingChannels(apu));
			// The third frame step sweeps to 0x600. The next sweep, 0x900,
			// would overflow, so the channel stops at once.
			apu.Tick(16777216 / 512);
			Assert::AreEqual(0x600u, apu.Written(0x04000064) & 0x7FFu);
			Assert::AreEqual(uint16_t(0), PlayingChannels(apu));

			// A sweep that would overflow on the restart stops it then.
			apu.WriteHalfword(0x04000064, 0x87FF);
			Assert::AreEqual(uint16_t(0), PlayingChannels(apu));
		}

		TEST_METHOD(Apu_WaveChannelPlaysItsBanksHighNibbleFirst)
		{
			Apu apu = PsgApu(0x4077);
			// The CPU fills bank 0 while bank 1 is selected, then bank 1.
			apu.WriteHalfword(0x04000070, 0x40);
			apu.WriteHalfword(0x04000090, 0x08F0);
			apu.WriteHalfword(0x04000070, 0x00);
			apu.WriteHalfword(0x04000090, 0x00FF);
			// Play bank 0 then bank 1, at 100%, a sample every 512 cycles.
			apu.WriteHalfword(0x04000070, 0xA0);
			apu.WriteHalfword(0x04000072, 0x2000);
			apu.WriteHalfword(0x04000074, 0x8000 | 1984);
			Assert::AreEqual(uint16_t(4), PlayingChannels(apu));
			// Samples 15, 0, 0, 8 become 15, -15, -15, 1 around zero.
			const auto samples = LeftSamples(apu, 32);
			Assert::AreEqual(-15 * 512, samples[0]);
			Assert::AreEqual(-15 * 512, samples[1]);
			Assert::AreEqual(1 * 512, samples[2]);
			// Sample 32 is the first of bank 1.
			Assert::AreEqual(15 * 512, samples[31]);

			// Volume 0 mutes it.
			apu.WriteHalfword(0x04000072, 0);
			Assert::AreEqual(0, LeftSamples(apu, 1)[0]);
		}

		TEST_METHOD(Apu_NoiseRepeatsEvery127ShiftsInItsSevenBitMode)
		{
			Apu apu = PsgApu(0x8077);
			apu.WriteHalfword(0x04000078, 0xF000);
			// Ratio 0 and shift 4: a shift every 512 cycles, 7-bit counter.
			apu.WriteHalfword(0x0400007C, 0x8048);
			Assert::AreEqual(uint16_t(8), PlayingChannels(apu));
			const auto samples = LeftSamples(apu, 254);
			Assert::IsTrue(std::equal(samples.begin(), samples.begin() + 127, samples.begin() + 127));
			Assert::IsTrue(std::ranges::count(samples, 7680) > 0 && std::ranges::count(samples, -7680) > 0);
		}

		TEST_METHOD(GbaEmulator_GivesTheSoundOfAFrame)
		{
			// A game that branches to itself forever.
			std::vector<uint8_t> rom(CartridgeHeaderEnd);
			for (size_t i = 0; i < rom.size(); i += 4) std::memcpy(&rom[i], "\xFE\xFF\xFF\xEA", 4);
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(std::move(rom)));
			std::vector<int16_t> samples;
			Assert::IsTrue(emulator.RunUntilVBlank());
			emulator.TakeSamples(samples);
			samples.clear();
			Assert::IsTrue(emulator.RunUntilVBlank());
			emulator.TakeSamples(samples);
			// A frame is about 548.6 samples.
			const size_t pairs = samples.size() / 2;
			Assert::IsTrue(pairs == Ppu::CyclesPerFrame / Apu::CyclesPerSample || pairs == Ppu::CyclesPerFrame / Apu::CyclesPerSample + 1);
		}

		TEST_METHOD(Bus_SerialRegistersReadBackAndANormalTransferFinishesAlone)
		{
			Bus bus;
			Assert::IsTrue(bus.WriteWord(0x04000120, 0x89ABCDEF));
			Assert::AreEqual(0x89ABCDEFu, bus.ReadWord(0x04000120).value());
			Assert::IsTrue(bus.WriteHalfword(0x0400012A, 0x0042));
			Assert::AreEqual(0x42u, uint32_t(bus.ReadHalfword(0x0400012A).value()));
			Assert::IsTrue(bus.WriteHalfword(0x04000140, 0xFFFF));
			Assert::AreEqual(0x47u, uint32_t(bus.ReadHalfword(0x04000140).value()));
			Assert::IsTrue(bus.WriteWord(0x04000154, 0x12345678));
			Assert::AreEqual(0x12345678u, bus.ReadWord(0x04000154).value());

			// With no cable, a normal mode transfer on the internal clock
			// finishes at once and requests the serial IRQ.
			Assert::IsTrue(bus.WriteHalfword(0x04000128, 0x4081));
			Assert::AreEqual(0x4001u, uint32_t(bus.ReadHalfword(0x04000128).value()));
			Assert::AreEqual(0x80u, uint32_t(bus.ReadHalfword(0x04000202).value()));

			// An external clock or multi-player mode waits for the other side.
			Assert::IsTrue(bus.WriteHalfword(0x04000202, 0x80));
			Assert::IsTrue(bus.WriteHalfword(0x04000128, 0x4080));
			Assert::AreEqual(0x4080u, uint32_t(bus.ReadHalfword(0x04000128).value()));
			Assert::IsTrue(bus.WriteHalfword(0x04000128, 0x6081));
			Assert::AreEqual(0x6081u, uint32_t(bus.ReadHalfword(0x04000128).value()));
			Assert::AreEqual(0u, uint32_t(bus.ReadHalfword(0x04000202).value()));
		}

		// Save states

		static std::string StateOf(const GbaEmulator& emulator)
		{
			std::stringstream out;
			emulator.SaveState(out);
			return out.str();
		}

		static void LoadStateFrom(GbaEmulator& emulator, const std::string& state)
		{
			std::stringstream in(state);
			emulator.LoadState(in);
		}

		static std::string StateOf(const Bus& bus)
		{
			std::stringstream out;
			State::Writer writer(out);
			bus.SaveState(writer);
			return out.str();
		}

		static void LoadStateFrom(Bus& bus, const std::string& state)
		{
			std::stringstream in(state);
			State::Reader reader(in);
			bus.LoadState(reader);
		}

		static void AssertSameState(const std::string& expected, const std::string& actual, std::wstring_view what)
		{
			if (expected == actual) return;
			const auto mismatch = std::ranges::mismatch(expected, actual);
			Assert::Fail(std::format(L"{}: the states differ from byte {} of {} (sizes {} and {})",
				what, mismatch.in1 - expected.begin(), expected.size(), expected.size(), actual.size()).c_str());
		}

		static std::vector<uint8_t> ReadRom(const std::filesystem::path& path)
		{
			std::ifstream file(path, std::ios::binary);
			Assert::IsTrue(file.is_open());
			return std::vector<uint8_t>(std::istreambuf_iterator<char>{file}, {});
		}

		// Run a game, save a state partway, and run on. Then load the state
		// into an emulator that has run the same game for a different time,
		// run the same steps, and check both end in the same state. A field
		// missing from the state would carry the second emulator's value and
		// make the two drift apart.
		static void VerifyStateRoundTrip(const std::vector<uint8_t>& rom, int saveAt, int after,
			const std::function<void(GbaEmulator&, int step)>& step, std::wstring_view what)
		{
			GbaEmulator first;
			Assert::IsTrue(first.LoadRom(rom));
			for (int i = 0; i < saveAt; ++i) step(first, i);
			const auto saved = StateOf(first);
			for (int i = saveAt; i < saveAt + after; ++i) step(first, i);
			const auto expected = StateOf(first);
			Assert::AreNotEqual(saved, expected, std::format(L"{}: nothing changed after the save", what).c_str());

			GbaEmulator second;
			Assert::IsTrue(second.LoadRom(rom));
			for (int i = 0; i < saveAt / 2 + 3; ++i) step(second, i);
			LoadStateFrom(second, saved);
			AssertSameState(saved, StateOf(second), std::format(L"{} straight after loading", what));
			for (int i = saveAt; i < saveAt + after; ++i) step(second, i);
			AssertSameState(expected, StateOf(second), what);
			Assert::IsTrue(first.GetDisplay().pixels == second.GetDisplay().pixels, std::format(L"{}: the pictures differ", what).c_str());
		}

		// One frame of the mGBA suite with the keys that pick a suite from its
		// menu by index and start it, as RunSuite presses them.
		static void SuiteFrame(GbaEmulator& emulator, int frame, int index)
		{
			uint16_t keys = 0;
			const int menu = frame - 4;
			if (menu >= 0 && menu < index * 4) keys = menu % 4 < 2 ? Key::Down : 0;
			else if (menu >= index * 4 && menu < index * 4 + 2) keys = Key::A;
			emulator.SetKeys(keys);
			Assert::IsTrue(emulator.RunUntilVBlank(), std::format(L"suite.gba stopped at PC 0x{:08X}", emulator.GetPC()).c_str());
		}

		static void Instruction(GbaEmulator& emulator, int)
		{
			Assert::IsTrue(emulator.Tick().has_value(), std::format(L"stopped at PC 0x{:08X}", emulator.GetPC()).c_str());
		}

		TEST_METHOD(SaveState_SuiteRunsOnTheSameFromAStateMidTest)
		{
			const auto rom = ReadRom(SuiteRomPath());
			// Timers and their IRQs, DMA, and memory, which logs to SRAM.
			for (const auto& [index, name] : { std::pair{ 4, L"timer IRQ" }, std::pair{ 9, L"DMA" }, std::pair{ 0, L"memory" } })
			{
				const int started = 4 + index * 4 + 2;
				VerifyStateRoundTrip(rom, started + 5, 40, [index](GbaEmulator& emulator, int frame) { SuiteFrame(emulator, frame, index); },
					std::format(L"suite.gba {}", name));
			}
		}

		TEST_METHOD(SaveState_SaveRomsRunOnTheSameFromAStateMidTest)
		{
			// Saved at several points, to catch the flash chip in the middle of commands.
			for (const char* name : { "sram", "flash64", "flash128" })
			{
				const auto rom = ReadRom(SaveRomPath(name));
				for (int saveAt : { 300, 1000, 3000, 10000 })
				{
					VerifyStateRoundTrip(rom, saveAt, 3000, Instruction, std::format(L"{} after {} instructions", std::wstring(name, name + std::strlen(name)), saveAt));
				}
			}
		}

		TEST_METHOD(SaveState_BiosRomRunsOnTheSameFromAStateInAnIrq)
		{
			// bios.gba takes SWIs and IRQs, which cover the CPU modes and the BIOS latch.
			const auto rom = ReadRom(BiosRomPath());
			for (int saveAt : { 50, 5000, 20000, 60000 })
			{
				VerifyStateRoundTrip(rom, saveAt, 5000, Instruction, std::format(L"bios.gba after {} instructions", saveAt));
			}
		}

		TEST_METHOD(SaveState_EepromRequestCarriesOnFromAState)
		{
			Bus first = FlashBus("EEPROM_V124");
			first.Save.BeginEepromTransfer(73);
			WriteEepromBlock(first, 6, 5, 0x0123456789ABCDEF);
			// Halfway through the address of a read.
			SendEepromBits(first, 0b11, 2);
			SendEepromBits(first, 0, 3);

			Bus second = FlashBus("EEPROM_V124");
			LoadStateFrom(second, StateOf(first));
			Assert::AreEqual(size_t(512), second.Save.Data().size());
			for (Bus* bus : { &first, &second })
			{
				SendEepromBits(*bus, 0b101, 3);
				SendEepromBits(*bus, 0, 1);
				for (int i = 0; i < 4; ++i) bus->ReadHalfword(0x0D000000);
				uint64_t data = 0;
				for (int i = 0; i < 64; ++i) data = (data << 1) | bus->ReadHalfword(0x0D000000).value();
				Assert::AreEqual(0x0123456789ABCDEFull, data);
			}

			// Part way through a reply: 4 unused bits and the first 8 data bits read.
			SendEepromBits(first, 0b11, 2);
			SendEepromBits(first, 5, 6);
			SendEepromBits(first, 0, 1);
			for (int i = 0; i < 12; ++i) first.ReadHalfword(0x0D000000);
			Bus third = FlashBus("EEPROM_V124");
			LoadStateFrom(third, StateOf(first));
			for (Bus* bus : { &first, &third })
			{
				uint64_t rest = 0;
				for (int i = 0; i < 56; ++i) rest = (rest << 1) | bus->ReadHalfword(0x0D000000).value();
				Assert::AreEqual(0x23456789ABCDEFull, rest);
				Assert::AreEqual(1u, uint32_t(bus->ReadHalfword(0x0D000000).value()));
			}
		}

		TEST_METHOD(SaveState_CpuKeepsEveryModesRegisters)
		{
			// Supervisor, then FIQ, which has its own R8-R14. Each mode's
			// registers differ, and FIQ is left active.
			Cpu first;
			for (uint32_t mode : { 0x13u, 0x12u, 0x11u })
			{
				Assert::IsTrue(first.WriteStatus(false, 1, mode));
				for (uint8_t i = 0; i < 15; ++i) first.SetRegister(i, mode << 24 | i);
				Assert::IsTrue(first.WriteStatus(true, 9, mode << 24 | 0x1F));
			}
			std::stringstream out;
			State::Writer writer(out);
			first.SaveState(writer);

			Cpu second;
			State::Reader reader(out);
			second.LoadState(reader);
			Assert::AreEqual(first.GetCpsr(), second.GetCpsr());
			for (uint32_t mode : { 0x11u, 0x12u, 0x13u, 0x1Fu })
			{
				Assert::IsTrue(first.WriteStatus(false, 1, mode));
				Assert::IsTrue(second.WriteStatus(false, 1, mode));
				for (uint8_t i = 0; i < 15; ++i) Assert::AreEqual(first.GetRegister(i), second.GetRegister(i));
				if (first.HasSpsr()) Assert::AreEqual(first.GetSpsr(), second.GetSpsr());
			}
		}

		TEST_METHOD(SaveState_ClockTransferAndTimeCarryOnFromAState)
		{
			int64_t seconds = 0;
			Bus first = ClockBus(&seconds);
			RtcPins firstPins{ first };
			firstPins.Command(0x26, { 0x24, 0x02, 0x29, 0x00, 0x13, 0x45, 0x30 });
			first.Clock.ClearChanged();
			// Three bytes into reading the date and time.
			firstPins.Begin();
			firstPins.Send(0xA6);
			for (int i = 0; i < 3; ++i) firstPins.Receive();

			Bus second = ClockBus(&seconds);
			LoadStateFrom(second, StateOf(first));
			// The game set the time, which the second emulator's save file doesn't have yet.
			Assert::IsTrue(second.Clock.Changed());
			RtcPins secondPins{ second };
			for (RtcPins* pins : { &firstPins, &secondPins })
			{
				Assert::AreEqual(0x04u, uint32_t(pins->Receive())); // Thursday
				Assert::AreEqual(0x13u, uint32_t(pins->Receive()));
				pins->End();
			}

			// The clock runs on from where the state left it.
			seconds = 90;
			const std::array<uint8_t, 7> later = { 0x24, 0x02, 0x29, 0x04, 0x13, 0x47, 0x00 };
			Assert::IsTrue(later == secondPins.ReadDateTime());
		}

		TEST_METHOD(SaveState_LoadMarksTheSaveChangedOnlyWhenItsDataDiffers)
		{
			std::vector<uint8_t> data(32 * 1024, 0x5A);
			GbaEmulator first;
			Assert::IsTrue(first.LoadRom(RomWithLibrary("SRAM_V113")));
			first.LoadSaveData(data);
			const auto state = StateOf(first);

			GbaEmulator second;
			Assert::IsTrue(second.LoadRom(RomWithLibrary("SRAM_V113")));
			LoadStateFrom(second, state);
			Assert::IsTrue(second.SaveChanged());
			Assert::IsTrue(std::ranges::equal(data, second.SaveData()));

			GbaEmulator same;
			Assert::IsTrue(same.LoadRom(RomWithLibrary("SRAM_V113")));
			same.LoadSaveData(data);
			LoadStateFrom(same, state);
			Assert::IsFalse(same.SaveChanged());
		}

		// Fill every I/O register, the video memory and the state behind the
		// registers with values that depend on the seed, so two buses filled
		// with different seeds differ in everything a state should hold.
		static void FillState(Bus& bus, uint32_t seed)
		{
			const auto value = [seed](uint32_t address) { return static_cast<uint16_t>(((address ^ seed) * 2654435761u) >> 16); };
			for (uint32_t address = 0x04000000; address < 0x04000400; address += 2)
			{
				uint16_t written = value(address);
				// A DMA started here would copy from wherever the values point.
				const uint32_t dma = address - DmaChannel::Base;
				if (dma < 4 * DmaChannel::Size && dma % DmaChannel::Size == 10) written &= ~DmaChannel::Enable;
				// HALTCNT would halt both; the test halts one.
				if (address == 0x04000300) bus.WriteByte(address, static_cast<uint8_t>(written));
				else bus.WriteHalfword(address, written);
			}
			// Mode 1 with BG2 on, wrapping round its map, so every pixel drawn
			// goes through BG2's affine reference point.
			bus.WriteHalfword(0x04000000, 0x0401);
			bus.WriteHalfword(0x0400000C, 0x2000);
			for (size_t i = 0; i < bus.Video.Vram.size(); ++i) bus.Video.Vram[i] = static_cast<uint8_t>(value(static_cast<uint32_t>(i)));
			for (size_t i = 0; i < bus.Video.Palette.size(); ++i) bus.Video.Palette[i] = value(static_cast<uint32_t>(i) * 2);
			for (size_t i = 0; i < bus.Video.Oam.size(); ++i) bus.Video.Oam[i] = static_cast<uint8_t>(value(static_cast<uint32_t>(i) * 3));
			bus.IntrWaitMask = value(0x1234);
			// Draw part of a frame, which moves the affine reference points on.
			bus.Tick(Ppu::CyclesPerLine * (20 + seed % 50) + seed % 1000);
		}

		// Everything the game could read back from the bus agrees.
		static void AssertSameReads(const Bus& expected, const Bus& actual, std::wstring_view what)
		{
			AssertSameState(StateOf(expected), StateOf(actual), what);
			const auto same = [&](uint32_t address, auto read)
			{
				const auto e = read(expected, address);
				const auto a = read(actual, address);
				if (e != a)
				{
					Assert::Fail(std::format(L"{}: 0x{:08X} reads 0x{:X}, expected 0x{:X}", what, address, a.value_or(0xDEAD), e.value_or(0xDEAD)).c_str());
				}
			};
			const auto halfword = [](const Bus& bus, uint32_t address) { return bus.ReadHalfword(address); };
			const auto byte = [](const Bus& bus, uint32_t address) { return bus.ReadByte(address); };
			const auto word = [](const Bus& bus, uint32_t address) { return bus.ReadWord(address); };
			for (uint32_t address = 0x04000000; address < 0x04000400; address += 2) same(address, halfword);
			// EWRAM, IWRAM, palette, VRAM and OAM.
			for (const auto [base, size] : { std::pair{ 0x02000000u, 256u * 1024 }, std::pair{ 0x03000000u, 32u * 1024 },
				std::pair{ 0x05000000u, 1024u }, std::pair{ 0x06000000u, 96u * 1024 }, std::pair{ 0x07000000u, 1024u } })
			{
				for (uint32_t address = base; address < base + size; address += 2) same(address, halfword);
			}
			for (uint32_t address = MgbaDebug::Buffer; address < MgbaDebug::Enable + 2; ++address) same(address, byte);
			// The BIOS latch, the open bus after the BIOS and past the cartridge, and save memory.
			for (uint32_t address : { 0x00000000u, 0x00004000u, 0x10000000u }) same(address, word);
			for (uint32_t address = SaveMemory::Base; address < SaveMemory::Base + 4; ++address) same(address, byte);
			Assert::AreEqual(expected.IsHalted(), actual.IsHalted(), std::format(L"{}: halted", what).c_str());
			Assert::AreEqual(expected.IntrWaitMask, actual.IntrWaitMask, std::format(L"{}: IntrWait mask", what).c_str());
			Assert::IsTrue(expected.Clock.DateTime() == actual.Clock.DateTime(), std::format(L"{}: clock", what).c_str());
			Assert::IsTrue(expected.Video.GetDisplay().pixels == actual.Video.GetDisplay().pixels, std::format(L"{}: picture", what).c_str());
		}

		TEST_METHOD(SaveState_EveryRegisterAndLatchComesBackFromAState)
		{
			int64_t seconds = 0;
			Bus first = ClockBus(&seconds);
			Bus second = ClockBus(&seconds);
			FillState(first, 0x1357);
			FillState(second, 0xACE0);

			// State that only shows through later accesses: the BIOS latch, the
			// instruction the open bus follows, the debug registers, a flash
			// command and bank, the last value DMA moved, and a clock transfer.
			// The first runs Thumb code in IWRAM after a SWI, the second the BIOS.
			for (uint32_t i = 0; i < 8; ++i) Assert::IsTrue(first.WriteWord(0x03000100 + i * 4, 0xCAFE0000 + i));
			first.BeginInstruction(0x00000100, 4);
			first.LeaveBios(BiosSwiExit);
			first.BeginInstruction(0x03000102, 2);
			second.BeginInstruction(0x00000200, 4);
			// DMA0 copies a word to EWRAM each HBlank, moving its destination on.
			Assert::IsTrue(first.WriteWord(0x040000B0, 0x03000100));
			Assert::IsTrue(first.WriteWord(0x040000B4, 0x02001000));
			Assert::IsTrue(first.WriteWord(0x040000B8, 0xA6000001)); // HBlank, repeat, word, one
			first.Tick(Ppu::CyclesPerLine * 3);
			first.Halt();
			Assert::IsTrue(first.WriteHalfword(MgbaDebug::Enable, 0xC0DE));
			Assert::IsTrue(first.WriteByte(MgbaDebug::Buffer, 'x'));
			const auto flash = [&](uint32_t offset, uint8_t value) { Assert::IsTrue(first.WriteByte(SaveMemory::Base + offset, value)); };
			const auto unlock = [&] { flash(0x5555, 0xAA); flash(0x2AAA, 0x55); };
			unlock(); flash(0x5555, 0xB0); flash(0, 1); // Bank 1
			unlock(); flash(0x5555, 0xA0); flash(2, 0x42); // Program a byte
			unlock(); // A command may follow
			Assert::IsTrue(first.WriteWord(0x03000000, 0x12345678));
			Assert::IsTrue(first.WriteWord(0x040000D4, 0x03000000)); // DMA3 from IWRAM
			Assert::IsTrue(first.WriteWord(0x040000D8, 0x02000000));
			Assert::IsTrue(first.WriteWord(0x040000DC, 0x84000001)); // One word, now
			RtcPins pins{ first };
			pins.Begin();
			pins.Send(0xA6);
			pins.Receive();

			LoadStateFrom(second, StateOf(first));
			AssertSameReads(first, second, L"after loading");

			for (Bus* bus : { &first, &second })
			{
				// The chip ID command, once unlocked. Then DMA from the BIOS repeats the latch.
				Assert::IsTrue(bus->WriteByte(SaveMemory::Base + 0x5555, 0x90));
				Assert::IsTrue(bus->WriteWord(0x040000D4, 0x00000000));
				Assert::IsTrue(bus->WriteWord(0x040000D8, 0x02000004));
				Assert::IsTrue(bus->WriteWord(0x040000DC, 0x84000001));
				RtcPins{ *bus }.Receive();
			}
			Assert::AreEqual(0x12345678u, second.ReadWord(0x02000004).value());
			AssertSameReads(first, second, L"after later accesses");

			// Timers, prescalers and drawing carry on alike.
			first.Tick(Ppu::CyclesPerFrame + 12345);
			second.Tick(Ppu::CyclesPerFrame + 12345);
			AssertSameReads(first, second, L"after running on");
		}

		// Loading a state that can't be used throws and leaves the emulator as it was.
		static void VerifyStateRejected(GbaEmulator& emulator, const std::string& state)
		{
			const auto before = StateOf(emulator);
			const bool changed = emulator.SaveChanged();
			Assert::ExpectException<State::InvalidState>([&] { LoadStateFrom(emulator, state); });
			AssertSameState(before, StateOf(emulator), L"after a rejected state");
			Assert::AreEqual(changed, emulator.SaveChanged());
		}

		static GbaEmulator RunningSuite(int frames)
		{
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(SuiteRomPath()));
			for (int i = 0; i < frames; ++i) SuiteFrame(emulator, i, 9);
			return emulator;
		}

		TEST_METHOD(SaveState_RejectsAStateCutShort)
		{
			auto emulator = RunningSuite(60);
			const auto state = StateOf(RunningSuite(20));
			// Cut in the CPU, in RAM, and in the last byte.
			for (size_t size : { size_t(10), state.size() / 2, state.size() - 1 })
			{
				VerifyStateRejected(emulator, state.substr(0, size));
			}
		}

		TEST_METHOD(SaveState_RejectsValuesTheHardwareCantHold)
		{
			auto emulator = RunningSuite(60);
			const auto state = StateOf(RunningSuite(20));
			// The CPSR follows R0-R12, SP, PC and LR. Mode 0 doesn't exist.
			auto mode = state;
			mode[64] = 0;
			VerifyStateRejected(emulator, mode);
			// The flag after the CPU says whether it is blocked.
			auto flag = state;
			flag[64 + 4 + 6 * 12 + 5 * 4] = 2;
			VerifyStateRejected(emulator, flag);
		}

		TEST_METHOD(SaveState_RejectsAnotherSaveTypeOrClock)
		{
			GbaEmulator flash;
			Assert::IsTrue(flash.LoadRom(RomWithLibrary("FLASH1M_V103")));
			GbaEmulator sram;
			Assert::IsTrue(sram.LoadRom(RomWithLibrary("SRAM_V113")));
			VerifyStateRejected(sram, StateOf(flash));

			GbaEmulator clock;
			Assert::IsTrue(clock.LoadRom(ClockRom()));
			VerifyStateRejected(flash, StateOf(clock));
			VerifyStateRejected(clock, StateOf(flash));
		}

		TEST_METHOD(SaveState_NeedsAGameLoaded)
		{
			GbaEmulator game;
			Assert::IsTrue(game.LoadRom(RomWithLibrary("NONE")));
			GbaEmulator empty;
			Assert::ExpectException<State::InvalidState>([&] { LoadStateFrom(empty, StateOf(game)); });
		}

		// Save state files

		static std::filesystem::path TemporaryStatePath(std::wstring_view name)
		{
			auto path = std::filesystem::temp_directory_path() / std::format(L"RetroGBm-{}.state", name);
			std::filesystem::remove(path);
			return path;
		}

		static std::string ReadFile(const std::filesystem::path& path)
		{
			std::ifstream file(path, std::ios::binary);
			Assert::IsTrue(file.is_open());
			return std::string(std::istreambuf_iterator<char>{file}, {});
		}

		static void WriteFile(const std::filesystem::path& path, const std::string& data)
		{
			std::ofstream file(path, std::ios::binary | std::ios::trunc);
			file.write(data.data(), static_cast<std::streamsize>(data.size()));
		}

		template<class T>
		static T ReadLittleEndian(const std::string& data, size_t offset)
		{
			uint64_t bits = 0;
			for (size_t i = 0; i < sizeof(T); ++i) bits |= uint64_t(static_cast<uint8_t>(data.at(offset + i))) << (i * 8);
			if constexpr (std::is_floating_point_v<T>) return std::bit_cast<T>(bits);
			else return static_cast<T>(bits);
		}

		// The emulator's clock for save state files, moved on by the test.
		struct StateClock
		{
			int64_t seconds = 0;
			void Use(GbaEmulator& emulator) { emulator.SetStateTimeSource([this] { return ClockTime(seconds); }); }
		};

		TEST_METHOD(StateFile_HeaderIsLaidOutAsTheGameBoyCoresThenTheState)
		{
			StateClock clock;
			GbaEmulator emulator;
			clock.Use(emulator);
			Assert::IsTrue(emulator.LoadRom(SuiteRomPath()));
			for (int i = 0; i < 20; ++i) SuiteFrame(emulator, i, 9);
			clock.seconds = 125;
			const auto path = TemporaryStatePath(L"Header");
			Assert::IsTrue(emulator.SaveStateFile(path));

			const auto file = ReadFile(path);
			const auto state = StateOf(emulator);
			Assert::AreEqual(size_t(64) + state.size(), file.size());
			Assert::AreEqual(std::string("RETROGBA"), file.substr(0, 8));
			Assert::AreEqual(GbaEmulator::StateFileVersion, ReadLittleEndian<int32_t>(file, 8));
			const int64_t unix = 1705320000 + 125;
			Assert::AreEqual(unix, ReadLittleEndian<int64_t>(file, 12)); // Created
			Assert::AreEqual(unix, ReadLittleEndian<int64_t>(file, 20)); // Modified
			Assert::AreEqual(125.0, ReadLittleEndian<double>(file, 28)); // Time played
			Assert::IsTrue(std::ranges::equal(emulator.RomChecksum(), std::string_view(file).substr(36, 16), [](uint8_t a, char b) { return a == static_cast<uint8_t>(b); }));
			Assert::AreEqual(std::string(12, '\0'), file.substr(52, 12));
			Assert::IsTrue(file.substr(64) == state);
			Assert::IsFalse(std::filesystem::exists(path.wstring() + L".tmp"));

			const auto info = GbaEmulator::ReadStateFileInfo(path);
			Assert::IsTrue(info.has_value());
			Assert::AreEqual(GbaEmulator::StateFileVersion, info->version);
			Assert::IsTrue(info->created == ClockTime(125) && info->modified == ClockTime(125));
			Assert::AreEqual(125.0, info->timePlayed.count());
			Assert::IsTrue(info->romChecksum == emulator.RomChecksum());
			std::filesystem::remove(path);
		}

		TEST_METHOD(StateFile_LoadsBackAndRunsOn)
		{
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(SuiteRomPath()));
			for (int i = 0; i < 30; ++i) SuiteFrame(emulator, i, 9);
			const auto path = TemporaryStatePath(L"LoadsBack");
			Assert::IsTrue(emulator.SaveStateFile(path));
			const auto saved = StateOf(emulator);
			for (int i = 30; i < 40; ++i) SuiteFrame(emulator, i, 9);
			const auto later = StateOf(emulator);

			emulator.LoadStateFile(path);
			AssertSameState(saved, StateOf(emulator), L"loaded from the file");
			for (int i = 30; i < 40; ++i) SuiteFrame(emulator, i, 9);
			AssertSameState(later, StateOf(emulator), L"run on from the file");
			std::filesystem::remove(path);
		}

		TEST_METHOD(StateFile_TimePlayedCarriesOnFromTheStateLoaded)
		{
			StateClock clock;
			GbaEmulator emulator;
			clock.Use(emulator);
			Assert::IsTrue(emulator.LoadRom(RomWithLibrary("NONE")));
			const auto first = TemporaryStatePath(L"Played1");
			const auto second = TemporaryStatePath(L"Played2");

			clock.seconds = 100;
			Assert::IsTrue(emulator.SaveStateFile(first));
			// Overwriting the slot keeps its creation date.
			clock.seconds = 300;
			Assert::IsTrue(emulator.SaveStateFile(first));
			auto info = GbaEmulator::ReadStateFileInfo(first);
			Assert::IsTrue(info->created == ClockTime(100) && info->modified == ClockTime(300));
			Assert::AreEqual(300.0, info->timePlayed.count());

			// Loading picks up its time, whichever slot is saved next.
			clock.seconds = 1000;
			emulator.LoadStateFile(first);
			clock.seconds = 1030;
			Assert::IsTrue(emulator.SaveStateFile(second));
			info = GbaEmulator::ReadStateFileInfo(second);
			Assert::AreEqual(330.0, info->timePlayed.count());
			Assert::IsTrue(info->created == ClockTime(1030));

			// A restart is a new game.
			emulator.Restart();
			clock.seconds = 1040;
			Assert::IsTrue(emulator.SaveStateFile(second));
			Assert::AreEqual(10.0, GbaEmulator::ReadStateFileInfo(second)->timePlayed.count());
			std::filesystem::remove(first);
			std::filesystem::remove(second);
		}

		TEST_METHOD(StateFile_TimePausedIsNotPlayed)
		{
			StateClock clock;
			GbaEmulator emulator;
			clock.Use(emulator);
			Assert::IsTrue(emulator.LoadRom(RomWithLibrary("NONE")));
			const auto path = TemporaryStatePath(L"Paused");
			const auto played = [&]
			{
				Assert::IsTrue(emulator.SaveStateFile(path));
				return GbaEmulator::ReadStateFileInfo(path)->timePlayed.count();
			};

			// Pausing twice changes nothing, as Android does.
			clock.seconds = 100;
			emulator.PausePlayTime(true);
			clock.seconds = 5000;
			emulator.PausePlayTime(true);
			Assert::AreEqual(100.0, played());

			emulator.PausePlayTime(false);
			clock.seconds = 5010;
			emulator.PausePlayTime(false);
			clock.seconds = 5020;
			Assert::AreEqual(120.0, played());

			// A state loaded while paused counts from when the game resumes.
			emulator.PausePlayTime(true);
			emulator.LoadStateFile(path);
			clock.seconds = 9000;
			emulator.PausePlayTime(false);
			clock.seconds = 9030;
			Assert::AreEqual(150.0, played());
			std::filesystem::remove(path);
		}

		TEST_METHOD(StateFile_AnotherGamesFileInTheSlotDoesNotGiveItsDate)
		{
			StateClock clock;
			GbaEmulator other;
			clock.Use(other);
			Assert::IsTrue(other.LoadRom(RomWithLibrary("SRAM_V113")));
			const auto path = TemporaryStatePath(L"OtherGame");
			Assert::IsTrue(other.SaveStateFile(path));

			GbaEmulator emulator;
			clock.Use(emulator);
			Assert::IsTrue(emulator.LoadRom(RomWithLibrary("NONE")));
			Assert::IsFalse(emulator.RomChecksum() == other.RomChecksum());
			clock.seconds = 50;
			Assert::IsTrue(emulator.SaveStateFile(path));
			Assert::IsTrue(GbaEmulator::ReadStateFileInfo(path)->created == ClockTime(50));
			std::filesystem::remove(path);
		}

		// Loading the file throws with this message and leaves the emulator as it was.
		static void VerifyStateFileRejected(GbaEmulator& emulator, const std::filesystem::path& path, std::string_view message)
		{
			const auto before = StateOf(emulator);
			try
			{
				emulator.LoadStateFile(path);
				Assert::Fail(L"The save state loaded");
			}
			catch (const State::InvalidState& error)
			{
				Assert::AreEqual(std::string(message), std::string(error.what()));
			}
			AssertSameState(before, StateOf(emulator), L"after a rejected file");
		}

		TEST_METHOD(StateFile_RejectsOtherFilesWithAMessage)
		{
			auto emulator = RunningSuite(30);
			const auto path = TemporaryStatePath(L"Rejected");
			Assert::IsTrue(RunningSuite(10).SaveStateFile(path));
			const auto good = ReadFile(path);
			const auto with = [&](size_t offset, std::string_view bytes)
			{
				auto data = good;
				data.replace(offset, bytes.size(), bytes);
				WriteFile(path, data);
			};

			with(0, "RETROGBM");
			VerifyStateFileRejected(emulator, path, "This save state is for a Game Boy game");
			with(0, "NOTSTATE");
			VerifyStateFileRejected(emulator, path, "This file isn't a save state");
			const auto version = [](int32_t n) { return std::string(reinterpret_cast<const char*>(&n), 4); };
			with(8, version(GbaEmulator::StateFileVersion + 1));
			VerifyStateFileRejected(emulator, path, "This save state was made by a newer version of RetroGBm");
			with(8, version(GbaEmulator::StateFileVersion - 1));
			VerifyStateFileRejected(emulator, path, "This save state was made by an older version of RetroGBm and can't be loaded");
			with(40, "x");
			VerifyStateFileRejected(emulator, path, "This save state is for a different game");
			WriteFile(path, good.substr(0, 40));
			VerifyStateFileRejected(emulator, path, "The save state is cut short");
			WriteFile(path, good.substr(0, good.size() - 1));
			VerifyStateFileRejected(emulator, path, "The save state is cut short");
			std::filesystem::remove(path);
			VerifyStateFileRejected(emulator, path, "Unable to open the save state");

			Assert::IsFalse(GbaEmulator::ReadStateFileInfo(path).has_value());
			with(0, "RETROGBM");
			Assert::IsFalse(GbaEmulator::ReadStateFileInfo(path).has_value());
			std::filesystem::remove(path);
		}

		TEST_METHOD(StateFile_FailedWriteLeavesNothing)
		{
			GbaEmulator emulator;
			Assert::IsTrue(emulator.LoadRom(RomWithLibrary("NONE")));
			const auto folder = std::filesystem::temp_directory_path() / L"RetroGBm-NoSuchFolder";
			std::filesystem::remove_all(folder);
			Assert::IsFalse(emulator.SaveStateFile(folder / L"Save-1.state"));
			Assert::IsFalse(std::filesystem::exists(folder));

			GbaEmulator empty;
			Assert::IsFalse(empty.SaveStateFile(TemporaryStatePath(L"NoGame")));
		}

	};
}
