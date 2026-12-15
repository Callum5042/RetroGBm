#pragma once

#include "GbaCore/Display.h"
#include "GbaCore/State.h"

#include <array>

namespace Gba
{
	class Ppu
	{
	public:
		static constexpr unsigned CyclesPerLine = 1232;
		static constexpr unsigned LinesPerFrame = 228;
		static constexpr unsigned CyclesPerFrame = CyclesPerLine * LinesPerFrame;

		void Reset();
		// HBlank starts this many cycles into each line.
		static constexpr unsigned HBlankStart = 1006;
		static constexpr uint16_t VBlankInterrupt = 1;
		static constexpr uint16_t HBlankInterrupt = 2;
		static constexpr uint16_t VCountInterrupt = 4;
		// What happened while advancing: interrupt request bits for IF, and
		// the starts of VBlank and of HBlank in visible lines, which DMA can wait for.
		struct Events
		{
			uint16_t interrupts = 0;
			bool vblank = false;
			bool hblank = false;
		};
		Events Tick(unsigned cycles);
		// Cycles until HBlank or the end of the line.
		unsigned CyclesToEvent() const { return (m_Cycles < HBlankStart ? HBlankStart : CyclesPerLine) - m_Cycles; }
		uint16_t Status() const;
		uint16_t Line() const { return m_Line; }
		// OBJ tiles start after the BG data, which is larger in the bitmap modes.
		uint32_t ObjectVramOffset() const { return (Control & 7) >= 3 ? 0x14000 : 0x10000; }
		uint64_t FrameNumber() const { return m_FrameNumber; }
		const Display& GetDisplay() const { return m_Display; }

		// The registers, memory, timing and the picture drawn so far.
		void SaveState(State::Writer& state) const;
		void LoadState(State::Reader& state);

		uint16_t Control = 0;
		uint16_t GreenSwap = 0; // Stored, not yet drawn
		uint16_t StatusControl = 0;
		std::array<uint16_t, 4> BackgroundControl = {};
		std::array<uint16_t, 4> HorizontalOffset = {};
		std::array<uint16_t, 4> VerticalOffset = {};
		// BG2PA-BG3Y_H as written: PA, PB, PC, PD, X_L, X_H, Y_L and Y_H for
		// BG2, then for BG3. PA and PD start at 0x100, the identity transform.
		static constexpr std::array<uint16_t, 16> AffineReset = { 0x100, 0, 0, 0x100, 0, 0, 0, 0, 0x100, 0, 0, 0x100 };
		std::array<uint16_t, 16> Affine = AffineReset;
		// Store one of BG2PA-BG3Y_H. Writing a reference point also reloads
		// the internal one that drawing uses.
		void WriteAffine(unsigned index, uint16_t value);
		// Store DISPCNT. A background turned on during the frame is drawn
		// from three lines after the one the write happens in; one turned
		// off is gone from the next line drawn. See BackgroundShown.
		void WriteControl(uint16_t value);
		// WIN0H, WIN1H, WIN0V and WIN1V, then WININ and WINOUT, MOSAIC (stored,
		// not yet drawn), BLDCNT, BLDALPHA and BLDY.
		std::array<uint16_t, 4> WindowBounds = {};
		uint16_t WindowInside = 0;
		uint16_t WindowOutside = 0;
		uint16_t Mosaic = 0;
		uint16_t BlendControl = 0;
		uint16_t BlendAlpha = 0;
		uint16_t BlendBrightness = 0;
		std::array<uint16_t, 512> Palette = {};
		std::vector<uint8_t> Vram = std::vector<uint8_t>(96 * 1024);
		std::array<uint8_t, 1024> Oam = {};

	private:
		// A colour and a priority (0 in front to 3 behind) for each pixel of a line.
		struct Layer
		{
			// No pixel: behind every background priority.
			static constexpr uint8_t None = 4;
			std::array<uint16_t, Display::Width> colours;
			std::array<uint8_t, Display::Width> priorities;
		};

