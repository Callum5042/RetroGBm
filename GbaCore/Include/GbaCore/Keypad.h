#pragma once

#include <cstdint>

namespace Gba
{
	// The keypad buttons, in KEYINPUT bit order.
	namespace Key
	{
		constexpr uint16_t A = 1 << 0;
		constexpr uint16_t B = 1 << 1;
		constexpr uint16_t Select = 1 << 2;
		constexpr uint16_t Start = 1 << 3;
		constexpr uint16_t Right = 1 << 4;
		constexpr uint16_t Left = 1 << 5;
		constexpr uint16_t Up = 1 << 6;
		constexpr uint16_t Down = 1 << 7;
		constexpr uint16_t R = 1 << 8;
		constexpr uint16_t L = 1 << 9;
		constexpr uint16_t All = 0x3FF;
	}
}
