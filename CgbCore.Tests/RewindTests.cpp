#include "CppUnitTest.h"
#include "NullDisplayOutput.h"
#include "NullNetworkOutput.h"
#include "NullSoundOutput.h"
#include "VideoTestFixture.h"

#include <RetroGBm/CgbEmulator.h>
#include <RetroGBm/RewindBuffer.h>
#include <RetroGBm/SaveStateHeader.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace CgbCoreTests
{
	namespace
	{
		std::vector<uint8_t> MakeState(size_t size, int seed)
		{
			std::vector<uint8_t> state(size, 0x11);
			for (size_t i = 0; i < size; i += 97)
			{
				state[i] = static_cast<uint8_t>(i * seed);
			}

			return state;
		}

		struct TestEmulator
		{
			NullDisplayOutput display_output;
			NullSoundOutput sound_output;
			NullNetworkOutput network_output;
			CgbEmulator emulator{ &display_output, &sound_output, &network_output };

			TestEmulator()
			{
				emulator.SetFramePacingEnabled(false);
				emulator.LoadRom((VideoTests::RomRoot() / "Blargg" / "dmg_sound" / "dmg_sound.gb").string());
			}

			void TickUntilStateCount(size_t count)
			{
				while (emulator.GetRewindStateCount() != count)
				{
					emulator.Tick();
				}
			}
		};

		std::vector<uint8_t> StateBody(const std::filesystem::path& path)
		{
			std::ifstream file(path, std::ios::binary);
			std::vector<uint8_t> data(std::istreambuf_iterator<char>(file), {});
			return std::vector<uint8_t>(data.begin() + sizeof(SaveStateHeader), data.end());
		}
	}

	TEST_CLASS(RewindBufferTests)
	{
	public:
		TEST_METHOD(Pop_SeveralPushed_ReturnsThemNewestFirst)
		{
			// Arrange - sizes differ, as a state's PPU FIFO can
			RewindBuffer buffer(10, 1024 * 1024);
			std::vector<std::vector<uint8_t>> states = { MakeState(5000, 1), MakeState(5003, 2), MakeState(4990, 3), MakeState(5000, 3) };
			for (const auto& state : states)
			{
				buffer.Push(state);
			}

			// Act and assert
			Assert::AreEqual(size_t(4), buffer.Count());
			for (auto it = states.rbegin(); it != states.rend(); ++it)
			{
				std::vector<uint8_t> state;
				Assert::IsTrue(buffer.Pop(state));
				Assert::IsTrue(*it == state);
			}

			std::vector<uint8_t> state;
			Assert::IsFalse(buffer.Pop(state));
			Assert::AreEqual(size_t(0), buffer.Count());
		}

		TEST_METHOD(Push_PastStateLimit_DropsOldest)
		{
			// Arrange
			RewindBuffer buffer(3, 1024 * 1024);

			// Act
			for (int i = 1; i <= 5; ++i)
			{
				buffer.Push(MakeState(1000, i));
			}

			// Assert
			Assert::AreEqual(size_t(3), buffer.Count());

			std::vector<uint8_t> state;
			buffer.Pop(state);
			buffer.Pop(state);
			buffer.Pop(state);
			Assert::IsTrue(MakeState(1000, 3) == state);
		}

		TEST_METHOD(Push_SimilarStates_StoredInLessThanTheirSize)
		{
			// Arrange
			RewindBuffer buffer(100, 64 * 1024 * 1024);
			std::vector<uint8_t> state(100000, 0);

			// Act - each state changes a few bytes
			for (int i = 0; i < 50; ++i)
			{
				state[i * 1000] = static_cast<uint8_t>(i + 1);
				buffer.Push(state);
			}

			// Assert - the newest is whole, the rest a few bytes each
			Assert::AreEqual(size_t(50), buffer.Count());
			Assert::IsTrue(buffer.MemoryUsed() < state.size() + 49 * 32);
		}

		TEST_METHOD(Push_PastByteLimit_DropsOldest)
		{
			// Arrange - every byte differs, so each delta is the full size
			RewindBuffer buffer(100, 3500);

			// Act
			for (int i = 0; i < 10; ++i)
			{
				buffer.Push(std::vector<uint8_t>(1000, static_cast<uint8_t>(i)));
			}

			// Assert
			Assert::IsTrue(buffer.MemoryUsed() <= 3500);
			Assert::IsTrue(buffer.Count() >= 2);
		}
	};

	TEST_CLASS(EmulatorRewindTests)
	{
	public:
		TEST_METHOD(Rewind_BackToAState_RestoresItExactly)
		{
			// Arrange - save as soon as a rewind state is taken, so both hold the same moment
			TestEmulator test;
			CgbEmulator& emulator = test.emulator;
			test.TickUntilStateCount(20);

			auto expected = std::filesystem::temp_directory_path() / "RetroGBm-rewind-expected.state";
			auto actual = std::filesystem::temp_directory_path() / "RetroGBm-rewind-actual.state";
			emulator.SaveState(expected.string());
			test.TickUntilStateCount(23);

			// Act - each tick goes back one state
			emulator.SetRewinding(true);
			for (int i = 0; i < 4; ++i)
			{
				emulator.Tick();
			}

			emulator.SetRewinding(false);

			// Assert
			Assert::AreEqual(size_t(19), emulator.GetRewindStateCount());
			emulator.SaveState(actual.string());
			Assert::IsTrue(StateBody(expected) == StateBody(actual));

			std::filesystem::remove(expected);
			std::filesystem::remove(actual);
		}

		TEST_METHOD(Rewind_PastOldestState_StaysAndResumes)
		{
			// Arrange
			TestEmulator test;
			CgbEmulator& emulator = test.emulator;
			test.TickUntilStateCount(3);

			// Act
			emulator.SetRewinding(true);
			for (int i = 0; i < 10; ++i)
			{
				emulator.Tick();
			}

			emulator.SetRewinding(false);

			// Assert - running again takes new states
			Assert::AreEqual(size_t(0), emulator.GetRewindStateCount());
			test.TickUntilStateCount(2);
		}

		TEST_METHOD(SetRewindEnabled_Off_ClearsAndTakesNoStates)
		{
			// Arrange
			TestEmulator test;
			CgbEmulator& emulator = test.emulator;
			test.TickUntilStateCount(3);

			// Act
			emulator.SetRewindEnabled(false);
			for (int i = 0; i < 100000; ++i)
			{
				emulator.Tick();
			}

			// Assert
			Assert::AreEqual(size_t(0), emulator.GetRewindStateCount());
		}
	};
}
