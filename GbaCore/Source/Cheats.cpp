#include "GbaCore/Cheats.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <utility>

namespace Gba
{
	namespace
	{
		// The tables a DEADFACE code picks new keys from, as the devices hold them.
		constexpr std::array<uint8_t, 256> GameSharkTable1 = {
			0x31, 0x1C, 0x23, 0xE5, 0x89, 0x8E, 0xA1, 0x37, 0x74, 0x6D, 0x67, 0xFC, 0x1F, 0xC0, 0xB1, 0x94,
			0x3B, 0x05, 0x56, 0x86, 0x00, 0x24, 0xF0, 0x17, 0x72, 0xA2, 0x3D, 0x1B, 0xE3, 0x17, 0xC5, 0x0B,
			0xB9, 0xE2, 0xBD, 0x58, 0x71, 0x1B, 0x2C, 0xFF, 0xE4, 0xC9, 0x4C, 0x5E, 0xC9, 0x55, 0x33, 0x45,
			0x7C, 0x3F, 0xB2, 0x51, 0xFE, 0x10, 0x7E, 0x75, 0x3C, 0x90, 0x8D, 0xDA, 0x94, 0x38, 0xC3, 0xE9,
			0x95, 0xEA, 0xCE, 0xA6, 0x06, 0xE0, 0x4F, 0x3F, 0x2A, 0xE3, 0x3A, 0xE4, 0x43, 0xBD, 0x7F, 0xDA,
			0x55, 0xF0, 0xEA, 0xCB, 0x2C, 0xA8, 0x47, 0x61, 0xA0, 0xEF, 0xCB, 0x13, 0x18, 0x20, 0xAF, 0x3E,
			0x4D, 0x9E, 0x1E, 0x77, 0x51, 0xC5, 0x51, 0x20, 0xCF, 0x21, 0xF9, 0x39, 0x94, 0xDE, 0xDD, 0x79,
			0x4E, 0x80, 0xC4, 0x9D, 0x94, 0xD5, 0x95, 0x01, 0x27, 0x27, 0xBD, 0x6D, 0x78, 0xB5, 0xD1, 0x31,
			0x6A, 0x65, 0x74, 0x74, 0x58, 0xB3, 0x7C, 0xC9, 0x5A, 0xED, 0x50, 0x03, 0xC4, 0xA2, 0x94, 0x4B,
			0xF0, 0x58, 0x09, 0x6F, 0x3E, 0x7D, 0xAE, 0x7D, 0x58, 0xA0, 0x2C, 0x91, 0xBB, 0xE1, 0x70, 0xEB,
			0x73, 0xA6, 0x9A, 0x44, 0x25, 0x90, 0x16, 0x62, 0x53, 0xAE, 0x08, 0xEB, 0xDC, 0xF0, 0xEE, 0x77,
			0xC2, 0xDE, 0x81, 0xE8, 0x30, 0x89, 0xDB, 0xFE, 0xBC, 0xC2, 0xDF, 0x26, 0xE9, 0x8B, 0xD6, 0x93,
			0xF0, 0xCB, 0x56, 0x90, 0xC0, 0x46, 0x68, 0x15, 0x43, 0xCB, 0xE9, 0x98, 0xE3, 0xAF, 0x31, 0x25,
			0x4D, 0x7B, 0xF3, 0xB1, 0x74, 0xE2, 0x64, 0xAC, 0xD9, 0xF6, 0xA0, 0xD5, 0x0B, 0x9B, 0x49, 0x52,
			0x69, 0x3B, 0x71, 0x00, 0x2F, 0xBB, 0xBA, 0x08, 0xB1, 0xAE, 0xBB, 0xB3, 0xE1, 0xC9, 0xA6, 0x7F,
			0x17, 0x97, 0x28, 0x72, 0x12, 0x6E, 0x91, 0xAE, 0x3A, 0xA2, 0x35, 0x46, 0x27, 0xF8, 0x12, 0x50,
		};

		constexpr std::array<uint8_t, 256> GameSharkTable2 = {
			0xD8, 0x65, 0x04, 0xC2, 0x65, 0xD5, 0xB0, 0x0C, 0xDF, 0x9D, 0xF0, 0xC3, 0x9A, 0x17, 0xC9, 0xA6,
			0xE1, 0xAC, 0x0D, 0x14, 0x2F, 0x3C, 0x2C, 0x87, 0xA2, 0xBF, 0x4D, 0x5F, 0xAC, 0x2D, 0x9D, 0xE1,
			0x0C, 0x9C, 0xE7, 0x7F, 0xFC, 0xA8, 0x66, 0x59, 0xAC, 0x18, 0xD7, 0x05, 0xF0, 0xBF, 0xD1, 0x8B,
			0x35, 0x9F, 0x59, 0xB4, 0xBA, 0x55, 0xB2, 0x85, 0xFD, 0xB1, 0x72, 0x06, 0x73, 0xA4, 0xDB, 0x48,
			0x7B, 0x5F, 0x67, 0xA5, 0x95, 0xB9, 0xA5, 0x4A, 0xCF, 0xD1, 0x44, 0xF3, 0x81, 0xF5, 0x6D, 0xF6,
			0x3A, 0xC3, 0x57, 0x83, 0xFA, 0x8E, 0x15, 0x2A, 0xA2, 0x04, 0xB2, 0x9D, 0xA8, 0x0D, 0x7F, 0xB8,
			0x0F, 0xF6, 0xAC, 0xBE, 0x97, 0xCE, 0x16, 0xE6, 0x31, 0x10, 0x60, 0x16, 0xB5, 0x83, 0x45, 0xEE,
			0xD7, 0x5F, 0x2C, 0x08, 0x58, 0xB1, 0xFD, 0x7E, 0x79, 0x00, 0x34, 0xAD, 0xB5, 0x31, 0x34, 0x39,
			0xAF, 0xA8, 0xDD, 0x52, 0x6A, 0xB0, 0x60, 0x35, 0xB8, 0x1D, 0x52, 0xF5, 0xF5, 0x30, 0x00, 0x7B,
			0xF4, 0xBA, 0x03, 0xCB, 0x3A, 0x84, 0x14, 0x8A, 0x6A, 0xEF, 0x21, 0xBD, 0x01, 0xD8, 0xA0, 0xD4,
			0x43, 0xBE, 0x23, 0xE7, 0x76, 0x27, 0x2C, 0x3F, 0x4D, 0x3F, 0x43, 0x18, 0xA7, 0xC3, 0x47, 0xA5,
			0x7A, 0x1D, 0x02, 0x55, 0x09, 0xD1, 0xFF, 0x55, 0x5E, 0x17, 0xA0, 0x56, 0xF4, 0xC9, 0x6B, 0x90,
			0xB4, 0x80, 0xA5, 0x07, 0x22, 0xFB, 0x22, 0x0D, 0xD9, 0xC0, 0x5B, 0x08, 0x35, 0x05, 0xC1, 0x75,
			0x4F, 0xD0, 0x51, 0x2D, 0x2E, 0x5E, 0x69, 0xE7, 0x3B, 0xC2, 0xDA, 0xFF, 0xF6, 0xCE, 0x3E, 0x76,
			0xE8, 0x36, 0x8C, 0x39, 0xD8, 0xF3, 0xE9, 0xA6, 0x42, 0xE6, 0xC1, 0x4C, 0x05, 0xBE, 0x17, 0xF2,
			0x5C, 0x1B, 0x19, 0xDB, 0x0F, 0xF3, 0xF8, 0x49, 0xEB, 0x36, 0xF6, 0x40, 0x6F, 0xAD, 0xC1, 0x8C,
		};

