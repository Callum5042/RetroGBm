#include "ProfileParser.h"
#include "json.hpp"

#include <RetroGBm/Logger.h>

#include <fstream>

// JSON - Must be first
void to_json(nlohmann::json& j, const ProfileCheats& p)
{
	j = nlohmann::json
	{
		{"name", p.name},
		{"code", p.code},
		{"enabled", p.enabled}
	};
}

void to_json(nlohmann::json& j, const ProfileGameData& p)
{
	j = nlohmann::json
	{
		{"checksum", p.checksum},
		{"fileName", p.filename},
		{"lastPlayed", p.lastPlayed},
		{"totalPlayTimeMinutes", p.totalPlayTimeMinutes},
		{"favourite", p.favourite},
		{"cheats", p.cheats}
	};
}

ProfileData ParseProfile(const std::filesystem::path& path)
{
	ProfileData profile;

	if (!std::filesystem::exists("profile.json"))
	{
		Logger::Warning("profile.json does not exist");
		return profile;
	}

	std::ifstream file("profile.json");
	if (!file)
	{
		Logger::Error("Unable to open profile.json");
		return profile;
	}

	std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

	nlohmann::json doc;
	try
	{
		doc = nlohmann::json::parse(content);
	}
	catch (const std::exception& e)
	{
		Logger::Error("Failed to parse profile.json: " + std::string(e.what()));
		return profile;
	}

	// Parse gameData
	if (doc.contains("gameData") && doc["gameData"].is_array())
	{
		for (const auto& game : doc["gameData"])
		{
			ProfileGameData profileData;

			if (game.contains("cheats") && game["cheats"].is_array())
			{
				for (const auto& cheat : game["cheats"]) 
				{
					ProfileCheats pc;
					if (cheat.contains("name")) pc.name = cheat["name"].get<std::string>();
					if (cheat.contains("code")) pc.code = cheat["code"].get<std::string>();

					// Older profiles don't have "enabled", so those cheats load switched off
					if (cheat.contains("enabled") && cheat["enabled"].is_boolean()) pc.enabled = cheat["enabled"].get<bool>();
					profileData.cheats.push_back(pc);
				}
			}

			if (game.contains("checksum")) profileData.checksum = game["checksum"].get<std::string>();
			if (game.contains("fileName")) profileData.filename = game["fileName"].get<std::string>();
			if (game.contains("lastPlayed")) profileData.lastPlayed = game["lastPlayed"].get<std::string>();
			if (game.contains("totalPlayTimeMinutes")) profileData.totalPlayTimeMinutes = game["totalPlayTimeMinutes"].get<int>();

			// Older profiles don't have "favourite", so those games load as not favourites
			if (game.contains("favourite") && game["favourite"].is_boolean()) profileData.favourite = game["favourite"].get<bool>();

			// Older profiles can hold blank entries, which match no game. Drop them so they are not saved again
			if (profileData.checksum.empty() && profileData.filename.empty())
			{
				continue;
			}

			profile.gameData.push_back(profileData);
		}
	}


	return profile;
}

void SaveProfile(const std::filesystem::path& path, const ProfileData& data)
{
	nlohmann::json j;
	j["gameData"] = data.gameData;

	std::string json = j.dump(2);

	std::ofstream file("profile.json", std::ios_base::trunc);
	file << json;
}
