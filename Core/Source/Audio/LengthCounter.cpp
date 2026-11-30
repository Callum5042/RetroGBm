#include "RetroGBm/Pch.h"
#include "RetroGBm/Audio/LengthCounter.h"
#include "RetroGBm/VideoState.h"

LengthCounter::LengthCounter(int full_length)
{
    m_FullLength = full_length;
}

void LengthCounter::Start()
{
    m_Tick = 8192;
}

void LengthCounter::Tick()
{
    m_Tick++;

	if (m_Tick == m_Divider)
	{
        m_Tick = 0;
		if (m_Enabled && m_Length > 0)
		{
            m_Length--;
		}
	}
}

void LengthCounter::SetLength(int length)
{
    if (length == 0)
    {
        m_Length = m_FullLength;
    }
    else
    {
        m_Length = length;
    }
}

void LengthCounter::SetRegister(int value)
{
    bool enable = (value & (1 << 6)) != 0;
    bool trigger = (value & (1 << 7)) != 0;

    if (m_Enabled)
    {
        if (m_Length == 0 && trigger)
        {
            if (enable && m_Tick < m_Divider / 2)
            {
                SetLength(m_FullLength - 1);
            }
            else
            {
                SetLength(m_FullLength);
            }
        }
    }
    else if (enable)
    {
        if (m_Length > 0 && m_Tick < m_Divider / 2)
        {
            m_Length--;
        }

        if (m_Length == 0 && trigger && m_Tick < m_Divider / 2)
        {
            SetLength(m_FullLength - 1);
        }
    }
    else
    {
        if (m_Length == 0 && trigger)
        {
            SetLength(m_FullLength);
        }
    }

    m_Enabled = enable;
}

void LengthCounter::Reset()
{
    m_Enabled = true;
    m_Length = 0;
    m_Tick = 0;
}

void LengthCounter::SaveState(std::ostream& file) const
{
	using VideoState::Write;
	Write(file, int64_t(m_Tick));
	Write(file, m_Enabled);
	Write(file, int32_t(m_Length));
}

void LengthCounter::LoadState(std::istream& file)
{
	using VideoState::Read;
	int64_t tick;
	int32_t length;
	Read(file, tick);
	Read(file, m_Enabled);
	Read(file, length);

	m_Tick = static_cast<long>(tick);
	m_Length = length;
}
