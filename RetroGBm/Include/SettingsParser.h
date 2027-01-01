#pragma once

#include <array>
#include <string>
#include <filesystem>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <Xinput.h>

#include <RetroGBm/Joypad.h>

// Emulator actions that can be bound to a key or controller button
enum class Hotkey
{
	Pause,
	Restart,
	DoubleSpeed,
	FrameAdvance,
	Screenshot,
	QuickSave,
	QuickLoad,

	// Works while held, rather than once per press
	Rewind,
};

// The Game Boy buttons come first, indexed by JoypadButton. The GBA's L and R follow them
constexpr size_t GameBoyButtonCount = 8;
constexpr size_t GbaButtonL = 8;
constexpr size_t GbaButtonR = 9;
constexpr size_t JoypadButtonCount = 10;
constexpr size_t HotkeyCount = 8;

// Controller bindings are XInput button bits. The triggers are analog, so they get bits above the 16-bit button range
constexpr int ControllerLeftTrigger = 0x10000;
constexpr int ControllerRightTrigger = 0x20000;

// A binding of 0 means nothing is bound
using ButtonBindings = std::array<int, JoypadButtonCount>;
using HotkeyBindings = std::array<int, HotkeyCount>;

// A host this PC joined for link play
struct RecentLinkAddress
{
	std::string address;
	std::string last_joined; // Local date, YYYY-MM-DD
};

// Device specific settings, kept out of profile.json so the profile can be shared between platforms
struct Settings
{
	std::string rom_directories = "ROMS";
	bool dmg_colourisation = true;
	bool sgb_border = false;
	bool skip_boot_rom = true;
	bool enable_audio = true;
	bool stretch_display = false;
	bool linear_filtering = true;

	// Keyboard, as virtual key codes. Indexed by button and Hotkey
	ButtonBindings keyboard_buttons = { 'X', 'Z', VK_RETURN, VK_TAB, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, 'A', 'S' };
	HotkeyBindings keyboard_hotkeys = { 'P', 'R', VK_SPACE, 'F', VK_F9, VK_F5, VK_F8, VK_BACK };

	// Controller, as XInput button bits. Indexed by button and Hotkey
	int controller_index = 0;
	ButtonBindings controller_buttons =
	{
		XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_START, XINPUT_GAMEPAD_BACK,
		XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_RIGHT,
		XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER
	};
	// The shoulder buttons are the GBA's L and R, so only the triggers have hotkeys
	HotkeyBindings controller_hotkeys = { 0, 0, ControllerRightTrigger, 0, 0, 0, 0, ControllerLeftTrigger };

	bool stick_as_dpad = true;
	int stick_deadzone = 24; // Percent of the stick's travel

	// Hosts this PC joined for link play, most recent first
	std::vector<RecentLinkAddress> recent_link_addresses;
};

// Moves the address to the front of the recent list, stamped with today's date
void AddRecentLinkAddress(Settings* settings, const std::string& address);

// The held buttons as binding bits, with the analog triggers folded in
int GetHeldControllerButtons(const XINPUT_GAMEPAD& pad);

// Display name of a controller binding, such as "A" or "D-pad Up". Empty when nothing is bound
std::string GetControllerButtonName(int button);

// Reads the settings file. If it does not exist yet, the "options" from an older profile are
// moved across and written to the settings file
Settings ParseSettings(const std::filesystem::path& path, const std::filesystem::path& legacy_profile_path);

void SaveSettings(const std::filesystem::path& path, const Settings& settings);