		constexpr std::array<uint8_t, 256> ActionReplayTable1 = {
			0xD0, 0xFF, 0xBA, 0xE5, 0xC1, 0xC7, 0xDB, 0x5B, 0x16, 0xE3, 0x6E, 0x26, 0x62, 0x31, 0x2E, 0x2A,
			0xD1, 0xBB, 0x4A, 0xE6, 0xAE, 0x2F, 0x0A, 0x90, 0x29, 0x90, 0xB6, 0x67, 0x58, 0x2A, 0xB4, 0x45,
			0x7B, 0xCB, 0xF0, 0x73, 0x84, 0x30, 0x81, 0xC2, 0xD7, 0xBE, 0x89, 0xD7, 0x4E, 0x73, 0x5C, 0xC7,
			0x80, 0x1B, 0xE5, 0xE4, 0x43, 0xC7, 0x46, 0xD6, 0x6F, 0x7B, 0xBF, 0xED, 0xE5, 0x27, 0xD1, 0xB5,
			0xD0, 0xD8, 0xA3, 0xCB, 0x2B, 0x30, 0xA4, 0xF0, 0x84, 0x14, 0x72, 0x5C, 0xFF, 0xA4, 0xFB, 0x54,
			0x9D, 0x70, 0xE2, 0xFF, 0xBE, 0xE8, 0x24, 0x76, 0xE5, 0x15, 0xFB, 0x1A, 0xBC, 0x87, 0x02, 0x2A,
			0x58, 0x8F, 0x9A, 0x95, 0xBD, 0xAE, 0x8D, 0x0C, 0xA5, 0x4C, 0xF2, 0x5C, 0x7D, 0xAD, 0x51, 0xFB,
			0xB1, 0x22, 0x07, 0xE0, 0x29, 0x7C, 0xEB, 0x98, 0x14, 0xC6, 0x31, 0x97, 0xE4, 0x34, 0x8F, 0xCC,
			0x99, 0x56, 0x9F, 0x78, 0x43, 0x91, 0x85, 0x3F, 0xC2, 0xD0, 0xD1, 0x80, 0xD1, 0x77, 0xA7, 0xE2,
			0x43, 0x99, 0x1D, 0x2F, 0x8B, 0x6A, 0xE4, 0x66, 0x82, 0xF7, 0x2B, 0x0B, 0x65, 0x14, 0xC0, 0xC2,
			0x1D, 0x96, 0x78, 0x1C, 0xC4, 0xC3, 0xD2, 0xB1, 0x64, 0x07, 0xD7, 0x6F, 0x02, 0xE9, 0x44, 0x31,
			0xDB, 0x3C, 0xEB, 0x93, 0xED, 0x9A, 0x57, 0x05, 0xB9, 0x0E, 0xAF, 0x1F, 0x48, 0x11, 0xDC, 0x35,
			0x6C, 0xB8, 0xEE, 0x2A, 0x48, 0x2B, 0xBC, 0x89, 0x12, 0x59, 0xCB, 0xD1, 0x18, 0xEA, 0x72, 0x11,
			0x01, 0x75, 0x3B, 0xB5, 0x56, 0xF4, 0x8B, 0xA0, 0x41, 0x75, 0x86, 0x7B, 0x94, 0x12, 0x2D, 0x4C,
			0x0C, 0x22, 0xC9, 0x4A, 0xD8, 0xB1, 0x8D, 0xF0, 0x55, 0x2E, 0x77, 0x50, 0x1C, 0x64, 0x77, 0xAA,
			0x3E, 0xAC, 0xD3, 0x3D, 0xCE, 0x60, 0xCA, 0x5D, 0xA0, 0x92, 0x78, 0xC6, 0x51, 0xFE, 0xF9, 0x30,
		};

