#include "SettingsParser.h"
#include "json.hpp"

#include <RetroGBm/Logger.h>

#include <fstream>

namespace
{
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
	void ReadValue(const nlohmann::json& doc, const char* key, T* value)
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
			Logger::Warning("Ignoring setting '" + std::string(key) + "': " + std::string(e.what()));
		}
	}

	Settings ReadSettings(const nlohmann::json& doc)
	{
		Settings settings;
		if (!doc.is_object())
		{
			return settings;
		}

		ReadValue(doc, "romDirectories", &settings.rom_directories);
		ReadValue(doc, "dmgColourisation", &settings.dmg_colourisation);
		ReadValue(doc, "key_a", &settings.key_a);
		ReadValue(doc, "key_b", &settings.key_b);
		ReadValue(doc, "key_start", &settings.key_start);
		ReadValue(doc, "key_select", &settings.key_select);
		ReadValue(doc, "key_up", &settings.key_up);
		ReadValue(doc, "key_down", &settings.key_down);
		ReadValue(doc, "key_left", &settings.key_left);
		ReadValue(doc, "key_right", &settings.key_right);

		return settings;
	}

	bool IsLocalPath(const std::string& path)
	{
		// Profiles shared from Android hold a content:// URI here, which is no use on Windows
		return path.find("://") == std::string::npos;
	}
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

void SaveSettings(const std::filesystem::path& path, const Settings& settings)
{
	nlohmann::json j =
	{
		{"romDirectories", settings.rom_directories},
		{"dmgColourisation", settings.dmg_colourisation},
		{"key_a", settings.key_a},
		{"key_b", settings.key_b},
		{"key_start", settings.key_start},
		{"key_select", settings.key_select},
		{"key_up", settings.key_up},
		{"key_down", settings.key_down},
		{"key_left", settings.key_left},
		{"key_right", settings.key_right},
	};

	std::ofstream file(path, std::ios_base::trunc);
	if (!file)
	{
		Logger::Error("Unable to write " + path.string());
		return;
	}

	file << j.dump(2);
}
