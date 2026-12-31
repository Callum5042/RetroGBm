#include "RetroGBm/Pch.h"
#include "RetroGBm/Display.h"
#include "RetroGBm/Ppu.h"
#include "RetroGBm/Sgb.h"
#include "RetroGBm/Cartridge/BaseCartridge.h"
#include "RetroGBm/VideoState.h"
#include "RetroGBm/CompatibilityPalettes.h"

Display::Display(IDisplayOutput* output) : Display(nullptr, output)
{}

Display::Display(BaseCartridge* cartridge, IDisplayOutput* output) : m_Cartridge(cartridge), m_Colour(cartridge && !cartridge->IsColourModeDMG()), m_Output(output)
{
	Init();
}

void Display::Init(bool bootRom, bool cgbHardware)
{
	// At reset a CGB exposes its colour registers even for a DMG cartridge.
	m_CgbHardware = cgbHardware;
	m_Colour = cgbHardware && (bootRom || (m_Cartridge && !m_Cartridge->IsColourModeDMG()));
	m_Registers = {};
	m_Registers[0] = bootRom ? 0 : 0x91;
	m_Registers[1] = 0x80;
	m_Registers[6] = cgbHardware ? 0 : 0xFF;
	m_Registers[7] = 0xFC;
	m_Registers[8] = m_Registers[9] = 0xFF;

	m_Background.fill(0xFF);
	m_Objects.fill(0xFF);

	if (!m_Colour)
	{
		InitCompatibilityPalettes();
	}

	m_BgIndex = !bootRom && cgbHardware && !m_Colour ? 0x88 : 0;
	m_ObjIndex = !bootRom && cgbHardware && !m_Colour ? 0x90 : 0;
	m_Priority = 0;

	m_Front.fill(0xFFFFFFFF);
	m_Back.fill(0xFFFFFFFF);
	m_Shades.fill(0);
}

uint8_t Display::Read(uint16_t address) const
{
	if (address >= 0xFF40 && address <= 0xFF4B)
	{
		return m_Registers[address - 0xFF40];
	}

	if (!m_CgbHardware || (!m_Colour && address != 0xFF68 && address != 0xFF6A))
	{
		return 0xFF;
	}

	switch (address)
	{
		case 0xFF68:
			return m_BgIndex | 0x40;
		case 0xFF6A:
			return m_ObjIndex | 0x40;
		case 0xFF69:
			return GetLcdMode() == LcdMode::PixelTransfer && IsLcdEnabled() ? 0xFF : m_Background[m_BgIndex & 63];
		case 0xFF6B:
			return GetLcdMode() == LcdMode::PixelTransfer && IsLcdEnabled() ? 0xFF : m_Objects[m_ObjIndex & 63];
		case 0xFF6C:
			return GetObjectPriorityMode();
		default:
			return 0xFF;
	}
}

void Display::Write(uint16_t address, uint8_t value)
{
	if (address >= 0xFF40 && address <= 0xFF4B)
	{
		bool enabled = IsLcdEnabled();
		if (address == 0xFF44)
		{
			return;
		}

		if (address == 0xFF41)
		{
			value = uint8_t(0x80 | (value & 0x78) | (m_Registers[1] & 7));
		}

		uint8_t previous = m_Registers[address - 0xFF40];
		m_Registers[address - 0xFF40] = value;

		if (m_Ppu)
		{
			if (address == 0xFF40) m_Ppu->LcdcWritten(previous, value);
			if (address == 0xFF40 && enabled != IsLcdEnabled()) m_Ppu->LcdEnableChanged();
			if (address == 0xFF41 || address == 0xFF45) m_Ppu->UpdateStat();
		}

		return;
	}

	if (!m_Colour)
	{
		return;
	}

	switch (address)
	{
		case 0xFF68:
			m_BgIndex = value & 0xBF;
			break;
		case 0xFF6A:
			m_ObjIndex = value & 0xBF;
			break;
		case 0xFF69:
		case 0xFF6B:
		{
			auto& index = address == 0xFF69 ? m_BgIndex : m_ObjIndex;
			auto& ram = address == 0xFF69 ? m_Background : m_Objects;
			if (!IsLcdEnabled() || GetLcdMode() != LcdMode::PixelTransfer)
			{
				ram[index & 63] = value;
			}

			if (index & 0x80)
			{
				index = uint8_t(0x80 | ((index + 1) & 63));
			}

			break;
		}
		case 0xFF6C:
			SetObjectPriorityMode(value);
			break;
		default:
			break;
	}
}