		constexpr std::array<uint8_t, 256> ActionReplayTable2 = {
			0xAA, 0xAF, 0xF0, 0x72, 0x90, 0xF7, 0x71, 0x27, 0x06, 0x11, 0xEB, 0x9C, 0x37, 0x12, 0x72, 0xAA,
			0x65, 0xBC, 0x0D, 0x4A, 0x76, 0xF6, 0x5C, 0xAA, 0xB0, 0x7A, 0x7D, 0x81, 0xC1, 0xCE, 0x2F, 0x9F,
			0x02, 0x75, 0x38, 0xC8, 0xFC, 0x66, 0x05, 0xC2, 0x2C, 0xBD, 0x91, 0xAD, 0x03, 0xB1, 0x88, 0x93,
			0x31, 0xC6, 0xAB, 0x40, 0x23, 0x43, 0x76, 0x54, 0xCA, 0xE7, 0x00, 0x96, 0x9F, 0xD8, 0x24, 0x8B,
			0xE4, 0xDC, 0xDE, 0x48, 0x2C, 0xCB, 0xF7, 0x84, 0x1D, 0x45, 0xE5, 0xF1, 0x75, 0xA0, 0xED, 0xCD,
			0x4B, 0x24, 0x8A, 0xB3, 0x98, 0x7B, 0x12, 0xB8, 0xF5, 0x63, 0x97, 0xB3, 0xA6, 0xA6, 0x0B, 0xDC,
			0xD8, 0x4C, 0xA8, 0x99, 0x27, 0x0F, 0x8F, 0x94, 0x63, 0x0F, 0xB0, 0x11, 0x94, 0xC7, 0xE9, 0x7F,
			0x3B, 0x40, 0x72, 0x4C, 0xDB, 0x84, 0x78, 0xFE, 0xB8, 0x56, 0x08, 0x80, 0xDF, 0x20, 0x2F, 0xB9,
			0x66, 0x2D, 0x60, 0x63, 0xF5, 0x18, 0x15, 0x1B, 0x86, 0x85, 0xB9, 0xB4, 0x68, 0x0E, 0xC6, 0xD1,
			0x8A, 0x81, 0x2B, 0xB3, 0xF6, 0x48, 0xF0, 0x4F, 0x9C, 0x28, 0x1C, 0xA4, 0x51, 0x2F, 0xD7, 0x4B,
			0x17, 0xE7, 0xCC, 0x50, 0x9F, 0xD0, 0xD1, 0x40, 0x0C, 0x0D, 0xCA, 0x83, 0xFA, 0x5E, 0xCA, 0xEC,
			0xBF, 0x4E, 0x7C, 0x8F, 0xF0, 0xAE, 0xC2, 0xD3, 0x28, 0x41, 0x9B, 0xC8, 0x04, 0xB9, 0x4A, 0xBA,
			0x72, 0xE2, 0xB5, 0x06, 0x2C, 0x1E, 0x0B, 0x2C, 0x7F, 0x11, 0xA9, 0x26, 0x51, 0x9D, 0x3F, 0xF8,
			0x62, 0x11, 0x2E, 0x89, 0xD2, 0x9D, 0x35, 0xB1, 0xE4, 0x0A, 0x4D, 0x93, 0x01, 0xA7, 0xD1, 0x2D,
			0x00, 0x87, 0xE2, 0x2D, 0xA4, 0xE9, 0x0A, 0x06, 0x66, 0xF8, 0x1F, 0x44, 0x75, 0xB5, 0x6B, 0x1C,
			0xFC, 0x31, 0x09, 0x48, 0xA3, 0xFF, 0x92, 0x12, 0x58, 0xE9, 0xFA, 0xAE, 0x4F, 0xE2, 0xB4, 0xCC,
		};

		constexpr uint32_t TeaDelta = 0x9E3779B9;
		constexpr uint32_t GameIdMarker = 0x001DC0DE;
		constexpr uint32_t Deadface = 0xDEADFACE;

		// A fill can't usefully write more than the largest RAM holds, and a
		// mistyped count shouldn't stall the game.
		constexpr uint32_t MaxWrites = 0x40000;

		uint32_t WidthMask(int width)
		{
			return width >= 4 ? 0xFFFFFFFFu : (1u << (width * 8)) - 1;
		}

		// How likely a code is to touch this address, for telling the formats apart.
		int AddressScore(uint32_t address)
		{
			const uint32_t offset = address & 0x00FFFFFF;
			switch (address >> 24)
			{
				case 0x00: return -0x80; // BIOS
				case 0x02: return offset < 0x40000 ? 0x20 : -0x40;
				case 0x03: return offset < 0x8000 ? 0x20 : -0x40;
				case 0x04: return offset < 0x400 ? 0x10 : -0x80;
				case 0x05: return offset < 0x400 ? -0x08 : -0x80;
				case 0x06: return offset < 0x18000 ? -0x08 : -0x80;
				case 0x07: return offset < 0x400 ? -0x08 : -0x80;
				case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D: return -0x08;
				case 0x0E: case 0x0F: return offset < 0x10000 ? -0x08 : -0x80;
				default: return -0xC0;
			}
		}

		// Codes only store to RAM, I/O and save memory, and only test what can
		// be read. Holding to that tells the formats apart far more often.
		bool Writable(uint32_t address)
		{
			const uint32_t region = address >> 24;
			return (region >= 0x02 && region <= 0x07) || region == 0x0E || region == 0x0F;
		}

		bool Readable(uint32_t address)
		{
			const uint32_t region = address >> 24;
			return region >= 0x02 && region <= 0x0F;
		}

		// Action Replay v3 addresses keep the region in bits 20-23.
		uint32_t ActionReplayAddress(uint32_t x)
		{
			return (x & 0xFFFFF) | ((x << 4) & 0x0F000000);
		}

		uint32_t RomPatchAddress(uint32_t x)
		{
			return 0x08000000 | ((x & 0xFFFFFF) << 1);
		}

		struct CodeLine
		{
			uint32_t op1 = 0;
			uint32_t op2 = 0;
		};

