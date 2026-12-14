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
		return StatusControl | (vblank ? 1 : 0) | (m_Cycles >= 1006 ? 2 : 0) | (match ? 4 : 0);
	}

	uint16_t Ppu::Tick(unsigned cycles)
	{
		uint16_t requests = 0;
		m_Cycles += cycles;
		while (m_Cycles >= CyclesPerLine)
		{
			m_Cycles -= CyclesPerLine;
			if (m_Line < Display::Height) DrawLine();
			if (++m_Line == Display::Height)
			{
				++m_FrameNumber;
				if (StatusControl & 8) requests |= VBlankInterrupt;
			}
			if (m_Line == LinesPerFrame) m_Line = 0;
		}
		return requests;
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
		const bool forcedBlank = (Control & 0x80) != 0;
		if (forcedBlank || (Control & 0x407) != 0x404)
		{
			std::fill_n(output, Display::Width, forcedBlank ? 0xFFFFFFFFu : ToRgba(Palette[0]));
			return;
		}

		// Mode 4 BG2, identity transform. Each page holds 240 x 160 palette indices.
		const unsigned page = (Control & 0x10) ? 0xA000 : 0;
		for (int x = 0; x < Display::Width; ++x)
		{
			output[x] = ToRgba(Palette[Vram[page + row + x]]);
		}
	}
}
