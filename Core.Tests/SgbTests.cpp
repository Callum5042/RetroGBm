#include "CppUnitTest.h"

#include <RetroGBm/Sgb.h>
#include <RetroGBm/Cartridge/BaseCartridge.h>
#include <RetroGBm/Display.h>

#include <sstream>

#include <array>
#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace CoreTests
{
	namespace
	{
		// Sends one packet the way a game does: a reset pulse, 128 bits least significant first, then a 0 stop bit.
		// Each bit pulls one select line low and then releases both.
		void SendPacket(Sgb& sgb, const std::array<uint8_t, Sgb::PacketSize>& packet)
		{
			sgb.WriteJoypad(0x00);
			sgb.WriteJoypad(0x30);

			for (int i = 0; i < Sgb::PacketSize * 8; ++i)
			{
				bool bit = (packet[i / 8] >> (i % 8)) & 1;
				sgb.WriteJoypad(bit ? 0x10 : 0x20);
				sgb.WriteJoypad(0x30);
			}

			sgb.WriteJoypad(0x20);
			sgb.WriteJoypad(0x30);
		}

		std::array<uint8_t, Sgb::PacketSize> MakePacket(uint8_t first, uint8_t fill)
		{
			std::array<uint8_t, Sgb::PacketSize> packet{};
			packet.fill(fill);
			packet[0] = first;
			return packet;
		}

		std::vector<uint8_t> MakeRom(uint8_t cgb_flag, uint8_t sgb_flag, uint8_t old_licensee)
		{
			std::vector<uint8_t> rom(0x8000, 0x00);
			rom[0x0143] = cgb_flag;
			rom[0x0146] = sgb_flag;
			rom[0x014B] = old_licensee;
			return rom;
		}

		// Sends a command of any length, split into packets
		void SendCommand(Sgb& sgb, SgbCommand command, const std::vector<uint8_t>& data)
		{
			int packets = int((data.size() + 1 + Sgb::PacketSize - 1) / Sgb::PacketSize);
			std::vector<uint8_t> bytes(packets * Sgb::PacketSize, 0);
			bytes[0] = uint8_t((static_cast<uint8_t>(command) << 3) | packets);
			std::copy(data.begin(), data.end(), bytes.begin() + 1);

			for (int p = 0; p < packets; ++p)
			{
				std::array<uint8_t, Sgb::PacketSize> packet{};
				std::copy(bytes.begin() + p * Sgb::PacketSize, bytes.begin() + (p + 1) * Sgb::PacketSize, packet.begin());
				SendPacket(sgb, packet);
			}
		}

		// Draws data on screen as tiles 0-255 from the top left, the way a game sets up a screen transfer
		Sgb::Shades ShowTransferData(const std::array<uint8_t, Sgb::TransferSize>& data)
		{
			Sgb::Shades shades{};
			for (int tile = 0; tile < 256; ++tile)
			{
				for (int row = 0; row < 8; ++row)
				{
					uint8_t low = data[tile * 16 + row * 2];
					uint8_t high = data[tile * 16 + row * 2 + 1];
					for (int pixel = 0; pixel < 8; ++pixel)
					{
						int x = (tile % Sgb::TilesX) * 8 + pixel;
						int y = (tile / Sgb::TilesX) * 8 + row;
						shades[y * Sgb::ScreenWidth + x] = uint8_t(((low >> (7 - pixel)) & 1) | (((high >> (7 - pixel)) & 1) << 1));
					}
				}
			}

			return shades;
		}

		// A transfer copies the frame after the one the command arrived in
		void Transfer(Sgb& sgb, SgbCommand command, const std::array<uint8_t, Sgb::TransferSize>& data)
		{
			SendCommand(sgb, command, {});
			Sgb::Shades shades = ShowTransferData(data);
			sgb.EndFrame(shades);
			sgb.EndFrame(shades);
		}
	}

	TEST_CLASS(SgbTests)
	{
	public:
		TEST_METHOD(WriteJoypad_SinglePacket_RunsCommand)
		{
			// Arrange
			Sgb sgb;
			auto packet = MakePacket(0x89, 0x00); // MLT_REQ, 1 packet
			packet[1] = 0x01;
			packet[15] = 0xA5;

			// Act
			SendPacket(sgb, packet);

			// Assert
			Assert::IsTrue(sgb.GetLastCommand() == SgbCommand::MLT_REQ);
			Assert::AreEqual(size_t(16), sgb.GetLastCommandData().size());
			Assert::AreEqual(uint8_t(0x01), sgb.GetLastCommandData()[1]);
			Assert::AreEqual(uint8_t(0xA5), sgb.GetLastCommandData()[15]);
		}

		TEST_METHOD(WriteJoypad_TwoPacketCommand_RunsOnceBothArrive)
		{
			// Arrange
			Sgb sgb;
			SendPacket(sgb, MakePacket(0x89, 0x00)); // MLT_REQ, so the last command is known

			// Act
			SendPacket(sgb, MakePacket(0x22, 0x11)); // ATTR_BLK, 2 packets
			bool ranAfterFirst = sgb.GetLastCommand() == SgbCommand::ATTR_BLK;
			SendPacket(sgb, MakePacket(0x33, 0x33));

			// Assert
			Assert::IsFalse(ranAfterFirst);
			Assert::IsTrue(sgb.GetLastCommand() == SgbCommand::ATTR_BLK);

			const std::vector<uint8_t>& data = sgb.GetLastCommandData();
			Assert::AreEqual(size_t(32), data.size());
			Assert::AreEqual(uint8_t(0x22), data[0]);
			Assert::AreEqual(uint8_t(0x11), data[15]);
			Assert::AreEqual(uint8_t(0x33), data[16]);
			Assert::AreEqual(uint8_t(0x33), data[31]);
		}

		TEST_METHOD(WriteJoypad_LineHeldLowAcrossWrites_CountsAsOneBit)
		{
			// Arrange
			Sgb sgb;
			auto packet = MakePacket(0x89, 0x00);
			packet[1] = 0x01;

			// Act: the same as SendPacket, but every pulse is written twice before release
			sgb.WriteJoypad(0x00);
			sgb.WriteJoypad(0x00);
			sgb.WriteJoypad(0x30);
			for (int i = 0; i < Sgb::PacketSize * 8 + 1; ++i)
			{
				bool bit = i < Sgb::PacketSize * 8 && ((packet[i / 8] >> (i % 8)) & 1);
				sgb.WriteJoypad(bit ? 0x10 : 0x20);
				sgb.WriteJoypad(bit ? 0x10 : 0x20);
				sgb.WriteJoypad(0x30);
			}

			// Assert
			Assert::IsTrue(sgb.IsMultiplayer());
		}

		TEST_METHOD(WriteJoypad_ResetPulseMidPacket_StartsAgain)
		{
			// Arrange
			Sgb sgb;
			sgb.WriteJoypad(0x00);
			sgb.WriteJoypad(0x30);
			for (int i = 0; i < 40; ++i)
			{
				sgb.WriteJoypad(0x10);
				sgb.WriteJoypad(0x30);
			}

			auto packet = MakePacket(0x89, 0x00);
			packet[1] = 0x03;

			// Act
			SendPacket(sgb, packet);

			// Assert
			Assert::AreEqual(uint8_t(0x03), sgb.GetLastCommandData()[1]);
		}

		TEST_METHOD(WriteJoypad_MultiplayerRequested_ReleasingP15CyclesControllers)
		{
			// Arrange
			Sgb sgb;
			auto packet = MakePacket(0x89, 0x00);
			packet[1] = 0x01; // 2 controllers
			SendPacket(sgb, packet);

			// Act and Assert
			Assert::AreEqual(uint8_t(0), sgb.GetCurrentPlayer());

			sgb.WriteJoypad(0x10);
			sgb.WriteJoypad(0x30);
			Assert::AreEqual(uint8_t(1), sgb.GetCurrentPlayer());

			// Releasing P14 does not move on
			sgb.WriteJoypad(0x20);
			sgb.WriteJoypad(0x30);
			Assert::AreEqual(uint8_t(1), sgb.GetCurrentPlayer());

			sgb.WriteJoypad(0x10);
			sgb.WriteJoypad(0x30);
			Assert::AreEqual(uint8_t(0), sgb.GetCurrentPlayer());
		}

		TEST_METHOD(WriteJoypad_SingleController_ReleasingP15DoesNothing)
		{
			// Arrange
			Sgb sgb;

			// Act
			sgb.WriteJoypad(0x10);
			sgb.WriteJoypad(0x30);

			// Assert
			Assert::IsFalse(sgb.IsMultiplayer());
			Assert::AreEqual(uint8_t(0), sgb.GetCurrentPlayer());
		}

		TEST_METHOD(Pal01_SetsPalettesAndSharesColour0)
		{
			// Arrange
			Sgb sgb;

			// Act: colour 0, then colours 1-3 of palette 0 and of palette 1
			SendCommand(sgb, SgbCommand::PAL01, { 0x11, 0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x04, 0x00, 0x05, 0x00, 0x06, 0x00 });

			// Assert
			Assert::AreEqual(uint16_t(0x0011), sgb.GetPaletteColour(0, 0));
			Assert::AreEqual(uint16_t(0x0011), sgb.GetPaletteColour(3, 0));
			Assert::AreEqual(uint16_t(0x0001), sgb.GetPaletteColour(0, 1));
			Assert::AreEqual(uint16_t(0x0003), sgb.GetPaletteColour(0, 3));
			Assert::AreEqual(uint16_t(0x0004), sgb.GetPaletteColour(1, 1));
			Assert::AreEqual(uint16_t(0x0006), sgb.GetPaletteColour(1, 3));
		}

		TEST_METHOD(AttrBlk_InsideOnly_AlsoSetsBorder)
		{
			// Arrange
			Sgb sgb;

			// Act: one block from (2, 3) to (5, 6), inside palette 2
			SendCommand(sgb, SgbCommand::ATTR_BLK, { 1, 0x01, 0x02, 2, 3, 5, 6 });

			// Assert
			Assert::AreEqual(uint8_t(2), sgb.GetAttribute(3, 4));
			Assert::AreEqual(uint8_t(2), sgb.GetAttribute(2, 3));
			Assert::AreEqual(uint8_t(2), sgb.GetAttribute(5, 6));
			Assert::AreEqual(uint8_t(0), sgb.GetAttribute(1, 3));
			Assert::AreEqual(uint8_t(0), sgb.GetAttribute(6, 6));
		}

		TEST_METHOD(AttrBlk_OutsideAndInside_LeavesBorder)
		{
			// Arrange
			Sgb sgb;

			// Act: inside 1, outside 3, border unchanged
			SendCommand(sgb, SgbCommand::ATTR_BLK, { 1, 0x05, 0x31, 2, 3, 5, 6 });

			// Assert
			Assert::AreEqual(uint8_t(1), sgb.GetAttribute(3, 4));
			Assert::AreEqual(uint8_t(0), sgb.GetAttribute(2, 3));
			Assert::AreEqual(uint8_t(3), sgb.GetAttribute(0, 0));
		}

		TEST_METHOD(AttrLin_RowAndColumn_SetsLines)
		{
			// Arrange
			Sgb sgb;

			// Act: row 4 with palette 1, column 7 with palette 2
			SendCommand(sgb, SgbCommand::ATTR_LIN, { 2, 0x80 | (1 << 5) | 4, (2 << 5) | 7 });

			// Assert
			Assert::AreEqual(uint8_t(1), sgb.GetAttribute(0, 4));
			Assert::AreEqual(uint8_t(1), sgb.GetAttribute(19, 4));
			Assert::AreEqual(uint8_t(2), sgb.GetAttribute(7, 0));
			Assert::AreEqual(uint8_t(2), sgb.GetAttribute(7, 17));
			Assert::AreEqual(uint8_t(0), sgb.GetAttribute(0, 0));
		}

		TEST_METHOD(AttrDiv_Rows_SplitsAboveLineAndBelow)
		{
			// Arrange
			Sgb sgb;

			// Act: divide on row 9, below 1, above 2, on the line 3
			SendCommand(sgb, SgbCommand::ATTR_DIV, { 0x40 | (3 << 4) | (2 << 2) | 1, 9 });

			// Assert
			Assert::AreEqual(uint8_t(2), sgb.GetAttribute(5, 8));
			Assert::AreEqual(uint8_t(3), sgb.GetAttribute(5, 9));
			Assert::AreEqual(uint8_t(1), sgb.GetAttribute(5, 10));
		}

		TEST_METHOD(AttrChr_LeftToRight_WrapsToNextRow)
		{
			// Arrange
			Sgb sgb;

			// Act: 4 tiles from (18, 0), palettes 1, 2, 3, 1
			SendCommand(sgb, SgbCommand::ATTR_CHR, { 18, 0, 4, 0, 0, 0b01101101 });

			// Assert
			Assert::AreEqual(uint8_t(1), sgb.GetAttribute(18, 0));
			Assert::AreEqual(uint8_t(2), sgb.GetAttribute(19, 0));
			Assert::AreEqual(uint8_t(3), sgb.GetAttribute(0, 1));
			Assert::AreEqual(uint8_t(1), sgb.GetAttribute(1, 1));
		}

		TEST_METHOD(PalTrn_ThenPalSet_UsesTransferredPalettes)
		{
			// Arrange: colour i of palette n is n * 4 + i
			Sgb sgb;
			std::array<uint8_t, Sgb::TransferSize> data{};
			for (int i = 0; i < 2048; ++i)
			{
				data[i * 2] = uint8_t(i);
				data[i * 2 + 1] = uint8_t(i >> 8);
			}

			// Act: palettes 5, 6, 7 and 300
			Transfer(sgb, SgbCommand::PAL_TRN, data);
			SendCommand(sgb, SgbCommand::PAL_SET, { 5, 0, 6, 0, 7, 0, 0x2C, 0x01, 0 });

			// Assert
			Assert::AreEqual(uint16_t(5 * 4 + 1), sgb.GetPaletteColour(0, 1));
			Assert::AreEqual(uint16_t(6 * 4 + 2), sgb.GetPaletteColour(1, 2));
			Assert::AreEqual(uint16_t(300 * 4 + 3), sgb.GetPaletteColour(3, 3));

			// Colour 0 of the first palette is shared
			Assert::AreEqual(uint16_t(5 * 4), sgb.GetPaletteColour(2, 0));
		}

		TEST_METHOD(Transfer_CommandMidFrame_WaitsForNextFrame)
		{
			// Arrange
			Sgb sgb;
			std::array<uint8_t, Sgb::TransferSize> data{};
			data[0] = 0xFF;

			// Act: the frame the command arrived in is not copied
			SendCommand(sgb, SgbCommand::PAL_TRN, {});
			sgb.EndFrame(ShowTransferData(data));
			SendCommand(sgb, SgbCommand::PAL_SET, {});
			uint16_t afterFirstFrame = sgb.GetPaletteColour(0, 0);
			sgb.EndFrame(ShowTransferData(data));
			SendCommand(sgb, SgbCommand::PAL_SET, {});

			// Assert
			Assert::AreEqual(uint16_t(0), afterFirstFrame);
			Assert::AreEqual(uint16_t(0x00FF), sgb.GetPaletteColour(0, 0));
		}

		TEST_METHOD(AttrTrn_ThenAttrSet_AppliesFileAndCancelsMask)
		{
			// Arrange: file 2 sets every tile to palette 3, except the first tile which is palette 1
			Sgb sgb;
			std::array<uint8_t, Sgb::TransferSize> data{};
			std::fill(data.begin() + 2 * Sgb::AttributeFileSize, data.begin() + 3 * Sgb::AttributeFileSize, uint8_t(0xFF));
			data[2 * Sgb::AttributeFileSize] = 0x7F;
			SendCommand(sgb, SgbCommand::MASK_EN, { 2 });

			// Act
			Transfer(sgb, SgbCommand::ATTR_TRN, data);
			SendCommand(sgb, SgbCommand::ATTR_SET, { 0x40 | 2 });

			// Assert
			Assert::AreEqual(uint8_t(1), sgb.GetAttribute(0, 0));
			Assert::AreEqual(uint8_t(3), sgb.GetAttribute(1, 0));
			Assert::AreEqual(uint8_t(3), sgb.GetAttribute(19, 17));
			Assert::IsTrue(sgb.GetMask() == SgbMask::None);
		}

		TEST_METHOD(MaskEn_SetsMask)
		{
			Sgb sgb;
			SendCommand(sgb, SgbCommand::MASK_EN, { 3 });
			Assert::IsTrue(sgb.GetMask() == SgbMask::Colour0);
		}

		TEST_METHOD(GetColour_UsesTilePalette)
		{
			// Arrange: palette 1 colour 2 is pure red, and tile (1, 0) uses palette 1
			Sgb sgb;
			SendCommand(sgb, SgbCommand::PAL01, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x1F, 0x00, 0, 0 });
			SendCommand(sgb, SgbCommand::ATTR_CHR, { 1, 0, 1, 0, 0, 0b01000000 });

			// Act and Assert
			Assert::AreEqual(0xFF0000FFu, sgb.GetColour(8, 0, 2));
			Assert::AreEqual(0xFF000000u, sgb.GetColour(0, 0, 2));
		}

		TEST_METHOD(SaveState_RoundTrip_KeepsColours)
		{
			// Arrange
			Sgb sgb;
			SendCommand(sgb, SgbCommand::PAL01, { 0x11, 0x22, 0x33, 0x44 });
			SendCommand(sgb, SgbCommand::ATTR_DIV, { 0x40 | (3 << 4) | (2 << 2) | 1, 9 });
			SendCommand(sgb, SgbCommand::MASK_EN, { 1 });

			// Act
			std::stringstream stream;
			sgb.SaveState(stream);
			Sgb loaded;
			loaded.LoadState(stream);

			// Assert
			Assert::AreEqual(uint16_t(0x2211), loaded.GetPaletteColour(2, 0));
			Assert::AreEqual(uint16_t(0x4433), loaded.GetPaletteColour(0, 1));
			Assert::AreEqual(uint8_t(3), loaded.GetAttribute(0, 9));
			Assert::IsTrue(loaded.GetMask() == SgbMask::Freeze);
		}

		TEST_METHOD(Display_WithSgb_ColoursFrameFromShades)
		{
			// Arrange: palette 0 colour 3 is pure blue
			Sgb sgb;
			SendCommand(sgb, SgbCommand::PAL01, { 0, 0, 0, 0, 0, 0, 0x00, 0x7C, 0, 0, 0, 0, 0, 0 });
			Display display(nullptr);
			display.AttachSgb(&sgb);

			// Act: the colour the PPU picked is replaced by the SGB colour for the shade
			display.SetVideoBufferPixel(0, 0, 0xFF123456, 3);
			display.UpdateDisplay();

			// Assert
			const uint32_t* pixels = static_cast<const uint32_t*>(display.GetVideoBuffer());
			Assert::AreEqual(0xFFFF0000u, pixels[0]);
		}

		TEST_METHOD(SupportsSgb_DmgGameWithFlagAndLicensee_ReturnsTrue)
		{
			auto cartridge = LoadCartridgeFromMemory(MakeRom(0x00, 0x03, 0x33));
			Assert::IsTrue(cartridge->SupportsSgb());
		}

		TEST_METHOD(SupportsSgb_OldLicenseeNot33_ReturnsFalse)
		{
			auto cartridge = LoadCartridgeFromMemory(MakeRom(0x00, 0x03, 0x01));
			Assert::IsFalse(cartridge->SupportsSgb());
		}

		TEST_METHOD(SupportsSgb_ColourGame_ReturnsFalse)
		{
			auto cartridge = LoadCartridgeFromMemory(MakeRom(0x80, 0x03, 0x33));
			Assert::IsFalse(cartridge->SupportsSgb());
		}
	};
}
