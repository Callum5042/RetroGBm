#include "SettingsParser.h"
#include "json.hpp"

#include <RetroGBm/Logger.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <fstream>
#include <utility>

namespace
{
	// JSON names, in button and Hotkey order
	const std::array<const char*, JoypadButtonCount> ButtonKeys = { "a", "b", "start", "select", "up", "down", "left", "right", "l", "r" };
	const std::array<const char*, HotkeyCount> HotkeyKeys = { "pause", "restart", "double_speed", "frame_advance", "screenshot", "quick_save", "quick_load", "rewind" };

	const std::pair<int, const char*> ControllerButtonNames[] =
	{
		{ XINPUT_GAMEPAD_A, "A" },
		{ XINPUT_GAMEPAD_B, "B" },
		{ XINPUT_GAMEPAD_X, "X" },
		{ XINPUT_GAMEPAD_Y, "Y" },
		{ XINPUT_GAMEPAD_LEFT_SHOULDER, "LB" },
		{ XINPUT_GAMEPAD_RIGHT_SHOULDER, "RB" },
		{ ControllerLeftTrigger, "LT" },
		{ ControllerRightTrigger, "RT" },
		{ XINPUT_GAMEPAD_START, "Start" },
		{ XINPUT_GAMEPAD_BACK, "Back" },
		{ XINPUT_GAMEPAD_LEFT_THUMB, "L3" },
		{ XINPUT_GAMEPAD_RIGHT_THUMB, "R3" },
		{ XINPUT_GAMEPAD_DPAD_UP, "D-pad Up" },
		{ XINPUT_GAMEPAD_DPAD_DOWN, "D-pad Down" },
		{ XINPUT_GAMEPAD_DPAD_LEFT, "D-pad Left" },
		{ XINPUT_GAMEPAD_DPAD_RIGHT, "D-pad Right" },
	};

	int GetControllerButtonFromName(const std::string& name)
	{
		for (const auto& [button, button_name] : ControllerButtonNames)
		{
			if (name == button_name)
			{
				return button;
			}
		}

		return 0;
	}

	bool ReadJson(const std::filesystem::path& path, nlohmann::json* doc)
	{
		std::ifstream file(path);
		if (!file)
		{
			Logger::Error("Unable to open " + path.string());
			return false;
		}

		try
		{
			*doc = nlohmann::json::parse(file);
		}
		catch (const std::exception& e)
		{
			Logger::Error("Failed to parse " + path.string() + ": " + std::string(e.what()));
			return false;
		}

		return true;
	}

	template <typename T>
	void ReadValue(const nlohmann::json& doc, const std::string& key, T* value)
	{
		if (!doc.contains(key))
		{
			return;
		}

		try
		{
			*value = doc[key].get<T>();
		}
		catch (const std::exception& e)
		{
			Logger::Warning("Ignoring setting '" + key + "': " + std::string(e.what()));
		}
	}

	void ReadControllerButton(const nlohmann::json& doc, const std::string& key, int* value)
	{
		std::string name;
		if (!doc.contains(key))
		{
			return;
		}

		ReadValue(doc, key, &name);

		int button = GetControllerButtonFromName(name);
		if (button == 0 && !name.empty())
		{
			Logger::Warning("Ignoring setting '" + key + "': unknown controller button '" + name + "'");
			return;
		}

		*value = button;
	}

	Settings ReadSettings(const nlohmann::json& doc)
	{
		Settings settings;
		if (!doc.is_object())
		{
			return settings;
		}

		ReadValue(doc, "romDirectories", &settings.rom_directories);
		if (settings.rom_directories == "RomData")
		{
			// Older versions defaulted to the battery save folder, which holds no ROMs
			settings.rom_directories = Settings().rom_directories;
		}
		ReadValue(doc, "dmgColourisation", &settings.dmg_colourisation);
		ReadValue(doc, "sgbBorder", &settings.sgb_border);
		ReadValue(doc, "skipBootRom", &settings.skip_boot_rom);
		ReadValue(doc, "enableAudio", &settings.enable_audio);
		ReadValue(doc, "stretchDisplay", &settings.stretch_display);
		ReadValue(doc, "linearFiltering", &settings.linear_filtering);

		for (size_t i = 0; i < JoypadButtonCount; ++i)
		{
			ReadValue(doc, std::string("key_") + ButtonKeys[i], &settings.keyboard_buttons[i]);
			ReadControllerButton(doc, std::string("pad_") + ButtonKeys[i], &settings.controller_buttons[i]);
		}

		for (size_t i = 0; i < HotkeyCount; ++i)
		{
			ReadValue(doc, std::string("key_") + HotkeyKeys[i], &settings.keyboard_hotkeys[i]);
			ReadControllerButton(doc, std::string("pad_") + HotkeyKeys[i], &settings.controller_hotkeys[i]);
		}

		ReadValue(doc, "controllerIndex", &settings.controller_index);
		ReadValue(doc, "stickAsDpad", &settings.stick_as_dpad);
		ReadValue(doc, "stickDeadzone", &settings.stick_deadzone);

		settings.controller_index = std::clamp(settings.controller_index, 0, static_cast<int>(XUSER_MAX_COUNT) - 1);
		settings.stick_deadzone = std::clamp(settings.stick_deadzone, 5, 95);

		if (doc.contains("recentLinkAddresses") && doc["recentLinkAddresses"].is_array())
		{
			for (const auto& item : doc["recentLinkAddresses"])
			{
				if (!item.is_object() || !item.contains("address") || !item["address"].is_string())
				{
					continue;
				}

				RecentLinkAddress recent;
				recent.address = item["address"].get<std::string>();
				if (item.contains("lastJoined") && item["lastJoined"].is_string())
				{
					recent.last_joined = item["lastJoined"].get<std::string>();
				}

				settings.recent_link_addresses.push_back(recent);
			}
		}

		return settings;
	}

