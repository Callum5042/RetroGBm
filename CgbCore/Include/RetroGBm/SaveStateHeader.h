#pragma once

#include <cstdint>

// Version 3 writes every field at a fixed width, so states move between 32-bit and 64-bit builds
// Version 2 is still read
// Version 5 distinguishes an active RetroGBm startup image from cartridge gameplay.
constexpr int SaveStateVersion = 5;

#pragma pack(push, 1)
struct SaveStateHeader
{
	char identifier[8] = { 'R', 'E', 'T', 'R', 'O', 'G', 'B', 'M' };
	int version = SaveStateVersion;

	int64_t date_created = 0;
	int64_t date_modified = 0;
	double time_played = 0;

	uint8_t checksum[16] = {};

	char reserved[12] = {};
};

#pragma pack(pop)

static_assert(sizeof(SaveStateHeader) == 64);
