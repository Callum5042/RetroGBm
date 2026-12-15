#include "GbaCore/Rtc.h"

#include <algorithm>
#include <ctime>

namespace Gba
{
	using namespace std::chrono;

	constexpr uint8_t Sck = 1, Sio = 2, Cs = 4;
	constexpr int64_t SecondsPerDay = 24 * 60 * 60;

	// The bytes each command reads or writes (GBATEK, and mGBA's RTC_BYTES).
	enum Command : uint8_t { ResetCommand = 0, DateTimeCommand = 2, ControlCommand = 4, TimeCommand = 6 };
	constexpr std::array<int, 8> CommandBytes = { 0, 0, 7, 0, 1, 0, 3, 0 };

	static uint8_t ToBcd(int value) { return static_cast<uint8_t>((value / 10) << 4 | (value % 10)); }

	// Nothing when the byte isn't a BCD number below the limit.
	static std::optional<int> FromBcd(uint8_t value, int limit)
	{
		const int tens = value >> 4, ones = value & 0xF;
		if (tens > 9 || ones > 9 || tens * 10 + ones >= limit) return std::nullopt;
		return tens * 10 + ones;
	}

	static int64_t CivilSeconds(int y, int m, int d, int hour, int minute, int second)
	{
		const sys_days date = year_month_day(year(y), month(static_cast<unsigned>(m)), day(static_cast<unsigned>(d)));
		return int64_t(date.time_since_epoch().count()) * SecondsPerDay + hour * 3600 + minute * 60 + second;
	}

	// Seconds from 1970 in the host's local calendar, so a clock that
	// matches it shows the local time.
	static int64_t LocalSeconds(system_clock::time_point time)
	{
		const std::time_t unix_time = system_clock::to_time_t(time);
		std::tm local = {};
#ifdef _WIN32
		localtime_s(&local, &unix_time);
#else
		localtime_r(&unix_time, &local);
#endif
		return CivilSeconds(local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec);
	}

	// The date and time, with a 24-hour hour, as the chip lays them out.
	static std::array<uint8_t, 7> ToBcdDateTime(int64_t seconds)
	{
		const int64_t days = seconds >= 0 ? seconds / SecondsPerDay : (seconds - SecondsPerDay + 1) / SecondsPerDay;
		const int64_t time = seconds - days * SecondsPerDay;
		const sys_days date{ std::chrono::days(days) };
		const year_month_day ymd(date);
		const int y = ((int(ymd.year()) % 100) + 100) % 100;
		return {
			ToBcd(y), ToBcd(int(unsigned(ymd.month()))), ToBcd(int(unsigned(ymd.day()))),
			ToBcd(int(weekday(date).c_encoding())),
			ToBcd(int(time / 3600)), ToBcd(int(time / 60 % 60)), ToBcd(int(time % 60)),
		};
	}

	// Nothing when a field is out of range. The weekday isn't checked: it
	// follows from the date.
	static std::optional<int64_t> FromBcdDateTime(std::span<const uint8_t> bytes)
	{
		const auto y = FromBcd(bytes[0], 100), m = FromBcd(bytes[1], 13), d = FromBcd(bytes[2], 32);
		// Bit 7 of the hour can carry a PM flag, which is dropped.
		const auto hour = FromBcd(bytes[4] & 0x3F, 24), minute = FromBcd(bytes[5], 60), second = FromBcd(bytes[6], 60);
		if (!y || !m || !d || !hour || !minute || !second || !*m || !*d) return std::nullopt;
		const year_month_day ymd(year(2000 + *y), month(unsigned(*m)), day(unsigned(*d)));
		if (!ymd.ok()) return std::nullopt;
		return CivilSeconds(2000 + *y, *m, *d, *hour, *minute, *second);
	}

	void Rtc::Insert(bool present)
	{
		m_Present = present;
		m_Offset = 0;
		m_Control = 0x40;
		m_Changed = false;
		Reset();
	}

