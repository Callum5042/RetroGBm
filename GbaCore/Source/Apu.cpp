#include "GbaCore/Apu.h"

#include <algorithm>
#include <limits>

namespace Gba
{
	namespace
	{
		constexpr uint32_t Sound3Select = 0x04000070; // SOUND3CNT_L
		constexpr uint32_t DirectSoundControl = 0x04000082; // SOUNDCNT_H
		constexpr uint32_t SoundEnable = 0x04000084; // SOUNDCNT_X
		// SOUNDCNT_H bits for FIFO A, and for FIFO B four bits higher.
		constexpr uint16_t FifoTimer = 0x0400;
		constexpr uint16_t FifoReset = 0x0800;
		// SOUNDCNT_H bits for FIFO A's volume and its right and left
		// outputs, and for FIFO B one bit or four bits higher.
		constexpr uint16_t FifoFullVolume = 0x0004;
		constexpr uint16_t FifoRight = 0x0100;
		constexpr uint16_t FifoLeft = 0x0200;
		// A FIFO this empty asks DMA to refill it.
		constexpr size_t FifoRefillLevel = 16;
		constexpr uint32_t SoundBias = 0x04000088;
		// While the master enable is clear, 0x60-0x81 read as zero and ignore writes.
		constexpr uint32_t ResetEnd = 0x04000082;

		// The bits each register halfword reads back, from SOUND1CNT_L to the
		// half after SOUNDBIAS. Lengths, frequencies and restart bits are write-only.
		constexpr std::array<uint16_t, 24> ReadMasks = {
			0x007F, 0xFFC0, 0x4000, 0, // SOUND1CNT_L, _H, _X, unused
			0xFFC0, 0, 0x4000, 0, // SOUND2CNT_L, unused, SOUND2CNT_H, unused
			0x00E0, 0xE000, 0x4000, 0, // SOUND3CNT_L, _H, _X, unused
			0xFF00, 0, 0x40FF, 0, // SOUND4CNT_L, unused, SOUND4CNT_H, unused
			0xFF77, 0x770F, 0x0080, 0, // SOUNDCNT_L, _H, _X, unused
			0xC3FE, 0, 0, 0, // SOUNDBIAS, unused, then two open bus halfwords
		};
	}

	void Apu::Reset()
	{
		m_Registers.fill(0);
		for (auto& bank : m_WaveBanks) bank.fill(0);
		m_Fifos = {};
		m_SampleCycles = 0;
		m_Output.clear();
		// The BIOS centres the output before the game starts.
		m_Registers[(SoundBias - Base) / 2] = 0x200;
	}

	bool Apu::Enabled() const
	{
		return (m_Registers[(SoundEnable - Base) / 2] & MasterEnable) != 0;
	}

	std::array<uint16_t, 8>& Apu::CpuWaveBank()
	{
		return m_WaveBanks[(m_Registers[(Sound3Select - Base) / 2] & 0x40) ? 0 : 1];
	}

	const std::array<uint16_t, 8>& Apu::CpuWaveBank() const
	{
		return m_WaveBanks[(m_Registers[(Sound3Select - Base) / 2] & 0x40) ? 0 : 1];
	}

	void Apu::WriteHalfword(uint32_t address, uint16_t value)
	{
		if (address >= Fifo)
		{
			WriteFifoByte(address, static_cast<uint8_t>(value));
			WriteFifoByte(address + 1, static_cast<uint8_t>(value >> 8));
			return;
		}
		if (address >= WaveRam)
		{
			CpuWaveBank()[(address - WaveRam) / 2] = value;
			return;
		}
		if (address < ResetEnd && !Enabled()) return;
		if (address == SoundEnable)
		{
			// The channel status bits are read-only and show no channel playing.
			value &= MasterEnable;
			if (!value) std::fill(m_Registers.begin(), m_Registers.begin() + (ResetEnd - Base) / 2, uint16_t(0));
		}
		if (address == DirectSoundControl)
		{
			// The reset bits empty a FIFO and aren't kept, so a later byte
			// store to the register doesn't empty it again.
			if (value & FifoReset) m_Fifos[0].Clear();
			if (value & (FifoReset << 4)) m_Fifos[1].Clear();
			value &= ~(FifoReset | (FifoReset << 4));
		}
		m_Registers[(address - Base) / 2] = value;
	}

	void Apu::SampleFifo::Push(uint8_t value)
	{
		// A full FIFO ignores further bytes.
		if (size == FifoCapacity) return;
		data[(read + size) % FifoCapacity] = static_cast<int8_t>(value);
		++size;
	}

