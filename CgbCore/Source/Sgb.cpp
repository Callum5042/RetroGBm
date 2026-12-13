#include "RetroGBm/Pch.h"
#include "RetroGBm/Sgb.h"
#include "RetroGBm/VideoState.h"

namespace
{
	// The SGB's default palette (1-A), used until the game sets its own
	constexpr std::array<uint16_t, 4> DefaultPalette = { 0x67BF, 0x265B, 0x10B5, 0x2866 };

	uint32_t ToColour(uint16_t bgr555)
	{
		auto expand = [](uint32_t channel) { return (channel << 3) | (channel >> 2); };
		return 0xFF000000 | expand(bgr555 & 31) | (expand((bgr555 >> 5) & 31) << 8) | (expand((bgr555 >> 10) & 31) << 16);
	}
}

Sgb::Sgb()
{
	for (int i = 0; i < 16; ++i)
	{
		m_Palettes[i] = DefaultPalette[i % 4];
	}
}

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

// https://gbdev.io/pandocs/SGB_Functions.html
void Sgb::RunCommand()
{
	m_LastCommand = static_cast<SgbCommand>(m_Command[0] >> 3);
	m_LastCommandData = m_Command;

	switch (m_LastCommand)
	{
		case SgbCommand::PAL01:
			SetPalettes(0, 1);
			break;
		case SgbCommand::PAL23:
			SetPalettes(2, 3);
			break;
		case SgbCommand::PAL03:
			SetPalettes(0, 3);
			break;
		case SgbCommand::PAL12:
			SetPalettes(1, 2);
			break;
		case SgbCommand::ATTR_BLK:
			AttributeBlock();
			break;
		case SgbCommand::ATTR_LIN:
			AttributeLine();
			break;
		case SgbCommand::ATTR_DIV:
			AttributeDivide();
			break;
		case SgbCommand::ATTR_CHR:
			AttributeCharacter();
			break;
		case SgbCommand::PAL_SET:
			PaletteSet();
			break;
		case SgbCommand::ATTR_SET:
			ApplyAttributeFile(Byte(1));
			break;
		case SgbCommand::MASK_EN:
			m_Mask = static_cast<SgbMask>(Byte(1) & 3);
			break;
		case SgbCommand::PAL_TRN:
		case SgbCommand::ATTR_TRN:
		case SgbCommand::CHR_TRN:
		case SgbCommand::PCT_TRN:
			m_PendingTransfer = m_LastCommand;
			m_PendingTransferParameter = Byte(1);
			m_TransferPending = true;
			m_TransferFrameStarted = false;
			break;
		case SgbCommand::MLT_REQ:
		{
			// 0 is one controller, 1 is two, 3 is four
			static constexpr uint8_t counts[] = { 1, 2, 1, 4 };
			m_PlayerCount = counts[Byte(1) & 3];
			m_CurrentPlayer = 0;
			break;
		}
		default:
			break;
	}
}

void Sgb::SetPalettes(int first, int second)
{
	// Colour 0, then colours 1-3 of each palette. Colour 0 is shared by every palette.
	auto colour = [this](int index) { return uint16_t(Byte(1 + index * 2) | (Byte(2 + index * 2) << 8)); };

	uint16_t colour0 = colour(0);
	for (int palette = 0; palette < 4; ++palette)
	{
		m_Palettes[palette * 4] = colour0;
	}

	for (int i = 1; i < 4; ++i)
	{
		m_Palettes[first * 4 + i] = colour(i);
		m_Palettes[second * 4 + i] = colour(i + 3);
	}
}

