#pragma once

#include "GbaCore/Bus.h"
#include "GbaCore/Cheats.h"
#include "GbaCore/Cpu.h"
#include "GbaCore/Keypad.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <istream>
#include <optional>
#include <ostream>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace Gba
{
	// What a save state file's header says, for a list of slots.
	struct StateFileInfo
	{
		int32_t version = 0;
		std::chrono::system_clock::time_point created;
		std::chrono::system_clock::time_point modified;
		// Play time of the game the state comes from, since it started.
		std::chrono::duration<double> timePlayed{};
		std::array<uint8_t, 16> romChecksum = {};
	};

	class GbaEmulator
	{
	public:
		bool LoadRom(const std::filesystem::path& path);
		bool LoadRom(std::vector<uint8_t> rom);
		void Restart();

		uint32_t GetRegister(uint8_t index) const { return m_Cpu.GetRegister(index); }
		uint32_t GetPC() const { return m_Cpu.ProgramCounter; }
		uint32_t GetLR() const { return m_Cpu.LinkRegister; }
		uint32_t GetSP() const { return m_Cpu.StackPointer; }
		bool IsThumb() const { return m_Cpu.IsThumb(); }
		uint32_t GetCpsr() const { return m_Cpu.GetCpsr(); }
		bool IsRunning() const { return !m_Blocked && FetchOpcode().has_value(); }
		// The instruction that runs next, which may already be in the pipeline.
		std::optional<uint32_t> FetchOpcode() const;
		bool IsBlocked() const { return m_Blocked; }
		std::optional<uint16_t> ReadHalfword(uint32_t address) const { return m_Bus.ReadHalfword(address); }
		std::optional<uint32_t> ReadWord(uint32_t address) const { return m_Bus.ReadWord(address); }
		// Run one instruction and return it. While the CPU is halted this
		// advances the hardware and returns the instruction that runs next.
		std::optional<uint32_t> Tick();
		const Display& GetDisplay() const { return m_Bus.Video.GetDisplay(); }
		// The keys held, as Key bits.
		void SetKeys(uint16_t keys) { m_Bus.SetKeys(keys); }
		// Receives messages the game logs through mGBA's debug registers.
		void SetDebugOutput(std::function<void(int level, std::string_view message)> output) { m_Bus.Debug.Output = std::move(output); }
		// Run to the start of the next VBlank, then apply the cheats that are on.
		bool RunUntilVBlank();

		// GameShark and Action Replay cheats. They can be changed from another
		// thread while the game runs.
		CheatEngine& Cheats() { return m_Cheats; }
		const CheatEngine& Cheats() const { return m_Cheats; }

		// Sound comes out as 16-bit stereo at Apu::SampleRate. Add the
		// samples (left, right, left, ...) made since the last call to out.
		// Up to a second is kept for a frontend that falls behind.
		void TakeSamples(std::vector<int16_t>& out) { m_Bus.Sound.TakeSamples(out); }

		// The cartridge's battery-backed save memory, in the raw layout of a
		// .sav file, which other emulators share.
		SaveType GetSaveType() const { return m_Bus.Save.Type(); }
		std::span<const uint8_t> SaveData() const { return m_Bus.Save.Data(); }
		void LoadSaveData(std::span<const uint8_t> data) { m_Bus.Save.Load(data); }
		// Whether the game has changed its save, or set its clock, since it was
		// loaded or written.
		bool SaveChanged() const { return m_Bus.Save.Changed() || m_Bus.Clock.Changed(); }
		// Fill the save memory from a file, and the clock from the 16 bytes
		// after it if the cartridge has one (mGBA's layout). False when the
		// cartridge has no save memory or the file can't be read, which leaves
		// the memory erased and the clock on the host's time.
		bool LoadSaveFile(const std::filesystem::path& path);
		// Write the save memory to a file, then the clock if there is one. It
		// goes to a temporary file first, so a failed write keeps the old save.
		bool WriteSaveFile(const std::filesystem::path& path);

		// The cartridge's real-time clock, as Rtc describes.
		bool HasClock() const { return m_Bus.Clock.Present(); }
		std::array<uint8_t, 7> ClockDateTime() const { return m_Bus.Clock.DateTime(); }
		// Where the clock gets the host time. Tests replace it.
		void SetClockSource(std::function<std::chrono::system_clock::time_point()> now) { m_Bus.Clock.Now = std::move(now); }

		// A snapshot of the running game: the CPU, memory and hardware, the
		// save memory and the clock. The ROM and the keys held aren't in it,
		// so a state only fits the game it came from.
		void SaveState(std::ostream& out) const;
		// Throws State::InvalidState if the state is cut short, holds values
		// the hardware can't, or has a different save type or clock. The
		// emulator is then left as it was.
		void LoadState(std::istream& in);

		// Save state files: a 64-byte header laid out as the Game Boy core's,
		// with the identifier RETROGBA, then the state. Only this version
		// loads until the format settles.
		static constexpr int32_t StateFileVersion = 5;
		// The file goes to a temporary file first, so a failed write keeps
		// the old one. A file there from the same game keeps its creation date.
		bool SaveStateFile(const std::filesystem::path& path);
		// Throws State::InvalidState, with a message for the player, if the
		// file isn't a GBA save state of this version for this game, or can't
		// be loaded. The emulator is then left as it was.
		void LoadStateFile(const std::filesystem::path& path);
		// The header of a GBA save state file, or nullopt if it isn't one.
		static std::optional<StateFileInfo> ReadStateFileInfo(const std::filesystem::path& path);
		// Identifies the ROM loaded, for save state files.
		const std::array<uint8_t, 16>& RomChecksum() const { return m_RomChecksum; }
		// Stops the play time in save state files while the frontend holds the
		// game. Call it from the thread that saves and loads state files, or
		// under the same lock.
		void PausePlayTime(bool pause);
		// Where save state files get the time. Tests replace it.
		void SetStateTimeSource(std::function<std::chrono::system_clock::time_point()> now) { m_StateNow = std::move(now); }

	private:
		Bus m_Bus;
		Cpu m_Cpu;
		bool m_Blocked = false;
		CheatEngine m_Cheats;
		void ApplyCheats();

		// The CPU fetches two instructions ahead of the one it runs, so a store
		// to either of them has no effect until a jump refills the pipeline.
		struct Pipeline
		{
			uint32_t address = 0;
			bool thumb = false;
			std::array<std::optional<uint32_t>, 2> opcodes;
		};
		std::optional<Pipeline> m_Pipeline;
		bool PipelineHolds(uint32_t pc, bool thumb) const;

		void WriteState(State::Writer& state) const;
		void ReadState(State::Reader& state);

		std::array<uint8_t, 16> m_RomChecksum = {};
		std::function<std::chrono::system_clock::time_point()> m_StateNow = [] { return std::chrono::system_clock::now(); };
		// Play time counts from a restart, or from a state loaded with the
		// time it had already been played, and stops while paused.
		std::chrono::system_clock::time_point m_PlayStart;
		bool m_PlayTimePaused = false;
		std::chrono::duration<double> m_PlayedBefore{};
		std::chrono::duration<double> TimePlayed() const;
	};
}
