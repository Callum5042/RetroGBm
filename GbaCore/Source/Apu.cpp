#include "GbaCore/Apu.h"

#include <algorithm>

namespace Gba
{
	namespace
	{
		constexpr uint32_t Sound3Select = 0x04000070; // SOUND3CNT_L
		constexpr uint32_t SoundEnable = 0x04000084; // SOUNDCNT_X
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
			// The FIFOs feed sound that isn't played yet, so their samples are dropped.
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
		m_Registers[(address - Base) / 2] = value;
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
	}

	void Apu::SaveState(State::Writer& state) const
	{
		Serialize(*this, state);
	}

	void Apu::LoadState(State::Reader& state)
	{
		Serialize(*this, state);
	}
}