void Sgb::AttributeBlock()
{
	int count = Byte(1);
	if (count > 18)
	{
		return;
	}

	for (int i = 0; i < count; ++i)
	{
		size_t data = 2 + i * 6;
		uint8_t control = Byte(data);
		uint8_t palettes = Byte(data + 1);
		int left = Byte(data + 2) & 0x1F;
		int top = Byte(data + 3) & 0x1F;
		int right = Byte(data + 4) & 0x1F;
		int bottom = Byte(data + 5) & 0x1F;

		bool inside = control & 1;
		bool border = control & 2;
		bool outside = control & 4;
		uint8_t inside_palette = palettes & 3;
		uint8_t border_palette = (palettes >> 2) & 3;
		uint8_t outside_palette = (palettes >> 4) & 3;

		// Changing only the inside or only the outside also changes the border to match
		if (inside && !border && !outside)
		{
			border = true;
			border_palette = inside_palette;
		}
		else if (outside && !border && !inside)
		{
			border = true;
			border_palette = outside_palette;
		}

		for (int y = 0; y < TilesY; ++y)
		{
			for (int x = 0; x < TilesX; ++x)
			{
				uint8_t& attribute = m_Attributes[y * TilesX + x];
				if (x < left || x > right || y < top || y > bottom)
				{
					if (outside) attribute = outside_palette;
				}
				else if (x > left && x < right && y > top && y < bottom)
				{
					if (inside) attribute = inside_palette;
				}
				else if (border)
				{
					attribute = border_palette;
				}
			}
		}
	}
}

void Sgb::AttributeLine()
{
	int count = Byte(1);
	for (int i = 0; i < count && i < 110; ++i)
	{
		uint8_t data = Byte(2 + i);
		int line = data & 0x1F;
		uint8_t palette = (data >> 5) & 3;

		// Bit 7 set is a row, clear is a column
		if (data & 0x80)
		{
			for (int x = 0; x < TilesX && line < TilesY; ++x) m_Attributes[line * TilesX + x] = palette;
		}
		else
		{
			for (int y = 0; y < TilesY && line < TilesX; ++y) m_Attributes[y * TilesX + line] = palette;
		}
	}
}

void Sgb::AttributeDivide()
{
	uint8_t data = Byte(1);
	int line = Byte(2) & 0x1F;
	uint8_t after = data & 3;
	uint8_t before = (data >> 2) & 3;
	uint8_t on = (data >> 4) & 3;
	bool rows = data & 0x40;

	for (int y = 0; y < TilesY; ++y)
	{
		for (int x = 0; x < TilesX; ++x)
		{
			int position = rows ? y : x;
			m_Attributes[y * TilesX + x] = position < line ? before : position == line ? on : after;
		}
	}
}

void Sgb::AttributeCharacter()
{
	int x = Byte(1);
	int y = Byte(2);
	int count = Byte(3) | (Byte(4) << 8);
	bool vertical = Byte(5) & 1;

	for (int i = 0; i < count && i < TilesX * TilesY; ++i)
	{
		if (x >= TilesX || y >= TilesY)
		{
			break;
		}

		// Four palettes per byte, the first in the top bits
		uint8_t palette = (Byte(6 + i / 4) >> (6 - (i % 4) * 2)) & 3;
		m_Attributes[y * TilesX + x] = palette;

		if (vertical)
		{
			if (++y == TilesY) { y = 0; ++x; }
		}
		else
		{
			if (++x == TilesX) { x = 0; ++y; }
		}
	}
}

void Sgb::PaletteSet()
{
	// Four palette numbers into the palettes sent with PAL_TRN. Colour 0 of the first is shared.
	for (int palette = 0; palette < 4; ++palette)
	{
		int number = (Byte(1 + palette * 2) | (Byte(2 + palette * 2) << 8)) & 0x1FF;
		for (int i = 0; i < 4; ++i)
		{
			m_Palettes[palette * 4 + i] = m_SystemPalettes[number * 4 + i];
		}
	}

	for (int palette = 1; palette < 4; ++palette)
	{
		m_Palettes[palette * 4] = m_Palettes[0];
	}

	if (Byte(9) & 0x80)
	{
		ApplyAttributeFile(Byte(9));
	}
	else if (Byte(9) & 0x40)
	{
		m_Mask = SgbMask::None;
	}
}

void Sgb::ApplyAttributeFile(uint8_t value)
{
	// Bits 0-5 are the file, bit 6 also cancels the mask
	int file = value & 0x3F;
	if (file < AttributeFileCount)
	{
		for (int i = 0; i < TilesX * TilesY; ++i)
		{
			uint8_t data = m_AttributeFiles[file * AttributeFileSize + i / 4];
			m_Attributes[i] = (data >> (6 - (i % 4) * 2)) & 3;
		}
	}

	if (value & 0x40)
	{
		m_Mask = SgbMask::None;
	}
}

