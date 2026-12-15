#pragma once

#include "GbaCore/State.h"

#include <array>
#include <cstdint>
#include <optional>

namespace Gba
{
	// The sound registers at 0x04000060-0x040000AF (GBATEK "GBA Sound
	// Controller"). They are kept and read back like the hardware's, but
	// no sound is played yet.
	class Apu
	{
	public:
		static constexpr uint32_t Base = 0x04000060;
		static constexpr uint32_t End = 0x040000B0;
		static bool Contains(uint32_t address) { return address - Base < End - Base; }

		Apu() { Reset(); }
		void Reset();
		// Call with an even address that Contains.
		void WriteHalfword(uint32_t address, uint16_t value);
		// The readable bits of a register. Write-only registers and the
		// unused halfwords after SOUNDBIAS give nullopt: they read the open bus.
		std::optional<uint16_t> ReadHalfword(uint32_t address) const;
		// The register as last written, write-only bits included, for byte
		// stores that keep the other byte.
		uint16_t Written(uint32_t address) const;

		void SaveState(State::Writer& state) const;
		void LoadState(State::Reader& state);

	private:
		static constexpr uint32_t ControlEnd = 0x04000090; // Past SOUNDBIAS's unused half
		static constexpr uint32_t WaveRam = 0x04000090;
		static constexpr uint32_t Fifo = 0x040000A0;
		static constexpr uint16_t MasterEnable = 0x80;
		bool Enabled() const;
		// The wave RAM bank the CPU sees: the one channel 3 isn't playing.
		std::array<uint16_t, 8>& CpuWaveBank();
		const std::array<uint16_t, 8>& CpuWaveBank() const;
		std::array<uint16_t, (ControlEnd - Base) / 2> m_Registers = {};
		std::array<std::array<uint16_t, 8>, 2> m_WaveBanks = {};
		template<class Self, class Archive> static void Serialize(Self& self, Archive& state);
	};
}
