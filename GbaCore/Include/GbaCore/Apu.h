#pragma once

#include "GbaCore/State.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace Gba
{
	// The sound registers at 0x04000060-0x040000AF (GBATEK "GBA Sound
	// Controller"). They are kept and read back like the hardware's. The
	// Direct Sound FIFOs take samples and play them on timer overflows,
	// the four PSG channels play as the Game Boy's do, and the mixer turns
	// both into stereo output.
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

		static constexpr uint32_t FifoA = 0x040000A0;
		static constexpr uint32_t FifoB = 0x040000A4;
		static constexpr size_t FifoCapacity = 32;
		// A byte store to a FIFO adds that one byte.
		void WriteFifoByte(uint32_t address, uint8_t value);
		// Timer 0 or 1 overflowed count times: each FIFO it drives plays its
		// next sample per overflow. Returns the FIFOs (bit 0 for A, bit 1
		// for B) left with 16 bytes or fewer, which ask DMA for 16 more.
		unsigned TimerOverflow(int timer, unsigned count);
		// The sample a FIFO (0 for A, 1 for B) played last, and the bytes it holds.
		int8_t FifoSample(int fifo) const { return m_Fifos[fifo].sample; }
		size_t FifoSize(int fifo) const { return m_Fifos[fifo].size; }

		// Output is made at 32768 Hz, the rate of SOUNDBIAS's default
		// resolution, whatever resolution the game picks.
		static constexpr int SampleRate = 32768;
		static constexpr unsigned CyclesPerSample = 16777216 / SampleRate;
		// Samples the frontend hasn't taken are kept up to a second, then
		// new ones are dropped.
		static constexpr size_t MaxBufferedSamples = SampleRate;
		void Tick(unsigned cycles);
		// Cycles until the next sample is mixed.
		unsigned CyclesToSample() const { return CyclesPerSample - m_SampleCycles; }
		// Add the stereo samples (left, right, left, ...) made since the
		// last call to out, and forget them.
		void TakeSamples(std::vector<int16_t>& out);

		void SaveState(State::Writer& state) const;
		void LoadState(State::Reader& state);

	private:
		static constexpr uint32_t ControlEnd = 0x04000090; // Past SOUNDBIAS's unused half
		static constexpr uint32_t WaveRam = 0x04000090;
		static constexpr uint32_t Fifo = FifoA;
		static constexpr uint16_t MasterEnable = 0x80;
		bool Enabled() const;
		// The output now, left then right.
		std::array<int16_t, 2> Mix() const;

		// The PSG channels: 0 and 1 square waves (0 with a sweep), 2 the
		// wave channel and 3 noise. GBATEK "GBA Sound Channel 1-4".
		struct PsgChannel
		{
			bool on = false;
			uint16_t length = 0; // Steps left while the length enable is set
			int32_t timer = 0; // Cycles until the next duty step, sample or noise shift
			uint8_t step = 0; // Duty step, or the wave sample playing
			uint8_t volume = 0; // The envelope's volume, 0-15
			uint8_t envelopeTimer = 0;
		};
		std::array<PsgChannel, 4> m_Psg = {};
		uint16_t m_SweepShadow = 0;
		uint8_t m_SweepTimer = 0;
		bool m_SweepEnabled = false;
		uint16_t m_Lfsr = 0;
		// The frame sequencer clocks length, sweep and envelope at 512 Hz.
		uint8_t m_FrameStep = 0;
		uint32_t m_FrameCycles = 0;

		uint16_t Register(uint32_t address) const { return m_Registers[(address - Base) / 2]; }
		void WritePsg(uint32_t address, uint16_t value);
		bool DacOn(int channel) const;
		void Trigger(int channel);
		int32_t Period(int channel) const;
		void ClockFrameSequencer();
		uint16_t NextSweep();
		void TickPsg(unsigned cycles);
		// A channel's output, -15 to 15, before panning and volume.
		int PsgOutput(int channel) const;
		// The wave RAM bank the CPU sees: the one channel 3 isn't playing.
		std::array<uint16_t, 8>& CpuWaveBank();
		const std::array<uint16_t, 8>& CpuWaveBank() const;
		std::array<uint16_t, (ControlEnd - Base) / 2> m_Registers = {};
		std::array<std::array<uint16_t, 8>, 2> m_WaveBanks = {};

		// A Direct Sound FIFO: signed 8-bit samples, oldest first.
		struct SampleFifo
		{
			std::array<int8_t, FifoCapacity> data = {};
			uint8_t read = 0;
			uint8_t size = 0;
			int8_t sample = 0;
			void Push(uint8_t value);
			void Pop();
			void Clear() { read = size = 0; }
		};
		std::array<SampleFifo, 2> m_Fifos = {};

		uint32_t m_SampleCycles = 0; // Cycles toward the next sample
		std::vector<int16_t> m_Output;
		template<class Self, class Archive> static void Serialize(Self& self, Archive& state);
	};
}
