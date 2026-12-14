#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace Gba
{
	class Bus
	{
	public:
		void LoadRom(std::vector<uint8_t> rom);
		void Reset();
		bool CanReadWord(uint32_t address) const;
		std::optional<uint32_t> ReadWord(uint32_t address) const;
		void WriteWord(uint32_t address, uint32_t value);

	private:
		std::vector<uint8_t> m_Rom;
		std::array<uint8_t, 32 * 1024> m_Iwram = {};
	};
}