void Sgb::EndFrame(const Shades& shades)
{
	if (!m_TransferPending)
	{
		return;
	}

	// Wait for a frame drawn entirely after the command
	if (!m_TransferFrameStarted)
	{
		m_TransferFrameStarted = true;
		return;
	}

	m_TransferPending = false;

	// The game shows tiles 0-255 in order from the top left (with BGP $E4), so rebuild each tile's 16 bytes
	// from the shades on screen: 256 tiles is the first 12.8 rows of 20 tiles
	std::array<uint8_t, TransferSize> data{};
	for (int tile = 0; tile < 256; ++tile)
	{
		int tile_x = (tile % TilesX) * 8;
		int tile_y = (tile / TilesX) * 8;
		for (int row = 0; row < 8; ++row)
		{
			uint8_t low = 0;
			uint8_t high = 0;
			for (int pixel = 0; pixel < 8; ++pixel)
			{
				uint8_t shade = shades[(tile_y + row) * ScreenWidth + tile_x + pixel];
				low |= uint8_t((shade & 1) << (7 - pixel));
				high |= uint8_t(((shade >> 1) & 1) << (7 - pixel));
			}

			data[tile * 16 + row * 2] = low;
			data[tile * 16 + row * 2 + 1] = high;
		}
	}

	Transfer(data);
}

void Sgb::Transfer(const std::array<uint8_t, TransferSize>& data)
{
	switch (m_PendingTransfer)
	{
		case SgbCommand::PAL_TRN:
			for (size_t i = 0; i < m_SystemPalettes.size(); ++i)
			{
				m_SystemPalettes[i] = uint16_t(data[i * 2] | (data[i * 2 + 1] << 8));
			}
			break;
		case SgbCommand::ATTR_TRN:
			std::copy(data.begin(), data.begin() + m_AttributeFiles.size(), m_AttributeFiles.begin());
			break;
		case SgbCommand::CHR_TRN:
		{
			// 128 tiles at a time, bit 0 picks the first or second half
			size_t offset = (m_PendingTransferParameter & 1) ? TransferSize : 0;
			std::copy(data.begin(), data.end(), m_BorderTiles.begin() + offset);
			RenderBorder();
			break;
		}
		case SgbCommand::PCT_TRN:
			for (size_t i = 0; i < m_BorderMap.size(); ++i)
			{
				m_BorderMap[i] = uint16_t(data[i * 2] | (data[i * 2 + 1] << 8));
			}

			for (size_t i = 0; i < m_BorderPalettes.size(); ++i)
			{
				m_BorderPalettes[i] = uint16_t(data[0x800 + i * 2] | (data[0x800 + i * 2 + 1] << 8));
			}

			RenderBorder();
			break;
		default:
			break;
	}
}

void Sgb::RenderBorder()
{
	// Each map entry: bits 0-7 tile, bits 10-12 palette (4-7), bit 14 flips horizontally, bit 15 vertically
	for (int tile_y = 0; tile_y < BorderHeight / 8; ++tile_y)
	{
		for (int tile_x = 0; tile_x < BorderWidth / 8; ++tile_x)
		{
			uint16_t entry = m_BorderMap[tile_y * 32 + tile_x];
			const uint8_t* tile = &m_BorderTiles[(entry & 0xFF) * 32];
			int palette = (entry >> 10) & 3;
			bool flip_x = entry & 0x4000;
			bool flip_y = entry & 0x8000;

			for (int y = 0; y < 8; ++y)
			{
				int row = flip_y ? 7 - y : y;
				for (int x = 0; x < 8; ++x)
				{
					// Four bit planes: 0 and 1 in the first 16 bytes, 2 and 3 in the second
					int bit = flip_x ? x : 7 - x;
					int colour = ((tile[row * 2] >> bit) & 1)
						| (((tile[row * 2 + 1] >> bit) & 1) << 1)
						| (((tile[16 + row * 2] >> bit) & 1) << 2)
						| (((tile[16 + row * 2 + 1] >> bit) & 1) << 3);

					m_Border[(tile_y * 8 + y) * BorderWidth + tile_x * 8 + x] = colour ? ToColour(m_BorderPalettes[palette * 16 + colour]) : 0;
				}
			}
		}
	}
}