		struct Attempt
		{
			bool ok = false;
			CheatProgram program;
			CheatSeeds seeds;
			int score = 0;
			// The line it stopped at when not ok, and why. A code cut short
			// got further than one that failed on its last line.
			size_t failedLine = 0;
			size_t reached = 0;
			std::string error;
		};

		const std::string InvalidCode = "is not a valid code";
		const std::string NeedsAnotherLine = "needs another line after it";

		// GameShark v1/v2. The top digit of the first word is the command.
		class GameSharkParser
		{
		public:
			explicit GameSharkParser(Attempt& attempt) : m_Attempt(attempt) {}

			// A line that is part of a code. False if it can't be.
			bool Add(uint32_t op1, uint32_t op2)
			{
				CheatProgram& program = m_Attempt.program;
				if (m_GroupRemaining > 0)
				{
					for (uint32_t address : { op1, op2 })
					{
						if (m_GroupRemaining == 0) break;
						program.ops.push_back(MakeWrite(address, 4, m_GroupValue));
						--m_GroupRemaining;
					}
					return true;
				}
				if (m_PendingAdd)
				{
					program.ops[*m_PendingAdd].value = m_PendingNegate ? 0u - op1 : op1;
					m_PendingAdd.reset();
					return true;
				}

				if (op2 == GameIdMarker)
				{
					m_Attempt.score += 0x100;
					return true;
				}

				const uint32_t address = op1 & 0x0FFFFFFF;
				switch (op1 >> 28)
				{
					case 0x0: case 0x1: case 0x2:
					{
						const int width = 1 << (op1 >> 28);
						if (!Writable(address)) return false;
						m_Attempt.score += 0x20 + AddressScore(address) - ((op2 & ~WidthMask(width)) ? 0x10 : 0);
						program.ops.push_back(MakeWrite(address, width, op2 & WidthMask(width)));
						return true;
					}
					case 0x3:
						return AddType3(op1, op2);
					case 0x6:
						// Patches to the second word's top digit apply the same way.
						if (op2 & 0xCFFF0000) return false;
						m_Attempt.score += 0x20;
						program.romPatches.push_back({ RomPatchAddress(op1), static_cast<uint16_t>(op2) });
						return true;
					case 0x8:
						// Writes for the device's own button, which there isn't one of, and slow motion
						switch ((op1 >> 20) & 0xF)
						{
							case 0x1: case 0x2: case 0x4: case 0xF:
								m_Attempt.score += 0x10;
								program.ops.push_back({});
								return true;
							default:
								return false;
						}
					case 0xD:
					{
						if (op1 == Deadface)
						{
							m_Attempt.score += (op2 & 0xFFFF0000) ? 0 : 0x100;
							m_Attempt.seeds.gameShark = ReseedCheatCodes(CheatFormat::GameShark, static_cast<uint16_t>(op2));
							return true;
						}
						const auto compare = Compare16((op2 >> 20) & 0xF);
						if (!compare || !Readable(address)) return false;
						m_Attempt.score += 0x20 + AddressScore(address) - ((op2 & 0xFFCF0000) ? 0x10 : 0);
						CheatOp op;
						op.kind = CheatOp::Kind::If;
						op.compare = *compare;
						op.width = 2;
						op.address = address;
						op.value = op2 & 0xFFFF;
						op.count = 1;
						program.ops.push_back(op);
						return true;
					}
					case 0xE:
					{
						// Skips the number of codes in the first word's second byte
						const auto compare = Compare16(op2 >> 28);
						if (!compare || !Readable(op2 & 0x0FFFFFFF)) return false;
						m_Attempt.score += 0x20 + AddressScore(op2 & 0x0FFFFFFF) - ((op1 & 0x0F000000) ? 0x10 : 0);
						CheatOp op;
						op.kind = CheatOp::Kind::If;
						op.compare = *compare;
						op.width = 2;
						op.address = op2 & 0x0FFFFFFF;
						op.value = op1 & 0xFFFF;
						op.count = (op1 >> 16) & 0xFF;
						program.ops.push_back(op);
						return true;
					}
					case 0xF:
						// Where the device hooks into the game. Cheats here run once a frame instead.
						m_Attempt.score += 0x20 - ((op2 & 0xFFFF0000) ? 0x10 : 0);
						return true;
					default:
						return false;
				}
			}

			bool Complete() const { return m_GroupRemaining == 0 && !m_PendingAdd; }
			bool Unsupported() const { return false; }

		private:
			static std::optional<CheatOp::Compare> Compare16(uint32_t type)
			{
				switch (type)
				{
					case 0: return CheatOp::Compare::Equal;
					case 1: return CheatOp::Compare::NotEqual;
					case 2: return CheatOp::Compare::LessOrEqualUnsigned;
					case 3: return CheatOp::Compare::GreaterOrEqualUnsigned;
					default: return std::nullopt;
				}
			}

			static CheatOp MakeWrite(uint32_t address, int width, uint32_t value)
			{
				CheatOp op;
				op.kind = CheatOp::Kind::Write;
				op.width = static_cast<uint8_t>(width);
				op.address = address;
				op.value = value;
				return op;
			}

			bool AddType3(uint32_t op1, uint32_t op2)
			{
				CheatProgram& program = m_Attempt.program;
				CheatOp add;
				add.kind = CheatOp::Kind::Add;
				add.width = 4;
				add.address = op2 & 0x0FFFFFFF;
				switch ((op1 >> 16) & 0xFFF)
				{
					case 0x000:
						// Writes the second word to the addresses on the lines after, two a line
						m_GroupRemaining = op1 & 0xFFFF;
						if (m_GroupRemaining == 0) return false;
						m_GroupValue = op2;
						m_Attempt.score += 0x20;
						return true;
					case 0x010: add.value = op1 & 0xFF; break;
					case 0x020: add.value = 0u - (op1 & 0xFF); break;
					case 0x030: add.value = op1 & 0xFFFF; break;
					case 0x040: add.value = 0u - (op1 & 0xFFFF); break;
					case 0x050: case 0x060:
						// The amount is the next line's first word
						m_PendingAdd = program.ops.size();
						m_PendingNegate = ((op1 >> 16) & 0xFFF) == 0x060;
						break;
					default:
						return false;
				}
				if (!Writable(add.address)) return false;
				m_Attempt.score += 0x20 + AddressScore(add.address);
				program.ops.push_back(add);
				return true;
			}