	bool IsLocalPath(const std::string& path)
	{
		// Profiles shared from Android hold a content:// URI here, which is no use on Windows
		return path.find("://") == std::string::npos;
	}
}

int GetHeldControllerButtons(const XINPUT_GAMEPAD& pad)
{
	int held = pad.wButtons;
	if (pad.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD)
	{
		held |= ControllerLeftTrigger;
	}
	if (pad.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD)
	{
		held |= ControllerRightTrigger;
	}

	return held;
}

std::string GetControllerButtonName(int button)
{
	for (const auto& [value, name] : ControllerButtonNames)
	{
		if (button == value)
		{
			return name;
		}
	}

	return "";
}

Settings ParseSettings(const std::filesystem::path& path, const std::filesystem::path& legacy_profile_path)
{
	nlohmann::json doc;

	if (std::filesystem::exists(path))
	{
		if (ReadJson(path, &doc))
		{
			return ReadSettings(doc);
		}

		return Settings();
	}

	// Older versions kept the settings in the profile under "options"
	Settings settings;
	if (std::filesystem::exists(legacy_profile_path) && ReadJson(legacy_profile_path, &doc) && doc.is_object() && doc.contains("options"))
	{
		Logger::Info("Moving settings from " + legacy_profile_path.string() + " to " + path.string());
		settings = ReadSettings(doc["options"]);

		if (!IsLocalPath(settings.rom_directories))
		{
			settings.rom_directories = Settings().rom_directories;
		}
	}

	SaveSettings(path, settings);
	return settings;
}

void AddRecentLinkAddress(Settings* settings, const std::string& address)
{
	const size_t max_recent = 5;
	auto& recent = settings->recent_link_addresses;

	std::erase_if(recent, [&](const RecentLinkAddress& item) { return item.address == address; });

	const auto today = std::chrono::year_month_day(std::chrono::floor<std::chrono::days>(
		std::chrono::current_zone()->to_local(std::chrono::system_clock::now())));

	recent.insert(recent.begin(), { address, std::format("{:%Y-%m-%d}", today) });
	if (recent.size() > max_recent)
	{
		recent.resize(max_recent);
	}
}

void SaveSettings(const std::filesystem::path& path, const Settings& settings)
{
	nlohmann::ordered_json j;
	j["romDirectories"] = settings.rom_directories;
	j["dmgColourisation"] = settings.dmg_colourisation;
	j["sgbBorder"] = settings.sgb_border;
	j["skipBootRom"] = settings.skip_boot_rom;
	j["enableAudio"] = settings.enable_audio;
	j["stretchDisplay"] = settings.stretch_display;
	j["linearFiltering"] = settings.linear_filtering;

	for (size_t i = 0; i < JoypadButtonCount; ++i)
	{
		j[std::string("key_") + ButtonKeys[i]] = settings.keyboard_buttons[i];
	}

	for (size_t i = 0; i < HotkeyCount; ++i)
	{
		j[std::string("key_") + HotkeyKeys[i]] = settings.keyboard_hotkeys[i];
	}

	j["controllerIndex"] = settings.controller_index;

	for (size_t i = 0; i < JoypadButtonCount; ++i)
	{
		j[std::string("pad_") + ButtonKeys[i]] = GetControllerButtonName(settings.controller_buttons[i]);
	}

	for (size_t i = 0; i < HotkeyCount; ++i)
	{
		j[std::string("pad_") + HotkeyKeys[i]] = GetControllerButtonName(settings.controller_hotkeys[i]);
	}

	j["stickAsDpad"] = settings.stick_as_dpad;
	j["stickDeadzone"] = settings.stick_deadzone;

	nlohmann::ordered_json recent = nlohmann::ordered_json::array();
	for (const auto& item : settings.recent_link_addresses)
	{
		recent.push_back({ {"address", item.address}, {"lastJoined", item.last_joined} });
	}

	j["recentLinkAddresses"] = recent;

	std::ofstream file(path, std::ios_base::trunc);
	if (!file)
	{
		Logger::Error("Unable to write " + path.string());
		return;
	}

	file << j.dump(2);
}
