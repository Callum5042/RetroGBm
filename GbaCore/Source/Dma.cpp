#include "GbaCore/Dma.h"

namespace Gba
{
	template<class Self, class Archive>
	void DmaChannel::Serialize(Self& self, Archive& state)
	{
		state(self.Source);
		state(self.Destination);
		state(self.Count);
		state(self.Control);
		state(self.CurrentSource);
		state(self.CurrentDestination);
	}

	void DmaChannel::SaveState(State::Writer& state) const
	{
		Serialize(*this, state);
	}

	void DmaChannel::LoadState(State::Reader& state)
	{
		Serialize(*this, state);
	}

	void DmaChannel::WriteRegister(uint32_t offset, uint16_t value)
	{
		const bool last = m_Index == 3;
		switch (offset)
		{
			case 0: Source = (Source & 0xFFFF0000) | value; break;
			case 2: Source = (Source & 0xFFFF) | (uint32_t(value) << 16); break;
			case 4: Destination = (Destination & 0xFFFF0000) | value; break;
			case 6: Destination = (Destination & 0xFFFF) | (uint32_t(value) << 16); break;
			case 8: Count = value & (last ? 0xFFFF : 0x3FFF); break;
			// Only DMA3 can wait for a Game Pak request (bit 11).
			case 10: Control = value & (last ? 0xFFE0 : 0xF7E0); break;
		}

		// DMA0 reads only internal memory, and only DMA3 writes to the Game Pak.
		Source &= m_Index == 0 ? 0x07FFFFFF : 0x0FFFFFFF;
		Destination &= last ? 0x0FFFFFFF : 0x07FFFFFF;
	}

	std::optional<uint16_t> DmaChannel::ReadRegister(uint32_t offset) const
	{
		if (offset == 8) return uint16_t(0);
		if (offset == 10) return Control;
		return std::nullopt;
	}
}