			Attempt& m_Attempt;
			uint32_t m_GroupRemaining = 0;
			uint32_t m_GroupValue = 0;
			std::optional<size_t> m_PendingAdd;
			bool m_PendingNegate = false;
		};

		// Action Replay v3. The first word's top bits say what the code does,
		// how wide it is and, for tests, what follows.
		class ActionReplayParser
		{
		public:
			explicit ActionReplayParser(Attempt& attempt) : m_Attempt(attempt) {}

			bool Add(uint32_t op1, uint32_t op2)
			{
				CheatProgram& program = m_Attempt.program;
				if (m_PendingPatch)
				{
					program.romPatches[*m_PendingPatch].value = static_cast<uint16_t>(op1);
					m_PendingPatch.reset();
					return true;
				}
				if (m_PendingButton)
				{
					m_PendingButton = false;
					return true;
				}
				if (m_PendingFill)
				{
					// Value, then the value's step, how many and the address step in elements
					CheatOp& fill = program.ops[*m_PendingFill];
					fill.value = op1 & WidthMask(fill.width);
					fill.valueStep = op2 >> 24;
					fill.count = (op2 >> 16) & 0xFF;
					fill.addressStep = (op2 & 0xFFFF) * fill.width;
					m_PendingFill.reset();
					return true;
				}

				if (op2 == GameIdMarker)
				{
					m_Attempt.score += 0x100;
					return true;
				}
				if (op1 == 0) return AddSpecial(op2);
				if (op1 == Deadface)
				{
					m_Attempt.score += (op2 & 0xFFFF0000) ? 0 : 0x100;
					m_Attempt.seeds.actionReplay = ReseedCheatCodes(CheatFormat::ActionReplay, static_cast<uint16_t>(op2));
					return true;
				}
				if ((op1 >> 25) == (0xC4 >> 1))
				{
					// Where the device hooks into the game. Cheats here run once a frame instead.
					m_Attempt.score += 0x20;
					return true;
				}

				const uint32_t widthBits = (op1 >> 25) & 3;
				const int width = 1 << widthBits;
				const uint32_t address = ActionReplayAddress(op1);
				if (op1 & 0x38000000) return AddTest(op1, op2, widthBits, address);

				// Only the I/O writes use the bit between the width and the address
				const uint32_t top = op1 & 0xFF000000;
				if ((op1 & 0x01000000) && top != 0xC7000000) return false;

				CheatOp op;
				op.address = address;
				op.width = static_cast<uint8_t>(width);
				op.value = op2 & WidthMask(width);
				switch (op1 & 0xC0000000)
				{
					case 0x00000000:
						// Narrow writes fill: the rest of the second word is how many more
						if (widthBits == 3 || !Writable(address)) return false;
						op.kind = CheatOp::Kind::Write;
						if (width < 4)
						{
							op.count = (op2 >> (width * 8)) + 1;
							op.addressStep = width;
						}
						m_Attempt.score += 0x20 + AddressScore(address);
						break;
					case 0x40000000:
						// To the address held there, plus the rest of the second word in elements
						if (widthBits == 3 || !Readable(address)) return false;
						op.kind = CheatOp::Kind::WritePointer;
						if (width < 4) op.offset = (op2 >> (width * 8)) * width;
						m_Attempt.score += 0x20 + AddressScore(address);
						break;
					case 0x80000000:
						if (widthBits == 3 || !Writable(address)) return false;
						op.kind = CheatOp::Kind::Add;
						m_Attempt.score += 0x20 + AddressScore(address) - ((op2 & ~WidthMask(width)) ? 0x10 : 0);
						break;
					default:
						// I/O register writes, a halfword for C6 and a word for C7
						if (top != 0xC6000000 && top != 0xC7000000) return false;
						op.kind = CheatOp::Kind::Write;
						op.width = top == 0xC6000000 ? 2 : 4;
						op.address = 0x04000000 | (op1 & 0x00FFFFFF);
						op.value = op2 & WidthMask(op.width);
						m_Attempt.score += 0x20 + AddressScore(op.address);
						break;
				}
				program.ops.push_back(op);
				return true;
			}

			bool Complete() const { return !m_PendingPatch && !m_PendingButton && !m_PendingFill; }
			bool Unsupported() const { return m_Unsupported; }

		private:
			bool AddSpecial(uint32_t op2)
			{
				CheatProgram& program = m_Attempt.program;
				m_Attempt.score += 0x40;
				CheatOp op;
				switch (op2 >> 24)
				{
					case 0x00: // End of the codes
						return true;
					case 0x08: // Slow motion
						program.ops.push_back(op);
						return true;
					case 0x10: case 0x12: case 0x14:
						// A write for the device's own button, with the value on the next line
						program.ops.push_back(op);
						m_PendingButton = true;
						return true;
					case 0x18: case 0x1A: case 0x1C: case 0x1E:
						// The halfword is the next line's first word
						m_PendingPatch = program.romPatches.size();
						program.romPatches.push_back({ RomPatchAddress(op2), 0 });
						return true;
					case 0x40:
						op.kind = CheatOp::Kind::EndIf;
						program.ops.push_back(op);
						return true;
					case 0x60:
						op.kind = CheatOp::Kind::Else;
						program.ops.push_back(op);
						return true;
					case 0x80: case 0x82: case 0x84:
						op.kind = CheatOp::Kind::Write;
						op.width = static_cast<uint8_t>(1 << ((op2 >> 25) & 3));
						op.address = ActionReplayAddress(op2);
						if (!Writable(op.address)) return false;
						m_Attempt.score += AddressScore(op.address);
						m_PendingFill = program.ops.size();
						program.ops.push_back(op);
						return true;
					default:
						return false;
				}
			}

