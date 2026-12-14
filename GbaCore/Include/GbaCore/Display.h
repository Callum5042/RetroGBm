#pragma once

#include <cstdint>
#include <vector>

namespace Gba
{
	struct Display
	{
		static constexpr int Width = 240;
		static constexpr int Height = 160;
		std::vector<uint32_t> pixels = std::vector<uint32_t>(Width * Height, 0xFFFFFFFF);
	};
}
