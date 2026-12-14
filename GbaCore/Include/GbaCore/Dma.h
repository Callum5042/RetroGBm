#pragma once

#include <cstdint>
#include <optional>

namespace Gba
{
	// The registers of one of the four DMA channels (GBATEK "DMA Transfers").
	// Each channel has 12 bytes at 0x040000B0 + 12 * index.
	class DmaChannel
	{
	public:
		static constexpr uint32_t Base = 0x040000B0;
		static constexpr uint32_t Size = 12;
		static constexpr uint16_t Enable = 0x8000;

		explicit DmaChannel(int index = 0) : m_Index(index) {}

		void WriteRegister(uint32_t offset, uint16_t value);
		// The addresses are write-only. The word count reads as zero.
		std::optional<uint16_t> ReadRegister(uint32_t offset) const;

		uint32_t Source = 0; // SAD
		uint32_t Destination = 0; // DAD
		uint16_t Count = 0; // CNT_L
		uint16_t Control = 0; // CNT_H

	private:
		int m_Index;
	};
}
