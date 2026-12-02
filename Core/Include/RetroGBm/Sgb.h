#pragma once

#include <array>
#include <cstdint>
#include <istream>
#include <ostream>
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

// What the SGB shows in place of the game screen, set by MASK_EN
enum class SgbMask : uint8_t
{
	None = 0,
	Freeze = 1,
	Black = 2,
	Colour0 = 3,
};

// The Super Game Boy side of the joypad register. Games send it commands by pulsing the two select lines
// (bits 4 and 5 of $FF00): both low starts a packet, then each bit is one line pulled low and released.
// 128 bits make a 16 byte packet, and a command can span up to 7 packets.
//
// For colour, the screen is split into 20x18 tiles of 8x8 pixels and each tile uses one of four palettes.
// The border is a 256x224 SNES picture drawn around the game, which sits in the middle at (48, 40).
// Larger data (palettes, attribute files and the border) is sent by drawing it on screen and sending a command
// that copies it.
class Sgb
{
public:
	static constexpr int PacketSize = 16;
	static constexpr int TilesX = 20;
	static constexpr int TilesY = 18;
	static constexpr int ScreenWidth = TilesX * 8;
	static constexpr int ScreenHeight = TilesY * 8;
	static constexpr int TransferSize = 4096;
	static constexpr int AttributeFileSize = 90;
	static constexpr int AttributeFileCount = 45;
	static constexpr int BorderWidth = 256;
	static constexpr int BorderHeight = 224;
	static constexpr int BorderGameX = 48;
	static constexpr int BorderGameY = 40;

	using Shades = std::array<uint8_t, ScreenWidth * ScreenHeight>;

	Sgb();

	// Called for every write to $FF00
	void WriteJoypad(uint8_t value);

	// Called at the end of every frame with the shade (0-3, after BGP/OBP) of each pixel.
	// Screen transfers requested by a command copy the frame after the command.
	void EndFrame(const Shades& shades);

	// The colour of a pixel with the given shade, as 0xAABBGGRR like the rest of the display
	uint32_t GetColour(int x, int y, uint8_t shade) const;
	inline SgbMask GetMask() const { return m_Mask; }

	// The colour shown where neither the border nor the game is drawn: colour 0 of the palettes
	uint32_t GetBackdropColour() const;

	// The border, 0 where it is transparent (the game or the backdrop shows through)
	inline const std::vector<uint32_t>& GetBorder() const { return m_Border; }

	// The controller number to report when neither select line is low, 0 for the first controller.
	// Games ask for multiplayer and check this changes to detect a Super Game Boy.
	inline uint8_t GetCurrentPlayer() const { return m_CurrentPlayer; }
	inline bool IsMultiplayer() const { return m_PlayerCount > 1; }

	// The last full command received, for debugging and tests
	inline SgbCommand GetLastCommand() const { return m_LastCommand; }
	inline const std::vector<uint8_t>& GetLastCommandData() const { return m_LastCommandData; }
	inline uint8_t GetAttribute(int tile_x, int tile_y) const { return m_Attributes[tile_y * TilesX + tile_x]; }
	inline uint16_t GetPaletteColour(int palette, int index) const { return m_Palettes[palette * 4 + index]; }

	void SaveState(std::ostream& file) const;
	void LoadState(std::istream& file);

private:
	void ReceiveBit(bool bit);
	void ReceivePacket();
	void RunCommand();

	// A byte of the current command, 0 past the end
	inline uint8_t Byte(size_t index) const { return index < m_Command.size() ? m_Command[index] : 0; }

	// Commands
	void SetPalettes(int first, int second);
	void AttributeBlock();
	void AttributeLine();
	void AttributeDivide();
	void AttributeCharacter();
	void PaletteSet();
	void ApplyAttributeFile(uint8_t value);
	void Transfer(const std::array<uint8_t, TransferSize>& data);
	void RenderBorder();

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

	// Screen transfer waiting for a full frame: the command, and whether a frame has started since
	SgbCommand m_PendingTransfer = SgbCommand::PAL01;
	uint8_t m_PendingTransferParameter = 0;
	bool m_TransferPending = false;
	bool m_TransferFrameStarted = false;

	// Colour: the four palettes in use (BGR555, colour 0 is shared), the palette of each tile,
	// and the palettes and attribute files sent with PAL_TRN and ATTR_TRN
	std::array<uint16_t, 16> m_Palettes{};
	std::array<uint8_t, TilesX * TilesY> m_Attributes{};
	std::array<uint16_t, 512 * 4> m_SystemPalettes{};
	std::array<uint8_t, AttributeFileSize * AttributeFileCount> m_AttributeFiles{};
	SgbMask m_Mask = SgbMask::None;

	// Border: 256 SNES tiles (4 bits per pixel, 32 bytes each) from CHR_TRN, and a 32x32 tile map and
	// palettes 4-7 from PCT_TRN. Colour 0 of each palette is transparent.
	std::vector<uint8_t> m_BorderTiles = std::vector<uint8_t>(256 * 32);
	std::array<uint16_t, 32 * 32> m_BorderMap{};
	std::array<uint16_t, 4 * 16> m_BorderPalettes{};
	std::vector<uint32_t> m_Border = std::vector<uint32_t>(BorderWidth * BorderHeight);

	SgbCommand m_LastCommand = SgbCommand::PAL01;
	std::vector<uint8_t> m_LastCommandData;
};
