#pragma once

#include <string>
#include <vector>
#include <filesystem>

struct ProfileCheats
{
	std::string name;
	std::string code;
	bool enabled = false;
};

struct ProfileGameData
{
	std::string checksum;
	std::string filename;
	std::string lastPlayed;
	int totalPlayTimeMinutes = 0;
	bool favourite = false;
	std::vector<ProfileCheats> cheats;
};

// Shared between devices, so it only holds play stats and cheats. Device settings are in SettingsParser.h
struct ProfileData
{
	std::vector<ProfileGameData> gameData;
};

ProfileData ParseProfile(const std::filesystem::path& path);

void SaveProfile(const std::filesystem::path& path, const ProfileData& data);
