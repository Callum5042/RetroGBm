#include "GbaCore/Apu.h"

#include <algorithm>
#include <limits>

namespace Gba
{
	namespace
	{
		constexpr uint32_t Sound1Sweep = 0x04000060; // SOUND1CNT_L
		constexpr uint32_t Sound3Select = 0x04000070; // SOUND3CNT_L
		constexpr uint32_t Sound3Volume = 0x04000072; // SOUND3CNT_H
		constexpr uint32_t Sound4Noise = 0x0400007C; // SOUND4CNT_H
		constexpr uint32_t PsgControl = 0x04000080; // SOUNDCNT_L
		// Each channel's length, duty and envelope register (the wave
		// channel's length and volume), and the one with its frequency,
		// length enable and restart bit.
		constexpr std::array<uint32_t, 4> LengthRegister = { 0x04000062, 0x04000068, 0x04000072, 0x04000078 };
		constexpr std::array<uint32_t, 4> ControlRegister = { 0x04000064, 0x0400006C, 0x04000074, 0x0400007C };
		constexpr uint16_t Restart = 0x8000;
		constexpr uint16_t LengthEnable = 0x4000;
		constexpr uint16_t WaveDacOn = 0x80;
		constexpr uint16_t WaveTwoBanks = 0x20;
		// The PSG runs on the Game Boy's clock, a quarter of the GBA's.
		constexpr int32_t PsgClock = 4;
		constexpr uint32_t CyclesPerFrameStep = 16777216 / 512;
		constexpr int32_t MaxPeriod = (112 << 15) * PsgClock;
		// The duty cycles, a bit per step: 12.5%, 25%, 50% and 75%.
		constexpr std::array<uint8_t, 4> DutyPatterns = { 0x01, 0x81, 0x87, 0x7E };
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
		m_Psg = {};
		m_SweepShadow = 0;
		m_SweepTimer = 0;
		m_SweepEnabled = false;
		m_Lfsr = 0;
		m_FrameStep = 0;
		m_FrameCycles = 0;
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
			if (!value)
			{
				std::fill(m_Registers.begin(), m_Registers.begin() + (ResetEnd - Base) / 2, uint16_t(0));
				m_Psg = {};
			}
		}
		if (address == DirectSoundControl)
		{
			// The reset bits empty a FIFO and aren't kept, so a later byte
			// store to the register doesn't empty it again.
			if (value & FifoReset) m_Fifos[0].Clear();
			if (value & (FifoReset << 4)) m_Fifos[1].Clear();
			value &= ~(FifoReset | (FifoReset << 4));
		}
		if (address < PsgControl)
		{
			WritePsg(address, value);
			return;
		}
		m_Registers[(address - Base) / 2] = value;
	}

	void Apu::WritePsg(uint32_t address, uint16_t value)
	{
		// The restart bit isn't kept, so a later byte store to the
		// frequency doesn't restart the channel.
		const auto control = std::ranges::find(ControlRegister, address);
		const bool restart = control != ControlRegister.end() && (value & Restart);
		if (restart) value &= ~Restart;
		m_Registers[(address - Base) / 2] = value;

		if (restart)
		{
			Trigger(static_cast<int>(control - ControlRegister.begin()));
			return;
		}
		const auto length = std::ranges::find(LengthRegister, address);
		if (length != LengthRegister.end())
		{
			const int channel = static_cast<int>(length - LengthRegister.begin());
			m_Psg[channel].length = static_cast<uint16_t>(channel == 2 ? 256 - (value & 0xFF) : 64 - (value & 0x3F));
		}
		// A channel whose DAC is turned off stops.
		for (int channel = 0; channel < 4; ++channel)
		{
			if (!DacOn(channel)) m_Psg[channel].on = false;
		}
	}

	bool Apu::DacOn(int channel) const
	{
		if (channel == 2) return (Register(Sound3Select) & WaveDacOn) != 0;
		// A starting volume, or an envelope that rises from zero.
		return (Register(LengthRegister[channel]) & 0xF800) != 0;
	}

	void Apu::Trigger(int channel)
	{
		PsgChannel& psg = m_Psg[channel];
		psg.on = DacOn(channel);
		if (!psg.length) psg.length = channel == 2 ? 256 : 64;
		psg.timer = Period(channel);
		psg.step = 0;
		if (channel != 2)
		{
			const uint16_t envelope = Register(LengthRegister[channel]);
			psg.volume = static_cast<uint8_t>(envelope >> 12);
			psg.envelopeTimer = static_cast<uint8_t>((envelope >> 8) & 7);
		}
		if (channel == 3) m_Lfsr = 0x7FFF;
		if (channel == 0)
		{
			const uint16_t sweep = Register(Sound1Sweep);
			const unsigned period = (sweep >> 4) & 7;
			m_SweepShadow = Register(ControlRegister[0]) & 0x7FF;
			m_SweepTimer = static_cast<uint8_t>(period ? period : 8);
			m_SweepEnabled = period || (sweep & 7);
			// A sweep that would overflow at once stops the channel now.
			if (sweep & 7) NextSweep();
		}
	}

	int32_t Apu::Period(int channel) const
	{
		const uint16_t control = Register(ControlRegister[channel]);
		switch (channel)
		{
			case 0: case 1: return (2048 - (control & 0x7FF)) * 4 * PsgClock;
			case 2: return (2048 - (control & 0x7FF)) * 2 * PsgClock;
			default:
			{
				const int32_t ratio = control & 7;
				const int32_t divisor = ratio ? ratio * 16 : 8;
				return std::min((divisor << ((control >> 4) & 0xF)) * PsgClock, MaxPeriod);
			}
		}
	}

	uint16_t Apu::NextSweep()
	{
		const uint16_t sweep = Register(Sound1Sweep);
		const uint16_t delta = m_SweepShadow >> (sweep & 7);
		const int next = (sweep & 8) ? m_SweepShadow - delta : m_SweepShadow + delta;
		if (next > 0x7FF) m_Psg[0].on = false;
		return static_cast<uint16_t>(next);
	}

	void Apu::ClockFrameSequencer()
	{
		// Length on even steps, the sweep on 2 and 6, envelopes on 7.
		const uint8_t step = m_FrameStep;
		m_FrameStep = (m_FrameStep + 1) & 7;
		if (!(step & 1))
		{
			for (int channel = 0; channel < 4; ++channel)
			{
				PsgChannel& psg = m_Psg[channel];
				if (!(Register(ControlRegister[channel]) & LengthEnable) || !psg.length) continue;
				if (!--psg.length) psg.on = false;
			}
		}
		if ((step == 2 || step == 6) && m_SweepTimer && !--m_SweepTimer)
		{
			const uint16_t sweep = Register(Sound1Sweep);
			const unsigned period = (sweep >> 4) & 7;
			m_SweepTimer = static_cast<uint8_t>(period ? period : 8);
			if (m_SweepEnabled && period && m_Psg[0].on)
			{
				const uint16_t next = NextSweep();
				if (next <= 0x7FF && (sweep & 7))
				{
					m_SweepShadow = next;
					uint16_t& frequency = m_Registers[(ControlRegister[0] - Base) / 2];
					frequency = static_cast<uint16_t>((frequency & ~0x7FF) | next);
					NextSweep();
				}
			}
		}
		if (step == 7)
		{
			for (int channel : { 0, 1, 3 })
			{
				PsgChannel& psg = m_Psg[channel];
				const uint16_t envelope = Register(LengthRegister[channel]);
				const unsigned period = (envelope >> 8) & 7;
				if (!period) continue;
				if (psg.envelopeTimer > 1)
				{
					--psg.envelopeTimer;
					continue;
				}
				psg.envelopeTimer = static_cast<uint8_t>(period);
				if ((envelope & 0x800) && psg.volume < 15) ++psg.volume;
				if (!(envelope & 0x800) && psg.volume > 0) --psg.volume;
			}
		}
	}

	void Apu::TickPsg(unsigned cycles)
	{
		if (!Enabled()) return;
		for (int channel = 0; channel < 4; ++channel)
		{
			PsgChannel& psg = m_Psg[channel];
			if (!psg.on) continue;
			psg.timer -= static_cast<int32_t>(cycles);
			while (psg.timer <= 0)
			{
				psg.timer += Period(channel);
				if (channel < 2)
				{
					psg.step = (psg.step + 1) & 7;
				}
				else if (channel == 2)
				{
					psg.step = static_cast<uint8_t>((psg.step + 1) % ((Register(Sound3Select) & WaveTwoBanks) ? 64 : 32));
				}
				else if (((Register(Sound4Noise) >> 4) & 0xF) < 14)
				{
					// Shifts of 14 and 15 leave the noise unclocked.
					const uint16_t feedback = (m_Lfsr ^ (m_Lfsr >> 1)) & 1;
					m_Lfsr = static_cast<uint16_t>((m_Lfsr >> 1) | (feedback << 14));
					if (Register(Sound4Noise) & 8) m_Lfsr = static_cast<uint16_t>((m_Lfsr & ~0x40) | (feedback << 6));
				}
			}
		}
		m_FrameCycles += cycles;
		while (m_FrameCycles >= CyclesPerFrameStep)
		{
			m_FrameCycles -= CyclesPerFrameStep;
			ClockFrameSequencer();
		}
	}

	int Apu::PsgOutput(int channel) const
	{
		const PsgChannel& psg = m_Psg[channel];
		if (!psg.on) return 0;
		// The Game Boy's DACs give 0-15. These swing either side of zero
		// instead, so a quiet channel adds no offset to the mix.
		if (channel < 2)
		{
			const unsigned duty = (Register(LengthRegister[channel]) >> 6) & 3;
			return ((DutyPatterns[duty] >> psg.step) & 1) ? psg.volume : -psg.volume;
		}
		if (channel == 3) return (m_Lfsr & 1) ? -psg.volume : psg.volume;

		// The wave channel plays the bank SOUND3CNT_L selects, then the
		// other one too in two-bank mode. Each byte holds two samples,
		// high nibble first.
		const uint16_t select = Register(Sound3Select);
		const unsigned bank = (((select >> 6) & 1) + psg.step / 32) & 1;
		const unsigned index = psg.step % 32;
		const uint16_t pair = m_WaveBanks[bank][index / 4];
		const unsigned byte = (index & 2) ? pair >> 8 : pair & 0xFF;
		const int sample = 2 * static_cast<int>((index & 1) ? byte & 0xF : byte >> 4) - 15;
		const uint16_t volume = Register(Sound3Volume);
		if (volume & 0x8000) return sample * 3 / 4;
		switch ((volume >> 13) & 3)
		{
			case 1: return sample;
			case 2: return sample / 2;
			case 3: return sample / 4;
			default: return 0;
		}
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
		TickPsg(cycles);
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

		// SOUNDCNT_L routes the PSG channels (bits 8-11 right, 12-15 left)
		// and sets each side's volume, 1-8 (bits 0-2 right, 4-6 left).
		// SOUNDCNT_H bits 0-1 scale them to 25%, 50% or 100%; 3, which
		// GBATEK calls prohibited, plays at 25% here.
		const uint16_t psgControl = Register(PsgControl);
		const unsigned psgShift = (control & 3) == 2 ? 0 : (control & 3) == 1 ? 1 : 2;
		for (int side = 0; side < 2; ++side)
		{
			const unsigned enables = (psgControl >> (side ? 8 : 12)) & 0xF;
			int sum = 0;
			for (int channel = 0; channel < 4; ++channel)
			{
				if (enables & (1u << channel)) sum += PsgOutput(channel);
			}
			const int volume = ((psgControl >> (side ? 0 : 4)) & 7) + 1;
			levels[side] += (sum * volume) >> psgShift;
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
		uint16_t value = static_cast<uint16_t>(m_Registers[index] & ReadMasks[index]);
		// SOUNDCNT_X shows which PSG channels are playing.
		if (address == SoundEnable)
		{
			for (int channel = 0; channel < 4; ++channel)
			{
				if (m_Psg[channel].on) value |= static_cast<uint16_t>(1u << channel);
			}
		}
		return value;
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
		for (auto& psg : self.m_Psg)
		{
			state(psg.on);
			state(psg.length);
			state(psg.timer);
			state(psg.step);
			state(psg.volume);
			state(psg.envelopeTimer);
		}
		state(self.m_SweepShadow);
		state(self.m_SweepTimer);
		state(self.m_SweepEnabled);
		state(self.m_Lfsr);
		state(self.m_FrameStep);
		state(self.m_FrameCycles);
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
		if (m_SampleCycles >= CyclesPerSample || m_FrameCycles >= CyclesPerFrameStep || m_FrameStep > 7)
		{
			throw State::InvalidState("Invalid sound timing in the save state");
		}
		for (const auto& psg : m_Psg)
		{
			if (psg.length > 256 || psg.timer < 0 || psg.timer > MaxPeriod || psg.step >= 64 || psg.volume > 15 || psg.envelopeTimer > 7)
			{
				throw State::InvalidState("Invalid sound channel in the save state");
			}
		}
		if (m_SweepShadow > 0x7FF || m_SweepTimer > 8 || m_Lfsr > 0x7FFF) throw State::InvalidState("Invalid sound channel in the save state");
	}
}