		void DrawLine();
		// The backdrop's place in the order DrawLine sorts layers by.
		static constexpr unsigned BackdropOrder = 4 * 8;
		// For each pixel of the line, the layers (bits 0-4: BG0-BG3, OBJ)
		// and effects (bit 5) its window shows, from WININ and WINOUT.
		std::array<uint8_t, Display::Width> WindowControls() const;
		// A window's left and right edges (WINxH) hold the pixel.
		static bool InsideWindow(unsigned start, unsigned end, unsigned value, unsigned limit);
		// Colour special effects on 15-bit colours: alpha blending with
		// BLDALPHA's EVA and EVB, and brightness up or down by BLDY's EVY.
		uint16_t BlendAlphaColours(uint16_t top, uint16_t below) const;
		uint16_t Brighten(uint16_t colour) const;
		uint16_t Darken(uint16_t colour) const;
		// The background is on in DISPCNT and its enable delay has passed.
		bool BackgroundShown(int background) const;
		// Drop the enable delays, as at the start of a frame.
		void ShowEnabledBackgrounds();
		// Draw a mode 0 text background over the pixels already in line.
		// Colour 0 of each tile is transparent.
		void DrawTextBackground(int background, Layer& line) const;
		// Draw BG2 or BG3 as an affine background over the pixels already in
		// line, from its internal reference point. Colour 0 is transparent.
		void DrawAffineBackground(int background, Layer& line) const;
		// Draw the mode 3, 4 or 5 bitmap as BG2 over the pixels already in
		// line, through BG2's transform. In mode 4, index 0 is transparent.
		void DrawBitmapBackground(Layer& line) const;
		// Copy the written BGxX and BGxY of BG2 and BG3 to the internal
		// reference points, all of them or one background's.
		void ReloadReferencePoints();
		void ReloadReferencePoint(unsigned affineBackground);
		// Draw the regular and affine sprites of a line into m_Sprites, as
		// OBJ palette entries and priorities with m_SemiTransparent, and OBJ
		// window sprites into m_ObjectWindow. Where sprites overlap, the lower
		// priority value wins, then the lower OAM number.
		void DrawSprites(unsigned line);
		// The internal reference points of BG2 and BG3: signed 20.8 fixed
		// point, advanced by PB and PD after each visible line.
		std::array<int32_t, 2> m_ReferenceX = {};
		std::array<int32_t, 2> m_ReferenceY = {};
		// The first line each background is drawn from once turned on:
		// three lines after the line the write happens in, whether before
		// or during that line's HBlank. 0 from the start of the frame.
		static constexpr uint16_t NoLine = 0xFFFF;
		std::array<uint16_t, 4> m_BackgroundShownFrom = {};
		// The line a background was turned off in while it was drawn.
		std::array<uint16_t, 4> m_BackgroundHiddenAt = { NoLine, NoLine, NoLine, NoLine };
		// A background turned back on within two lines of being turned off,
		// before a line is drawn, still shows on that line. The mGBA suite's
		// Layer toggle 2 test shows this on hardware.
		std::array<uint16_t, 4> m_BackgroundEarlyLine = { NoLine, NoLine, NoLine, NoLine };
		// The hardware works out each line's sprites while the line before
		// it is drawn, so OAM changes show a line later. m_Sprites holds the
		// next line's sprites: in colours, an OBJ palette entry (256-511),
		// read when the line is drawn.
		Layer m_Sprites = EmptySprites();
		static Layer EmptySprites();
		// The OBJ window on the next line: 1 where an OBJ window sprite has a
		// pixel. Worked out with m_Sprites.
		std::array<uint8_t, Display::Width> m_ObjectWindow = {};
		// 1 where the next line's sprite pixel is from a semi-transparent sprite.
		std::array<uint8_t, Display::Width> m_SemiTransparent = {};
		// Whether WIN0 and WIN1 cover the current line, from WIN0V and WIN1V.
		std::array<bool, 2> m_WindowOnLine = {};
		void UpdateWindowLines();
		uint16_t m_Line = 0;
		unsigned m_Cycles = 0;
		uint64_t m_FrameNumber = 0;
		Display m_Display;
		template<class Self, class Archive> static void Serialize(Self& self, Archive& state);
	};
}
