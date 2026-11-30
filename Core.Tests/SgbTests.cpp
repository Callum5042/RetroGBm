#include "CppUnitTest.h"

#include <RetroGBm/Sgb.h>
#include <RetroGBm/Cartridge/BaseCartridge.h>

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
