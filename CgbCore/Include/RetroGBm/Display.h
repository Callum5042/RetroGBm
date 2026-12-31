#pragma once
#include <array>
#include <cstdint>
#include <fstream>
#include <vector>
#include "RetroGBm/IDisplayOutput.h"

class BaseCartridge;
class Ppu;
class Sgb;
enum class LcdMode : uint8_t { HBlank, VBlank, OAM, PixelTransfer };

class Display
{
public:
    static constexpr int ScreenResolutionX = 160;
    static constexpr int ScreenResolutionY = 144;
    static constexpr int BorderResolutionX = 256;
    static constexpr int BorderResolutionY = 224;
    explicit Display(IDisplayOutput* output);
    Display(BaseCartridge* cartridge, IDisplayOutput* output);
    void AttachPpu(Ppu* ppu) { m_Ppu = ppu; }

    // While set (Game Boy games with Super Game Boy features), the SGB colours the screen
    void AttachSgb(Sgb* sgb) { m_Sgb = sgb; }

    // Whether to draw the Super Game Boy border around SGB games, which makes the screen 256x224
    void SetSgbBorderEnabled(bool enabled) { m_SgbBorderEnabled = enabled; }
    bool GetSgbBorderEnabled() const { return m_SgbBorderEnabled; }
    bool ShowsSgbBorder() const { return m_Sgb && !m_Colour && m_SgbBorderEnabled; }
    void Init(bool bootRom = false, bool cgbHardware = true);
    bool IsCgbHardware() const { return m_CgbHardware; }
    bool IsColour() const { return m_Colour; }
    void SetColourMode(bool colour) { m_Colour = m_CgbHardware && colour; }
    void FinishBoot();
    void SetDmgColourisation(bool enabled) { m_DmgColourisation = enabled; }
    bool GetDmgColourisation() const { return m_DmgColourisation; }
    uint8_t Read(uint16_t address) const;
    void Write(uint16_t address, uint8_t value);
    bool IsLcdEnabled() const { return (m_Registers[0] & 0x80) != 0; }
    LcdMode GetLcdMode() const { return static_cast<LcdMode>(m_Registers[1] & 3); }
    void SetStatus(LcdMode mode, uint8_t ly, bool compare = true, bool suppressCoincidence = false);
    uint8_t GetObjectPriorityMode() const { return m_Colour ? uint8_t(0xFE | m_Priority) : 0xFF; }
    void SetObjectPriorityMode(uint8_t value) { if (m_Colour) m_Priority = value & 1; }
    bool CoordinatePriority() const { return !m_Colour || m_Priority; }
    uint32_t GetColourFromBackgroundPalette(uint8_t palette, uint8_t index) const;
    uint32_t GetColourFromObjectPalette(uint8_t palette, uint8_t index) const;
    // The shade (0-3, after BGP/OBP) a Game Boy pixel would have, used by the Super Game Boy
    uint8_t GetShadeFromBackgroundPalette(uint8_t index) const { return (m_Registers[7] >> ((index & 3) * 2)) & 3; }
    uint8_t GetShadeFromObjectPalette(uint8_t palette, uint8_t index) const { return (m_Registers[8 + (palette & 1)] >> ((index & 3) * 2)) & 3; }
    void SetVideoBufferPixel(int x, int y, uint32_t value, uint8_t shade = 0);
    void UpdateDisplay();
    void Blank();
    void* GetVideoBuffer() { return m_Front.data(); }
    int GetVideoBufferSize() const { return ScreenResolutionX * ScreenResolutionY; }

    // What is shown on screen: the game, or the game inside the Super Game Boy border
    const void* GetScreenBuffer() const { return ShowsSgbBorder() ? static_cast<const void*>(m_Screen.data()) : m_Front.data(); }
    int GetScreenWidth() const { return ShowsSgbBorder() ? BorderResolutionX : ScreenResolutionX; }
    int GetScreenHeight() const { return ShowsSgbBorder() ? BorderResolutionY : ScreenResolutionY; }

    // Draws the last frame again, after something outside the display changed what it looks like
    void Redraw();
    void SaveState(std::ostream& file);
    void LoadState(std::istream& file);
private:
    void InitCompatibilityPalettes();
    void Present();
    void Output();
    BaseCartridge* m_Cartridge = nullptr;
    bool m_DmgColourisation = true;
    uint32_t Colour(const std::array<uint8_t, 64>& ram, uint8_t palette, uint8_t index) const;
    bool m_CgbHardware = true;
    bool m_Colour = false;
    IDisplayOutput* m_Output = nullptr;
    Ppu* m_Ppu = nullptr;
    Sgb* m_Sgb = nullptr;
    bool m_SgbBorderEnabled = false;
    std::array<uint8_t, 12> m_Registers{};
    std::array<uint8_t, 64> m_Background{}, m_Objects{};
    uint8_t m_BgIndex = 0, m_ObjIndex = 0, m_Priority = 0;
    std::array<uint32_t, ScreenResolutionX * ScreenResolutionY> m_Front{}, m_Back{};
    std::array<uint8_t, ScreenResolutionX * ScreenResolutionY> m_Shades{};
    std::vector<uint32_t> m_Screen = std::vector<uint32_t>(BorderResolutionX * BorderResolutionY);
};
