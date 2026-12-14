#pragma once

#include "GbaCore/Bus.h"
#include "GbaCore/Cpu.h"

#include <cstdint>
#include <filesystem>
#include <optional>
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
		std::optional<uint32_t> FetchOpcode() const;
		bool IsBlocked() const { return m_Blocked; }
		std::optional<uint16_t> ReadHalfword(uint32_t address) const { return m_Bus.ReadHalfword(address); }
		std::optional<uint32_t> ReadWord(uint32_t address) const { return m_Bus.ReadWord(address); }
		std::optional<uint32_t> Tick();
		const Display& GetDisplay() const { return m_Bus.Video.GetDisplay(); }
		bool RunUntilVBlank();

	private:
		Bus m_Bus;
		Cpu m_Cpu;
		bool m_Blocked = false;
	};
}