void Display::SetStatus(LcdMode mode, uint8_t ly, bool compare, bool suppressCoincidence)
{
	m_Registers[4] = ly;
	uint8_t coincidence = compare ? (ly == m_Registers[5] ? 4 : 0) : m_Registers[1] & 4;
	if (suppressCoincidence)
	{
		coincidence = 0;
	}

	m_Registers[1] = uint8_t((m_Registers[1] & 0xF8) | static_cast<uint8_t>(mode) | coincidence);
}

uint32_t Display::Colour(const std::array<uint8_t, 64>& ram, uint8_t palette, uint8_t index) const
{
	size_t offset = (palette & 7) * 8 + (index & 3) * 2;
	uint16_t rgb = ram[offset] | (uint16_t(ram[offset + 1]) << 8);
	auto expand = [](uint32_t channel) { return (channel << 3) | (channel >> 2); };
	return 0xFF000000 | expand(rgb & 31) | (expand((rgb >> 5) & 31) << 8) | (expand((rgb >> 10) & 31) << 16);
}

uint32_t Display::GetColourFromBackgroundPalette(uint8_t palette, uint8_t index) const
{
	if (m_Colour)
	{
		return Colour(m_Background, palette, index);
	}

	if (m_CgbHardware && m_DmgColourisation)
	{
		return Colour(m_Background, 0, (m_Registers[7] >> ((index & 3) * 2)) & 3);
	}

	uint32_t shade = 255 - 85 * ((m_Registers[7] >> ((index & 3) * 2)) & 3);
	return 0xFF000000 | shade * 0x010101;
}

uint32_t Display::GetColourFromObjectPalette(uint8_t palette, uint8_t index) const
{
	if (m_Colour)
	{
		return Colour(m_Objects, palette, index);
	}

	if (m_CgbHardware && m_DmgColourisation)
	{
		return Colour(m_Objects, palette & 1, (m_Registers[8 + (palette & 1)] >> ((index & 3) * 2)) & 3);
	}

	uint32_t shade = 255 - 85 * ((m_Registers[8 + (palette & 1)] >> ((index & 3) * 2)) & 3);
	return 0xFF000000 | shade * 0x010101;
}

void Display::SetVideoBufferPixel(int x, int y, uint32_t value, uint8_t shade)
{
	if (x >= 0 && x < ScreenResolutionX && y >= 0 && y < ScreenResolutionY)
	{
		m_Back[y * ScreenResolutionX + x] = value;
		m_Shades[y * ScreenResolutionX + x] = shade;
	}
}

void Display::UpdateDisplay()
{
	if (m_Sgb && !m_Colour)
	{
		m_Sgb->EndFrame(m_Shades);
	}

	Present();
}

void Display::Blank()
{
	m_Back.fill(0xFFFFFFFF);
	m_Shades.fill(0);
	Present();
}

void Display::Present()
{
	if (m_Sgb && !m_Colour)
	{
		// The SGB colours the whole frame from its shades, so palette changes apply to the next frame shown
		switch (m_Sgb->GetMask())
		{
			case SgbMask::Freeze:
				break;
			case SgbMask::Black:
				m_Front.fill(0xFF000000);
				break;
			case SgbMask::Colour0:
				m_Front.fill(m_Sgb->GetColour(0, 0, 0));
				break;
			default:
				for (int y = 0; y < ScreenResolutionY; ++y)
				{
					for (int x = 0; x < ScreenResolutionX; ++x)
					{
						int i = y * ScreenResolutionX + x;
						m_Front[i] = m_Sgb->GetColour(x, y, m_Shades[i]);
					}
				}
				break;
		}
	}
	else
	{
		std::copy(m_Back.begin(), m_Back.end(), m_Front.begin());
	}

	Output();
}

