#include "RetroGBm/Pch.h"
#include "RetroGBm/Apu.h"
#include "RetroGBm/VideoState.h"
#include "RetroGBm/Audio/SoundMode1.h"
#include "RetroGBm/Audio/SoundMode2.h"
#include "RetroGBm/Audio/SoundMode3.h"
#include "RetroGBm/Audio/SoundMode4.h"

Apu::Apu(ISoundOutput* output) : m_SoundOutput(output)
{
	m_SoundChannels[0] = std::make_unique<SoundMode1>(&Context);
	m_SoundChannels[1] = std::make_unique<SoundMode2>(&Context);
	m_SoundChannels[2] = std::make_unique<SoundMode3>(&Context);
	m_SoundChannels[3] = std::make_unique<SoundMode4>(&Context);
}

void Apu::Tick()
{
	if (!m_Enabled)
	{
		return;
	}

	// Tick each channel
	int left = 0, right = 0;
	for (int i = 0; i < 4; i++)
	{
		int channel_sample = m_SoundChannels[i]->TickChannel();
		if (!m_SoundChannels[i]->IsEnabled()) channel_sample = 0;
		// PCM12/34 tap the digital channels before routing and master gain.
		auto& pcm = i < 2 ? Context.pcm12 : Context.pcm34;
		const int shift = (i & 1) * 4;
		pcm = uint8_t((pcm & ~(15 << shift)) | ((channel_sample & 15) << shift));

		// Sound panning
		int selection = Context.sound_panning;
		if ((selection & (1 << (i + 4))) != 0)
		{
			left += channel_sample;
		}

		if ((selection & (1 << i)) != 0)
		{
			right += channel_sample;
		}
	}

	// Volume
	int volumes = Context.master_volume;
	left *= (volumes >> 4) & 0b111;
	right *= volumes & 0b111;

	if (m_SoundOutput) m_SoundOutput->Play(left / 4, right / 4);
}

void Apu::Write(uint16_t address, uint8_t value)
{
	if (address == 0xFF26)
	{
		Context.audio_master = value;

		bool audio_on = (value & 0x80) == 0x80;
		if (audio_on)
		{
			if (!m_Enabled)
			{
				m_Enabled = true;
				Start();
			}
		}
		else
		{
			if (m_Enabled)
			{
				m_Enabled = false;
				Stop();
			}
		}

		return;
	}
	else if (address == 0xFF25)
	{
		Context.sound_panning = value;
		return;
	}
	else if (address == 0xFF24)
	{
		Context.master_volume = value;
		return;
	}

	// Channel 1
	if (address >= 0xFF10 && address <= 0xFF14)
	{
		m_SoundChannels[0]->Write(address, value);
		return;
	}

	// Channel 2
	if (address >= 0xFF16 && address <= 0xFF19)
	{
		m_SoundChannels[1]->Write(address, value);
		return;
	}

	// Channel 3
	if ((address >= 0xFF1A && address <= 0xFF1E) || (address >= 0xFF30 && address <= 0xFF3F))
	{
		m_SoundChannels[2]->Write(address, value);
		return;
	}

	// Channel 4
	if (address >= 0xFF20 && address <= 0xFF23)
	{
		m_SoundChannels[3]->Write(address, value);
		return;
	}
}

int Apu::Read(uint16_t address)
{
	if (address == 0xFF76) return Context.pcm12;
	if (address == 0xFF77) return Context.pcm34;
	if (address == 0xFF26)
	{
		int result = 0;
		for (int i = 0; i < 4; i++)
		{
			result |= m_SoundChannels[i]->IsEnabled() ? (1 << i) : 0;
		}

		result |= m_Enabled ? (1 << 7) : 0;
		return result | 0x70;
	}
	else if (address == 0xFF25)
	{
		return Context.sound_panning;
	}
	else if (address == 0xFF24)
	{
		return Context.master_volume;
	}

	// Channel 1
	if (address >= 0xFF10 && address <= 0xFF14)
	{
		return m_SoundChannels[0]->Read(address);
	}

	// Channel 2
	if (address >= 0xFF16 && address <= 0xFF19)
	{
		return m_SoundChannels[1]->Read(address);
	}

	// Channel 3
	if ((address >= 0xFF1A && address <= 0xFF1E) || (address >= 0xFF30 && address <= 0xFF3F))
	{
		return m_SoundChannels[2]->Read(address);
	}

	// Channel 4
	if (address >= 0xFF20 && address <= 0xFF23)
	{
		return m_SoundChannels[3]->Read(address);
	}

	return 0xFF;
}

void Apu::Start()
{
	for (int address = 0xFF10; address <= 0xFF25; address++)
	{
		int value = 0;

		// lengths should be preserved
		if (address == 0xFF11)
		{
			value = Context.channel1_nr11 & 0x3F;
		}
		else if (address == 0xFF16)
		{
			value = Context.channel2_nr21 & 0x3F;
		}
		else if (address == 0xFF1B)
		{
			value = Context.channel3_nr31;
		}
		else if (address == 0xFF20)
		{
			value = Context.channel4_nr41 & 0x3F;
		}

		this->Write(address, value);
	}

	for (auto& channel : m_SoundChannels)
	{
		channel->Start();
	}

	if (m_SoundOutput) m_SoundOutput->Start();
}

void Apu::Stop()
{
	Context.pcm12 = Context.pcm34 = 0;
	if (m_SoundOutput) m_SoundOutput->Stop();
	for (auto& channel : m_SoundChannels)
	{
		channel->Stop();
	}
}

namespace
{
	template<class TContext, class TFunc> void ForEachRegister(TContext& context, TFunc func)
	{
		for (auto* value : { &context.audio_master, &context.sound_panning, &context.master_volume,
			&context.channel1_nr10, &context.channel1_nr11, &context.channel1_nr12, &context.channel1_nr13, &context.channel1_nr14,
			&context.channel2_nr21, &context.channel2_nr22, &context.channel2_nr23, &context.channel2_nr24,
			&context.channel3_nr30, &context.channel3_nr31, &context.channel3_nr32, &context.channel3_nr33, &context.channel3_nr34,
			&context.channel4_nr41, &context.channel4_nr42, &context.channel4_nr43, &context.channel4_nr44,
			&context.pcm12, &context.pcm34 })
		{
			func(*value);
		}
	}
}

void Apu::SaveState(std::ostream& file) const
{
	ForEachRegister(Context, [&](uint8_t value) { VideoState::Write(file, value); });
	VideoState::Write(file, m_Enabled);

	for (auto& channel : m_SoundChannels)
	{
		channel->SaveState(file);
	}
}

void Apu::LoadState(std::istream& file)
{
	const bool was_enabled = m_Enabled;

	ForEachRegister(Context, [&](uint8_t& value) { VideoState::Read(file, value); });
	VideoState::Read(file, m_Enabled);

	for (auto& channel : m_SoundChannels)
	{
		channel->LoadState(file);
	}

	// Follow the power flag without Start or Stop, which would reset the channels just loaded
	if (m_SoundOutput == nullptr)
	{
		return;
	}

	if (m_Enabled && !was_enabled)
	{
		m_SoundOutput->Start();
	}
	else if (!m_Enabled && was_enabled)
	{
		m_SoundOutput->Stop();
	}
}
