#include "GbaCore/MgbaDebug.h"

#include <cstring>

namespace Gba
{
	void MgbaDebug::Reset()
	{
		m_Enabled = false;
		m_Buffer.fill(0);
	}

	void MgbaDebug::WriteByte(uint32_t address, uint8_t value)
	{
		if (address - Buffer < m_Buffer.size())
		{
			if (m_Enabled) m_Buffer[address - Buffer] = static_cast<char>(value);
			return;
		}
		// The registers take whole halfwords. A byte stores to its own lane.
		WriteHalfword(address & ~1u, static_cast<uint16_t>(value << ((address & 1) * 8)));
	}

	void MgbaDebug::WriteHalfword(uint32_t address, uint16_t value)
	{
		if (address == Enable)
		{
			m_Enabled = value == 0xC0DE;
		}
		else if (address == Flags && m_Enabled && (value & 0x100))
		{
			const size_t length = strnlen(m_Buffer.data(), m_Buffer.size());
			if (Output) Output(value & 7, std::string_view(m_Buffer.data(), length));
			m_Buffer.fill(0);
		}
		else if (address - Buffer < m_Buffer.size())
		{
			WriteByte(address, static_cast<uint8_t>(value));
			WriteByte(address + 1, static_cast<uint8_t>(value >> 8));
		}
	}

	std::optional<uint8_t> MgbaDebug::ReadByte(uint32_t address) const
	{
		if (!m_Enabled || !Contains(address)) return std::nullopt;
		if ((address & ~1u) == Enable) return static_cast<uint8_t>(0x1DEA >> ((address & 1) * 8));
		if (address - Buffer < m_Buffer.size()) return static_cast<uint8_t>(m_Buffer[address - Buffer]);
		return uint8_t(0);
	}

	template<class Self, class Archive>
	void MgbaDebug::Serialize(Self& self, Archive& state)
	{
		state(self.m_Enabled);
		state(self.m_Buffer);
	}

	void MgbaDebug::SaveState(State::Writer& state) const
	{
		Serialize(*this, state);
	}

	void MgbaDebug::LoadState(State::Reader& state)
	{
		Serialize(*this, state);
	}
}