			bool AddTest(uint32_t op1, uint32_t op2, uint32_t widthBits, uint32_t address)
			{
				CheatOp op;
				switch (op1 & 0xC0000000)
				{
					case 0x00000000: op.kind = CheatOp::Kind::If; op.count = 1; break;
					case 0x40000000: op.kind = CheatOp::Kind::If; op.count = 2; break;
					case 0x80000000: op.kind = CheatOp::Kind::BlockIf; break;
					default:
						// Tests that turn the codes off for good aren't supported
						m_Unsupported = true;
						return false;
				}
				if (op1 & 0x01000000) return false;

				// The fourth width never passes
				const int width = widthBits == 3 ? 4 : 1 << widthBits;
				op.width = static_cast<uint8_t>(width);
				op.address = address;
				op.value = op2 & WidthMask(width);
				switch (op1 & 0x38000000)
				{
					case 0x08000000: op.compare = CheatOp::Compare::Equal; break;
					case 0x10000000: op.compare = CheatOp::Compare::NotEqual; break;
					case 0x18000000: op.compare = CheatOp::Compare::LessSigned; break;
					case 0x20000000: op.compare = CheatOp::Compare::GreaterSigned; break;
					case 0x28000000: op.compare = CheatOp::Compare::LessUnsigned; break;
					case 0x30000000: op.compare = CheatOp::Compare::GreaterUnsigned; break;
					default: op.compare = CheatOp::Compare::And; break;
				}
				if (widthBits != 3 && !Readable(address)) return false;
				if (widthBits == 3)
				{
					op.compare = CheatOp::Compare::Never;
					m_Attempt.score += 0x20;
				}
				else
				{
					m_Attempt.score += 0x20 + AddressScore(address) - ((op2 & ~WidthMask(width)) ? 0x10 : 0);
				}
				m_Attempt.program.ops.push_back(op);
				return true;
			}

			Attempt& m_Attempt;
			std::optional<size_t> m_PendingPatch;
			std::optional<size_t> m_PendingFill;
			bool m_PendingButton = false;
			bool m_Unsupported = false;
		};

		template<class Parser>
		Attempt Decode(const std::vector<CodeLine>& lines, CheatFormat format, bool encrypted, const CheatSeeds& seeds)
		{
			Attempt attempt;
			attempt.seeds = seeds;
			attempt.program.format = format;
			attempt.program.encrypted = encrypted;
			Parser parser(attempt);
			for (size_t i = 0; i < lines.size(); ++i)
			{
				uint32_t op1 = lines[i].op1;
				uint32_t op2 = lines[i].op2;
				// A DEADFACE code changes the keys for the lines after it
				if (encrypted)
				{
					DecryptCheatCode(op1, op2, format == CheatFormat::GameShark ? attempt.seeds.gameShark : attempt.seeds.actionReplay);
				}
				if (!parser.Add(op1, op2))
				{
					attempt.failedLine = attempt.reached = i;
					attempt.error = parser.Unsupported() ? "is a kind of code that isn't supported" : InvalidCode;
					return attempt;
				}
			}
			if (!parser.Complete())
			{
				attempt.failedLine = lines.size() - 1;
				attempt.reached = lines.size();
				attempt.error = NeedsAnotherLine;
				return attempt;
			}
			attempt.ok = true;
			return attempt;
		}

		std::optional<uint8_t> HexDigit(char c)
		{
			if (c >= '0' && c <= '9') return static_cast<uint8_t>(c - '0');
			if (c >= 'A' && c <= 'F') return static_cast<uint8_t>(c - 'A' + 10);
			if (c >= 'a' && c <= 'f') return static_cast<uint8_t>(c - 'a' + 10);
			return std::nullopt;
		}

		std::string Trim(const std::string& text)
		{
			const auto first = text.find_first_not_of(" \t\r");
			if (first == std::string::npos) return {};
			const auto last = text.find_last_not_of(" \t\r");
			return text.substr(first, last - first + 1);
		}

		uint32_t SignExtend(uint32_t value, int width)
		{
			const int shift = 32 - width * 8;
			return static_cast<uint32_t>(static_cast<int32_t>(value << shift) >> shift);
		}

		bool Test(const CheatOp& op, CheatMemory& memory)
		{
			if (op.compare == CheatOp::Compare::Never) return false;
			const auto read = memory.Read(op.address, op.width);
			if (!read) return false;
			const uint32_t value = *read & WidthMask(op.width);
			const int32_t signedValue = static_cast<int32_t>(SignExtend(value, op.width));
			const int32_t signedOperand = static_cast<int32_t>(SignExtend(op.value, op.width));
			switch (op.compare)
			{
				case CheatOp::Compare::Equal: return value == op.value;
				case CheatOp::Compare::NotEqual: return value != op.value;
				case CheatOp::Compare::LessSigned: return signedValue < signedOperand;
				case CheatOp::Compare::GreaterSigned: return signedValue > signedOperand;
				case CheatOp::Compare::LessUnsigned: return value < op.value;
				case CheatOp::Compare::GreaterUnsigned: return value > op.value;
				case CheatOp::Compare::LessOrEqualUnsigned: return value <= op.value;
				case CheatOp::Compare::GreaterOrEqualUnsigned: return value >= op.value;
				case CheatOp::Compare::And: return (value & op.value) != 0;
				default: return false;
			}
		}
	}