void Display::Redraw()
{
	Output();
}

void Display::Output()
{
	if (ShowsSgbBorder())
	{
		// The border is drawn over the game, which shows through where the border is transparent.
		// Outside the game, the backdrop shows through.
		const std::vector<uint32_t>& border = m_Sgb->GetBorder();
		uint32_t backdrop = m_Sgb->GetBackdropColour();
		for (int y = 0; y < BorderResolutionY; ++y)
		{
			int game_y = y - Sgb::BorderGameY;
			for (int x = 0; x < BorderResolutionX; ++x)
			{
				int i = y * BorderResolutionX + x;
				int game_x = x - Sgb::BorderGameX;
				if (border[i] != 0)
				{
					m_Screen[i] = border[i];
				}
				else if (game_x >= 0 && game_x < ScreenResolutionX && game_y >= 0 && game_y < ScreenResolutionY)
				{
					m_Screen[i] = m_Front[game_y * ScreenResolutionX + game_x];
				}
				else
				{
					m_Screen[i] = backdrop;
				}
			}
		}
	}

	if (m_Output)
	{
		m_Output->Draw(const_cast<void*>(GetScreenBuffer()), GetScreenWidth(), GetScreenHeight());
	}
}

void Display::SaveState(std::ostream& file)
{
	VideoState::Write(file, m_DmgColourisation);
	for (auto value : m_Registers) VideoState::Write(file, value);
	for (auto value : m_Background) VideoState::Write(file, value);
	for (auto value : m_Objects) VideoState::Write(file, value);
	VideoState::Write(file, m_BgIndex); VideoState::Write(file, m_ObjIndex); VideoState::Write(file, m_Priority);
	for (auto value : m_Front) VideoState::Write(file, value);
	for (auto value : m_Back) VideoState::Write(file, value);
}

void Display::LoadState(std::istream& file)
{
	VideoState::Read(file, m_DmgColourisation);
	for (auto& value : m_Registers) VideoState::Read(file, value);
	for (auto& value : m_Background) VideoState::Read(file, value);
	for (auto& value : m_Objects) VideoState::Read(file, value);
	VideoState::Read(file, m_BgIndex); VideoState::Read(file, m_ObjIndex); VideoState::Read(file, m_Priority);
	for (auto& value : m_Front) VideoState::Read(file, value);
	for (auto& value : m_Back) VideoState::Read(file, value);
	Output();
}

void Display::FinishBoot()
{
	// A frontend display option, not firmware data: retain the emulator's
	// pre-existing per-title colourisation for users who enable it.
	if (m_CgbHardware && !m_Colour) InitCompatibilityPalettes();
}

void Display::InitCompatibilityPalettes()
{
	using namespace CompatibilityPalettes;
	uint8_t combination = 0;

	if (m_Cartridge)
	{
		const auto& rom = m_Cartridge->GetCartridgeData().data;
		if (rom.size() >= 0x150 && (rom[0x14B] == 1 || (rom[0x14B] == 0x33 && rom[0x144] == '0' && rom[0x145] == '1')))
		{
			uint8_t checksum = 0;
			for (int i = 0x134; i <= 0x143; ++i) 
			{ 
				checksum += rom[i]; 
			}

			for (size_t i = 0; i < sizeof(Checksums); ++i)
			{
				if (Checksums[i] == checksum && (i < 65 || FourthLetters[i - 65] == rom[0x137]))
				{
					combination = CombinationsByTitle[i];
					break;
				}
			}
		}
	}

	for (int palette = 0; palette < 3; ++palette)
	{
		auto& ram = palette == 2 ? m_Background : m_Objects;
		int base = palette == 1 ? 8 : 0;
		for (int colour = 0; colour < 4; ++colour)
		{
			uint16_t rgb = Colours[Combinations[combination][palette] + colour];
			ram[base + colour * 2] = uint8_t(rgb);
			ram[base + colour * 2 + 1] = uint8_t(rgb >> 8);
		}
	}
}