	void Rtc::Reset()
	{
		m_Written = m_Direction = m_Pins = 0;
		m_Readable = false;
		m_Byte = 0;
		m_BitCount = 0;
		m_HaveCommand = false;
	}

	int64_t Rtc::ChipSeconds() const
	{
		return LocalSeconds(Now()) + m_Offset;
	}

	void Rtc::SetChipSeconds(int64_t seconds)
	{
		m_Offset = seconds - LocalSeconds(Now());
		m_Changed = true;
	}

	std::array<uint8_t, 7> Rtc::DateTime() const
	{
		auto bytes = ToBcdDateTime(ChipSeconds());
		if (!(m_Control & 0x40)) bytes[4] = ToBcd(*FromBcd(bytes[4], 24) % 12);
		return bytes;
	}

	void Rtc::WritePort(uint32_t address, uint16_t value)
	{
		if (!m_Present) return;
		const uint8_t old = m_Pins;
		switch (address - PortBase)
		{
			case 0: m_Written = value & 0xF; break;
			case 2: m_Direction = value & 0xF; break;
			case 4: m_Readable = value & 1; return;
			default: return;
		}
		// The GBA's outputs take the written levels. The rest keep what the chip drives.
		m_Pins = static_cast<uint8_t>((m_Pins & ~m_Direction) | (m_Written & m_Direction));
		UpdatePins(old);
	}

	std::optional<uint16_t> Rtc::ReadPort(uint32_t address) const
	{
		if (!m_Present || !m_Readable) return std::nullopt;
		switch (address - PortBase)
		{
			case 0: return m_Pins;
			case 2: return m_Direction;
			case 4: return uint16_t(1);
			default: return std::nullopt;
		}
	}

	void Rtc::UpdatePins(uint8_t old)
	{
		if (!(m_Pins & Cs))
		{
			// Lowering CS ends the transfer.
			m_HaveCommand = false;
			m_Byte = 0;
			m_BitCount = 0;
			return;
		}
		// Bits move on rising SCK, once CS is already high.
		if (!(old & Cs) || (old & Sck) || !(m_Pins & Sck)) return;

		if (m_HaveCommand && m_Reading)
		{
			const uint8_t bit = (m_Bytes[m_ByteIndex] >> m_BitCount) & 1;
			if (!(m_Direction & Sio)) m_Pins = static_cast<uint8_t>((m_Pins & ~Sio) | (bit << 1));
			if (++m_BitCount < 8) return;
			m_BitCount = 0;
			if (++m_ByteIndex == m_ByteCount) m_HaveCommand = false;
			return;
		}

		m_Byte |= static_cast<uint8_t>(((m_Pins & Sio) >> 1) << m_BitCount);
		if (++m_BitCount < 8) return;
		const uint8_t value = m_Byte;
		m_Byte = 0;
		m_BitCount = 0;
		ProcessByte(value);
	}

	void Rtc::ProcessByte(uint8_t value)
	{
		if (m_HaveCommand)
		{
			// A byte the game writes.
			m_Bytes[m_ByteIndex] = value;
			if (++m_ByteIndex < m_ByteCount) return;
			m_HaveCommand = false;
			if (m_Command == ControlCommand)
			{
				// Bit 7 is the chip's power flag, which only it sets.
				m_Control = value & 0x7F;
				m_Changed = true;
			}
			else if (m_Command == DateTimeCommand) SetDateTime(m_Bytes);
			else if (m_Command == TimeCommand) SetTime(std::span(m_Bytes).first(3));
			return;
		}

		// A command byte has 0110 in its low bits, the command, then 1 to read.
		if ((value & 0xF) != 0x6) return;
		m_Command = (value >> 4) & 7;
		m_Reading = (value & 0x80) != 0;
		m_ByteCount = CommandBytes[m_Command];
		m_ByteIndex = 0;
		m_HaveCommand = m_ByteCount > 0;
		if (m_Command == ResetCommand)
		{
			// mGBA keeps the time on reset, so games that reset it don't lose it.
			m_Control = 0;
			m_Changed = true;
		}
		if (!m_Reading) return;
		if (m_Command == DateTimeCommand) m_Bytes = DateTime();
		else if (m_Command == TimeCommand)
		{
			const auto now = DateTime();
			std::copy(now.begin() + 4, now.end(), m_Bytes.begin());
		}
		else if (m_Command == ControlCommand) m_Bytes[0] = m_Control;
	}