	void EncryptCheatCode(uint32_t& op1, uint32_t& op2, const std::array<uint32_t, 4>& seeds)
	{
		uint32_t sum = 0;
		for (int i = 0; i < 32; ++i)
		{
			sum += TeaDelta;
			op1 += ((op2 << 4) + seeds[0]) ^ (op2 + sum) ^ ((op2 >> 5) + seeds[1]);
			op2 += ((op1 << 4) + seeds[2]) ^ (op1 + sum) ^ ((op1 >> 5) + seeds[3]);
		}
	}

	void DecryptCheatCode(uint32_t& op1, uint32_t& op2, const std::array<uint32_t, 4>& seeds)
	{
		uint32_t sum = TeaDelta * 32;
		for (int i = 0; i < 32; ++i)
		{
			op2 -= ((op1 << 4) + seeds[2]) ^ (op1 + sum) ^ ((op1 >> 5) + seeds[3]);
			op1 -= ((op2 << 4) + seeds[0]) ^ (op2 + sum) ^ ((op2 >> 5) + seeds[1]);
			sum -= TeaDelta;
		}
	}

	std::array<uint32_t, 4> ReseedCheatCodes(CheatFormat format, uint16_t parameters)
	{
		const auto& table1 = format == CheatFormat::GameShark ? GameSharkTable1 : ActionReplayTable1;
		const auto& table2 = format == CheatFormat::GameShark ? GameSharkTable2 : ActionReplayTable2;
		const int high = parameters >> 8;
		const int low = parameters & 0xFF;

		// Each key takes four bytes, high byte first
		std::array<uint32_t, 4> seeds = {};
		for (int key = 0; key < 4; ++key)
		{
			for (int byte = 0; byte < 4; ++byte)
			{
				const uint8_t value = static_cast<uint8_t>(table1[(high + byte) & 0xFF] + table2[(low + key) & 0xFF]);
				seeds[key] = (seeds[key] << 8) | value;
			}
		}
		return seeds;
	}

	const char* CheatFormatName(CheatFormat format)
	{
		return format == CheatFormat::GameShark ? "GameShark v1/v2" : "Action Replay v3";
	}

	CheatValidation ValidateCheatCodes(const std::string& text)
	{
		CheatSeeds seeds;
		return ValidateCheatCodes(text, seeds);
	}

	CheatValidation ValidateCheatCodes(const std::string& text, CheatSeeds& seeds)
	{
		CheatValidation result;
		std::vector<CodeLine> lines;
		// Where each code came from, for errors
		std::vector<std::pair<size_t, std::string>> sources;

		size_t line_number = 0;
		size_t start = 0;
		while (start <= text.size())
		{
			size_t end = text.find('\n', start);
			if (end == std::string::npos) end = text.size();
			const std::string line = text.substr(start, end - start);
			start = end + 1;
			++line_number;

			std::string digits;
			bool bad_character = false;
			for (char c : line)
			{
				if (std::isspace(static_cast<unsigned char>(c))) continue;
				if (!HexDigit(c)) bad_character = true;
				digits += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
			}
			if (digits.empty()) continue;

			if (bad_character || digits.size() != 16)
			{
				result.error_line = line_number;
				result.error_text = Trim(line);
				result.error = !bad_character && digits.size() == 12
					? "is a CodeBreaker code, not supported yet"
					: "is not a code of 16 hex digits";
				return result;
			}

			CodeLine code;
			for (size_t i = 0; i < 8; ++i)
			{
				code.op1 = (code.op1 << 4) | *HexDigit(digits[i]);
				code.op2 = (code.op2 << 4) | *HexDigit(digits[i + 8]);
			}
			lines.push_back(code);
			sources.emplace_back(line_number, Trim(line));
			result.codes.push_back(digits.substr(0, 8) + " " + digits.substr(8));
		}

		if (lines.empty())
		{
			result.codes.clear();
			return result;
		}

		// Try each format, encrypted first, and keep the one that looks most
		// like real codes. Ties go to the first tried.
		const Attempt attempts[] = {
			Decode<GameSharkParser>(lines, CheatFormat::GameShark, true, seeds),
			Decode<ActionReplayParser>(lines, CheatFormat::ActionReplay, true, seeds),
			Decode<GameSharkParser>(lines, CheatFormat::GameShark, false, seeds),
			Decode<ActionReplayParser>(lines, CheatFormat::ActionReplay, false, seeds),
		};

		const Attempt* best = nullptr;
		for (const Attempt& attempt : attempts)
		{
			if (attempt.ok && (!best || attempt.score > best->score)) best = &attempt;
		}

		if (!best)
		{
			// Report the line the format that got furthest stopped at
			const Attempt* furthest = &attempts[0];
			for (const Attempt& attempt : attempts)
			{
				if (attempt.reached > furthest->reached) furthest = &attempt;
			}
			result.codes.clear();
			result.error_line = sources[furthest->failedLine].first;
			result.error_text = sources[furthest->failedLine].second;
			result.error = furthest->error;
			return result;
		}

		result.valid = true;
		result.program = best->program;
		seeds = best->seeds;
		return result;
	}

