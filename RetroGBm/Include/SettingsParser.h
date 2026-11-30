#pragma once

#include <string>
#include <filesystem>

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

// Device specific settings, kept out of profile.json so the profile can be shared between platforms
struct Settings
{
	std::string rom_directories = "RomData";
	bool dmg_colourisation = true;

	int key_a = 'X';
	int key_b = 'Z';
	int key_start = VK_RETURN;
	int key_select = VK_TAB;
	int key_up = VK_UP;
	int key_down = VK_DOWN;
	int key_left = VK_LEFT;
	int key_right = VK_RIGHT;
};

// Reads the settings file. If it does not exist yet, the "options" from an older profile are
// moved across and written to the settings file
Settings ParseSettings(const std::filesystem::path& path, const std::filesystem::path& legacy_profile_path);

void SaveSettings(const std::filesystem::path& path, const Settings& settings);
