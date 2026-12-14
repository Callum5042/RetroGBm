#pragma once

#include "GbaCore/Bus.h"
#include "GbaCore/Cpu.h"
#include "GbaCore/Keypad.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace Gba
{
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
		bool RunUntilVBlank();

		// The cartridge's battery-backed save memory, in the raw layout of a
		// .sav file, which other emulators share.
		SaveType GetSaveType() const { return m_Bus.Save.Type(); }
		std::span<const uint8_t> SaveData() const { return m_Bus.Save.Data(); }
		void LoadSaveData(std::span<const uint8_t> data) { m_Bus.Save.Load(data); }
		// Whether the game has changed its save since it was loaded or written.
		bool SaveChanged() const { return m_Bus.Save.Changed(); }
		// Fill the save memory from a file. False when the cartridge has no save
		// memory or the file can't be read, which leaves the memory erased.
		bool LoadSaveFile(const std::filesystem::path& path);
		// Write the save memory to a file. It goes to a temporary file first, so
		// a failed write keeps the old save.
		bool WriteSaveFile(const std::filesystem::path& path);

	private:
		Bus m_Bus;
		Cpu m_Cpu;
		bool m_Blocked = false;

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
	};
}
