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
		Affine = AffineReset;
		m_ReferenceX.fill(0);
		m_ReferenceY.fill(0);
		ShowEnabledBackgrounds();
		m_Sprites = EmptySprites();
		m_ObjectWindow.fill(0);
		m_SemiTransparent.fill(0);
		m_WindowOnLine = {};
		WindowBounds.fill(0);
		WindowInside = WindowOutside = Mosaic = BlendControl = BlendAlpha = BlendBrightness = 0;
		m_Cycles = 0;
		m_FrameNumber = 0;
		Palette.fill(0);
		std::fill(Vram.begin(), Vram.end(), 0);
		Oam.fill(0);
		std::fill(m_Display.pixels.begin(), m_Display.pixels.end(), 0xFFFFFFFF);
	}

	void Ppu::WriteControl(uint16_t value)
	{
		const uint16_t before = Control;
		std::array<bool, 4> wasShown;
		for (int background = 0; background < 4; ++background) wasShown[background] = BackgroundShown(background);
		Control = value;
		// Only writes during visible lines wait. Before line 0 is drawn the
		// change counts from the start of the frame.
		const bool visible = m_Line < Display::Height && !(m_Line == 0 && m_Cycles < HBlankStart);
		const bool beforeDrawing = m_Cycles < HBlankStart;
		for (int background = 0; background < 4; ++background)
		{
			const uint16_t bit = 0x100 << background;
			if ((before & bit) && !(value & bit))
			{
				m_BackgroundHiddenAt[background] = visible && wasShown[background] ? m_Line : NoLine;
				m_BackgroundEarlyLine[background] = NoLine;
			}
			else if (!(before & bit) && (value & bit))
			{
				if (!visible)
				{
					m_BackgroundShownFrom[background] = 0;
					continue;
				}
				m_BackgroundShownFrom[background] = m_Line + 3;
				const uint16_t hiddenAt = m_BackgroundHiddenAt[background];
				if (beforeDrawing && hiddenAt != NoLine && m_Line - hiddenAt <= 2)
				{
					m_BackgroundEarlyLine[background] = m_Line;
				}
			}
		}
	}

	bool Ppu::BackgroundShown(int background) const
	{
		if (!(Control & (0x100 << background))) return false;
		return m_Line >= m_BackgroundShownFrom[background] || m_Line == m_BackgroundEarlyLine[background];
	}

	void Ppu::ShowEnabledBackgrounds()
	{
		m_BackgroundShownFrom.fill(0);
		m_BackgroundHiddenAt.fill(NoLine);
		m_BackgroundEarlyLine.fill(NoLine);
	}

	void Ppu::WriteAffine(unsigned index, uint16_t value)
	{
		Affine[index] = value;
		// X_L, X_H, Y_L and Y_H are the last four halfwords of each group.
		if (index % 8 >= 4) ReloadReferencePoint(index / 8);
	}

	void Ppu::ReloadReferencePoints()
	{
		ReloadReferencePoint(0);
		ReloadReferencePoint(1);
	}

	void Ppu::ReloadReferencePoint(unsigned affineBackground)
	{
		// 28 bits, signed: 19 integer bits and 8 fraction bits.
		const auto point = [this](unsigned index)
		{
			const uint32_t raw = Affine[index] | (static_cast<uint32_t>(Affine[index + 1]) << 16);
			return static_cast<int32_t>(raw << 4) >> 4;
		};
		const unsigned group = affineBackground * 8;
		m_ReferenceX[affineBackground] = point(group + 4);
		m_ReferenceY[affineBackground] = point(group + 6);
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
					// Each line moves the reference points by PB and PD.
					for (unsigned i = 0; i < 2; ++i)
					{
						m_ReferenceX[i] += static_cast<int16_t>(Affine[i * 8 + 1]);
						m_ReferenceY[i] += static_cast<int16_t>(Affine[i * 8 + 3]);
					}
				}
				// The next line's sprites are worked out while this one is
				// drawn, so line 0's while the last VBlank line is.
				const unsigned next = (m_Line + 1) % LinesPerFrame;
				if (next < Display::Height) DrawSprites(next);
				// The HBlank IRQ comes in VBlank lines too.
				if (StatusControl & 0x10) events.interrupts |= HBlankInterrupt;
			}
			else if (m_Cycles == CyclesPerLine)
			{
				m_Cycles = 0;
				if (++m_Line == LinesPerFrame) m_Line = 0;
				UpdateWindowLines();
				if (m_Line == Display::Height)
				{
					++m_FrameNumber;
					events.vblank = true;
					// The next frame starts again from the written reference points,
					// with every background that is on shown from its first line.
					ReloadReferencePoints();
					ShowEnabledBackgrounds();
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

		// Each background draws its line on its own, so windows and effects
		// can pick between them pixel by pixel. Mode 0 has four text
		// backgrounds, mode 1 text BG0 and BG1 with affine BG2, mode 2 affine
		// BG2 and BG3, and modes 3 to 5 a bitmap as BG2.
		const unsigned mode = Control & 7;
		std::array<Layer, 4> backgrounds;
		std::array<bool, 4> drawn = {};
		for (int background = 0; background < 4; ++background)
		{
			const bool present = mode == 0 || (mode == 1 && background <= 2) || (mode == 2 && background >= 2)
				|| (mode >= 3 && mode <= 5 && background == 2);
			if (!present || !BackgroundShown(background)) continue;
			Layer& layer = backgrounds[background];
			layer.priorities.fill(Layer::None);
			if (mode >= 3)
			{
				DrawBitmapBackground(layer);
			}
			else if (background >= 2 && mode != 0)
			{
				DrawAffineBackground(background, layer);
			}
			else
			{
				DrawTextBackground(background, layer);
			}
			drawn[background] = true;
		}

		const auto windows = WindowControls();
		const bool objects = (Control & 0x1000) != 0;
		const unsigned effect = (BlendControl >> 6) & 3;
		const unsigned firstTargets = BlendControl & 0x3F;
		const unsigned secondTargets = (BlendControl >> 8) & 0x3F;
		Layer line;
		for (int x = 0; x < Display::Width; ++x)
		{
			// The two front layers the pixel's window shows. Lower priority
			// values are in front; at the same priority a sprite is in front
			// of backgrounds, and a lower numbered background in front of a
			// higher one. Palette entry 0, the backdrop, is behind them all.
			// Each keeps its bit in BLDCNT's targets: BG0-BG3, OBJ, backdrop.
			struct Pixel { unsigned order; uint16_t colour; unsigned target; };
			Pixel top = { BackdropOrder, Palette[0], 0x20 };
			Pixel below = top;
			const auto add = [&](const Pixel& pixel)
			{
				if (pixel.order < top.order)
				{
					below = top;
					top = pixel;
				}
				else if (pixel.order < below.order)
				{
					below = pixel;
				}
			};
			bool semiTransparent = false;
			if (objects && (windows[x] & 0x10) && m_Sprites.priorities[x] != Layer::None)
			{
				add({ m_Sprites.priorities[x] * 8u, Palette[m_Sprites.colours[x]], 0x10 });
				semiTransparent = m_SemiTransparent[x] != 0;
			}
			for (int background = 0; background < 4; ++background)
			{
				if (!drawn[background] || !(windows[x] & (1 << background))) continue;
				const uint8_t priority = backgrounds[background].priorities[x];
				if (priority == Layer::None) continue;
				add({ priority * 8u + 1 + background, backgrounds[background].colours[x], 1u << background });
			}
			// A semi-transparent sprite is only blended if it is the top layer.
			semiTransparent = semiTransparent && top.target == 0x10;

			// Colour special effects. A semi-transparent sprite is alpha
			// blended with a second target behind it whatever BLDCNT's effect
			// is, even where the window turns effects off; otherwise the
			// effect applies to a first target in front, where the pixel's
			// window allows it.
			uint16_t colour = top.colour;
			const bool secondTarget = (below.target & secondTargets) != 0;
			if (semiTransparent && secondTarget)
			{
				colour = BlendAlphaColours(top.colour, below.colour);
			}
			else if (windows[x] & 0x20)
			{
				const bool firstTarget = (top.target & firstTargets) != 0;
				if (effect == 1 && firstTarget && secondTarget)
				{
					colour = BlendAlphaColours(top.colour, below.colour);
				}
				else if (effect == 2 && firstTarget)
				{
					colour = Brighten(top.colour);
				}
				else if (effect == 3 && firstTarget)
				{
					colour = Darken(top.colour);
				}
			}
			line.colours[x] = colour;
		}

		std::ranges::transform(line.colours, output, ToRgba);
	}

	// Applies a channel function to each 5-bit channel of a colour.
	template <typename Function>
	static uint16_t EachChannel(uint16_t colour, Function function)
	{
		uint16_t result = 0;
		for (unsigned shift = 0; shift < 15; shift += 5)
		{
			result |= static_cast<uint16_t>(function((colour >> shift) & 31, shift) << shift);
		}
		return result;
	}

	uint16_t Ppu::BlendAlphaColours(uint16_t top, uint16_t below) const
	{
		// EVA and EVB are sixteenths, and act as 16 above that. The sum
		// clips at full brightness.
		const unsigned eva = std::min<unsigned>(BlendAlpha & 31, 16);
		const unsigned evb = std::min<unsigned>((BlendAlpha >> 8) & 31, 16);
		return EachChannel(top, [&](unsigned a, unsigned shift)
		{
			const unsigned b = (below >> shift) & 31;
			return std::min(31u, (a * eva + b * evb) >> 4);
		});
	}

	uint16_t Ppu::Brighten(uint16_t colour) const
	{
		const unsigned evy = std::min<unsigned>(BlendBrightness & 31, 16);
		return EachChannel(colour, [&](unsigned c, unsigned) { return c + (((31 - c) * evy) >> 4); });
	}

	uint16_t Ppu::Darken(uint16_t colour) const
	{
		const unsigned evy = std::min<unsigned>(BlendBrightness & 31, 16);
		return EachChannel(colour, [&](unsigned c, unsigned) { return c - ((c * evy) >> 4); });
	}

	void Ppu::UpdateWindowLines()
	{
		// A window turns on at the line of its top edge and off at the line
		// of its bottom edge, rather than covering the lines between them.
		// So with the top below the bottom it wraps round the frame, and a
		// bottom of 228 or more never turns it off. On a line that is both,
		// it turns on.
		for (int window = 0; window < 2; ++window)
		{
			const uint16_t bounds = WindowBounds[2 + window];
			if (m_Line == (bounds & 0xFF)) m_WindowOnLine[window] = false;
			if (m_Line == (bounds >> 8)) m_WindowOnLine[window] = true;
		}
	}

	bool Ppu::InsideWindow(unsigned start, unsigned end, unsigned value)
	{
		// A start after the end wraps round: the window runs to the edge and
		// on from the other. Edges past the screen are compared as written, so
		// equal ones are an empty window: Pokemon Emerald parks WIN1 at 255-255.
		if (start <= end) return value >= start && value < end;
		return value >= start || value < end;
	}

	std::array<uint8_t, Display::Width> Ppu::WindowControls() const
	{
		std::array<uint8_t, Display::Width> controls;
		if (!(Control & 0xE000))
		{
			// With no window on, every layer and effect shows everywhere.
			controls.fill(0x3F);
			return controls;
		}

		// WIN0 is in front of WIN1, which is in front of the OBJ window.
		// WININ holds WIN0's layers and effects bit, then WIN1's; WINOUT
		// those outside every window, then the OBJ window's.
		const bool win0 = (Control & 0x2000) && m_WindowOnLine[0];
		const bool win1 = (Control & 0x4000) && m_WindowOnLine[1];
		const bool objWindow = (Control & 0x8000) && (Control & 0x1000);
		for (unsigned x = 0; x < Display::Width; ++x)
		{
			if (win0 && InsideWindow(WindowBounds[0] >> 8, WindowBounds[0] & 0xFF, x))
			{
				controls[x] = WindowInside & 0x3F;
			}
			else if (win1 && InsideWindow(WindowBounds[1] >> 8, WindowBounds[1] & 0xFF, x))
			{
				controls[x] = (WindowInside >> 8) & 0x3F;
			}
			else if (objWindow && m_ObjectWindow[x])
			{
				controls[x] = (WindowOutside >> 8) & 0x3F;
			}
			else
			{
				controls[x] = WindowOutside & 0x3F;
			}
		}
		return controls;
	}

	Ppu::Layer Ppu::EmptySprites()
	{
		Layer sprites;
		sprites.colours.fill(0);
		sprites.priorities.fill(Layer::None);
		return sprites;
	}

	void Ppu::DrawSprites(unsigned line)
	{
		Layer& sprites = m_Sprites;
		sprites = EmptySprites();
		m_ObjectWindow.fill(0);
		m_SemiTransparent.fill(0);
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

			// Bit 8 makes a sprite affine. Bit 9 then doubles its drawing
			// area, and on a regular sprite it hides it.
			const bool affine = (attribute0 & 0x100) != 0;
			if (!affine && (attribute0 & 0x200)) continue;
			// OBJ window sprites shape the window rather than draw.
			const bool windowSprite = ((attribute0 >> 10) & 3) == 2;
			const bool semiTransparent = ((attribute0 >> 10) & 3) == 1;
			const unsigned shape = attribute0 >> 14;
			if (shape == 3) continue;
			const unsigned width = Sizes[shape][attribute1 >> 14][0];
			const unsigned height = Sizes[shape][attribute1 >> 14][1];
			const unsigned scale = (affine && (attribute0 & 0x200)) ? 2 : 1;
			const unsigned areaWidth = width * scale;
			const unsigned areaHeight = height * scale;

			// Y wraps at 256, so a sprite near the bottom shows at the top.
			const unsigned spriteY = (line - (attribute0 & 0xFF)) & 0xFF;
			if (spriteY >= areaHeight) continue;

			// An affine sprite maps each pixel of its area, measured from the
			// area's centre, through PA-PD (signed 8.8) to a pixel of the
			// sprite, measured from the sprite's centre. Parameter group n is
			// in the unused fourth halfword of OAM entries 4n to 4n + 3.
			int pa = 256, pb = 0, pc = 0, pd = 256;
			if (affine)
			{
				const uint8_t* group = Oam.data() + ((attribute1 >> 9) & 31) * 32 + 6;
				const auto parameter = [&](int n) { return static_cast<int16_t>(group[n * 8] | (group[n * 8 + 1] << 8)); };
				pa = parameter(0);
				pb = parameter(1);
				pc = parameter(2);
				pd = parameter(3);
			}
			const int dy = static_cast<int>(spriteY) - static_cast<int>(areaHeight / 2);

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

			for (unsigned spriteX = 0; spriteX < areaWidth; ++spriteX)
			{
				// X wraps at 512.
				const unsigned x = ((attribute1 & 0x1FF) + spriteX) & 0x1FF;
				if (x >= Display::Width || (!windowSprite && priority >= sprites.priorities[x])) continue;

				unsigned tileX, tileY;
				if (affine)
				{
					// Pixels that map outside the sprite are transparent.
					const int dx = static_cast<int>(spriteX) - static_cast<int>(areaWidth / 2);
					const int u = ((pa * dx + pb * dy) >> 8) + static_cast<int>(width / 2);
					const int v = ((pc * dx + pd * dy) >> 8) + static_cast<int>(height / 2);
					if (u < 0 || v < 0 || u >= static_cast<int>(width) || v >= static_cast<int>(height)) continue;
					tileX = u;
					tileY = v;
				}
				else
				{
					// Regular sprites use attribute 1 bits 12 and 13 as flips.
					tileX = (attribute1 & 0x1000) ? width - 1 - spriteX : spriteX;
					tileY = (attribute1 & 0x2000) ? height - 1 - spriteY : spriteY;
				}

				const unsigned tile = firstTile + (tileY / 8) * rowStep + (tileX / 8) * tileStep;
				const unsigned inTile = eightBit ? (tileY & 7) * 8 + (tileX & 7) : (tileY & 7) * 4 + (tileX & 7) / 2;
				// Tile numbers wrap within the 32 KB of OBJ VRAM.
				const uint32_t address = 0x10000 + ((tile * 32 + inTile) & 0x7FFF);
				if (address < firstTileAddress) continue;

				unsigned index = eightBit ? Vram[address] : (Vram[address] >> ((tileX & 1) * 4)) & 15;
				if (!index) continue;
				if (windowSprite)
				{
					m_ObjectWindow[x] = 1;
					continue;
				}
				if (!eightBit) index |= bank << 4;
				sprites.colours[x] = static_cast<uint16_t>(256 + index);
				sprites.priorities[x] = priority;
				m_SemiTransparent[x] = semiTransparent;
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

	void Ppu::DrawBitmapBackground(Layer& line) const
	{
		// Mode 3 is one page of 240 x 160 BGR555 colours, so it has no page
		// select. Mode 4 has two pages of 240 x 160 palette indices, and
		// mode 5 two pages of 160 x 128 BGR555 colours.
		const unsigned mode = Control & 7;
		const bool direct = mode != 4;
		const int width = mode == 5 ? 160 : Display::Width;
		const int height = mode == 5 ? 128 : Display::Height;
		const uint32_t page = (mode != 3 && (Control & 0x10)) ? 0xA000 : 0;
		const uint8_t priority = BackgroundControl[2] & 3;

		// BG2's transform picks each pixel, as for an affine background.
		const int32_t pa = static_cast<int16_t>(Affine[0]);
		const int32_t pc = static_cast<int16_t>(Affine[2]);
		int32_t pointX = m_ReferenceX[0];
		int32_t pointY = m_ReferenceY[0];

		for (unsigned x = 0; x < Display::Width; ++x, pointX += pa, pointY += pc)
		{
			// Bitmaps never repeat: pixels outside are transparent, whatever
			// BG2CNT bit 13 says.
			const int bitmapX = pointX >> 8;
			const int bitmapY = pointY >> 8;
			if (bitmapX < 0 || bitmapY < 0 || bitmapX >= width || bitmapY >= height) continue;

			if (direct)
			{
				// Every colour is drawn, black included. Bit 15 is unused.
				const uint32_t address = page + (bitmapY * width + bitmapX) * 2;
				line.colours[x] = (Vram[address] | (Vram[address + 1] << 8)) & 0x7FFF;
				line.priorities[x] = priority;
				continue;
			}

			// Index 0 is transparent.
			const uint8_t index = Vram[page + bitmapY * width + bitmapX];
			if (index)
			{
				line.colours[x] = Palette[index];
				line.priorities[x] = priority;
			}
		}
	}

	void Ppu::DrawAffineBackground(int background, Layer& line) const
	{
		const uint16_t control = BackgroundControl[background];
		const uint8_t priority = control & 3;
		const uint32_t tileBase = ((control >> 2) & 3) * 0x4000;
		const uint32_t mapBase = ((control >> 8) & 0x1F) * 0x800;
		// Square maps of 128, 256, 512 or 1024 pixels, one byte per tile.
		const int size = 128 << (control >> 14);
		// Bit 13 repeats the map; without it, pixels outside are transparent.
		const bool wrap = (control & 0x2000) != 0;

		// Each pixel along the line moves the map position by PA and PC.
		const unsigned affineBackground = background - 2;
		const int32_t pa = static_cast<int16_t>(Affine[affineBackground * 8]);
		const int32_t pc = static_cast<int16_t>(Affine[affineBackground * 8 + 2]);
		int32_t pointX = m_ReferenceX[affineBackground];
		int32_t pointY = m_ReferenceY[affineBackground];

		for (unsigned x = 0; x < Display::Width; ++x, pointX += pa, pointY += pc)
		{
			int mapX = pointX >> 8;
			int mapY = pointY >> 8;
			if (wrap)
			{
				mapX &= size - 1;
				mapY &= size - 1;
			}
			else if (mapX < 0 || mapY < 0 || mapX >= size || mapY >= size)
			{
				continue;
			}

			// Neither the map nor the 8bpp tiles can reach into OBJ VRAM.
			const uint32_t entryAddress = mapBase + (mapY / 8) * (size / 8) + mapX / 8;
			if (entryAddress >= 0x10000) continue;
			const uint32_t address = tileBase + Vram[entryAddress] * 64 + (mapY & 7) * 8 + (mapX & 7);
			if (address >= 0x10000) continue;
			const uint8_t index = Vram[address];
			if (index)
			{
				line.colours[x] = Palette[index];
				line.priorities[x] = priority;
			}
		}
	}

	template<class Self, class Archive>
	void Ppu::Serialize(Self& self, Archive& state)
	{
		state(self.Control);
		state(self.GreenSwap);
		state(self.StatusControl);
		state(self.BackgroundControl);
		state(self.HorizontalOffset);
		state(self.VerticalOffset);
		state(self.Affine);
		state(self.WindowBounds);
		state(self.WindowInside);
		state(self.WindowOutside);
		state(self.Mosaic);
		state(self.BlendControl);
		state(self.BlendAlpha);
		state(self.BlendBrightness);
		state(self.Palette);
		state(self.Vram);
		state(self.Oam);
		state(self.m_ReferenceX);
		state(self.m_ReferenceY);
		state(self.m_BackgroundShownFrom);
		state(self.m_BackgroundHiddenAt);
		state(self.m_BackgroundEarlyLine);
		state(self.m_Sprites.colours);
		state(self.m_Sprites.priorities);
		state(self.m_ObjectWindow);
		state(self.m_SemiTransparent);
		state(self.m_WindowOnLine);
		state(self.m_Line);
		state(self.m_Cycles);
		state(self.m_FrameNumber);
		state(self.m_Display.pixels);
	}

	void Ppu::SaveState(State::Writer& state) const
	{
		Serialize(*this, state);
	}

	void Ppu::LoadState(State::Reader& state)
	{
		Serialize(*this, state);
		if (m_Line >= LinesPerFrame || m_Cycles >= CyclesPerLine) throw State::InvalidState("Invalid PPU timing in the save state");
		for (int x = 0; x < Display::Width; ++x)
		{
			const uint8_t priority = m_Sprites.priorities[x];
			const uint16_t entry = m_Sprites.colours[x];
			if (priority > Layer::None || (priority != Layer::None && (entry < 256 || entry >= 512)))
			{
				throw State::InvalidState("Invalid sprite line in the save state");
			}
		}
	}
}