	void Rtc::SetDateTime(std::span<const uint8_t> bytes)
	{
		if (const auto seconds = FromBcdDateTime(bytes)) SetChipSeconds(*seconds);
	}

	void Rtc::SetTime(std::span<const uint8_t> bytes)
	{
		// Keep the date and replace the time of day.
		auto date = ToBcdDateTime(ChipSeconds());
		std::copy(bytes.begin(), bytes.end(), date.begin() + 4);
		SetDateTime(date);
	}

	std::array<uint8_t, Rtc::SaveSize> Rtc::Save() const
	{
		std::array<uint8_t, SaveSize> data = {};
		const auto now = Now();
		const auto time = ToBcdDateTime(LocalSeconds(now) + m_Offset);
		std::copy(time.begin(), time.end(), data.begin());
		data[7] = m_Control;
		const auto unix_time = static_cast<uint64_t>(system_clock::to_time_t(now));
		for (int i = 0; i < 8; ++i) data[8 + i] = static_cast<uint8_t>(unix_time >> (8 * i));
		return data;
	}

	void Rtc::Load(std::span<const uint8_t> data)
	{
		if (data.size() < SaveSize) return;
		const auto saved = FromBcdDateTime(data.first(7));
		if (!saved) return;

		uint64_t unix_time = 0;
		for (int i = 0; i < 8; ++i) unix_time |= uint64_t(data[8 + i]) << (8 * i);
		const auto latched = system_clock::from_time_t(static_cast<std::time_t>(unix_time));
		// The clock kept running for the real time passed since it was saved.
		m_Offset = *saved - LocalSeconds(latched);
		// FlashGBX fills the control byte with 1 when it has none to give.
		if (data[7] != 1) m_Control = data[7] & 0x7F;
		m_Changed = false;
	}

	template<class Self, class Archive>
	void Rtc::Serialize(Self& self, Archive& state)
	{
		state(self.m_Offset);
		state(self.m_Control);
		state(self.m_Written);
		state(self.m_Direction);
		state(self.m_Readable);
		state(self.m_Pins);
		state(self.m_Byte);
		state(self.m_BitCount);
		state(self.m_HaveCommand);
		state(self.m_Command);
		state(self.m_Reading);
		state(self.m_ByteIndex);
		state(self.m_ByteCount);
		state(self.m_Bytes);
	}

	void Rtc::SaveState(State::Writer& state) const
	{
		state(m_Present);
		Serialize(*this, state);
	}

	void Rtc::LoadState(State::Reader& state)
	{
		bool present = false;
		state(present);
		if (present != m_Present) throw State::InvalidState("The save state has a different cartridge clock");

		const auto offset = m_Offset;
		const auto control = m_Control;
		Serialize(*this, state);

		// The transfer indexes the 7 command bytes.
		const int size = static_cast<int>(m_Bytes.size());
		const bool valid = m_BitCount >= 0 && m_BitCount < 8
			&& m_ByteCount >= 0 && m_ByteCount <= size
			&& m_ByteIndex >= 0 && m_ByteIndex <= m_ByteCount
			&& (!m_HaveCommand || m_ByteIndex < size);
		if (!valid) throw State::InvalidState("Invalid clock transfer in the save state");

		if (m_Offset != offset || m_Control != control) m_Changed = true;
	}
}
