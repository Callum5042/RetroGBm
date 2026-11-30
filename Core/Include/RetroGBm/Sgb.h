#pragma once

#include <array>
#include <cstdint>
#include <vector>

// Super Game Boy commands sent by the game. The first byte of a command is (command << 3) | packet count
enum class SgbCommand : uint8_t
{
	PAL01 = 0x00,
	PAL23 = 0x01,
	PAL03 = 0x02,
	PAL12 = 0x03,
	ATTR_BLK = 0x04,
	ATTR_LIN = 0x05,
	ATTR_DIV = 0x06,
	ATTR_CHR = 0x07,
	PAL_SET = 0x0A,
	PAL_TRN = 0x0B,
	MLT_REQ = 0x11,
	CHR_TRN = 0x13,
	PCT_TRN = 0x14,
	ATTR_TRN = 0x15,
	ATTR_SET = 0x16,
	MASK_EN = 0x17,
};

// The Super Game Boy side of the joypad register. Games send it commands by pulsing the two select lines
// (bits 4 and 5 of $FF00): both low starts a packet, then each bit is one line pulled low and released.
// 128 bits make a 16 byte packet, and a command can span up to 7 packets.
class Sgb
{
public:
	static constexpr int PacketSize = 16;

	// Called for every write to $FF00
	void WriteJoypad(uint8_t value);

	// The controller number to report when neither select line is low, 0 for the first controller.
	// Games ask for multiplayer and check this changes to detect a Super Game Boy.
	inline uint8_t GetCurrentPlayer() const { return m_CurrentPlayer; }
	inline bool IsMultiplayer() const { return m_PlayerCount > 1; }

	// The last full command received, for debugging and tests
	inline SgbCommand GetLastCommand() const { return m_LastCommand; }
	inline const std::vector<uint8_t>& GetLastCommandData() const { return m_LastCommandData; }

private:
	void ReceiveBit(bool bit);
	void ReceivePacket();
	void RunCommand();

	// Packet transfer
	bool m_Receiving = false;
	bool m_WaitingForRelease = false;
	int m_BitIndex = 0;
	std::array<uint8_t, PacketSize> m_Packet{};
	std::vector<uint8_t> m_Command;
	int m_PacketsExpected = 0;
	uint8_t m_LastWrite = 0x30;

	// Multiplayer controller number
	uint8_t m_PlayerCount = 1;
	uint8_t m_CurrentPlayer = 0;

	SgbCommand m_LastCommand = SgbCommand::PAL01;
	std::vector<uint8_t> m_LastCommandData;
};
