#pragma once

#include "GbaCore/State.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>

namespace Gba
{
	// mGBA's debug output registers, which homebrew uses to log messages.
	// Writing 0xC0DE to 0x04FFF780 turns them on, and it then reads 0x1DEA.
	// A message goes in the 256-byte buffer at 0x04FFF600, and writing its
	// level with bit 8 set to 0x04FFF700 sends it. Until they are turned on
	// the addresses are unused I/O.
	class MgbaDebug
	{
	public:
		static constexpr uint32_t Buffer = 0x04FFF600;
		static constexpr uint32_t Flags = 0x04FFF700;
		static constexpr uint32_t Enable = 0x04FFF780;

		// mGBA's levels: 0 fatal, 1 error, 2 warning, 3 info, 4 debug.
		std::function<void(int level, std::string_view message)> Output;

		void Reset();
		static bool Contains(uint32_t address) { return address - Buffer < Enable + 2 - Buffer; }
		// Writes other than to Enable are lost while turned off.
		void WriteByte(uint32_t address, uint8_t value);
		void WriteHalfword(uint32_t address, uint16_t value);
		// Nothing while turned off, so the read sees the open bus.
		std::optional<uint8_t> ReadByte(uint32_t address) const;

		void SaveState(State::Writer& state) const;
		void LoadState(State::Reader& state);

	private:
		bool m_Enabled = false;
		std::array<char, 0x100> m_Buffer = {};
		template<class Self, class Archive> static void Serialize(Self& self, Archive& state);
	};
}
