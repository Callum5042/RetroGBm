#include "RetroGBm/Pch.h"
#include "RetroGBm/Sgb.h"

// https://gbdev.io/pandocs/SGB_Command_Packet.html
void Sgb::WriteJoypad(uint8_t value)
{
	uint8_t lines = value & 0x30;
	uint8_t previous = m_LastWrite;
	m_LastWrite = lines;

	// Both lines low resets the transfer and starts a new packet
	if (lines == 0x00)
	{
		m_Receiving = true;
		m_WaitingForRelease = true;
		m_BitIndex = 0;
		m_Packet.fill(0);
		return;
	}

	// Both lines high ends a pulse. Outside a transfer, releasing P15 moves on to the next controller.
	if (lines == 0x30)
	{
		m_WaitingForRelease = false;
		if (!m_Receiving && IsMultiplayer() && (previous & 0x20) == 0)
		{
			m_CurrentPlayer = (m_CurrentPlayer + 1) % m_PlayerCount;
		}
		return;
	}

	// One line low is a bit: P14 low (bit 4 clear) is a 0, P15 low (bit 5 clear) is a 1.
	// Writing the same line again before releasing it is still the same pulse.
	if (!m_Receiving || m_WaitingForRelease)
	{
		return;
	}

	m_WaitingForRelease = true;
	ReceiveBit(lines == 0x10);
}

void Sgb::ReceiveBit(bool bit)
{
	// Bits arrive least significant first, followed by a stop bit
	if (m_BitIndex < PacketSize * 8)
	{
		if (bit)
		{
			m_Packet[m_BitIndex / 8] |= uint8_t(1 << (m_BitIndex % 8));
		}

		m_BitIndex++;
		return;
	}

	m_Receiving = false;
	ReceivePacket();
}

void Sgb::ReceivePacket()
{
	// The first packet of a command says how many packets it spans
	if (m_PacketsExpected == 0)
	{
		m_Command.clear();
		m_PacketsExpected = m_Packet[0] & 0x07;
		if (m_PacketsExpected == 0)
		{
			return;
		}
	}

	m_Command.insert(m_Command.end(), m_Packet.begin(), m_Packet.end());
	if (--m_PacketsExpected == 0)
	{
		RunCommand();
	}
}

void Sgb::RunCommand()
{
	m_LastCommand = static_cast<SgbCommand>(m_Command[0] >> 3);
	m_LastCommandData = m_Command;

	switch (m_LastCommand)
	{
		case SgbCommand::MLT_REQ:
		{
			// 0 is one controller, 1 is two, 3 is four
			static constexpr uint8_t counts[] = { 1, 2, 1, 4 };
			m_PlayerCount = counts[m_Command[1] & 3];
			m_CurrentPlayer = 0;
			break;
		}
		default:
			break;
	}
}