	void RunCheatOps(const std::vector<CheatOp>& ops, CheatMemory& memory)
	{
		// The blocks open now, and whether the steps in each run.
		enum class Block : uint8_t { Test, Skipped, Unconditional };
		struct OpenBlock
		{
			Block kind = Block::Test;
			bool passed = false;
			bool inElse = false;
			bool Runs() const { return kind == Block::Unconditional || (kind == Block::Test && passed != inElse); }
		};
		std::vector<OpenBlock> blocks;
		uint32_t skip = 0;

		for (const CheatOp& op : ops)
		{
			// The ends of blocks aren't steps, so a test never skips them
			if (op.kind == CheatOp::Kind::Else)
			{
				if (!blocks.empty()) blocks.back().inElse = !blocks.back().inElse;
				continue;
			}
			if (op.kind == CheatOp::Kind::EndIf)
			{
				if (!blocks.empty()) blocks.pop_back();
				continue;
			}

			if (skip > 0)
			{
				--skip;
				// A block whose test was skipped runs all of its steps
				if (op.kind == CheatOp::Kind::BlockIf) blocks.push_back({ Block::Unconditional });
				continue;
			}

			if (!std::ranges::all_of(blocks, [](const OpenBlock& block) { return block.Runs(); }))
			{
				if (op.kind == CheatOp::Kind::BlockIf) blocks.push_back({ Block::Skipped });
				continue;
			}

			switch (op.kind)
			{
				case CheatOp::Kind::Write:
				{
					uint32_t address = op.address;
					uint32_t value = op.value;
					const uint32_t count = std::min(op.count, MaxWrites);
					for (uint32_t i = 0; i < count; ++i)
					{
						memory.Write(address, op.width, value & WidthMask(op.width));
						address += op.addressStep;
						value += op.valueStep;
					}
					break;
				}
				case CheatOp::Kind::WritePointer:
					if (const auto pointer = memory.Read(op.address, 4))
					{
						memory.Write(*pointer + op.offset, op.width, op.value);
					}
					break;
				case CheatOp::Kind::Add:
					if (const auto value = memory.Read(op.address, op.width))
					{
						memory.Write(op.address, op.width, (*value + op.value) & WidthMask(op.width));
					}
					break;
				case CheatOp::Kind::If:
					if (!Test(op, memory)) skip = op.count;
					break;
				case CheatOp::Kind::BlockIf:
					blocks.push_back({ Block::Test, Test(op, memory) });
					break;
				default:
					break;
			}
		}
	}

	CheatEngine::CheatEngine(const CheatEngine& other)
	{
		*this = other;
	}

	CheatEngine& CheatEngine::operator=(const CheatEngine& other)
	{
		if (this == &other) return *this;
		std::scoped_lock lock(m_Mutex, other.m_Mutex);
		m_Cheats = other.m_Cheats;
		m_Programs = other.m_Programs;
		m_AppliedPatches = other.m_AppliedPatches;
		m_WantedPatches = other.m_WantedPatches;
		m_PatchesChanged = other.m_PatchesChanged;
		return *this;
	}

	std::vector<Cheat> CheatEngine::GetCheats() const
	{
		std::lock_guard lock(m_Mutex);
		return m_Cheats;
	}

	void CheatEngine::SetCheats(std::vector<Cheat> cheats)
	{
		std::lock_guard lock(m_Mutex);
		m_Cheats = std::move(cheats);
		Compile();
	}

	void CheatEngine::AddCheat(Cheat cheat)
	{
		std::lock_guard lock(m_Mutex);
		m_Cheats.push_back(std::move(cheat));
		Compile();
	}

	bool CheatEngine::UpdateCheat(size_t index, std::string name, std::vector<std::string> codes)
	{
		std::lock_guard lock(m_Mutex);
		if (index >= m_Cheats.size()) return false;
		m_Cheats[index].name = std::move(name);
		m_Cheats[index].codes = std::move(codes);
		Compile();
		return true;
	}

	bool CheatEngine::RemoveCheat(size_t index)
	{
		std::lock_guard lock(m_Mutex);
		if (index >= m_Cheats.size()) return false;
		m_Cheats.erase(m_Cheats.begin() + static_cast<std::ptrdiff_t>(index));
		Compile();
		return true;
	}

	bool CheatEngine::SetCheatEnabled(size_t index, bool enabled)
	{
		std::lock_guard lock(m_Mutex);
		if (index >= m_Cheats.size()) return false;
		m_Cheats[index].enabled = enabled;
		Compile();
		return true;
	}

	CheatSeeds CheatEngine::SeedsBefore(size_t index) const
	{
		std::lock_guard lock(m_Mutex);
		CheatSeeds seeds;
		for (size_t i = 0; i < index && i < m_Cheats.size(); ++i)
		{
			std::string text;
			for (const std::string& code : m_Cheats[i].codes) text += code + "\n";
			ValidateCheatCodes(text, seeds);
		}
		return seeds;
	}

	void CheatEngine::Compile()
	{
		// Every cheat decodes, on or off, as a DEADFACE code in one changes
		// the keys for the ones after it.
		CheatSeeds seeds;
		m_Programs.clear();
		std::vector<CheatRomPatch> wanted;
		for (const Cheat& cheat : m_Cheats)
		{
			std::string text;
			for (const std::string& code : cheat.codes) text += code + "\n";
			CheatValidation validation = ValidateCheatCodes(text, seeds);
			m_Programs.push_back(std::move(validation.program));
			if (cheat.enabled && validation.valid)
			{
				wanted.insert(wanted.end(), m_Programs.back().romPatches.begin(), m_Programs.back().romPatches.end());
			}
			else
			{
				m_Programs.back() = {};
			}
		}

		if (wanted != m_WantedPatches)
		{
			m_WantedPatches = std::move(wanted);
			m_PatchesChanged = true;
		}
	}

	void CheatEngine::Apply(CheatMemory& memory)
	{
		std::lock_guard lock(m_Mutex);
		if (m_PatchesChanged)
		{
			// Newest first, so a halfword patched twice gets its own value back
			for (auto it = m_AppliedPatches.rbegin(); it != m_AppliedPatches.rend(); ++it)
			{
				memory.PatchRom(it->address, it->original);
			}
			m_AppliedPatches.clear();
			for (const CheatRomPatch& patch : m_WantedPatches)
			{
				if (const auto original = memory.PatchRom(patch.address, patch.value))
				{
					m_AppliedPatches.push_back({ patch.address, *original });
				}
			}
			m_PatchesChanged = false;
		}

		for (const CheatProgram& program : m_Programs)
		{
			RunCheatOps(program.ops, memory);
		}
	}

	void CheatEngine::ForgetRomPatches()
	{
		std::lock_guard lock(m_Mutex);
		m_AppliedPatches.clear();
		m_PatchesChanged = !m_WantedPatches.empty();
	}
}
