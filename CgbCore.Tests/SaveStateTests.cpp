#include "CppUnitTest.h"
#include "NullDisplayOutput.h"
#include "NullNetworkOutput.h"
#include "NullSoundOutput.h"
#include "VideoTestFixture.h"

#include <RetroGBm/CgbEmulator.h>
#include <RetroGBm/SaveStateHeader.h>

#include <chrono>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace CgbCoreTests
{
	namespace
	{
		struct TestEmulator
		{
			NullDisplayOutput display_output;
			NullSoundOutput sound_output;
			NullNetworkOutput network_output;
			CgbEmulator emulator{ &display_output, &sound_output, &network_output };

			TestEmulator()
			{
				emulator.SetFramePacingEnabled(false);
			}

			void Run(int instructions)
			{
				for (int i = 0; i < instructions; ++i)
				{
					emulator.Tick();
				}
			}
		};

		// ROM only CGB cartridge of NOPs
		std::vector<uint8_t> MakeRom()
		{
			std::vector<uint8_t> rom(0x8000, 0x00);
			rom[0x0143] = 0x80;
			return rom;
		}

		std::vector<uint8_t> ReadFile(const std::filesystem::path& path)
		{
			std::ifstream file(path, std::ios::binary);
			return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), {});
		}

		void WriteFile(const std::filesystem::path& path, const std::vector<uint8_t>& data)
		{
			std::ofstream file(path, std::ios::binary);
			file.write(reinterpret_cast<const char*>(data.data()), data.size());
		}

		// The state after the header, which holds the save dates
		std::vector<uint8_t> StateBody(const std::filesystem::path& path)
		{
			auto data = ReadFile(path);
			return std::vector<uint8_t>(data.begin() + sizeof(SaveStateHeader), data.end());
		}

		double TimePlayed(const std::filesystem::path& path)
		{
			SaveStateHeader header;
			std::memcpy(&header, ReadFile(path).data(), sizeof(SaveStateHeader));
			return header.time_played;
		}

		void SetTimePlayed(const std::filesystem::path& path, double seconds)
		{
			auto data = ReadFile(path);
			std::memcpy(data.data() + offsetof(SaveStateHeader, time_played), &seconds, sizeof(seconds));
			WriteFile(path, data);
		}

		template<class T> void Append(std::vector<uint8_t>& out, T value)
		{
			for (size_t i = 0; i < sizeof(T); ++i) out.push_back(static_cast<uint8_t>(static_cast<uint64_t>(value) >> (i * 8)));
		}

		void Append(std::vector<uint8_t>& out, const std::vector<uint8_t>& from, size_t offset, size_t count)
		{
			out.insert(out.end(), from.begin() + offset, from.begin() + offset + count);
		}

		// Rewrites a current state of a ROM only cartridge (no SGB) in the version 2 layout that this build would have written
		std::vector<uint8_t> ToVersion2(const std::vector<uint8_t>& v3, bool with_undocumented_registers)
		{
			const size_t header = sizeof(SaveStateHeader);
			const size_t cpu = 16;
			const size_t timer = 11;
			const size_t work_ram = 0x8000;
			const size_t high_ram = 0x80;
			const size_t ram = 4 + work_ram + 4 + high_ram + 1;

			// After the DMA's OAM lock: 5 flags, 4 undocumented registers, the APU (268), joypad (2), serial (2)
			// and whether there is a Super Game Boy (1, version 4)
			const size_t tail = 5 + 4 + 268 + 2 + 2 + 1;

			std::vector<uint8_t> v2;
			SaveStateHeader v2_header;
			std::memcpy(&v2_header, v3.data(), header);
			v2_header.version = 2;
			v2.resize(header);
			std::memcpy(v2.data(), &v2_header, header);

			size_t at = header;
			Append(v2, v3, at, cpu);
			at += cpu;

			// Timer context as a padded struct, without the reload state
			Append(v2, v3, at, 5);
			v2.push_back(0);
			at += timer;

			// Work and high RAM with size_t lengths
			Append(v2, size_t(work_ram));
			Append(v2, v3, at + 4, work_ram);
			Append(v2, size_t(high_ram));
			Append(v2, v3, at + 4 + work_ram + 4, high_ram + 1);
			at += ram;

			// Cartridge, display, PPU and DMA without the OAM lock
			const size_t oam_locked = v3.size() - tail - 1;
			Append(v2, v3, at, oam_locked - at);

			Append(v2, v3, oam_locked + 1, with_undocumented_registers ? 9 : 5);
			return v2;
		}
	}

	TEST_CLASS(SaveStateTests)
	{
	public:
		TEST_METHOD(SaveState_LoadAndRunAgain_ReachesSameState)
		{
			// Arrange - the sound tests keep the APU busy
			TestEmulator test;
			CgbEmulator& emulator = test.emulator;
			emulator.LoadRom((VideoTests::RomRoot() / "Blargg" / "dmg_sound" / "dmg_sound.gb").string());
			test.Run(300000);
			Assert::AreEqual(0x80, emulator.ReadIO(0xFF26) & 0x80, L"APU powered on");

			auto start = std::filesystem::temp_directory_path() / "RetroGBm-roundtrip-start.state";
			auto first = std::filesystem::temp_directory_path() / "RetroGBm-roundtrip-first.state";
			auto second = std::filesystem::temp_directory_path() / "RetroGBm-roundtrip-second.state";

			emulator.SaveState(start.string());
			test.Run(100000);
			emulator.SaveState(first.string());

			// Act
			emulator.LoadState(start.string());
			test.Run(100000);
			emulator.SaveState(second.string());

			// Assert
			Assert::IsTrue(StateBody(first) == StateBody(second));

			std::filesystem::remove(start);
			std::filesystem::remove(first);
			std::filesystem::remove(second);
		}

		TEST_METHOD(SaveState_JoypadSelectAndSerial_Restored)
		{
			// Arrange
			TestEmulator test;
			CgbEmulator& emulator = test.emulator;
			emulator.LoadRom(MakeRom());
			emulator.WriteIO(0xFF00, 0x20);
			emulator.WriteIO(0xFF01, 0x37);
			const uint8_t joypad = emulator.ReadIO(0xFF00);

			auto path = std::filesystem::temp_directory_path() / "RetroGBm-select-serial.state";
			emulator.SaveState(path.string());

			emulator.WriteIO(0xFF00, 0x10);
			emulator.WriteIO(0xFF01, 0x42);

			// Act
			emulator.LoadState(path.string());

			// Assert
			Assert::AreEqual(int(joypad), int(emulator.ReadIO(0xFF00)));
			Assert::AreEqual(0x37, int(emulator.ReadIO(0xFF01)));
			std::filesystem::remove(path);
		}

		TEST_METHOD(SaveState_TimePlayed_LeavesOutTimePaused)
		{
			// Arrange
			TestEmulator test;
			CgbEmulator& emulator = test.emulator;
			emulator.LoadRom(MakeRom());
			auto path = std::filesystem::temp_directory_path() / "RetroGBm-played-paused.state";

			// Act - Android saves as it goes into the background, and again the next time
			emulator.Pause(true);
			emulator.SaveState(path.string());
			const double before = TimePlayed(path);
			std::this_thread::sleep_for(std::chrono::milliseconds(300));
			emulator.SaveState(path.string());
			const double after = TimePlayed(path);

			// Assert
			Assert::AreEqual(before, after);
			std::filesystem::remove(path);
		}

		TEST_METHOD(SaveState_TimePlayed_CarriesOnFromTheStateLoaded)
		{
			// Arrange
			TestEmulator test;
			CgbEmulator& emulator = test.emulator;
			emulator.LoadRom(MakeRom());
			emulator.Pause(true);

			auto loaded = std::filesystem::temp_directory_path() / "RetroGBm-played-loaded.state";
			auto overwritten = std::filesystem::temp_directory_path() / "RetroGBm-played-overwritten.state";
			emulator.SaveState(loaded.string());
			emulator.SaveState(overwritten.string());
			SetTimePlayed(loaded, 3600);
			SetTimePlayed(overwritten, 36000);

			// Act
			emulator.LoadState(loaded.string());
			emulator.SaveState(overwritten.string());

			// Assert - not added to the time of the state it replaced
			Assert::AreEqual(3600.0, TimePlayed(overwritten));
			std::filesystem::remove(loaded);
			std::filesystem::remove(overwritten);
		}

		TEST_METHOD(LoadState_Version2_LoadsSameState)
		{
			// Arrange
			TestEmulator test;
			CgbEmulator& emulator = test.emulator;
			emulator.LoadRom(MakeRom());
			emulator.WriteIO(0xFF72, 0x12);
			test.Run(5000);

			auto v3 = std::filesystem::temp_directory_path() / "RetroGBm-v3.state";
			auto v2 = std::filesystem::temp_directory_path() / "RetroGBm-v2.state";
			auto resaved = std::filesystem::temp_directory_path() / "RetroGBm-v2-resaved.state";
			emulator.SaveState(v3.string());
			WriteFile(v2, ToVersion2(ReadFile(v3), true));

			test.Run(5000);
			emulator.WriteIO(0xFF72, 0x99);

			// Act
			emulator.LoadState(v2.string());

			// Assert - the parts version 2 has come back the same
			emulator.SaveState(resaved.string());
			auto expected = StateBody(v3);
			auto actual = StateBody(resaved);
			const size_t version2_only = 2 + 2 + 268;
			Assert::AreEqual(expected.size(), actual.size());
			Assert::IsTrue(std::equal(expected.begin(), expected.end() - version2_only, actual.begin()));
			Assert::AreEqual(0x12, int(emulator.ReadIO(0xFF72)));

			std::filesystem::remove(v3);
			std::filesystem::remove(v2);
			std::filesystem::remove(resaved);
		}

		TEST_METHOD(LoadState_Version2WithoutUndocumentedRegisters_FallsBackToInitialValues)
		{
			// Arrange
			TestEmulator test;
			CgbEmulator& emulator = test.emulator;
			emulator.LoadRom(MakeRom());

			auto v3 = std::filesystem::temp_directory_path() / "RetroGBm-v3-undocumented.state";
			auto v2 = std::filesystem::temp_directory_path() / "RetroGBm-v2-undocumented.state";
			emulator.SaveState(v3.string());
			WriteFile(v2, ToVersion2(ReadFile(v3), false));

			emulator.WriteIO(0xFF72, 0x99);
			emulator.WriteIO(0xFF75, 0x30);

			// Act
			emulator.LoadState(v2.string());

			// Assert
			Assert::AreEqual(0x00, int(emulator.ReadIO(0xFF72)));
			Assert::AreEqual(0x8F, int(emulator.ReadIO(0xFF75)));

			std::filesystem::remove(v3);
			std::filesystem::remove(v2);
		}
	};
}