	void Apu::SampleFifo::Pop()
	{
		// An empty FIFO keeps playing its last sample.
		if (!size) return;
		sample = data[read];
		read = static_cast<uint8_t>((read + 1) % FifoCapacity);
		--size;
	}

	void Apu::WriteFifoByte(uint32_t address, uint8_t value)
	{
		m_Fifos[address >= FifoB ? 1 : 0].Push(value);
	}

	unsigned Apu::TimerOverflow(int timer, unsigned count)
	{
		if (!Enabled() || !count) return 0;
		const uint16_t control = m_Registers[(DirectSoundControl - Base) / 2];
		unsigned requests = 0;
		for (int index = 0; index < 2; ++index)
		{
			const int selected = (control & (FifoTimer << (4 * index))) ? 1 : 0;
			if (selected != timer) continue;
			SampleFifo& fifo = m_Fifos[index];
			for (unsigned i = 0; i < count; ++i) fifo.Pop();
			if (fifo.size <= FifoRefillLevel) requests |= 1u << index;
		}
		return requests;
	}

	void Apu::Tick(unsigned cycles)
	{
		m_SampleCycles += cycles;
		while (m_SampleCycles >= CyclesPerSample)
		{
			m_SampleCycles -= CyclesPerSample;
			if (m_Output.size() >= 2 * MaxBufferedSamples) continue;
			const auto sample = Mix();
			m_Output.push_back(sample[0]);
			m_Output.push_back(sample[1]);
		}
	}

	void Apu::TakeSamples(std::vector<int16_t>& out)
	{
		out.insert(out.end(), m_Output.begin(), m_Output.end());
		m_Output.clear();
	}

	std::array<int16_t, 2> Apu::Mix() const
	{
		if (!Enabled()) return {};
		const uint16_t control = m_Registers[(DirectSoundControl - Base) / 2];

		// The mixer works in 10 bits: a FIFO sample is worth 4 at full
		// volume and 2 at half.
		std::array<int, 2> levels = {};
		for (int index = 0; index < 2; ++index)
		{
			const int sample = m_Fifos[index].sample * ((control & (FifoFullVolume << index)) ? 4 : 2);
			if (control & (FifoLeft << (4 * index))) levels[0] += sample;
			if (control & (FifoRight << (4 * index))) levels[1] += sample;
		}

		// The bias lifts the sum into 0-0x3FF, where it clips. Taking the
		// bias away again centres the output on zero, as the console's
		// output capacitor does.
		const int bias = m_Registers[(SoundBias - Base) / 2] & 0x3FE;
		std::array<int16_t, 2> output;
		for (size_t side = 0; side < 2; ++side)
		{
			const int level = std::clamp(levels[side] + bias, 0, 0x3FF) - bias;
			output[side] = static_cast<int16_t>(std::clamp(level * 64,
				int(std::numeric_limits<int16_t>::min()), int(std::numeric_limits<int16_t>::max())));
		}
		return output;
	}

	uint16_t Apu::Written(uint32_t address) const
	{
		if (address >= Fifo) return 0;
		if (address >= WaveRam) return CpuWaveBank()[(address - WaveRam) / 2];
		return m_Registers[(address - Base) / 2];
	}

	std::optional<uint16_t> Apu::ReadHalfword(uint32_t address) const
	{
		if (address >= Fifo) return std::nullopt;
		if (address >= WaveRam) return CpuWaveBank()[(address - WaveRam) / 2];
		if (address >= SoundBias + 4) return std::nullopt;
		const size_t index = (address - Base) / 2;
		return static_cast<uint16_t>(m_Registers[index] & ReadMasks[index]);
	}

	template<class Self, class Archive>
	void Apu::Serialize(Self& self, Archive& state)
	{
		state(self.m_Registers);
		state(self.m_WaveBanks[0]);
		state(self.m_WaveBanks[1]);
		for (auto& fifo : self.m_Fifos)
		{
			state(fifo.data);
			state(fifo.read);
			state(fifo.size);
			state(fifo.sample);
		}
		state(self.m_SampleCycles);
	}

	void Apu::SaveState(State::Writer& state) const
	{
		Serialize(*this, state);
	}

	void Apu::LoadState(State::Reader& state)
	{
		Serialize(*this, state);
		for (const auto& fifo : m_Fifos)
		{
			if (fifo.read >= FifoCapacity || fifo.size > FifoCapacity) throw State::InvalidState("Invalid sound FIFO in the save state");
		}
		if (m_SampleCycles >= CyclesPerSample) throw State::InvalidState("Invalid sound timing in the save state");
	}
}
