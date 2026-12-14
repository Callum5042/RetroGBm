#include "GbaCore/Ppu.h"

#include <algorithm>

namespace Gba
{
	void Ppu::Reset()
	{
		Control = GreenSwap = StatusControl = m_Line = 0;
		BackgroundControl.fill(0);
		HorizontalOffset.fill(0);
		VerticalOffset.fill(0);
		Affine.fill(0);
		WindowBounds.fill(0);
		WindowInside = WindowOutside = Mosaic = BlendControl = BlendAlpha = BlendBrightness = 0;
		m_Cycles = 0;
		m_FrameNumber = 0;
		Palette.fill(0);
		std::fill(Vram.begin(), Vram.end(), 0);
		Oam.fill(0);
		std::fill(m_Display.pixels.begin(), m_Display.pixels.end(), 0xFFFFFFFF);
	}

	uint16_t Ppu::Status() const
	{
		// VBlank clears one line before the next visible frame.
		const bool vblank = m_Line >= Display::Height && m_Line < LinesPerFrame - 1;
		const bool match = m_Line == (StatusControl >> 8);
		return StatusControl | (vblank ? 1 : 0) | (m_Cycles >= HBlankStart ? 2 : 0) | (match ? 4 : 0);
	}

	Ppu::Events Ppu::Tick(unsigned cycles)
	{
		Events events;
		while (cycles)
		{
			// Stop at HBlank and at the end of the line.
			const unsigned boundary = m_Cycles < HBlankStart ? HBlankStart : CyclesPerLine;
			const unsigned step = std::min(cycles, boundary - m_Cycles);
			m_Cycles += step;
			cycles -= step;
			if (m_Cycles == HBlankStart)
			{
				// The line is drawn by HBlank, so HBlank DMA and IRQs change the next one.
				if (m_Line < Display::Height)
				{
					DrawLine();
					events.hblank = true;
				}
				// The HBlank IRQ comes in VBlank lines too.
				if (StatusControl & 0x10) events.interrupts |= HBlankInterrupt;
			}
			else if (m_Cycles == CyclesPerLine)
			{
				m_Cycles = 0;
				if (++m_Line == LinesPerFrame) m_Line = 0;
				if (m_Line == Display::Height)
				{
					++m_FrameNumber;
					events.vblank = true;
					if (StatusControl & 8) events.interrupts |= VBlankInterrupt;
				}
				if (m_Line == (StatusControl >> 8) && (StatusControl & 0x20)) events.interrupts |= VCountInterrupt;
			}
		}
		return events;
	}

	static uint32_t Expand(uint32_t component)
	{
		component &= 31;
		return (component << 3) | (component >> 2);
	}

	static uint32_t ToRgba(uint16_t colour)
	{
		return 0xFF000000u | Expand(colour) | (Expand(colour >> 5) << 8) | (Expand(colour >> 10) << 16);
	}

	void Ppu::DrawLine()
	{
		const unsigned row = m_Line * Display::Width;
		auto* output = m_Display.pixels.data() + row;
		if (Control & 0x80)
		{
			// Forced blank shows white.
			std::fill_n(output, Display::Width, 0xFFFFFFFFu);
			return;
		}

		// Palette entry 0 is the backdrop wherever no background draws.
		std::array<uint16_t, Display::Width> line;
		line.fill(Palette[0]);
		const unsigned mode = Control & 7;
		if (mode == 0)
		{
			// Draw back to front: priority 3 first, and within a priority the
			// higher numbered background first.
			for (int priority = 3; priority >= 0; --priority)
			{
				for (int background = 3; background >= 0; --background)
				{
					const bool enabled = (Control & (0x100 << background)) != 0;
					if (enabled && (BackgroundControl[background] & 3) == priority)
					{
						DrawTextBackground(background, line);
					}
				}
			}
		}
		else if (mode == 4 && (Control & 0x400))
		{
			// BG2, identity transform. Each page holds 240 x 160 palette indices.
			const unsigned page = (Control & 0x10) ? 0xA000 : 0;
			for (int x = 0; x < Display::Width; ++x)
			{
				line[x] = Palette[Vram[page + row + x]];
			}
		}

		std::ranges::transform(line, output, ToRgba);
	}

	void Ppu::DrawTextBackground(int background, std::array<uint16_t, Display::Width>& line) const
	{
		const uint16_t control = BackgroundControl[background];
		const uint32_t tileBase = ((control >> 2) & 3) * 0x4000;
		const bool eightBit = (control & 0x80) != 0;
		const uint32_t mapBase = ((control >> 8) & 0x1F) * 0x800;
		const unsigned width = (control & 0x4000) ? 512 : 256;
		const unsigned height = (control & 0x8000) ? 512 : 256;
		const unsigned y = (m_Line + VerticalOffset[background]) & (height - 1);

		for (unsigned x = 0; x < Display::Width; ++x)
		{
			const unsigned mapX = (x + HorizontalOffset[background]) & (width - 1);

			// The map is made of 32 x 32 tile screens of 2 KB each, left to
			// right and then top to bottom.
			const unsigned screen = mapX / 256 + (y / 256) * (width / 256);
			const uint32_t entryAddress = mapBase + screen * 0x800 + ((y % 256) / 8) * 64 + ((mapX % 256) / 8) * 2;
			const uint16_t entry = static_cast<uint16_t>(Vram[entryAddress] | (Vram[entryAddress + 1] << 8));

			const unsigned tile = entry & 0x3FF;
			const unsigned tileX = (entry & 0x400) ? 7 - (mapX & 7) : mapX & 7;
			const unsigned tileY = (entry & 0x800) ? 7 - (y & 7) : y & 7;

			// Background tiles cannot reach into OBJ VRAM.
			unsigned index;
			if (eightBit)
			{
				const uint32_t address = tileBase + tile * 64 + tileY * 8 + tileX;
				if (address >= 0x10000) continue;
				index = Vram[address];
			}
			else
			{
				const uint32_t address = tileBase + tile * 32 + tileY * 4 + tileX / 2;
				if (address >= 0x10000) continue;
				index = (Vram[address] >> ((tileX & 1) * 4)) & 15;
				if (index) index |= (entry >> 12) << 4;
			}
			if (index) line[x] = Palette[index];
		}
	}
}
