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
		Layer line;
		line.colours.fill(Palette[0]);
		line.priorities.fill(Layer::None);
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
			const uint8_t priority = BackgroundControl[2] & 3;
			for (int x = 0; x < Display::Width; ++x)
			{
				// Index 0 is transparent and shows the backdrop, which is the same colour.
				const uint8_t index = Vram[page + row + x];
				line.colours[x] = Palette[index];
				if (index) line.priorities[x] = priority;
			}
		}

		if (Control & 0x1000)
		{
			// A sprite is in front of backgrounds with the same or a higher
			// priority value.
			Layer sprites;
			sprites.priorities.fill(Layer::None);
			DrawSprites(sprites);
			for (int x = 0; x < Display::Width; ++x)
			{
				if (sprites.priorities[x] != Layer::None && sprites.priorities[x] <= line.priorities[x])
				{
					line.colours[x] = sprites.colours[x];
				}
			}
		}

		std::ranges::transform(line.colours, output, ToRgba);
	}

	void Ppu::DrawSprites(Layer& sprites) const
	{
		// Width and height in pixels by shape (square, wide, tall) and size.
		static constexpr unsigned Sizes[3][4][2] =
		{
			{ { 8, 8 }, { 16, 16 }, { 32, 32 }, { 64, 64 } },
			{ { 16, 8 }, { 32, 8 }, { 32, 16 }, { 64, 32 } },
			{ { 8, 16 }, { 8, 32 }, { 16, 32 }, { 32, 64 } },
		};
		const bool oneDimensional = (Control & 0x40) != 0;
		// In the bitmap modes the first 512 OBJ tiles hold BG data and are not drawn.
		const uint32_t firstTileAddress = ObjectVramOffset();

		for (unsigned i = 0; i < 128; ++i)
		{
			const uint8_t* entry = Oam.data() + i * 8;
			const uint16_t attribute0 = static_cast<uint16_t>(entry[0] | (entry[1] << 8));
			const uint16_t attribute1 = static_cast<uint16_t>(entry[2] | (entry[3] << 8));
			const uint16_t attribute2 = static_cast<uint16_t>(entry[4] | (entry[5] << 8));

			// Affine sprites are not drawn yet. On a regular sprite bit 9 hides it.
			if (attribute0 & 0x300) continue;
			// OBJ window sprites shape the window rather than draw.
			if (((attribute0 >> 10) & 3) == 2) continue;
			const unsigned shape = attribute0 >> 14;
			if (shape == 3) continue;
			const unsigned width = Sizes[shape][attribute1 >> 14][0];
			const unsigned height = Sizes[shape][attribute1 >> 14][1];

			// Y wraps at 256, so a sprite near the bottom shows at the top.
			const unsigned spriteY = (m_Line - (attribute0 & 0xFF)) & 0xFF;
			if (spriteY >= height) continue;
			const unsigned tileY = (attribute1 & 0x2000) ? height - 1 - spriteY : spriteY;

			const bool eightBit = (attribute0 & 0x2000) != 0;
			const unsigned tileStep = eightBit ? 2 : 1;
			unsigned firstTile = attribute2 & 0x3FF;
			// 2D mapping ignores bit 0 of an 8bpp sprite's tile number.
			if (eightBit && !oneDimensional) firstTile &= ~1u;
			// Tiles are counted in 32 byte units. 2D mapping lays them out
			// 32 to a row, 1D mapping one sprite row after another.
			const unsigned rowStep = oneDimensional ? (width / 8) * tileStep : 32;
			const uint8_t priority = (attribute2 >> 10) & 3;
			const unsigned bank = attribute2 >> 12;

			for (unsigned spriteX = 0; spriteX < width; ++spriteX)
			{
				// X wraps at 512.
				const unsigned x = ((attribute1 & 0x1FF) + spriteX) & 0x1FF;
				if (x >= Display::Width || priority >= sprites.priorities[x]) continue;
				const unsigned tileX = (attribute1 & 0x1000) ? width - 1 - spriteX : spriteX;

				const unsigned tile = firstTile + (tileY / 8) * rowStep + (tileX / 8) * tileStep;
				const unsigned inTile = eightBit ? (tileY & 7) * 8 + (tileX & 7) : (tileY & 7) * 4 + (tileX & 7) / 2;
				// Tile numbers wrap within the 32 KB of OBJ VRAM.
				const uint32_t address = 0x10000 + ((tile * 32 + inTile) & 0x7FFF);
				if (address < firstTileAddress) continue;

				unsigned index = eightBit ? Vram[address] : (Vram[address] >> ((tileX & 1) * 4)) & 15;
				if (!index) continue;
				if (!eightBit) index |= bank << 4;
				sprites.colours[x] = Palette[256 + index];
				sprites.priorities[x] = priority;
			}
		}
	}

	void Ppu::DrawTextBackground(int background, Layer& line) const
	{
		const uint8_t priority = BackgroundControl[background] & 3;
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
			if (index)
			{
				line.colours[x] = Palette[index];
				line.priorities[x] = priority;
			}
		}
	}
}
