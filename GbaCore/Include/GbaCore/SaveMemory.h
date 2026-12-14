#pragma once

#include "GbaCore/Cartridge/CartridgeHeader.h"

#include <cstdint>
#include <vector>

namespace Gba
{
	// The cartridge's save memory at 0x0E000000-0x0FFFFFFF. It sits on an
	// 8-bit bus and repeats every 64 KB.
	class SaveMemory
	{
	public:
		static constexpr uint32_t Base = 0x0E000000;
		static bool Contains(uint32_t address) { return (address >> 25) == (Base >> 25); }

		// Fit erased memory of the cartridge's save type.
		void Insert(SaveType type);
		SaveType Type() const { return m_Type; }

		uint8_t Read(uint32_t address) const;
		void Write(uint32_t address, uint8_t value);

	private:
		SaveType m_Type = SaveType::None;
		std::vector<uint8_t> m_Data;
	};
}