uint32_t Sgb::GetBackdropColour() const
{
	return ToColour(m_Palettes[0]);
}

uint32_t Sgb::GetColour(int x, int y, uint8_t shade) const
{
	uint8_t palette = m_Attributes[(y / 8) * TilesX + (x / 8)];
	return ToColour(m_Palettes[palette * 4 + (shade & 3)]);
}

void Sgb::SaveState(std::ostream& file) const
{
	VideoState::Write(file, m_Receiving);
	VideoState::Write(file, m_WaitingForRelease);
	VideoState::Write(file, m_BitIndex);
	for (auto value : m_Packet) VideoState::Write(file, value);
	VideoState::WriteBlock(file, m_Command);
	VideoState::Write(file, m_PacketsExpected);
	VideoState::Write(file, m_LastWrite);

	VideoState::Write(file, m_PlayerCount);
	VideoState::Write(file, m_CurrentPlayer);

	VideoState::Write(file, static_cast<uint8_t>(m_PendingTransfer));
	VideoState::Write(file, m_PendingTransferParameter);
	VideoState::Write(file, m_TransferPending);
	VideoState::Write(file, m_TransferFrameStarted);

	for (auto value : m_Palettes) VideoState::Write(file, value);
	for (auto value : m_Attributes) VideoState::Write(file, value);
	for (auto value : m_SystemPalettes) VideoState::Write(file, value);
	for (auto value : m_AttributeFiles) VideoState::Write(file, value);
	VideoState::Write(file, static_cast<uint8_t>(m_Mask));

	VideoState::WriteBlock(file, m_BorderTiles);
	for (auto value : m_BorderMap) VideoState::Write(file, value);
	for (auto value : m_BorderPalettes) VideoState::Write(file, value);
}

void Sgb::LoadState(std::istream& file)
{
	VideoState::Read(file, m_Receiving);
	VideoState::Read(file, m_WaitingForRelease);
	VideoState::Read(file, m_BitIndex);
	for (auto& value : m_Packet) VideoState::Read(file, value);

	// The command buffer grows a packet at a time, up to 7 packets
	uint32_t size = 0;
	VideoState::Read(file, size);
	if (size > PacketSize * 7) throw std::runtime_error("Invalid SGB command size");
	m_Command.resize(size);
	for (auto& value : m_Command) VideoState::Read(file, value);

	VideoState::Read(file, m_PacketsExpected);
	VideoState::Read(file, m_LastWrite);

	VideoState::Read(file, m_PlayerCount);
	VideoState::Read(file, m_CurrentPlayer);

	uint8_t value = 0;
	VideoState::Read(file, value);
	m_PendingTransfer = static_cast<SgbCommand>(value);
	VideoState::Read(file, m_PendingTransferParameter);
	VideoState::Read(file, m_TransferPending);
	VideoState::Read(file, m_TransferFrameStarted);

	for (auto& colour : m_Palettes) VideoState::Read(file, colour);
	for (auto& attribute : m_Attributes) { VideoState::Read(file, attribute); attribute &= 3; }
	for (auto& colour : m_SystemPalettes) VideoState::Read(file, colour);
	for (auto& data : m_AttributeFiles) VideoState::Read(file, data);
	VideoState::Read(file, value);
	m_Mask = static_cast<SgbMask>(value & 3);

	VideoState::ReadBlock(file, m_BorderTiles);
	for (auto& entry : m_BorderMap) VideoState::Read(file, entry);
	for (auto& colour : m_BorderPalettes) VideoState::Read(file, colour);
	RenderBorder();

	// Keep a bad state from indexing past the packet or the controllers
	m_BitIndex = std::clamp(m_BitIndex, 0, PacketSize * 8);
	m_PacketsExpected = std::clamp(m_PacketsExpected, 0, 7);
	if (m_PlayerCount != 2 && m_PlayerCount != 4) m_PlayerCount = 1;
	m_CurrentPlayer %= m_PlayerCount;
}
