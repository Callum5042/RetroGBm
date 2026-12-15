#pragma once

#include "GbaCore/State.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>

namespace Gba
{
	// The Seiko S-3511A real-time clock some cartridges carry, such as Pokemon
	// Ruby, Sapphire and Emerald. It's wired to the cartridge's GPIO port at
	// 0x080000C4-0x080000C9 (GBATEK "GBA Cart Real-Time Clock").
	//
	// The clock follows the host's local time plus an offset, so it keeps
	// running while the emulator is closed, and a game that sets the time
	// moves the offset.
	class Rtc
	{
	public:
		// The port's data, direction and control halfwords, at a mirrored address.
		static constexpr uint32_t PortBase = 0x080000C4;
		static bool Contains(uint32_t address) { return address - PortBase < 6; }

		// Fit the clock, or take it away, for a newly loaded cartridge. It
		// starts on the host's time in 24-hour mode.
		void Insert(bool present);
		bool Present() const { return m_Present; }
		// A restart clears the port and any transfer but keeps the time.
		void Reset();

		// Data (bit 0 SCK, 1 SIO, 2 CS), direction (a set bit is driven by
		// the GBA) and control (bit 0 makes the port readable). Reads give
		// nothing while the port isn't readable, so the ROM shows through.
		void WritePort(uint32_t address, uint16_t value);
		std::optional<uint16_t> ReadPort(uint32_t address) const;

		// The time the chip shows now, in BCD: year (2000-2099), month, day,
		// weekday (0 Sunday), hour, minute, second. The hour is 24-hour or
		// 12-hour (no PM flag) as the control register says.
		std::array<uint8_t, 7> DateTime() const;
		uint8_t Control() const { return m_Control; }

		// What a save file keeps after the save data, in mGBA's 16-byte layout:
		// the time as above with a 24-hour hour, the control register, then
		// the host's Unix time when it was taken, 64-bit little-endian.
		static constexpr size_t SaveSize = 16;
		std::array<uint8_t, SaveSize> Save() const;
		// Pick up a saved clock with the real time passed since, as mGBA does.
		// Ignored if it's short or the time isn't valid.
		void Load(std::span<const uint8_t> data);
		// Whether the game has set the time or control since the last ClearChanged.
		bool Changed() const { return m_Changed; }
		void ClearChanged() { m_Changed = false; }

		// The port, any transfer, and the clock as an offset from the host's
		// time, so it keeps running from when the state is loaded. Loading
		// needs the clock fitted as it was, and marks it changed if the time
		// or control differ.
		void SaveState(State::Writer& state) const;
		void LoadState(State::Reader& state);

		// Where the host time comes from. Tests replace it.
		std::function<std::chrono::system_clock::time_point()> Now = [] { return std::chrono::system_clock::now(); };

	private:
		// The chip's time, as seconds from 1970-01-01 in its own calendar.
		int64_t ChipSeconds() const;
		void SetChipSeconds(int64_t seconds);
		void UpdatePins(uint8_t old);
		void ProcessByte(uint8_t value);
		void SetDateTime(std::span<const uint8_t> bytes);
		void SetTime(std::span<const uint8_t> bytes);
		template<class Self, class Archive> static void Serialize(Self& self, Archive& state);

		bool m_Present = false;
		int64_t m_Offset = 0; // Seconds the chip runs ahead of local time
		uint8_t m_Control = 0x40; // Bit 6 is 24-hour mode
		bool m_Changed = false;

		// The port.
		uint8_t m_Written = 0;
		uint8_t m_Direction = 0;
		bool m_Readable = false;
		// The pin levels: what the GBA drives on its outputs, and what the
		// chip drives (SIO while it replies) on the rest.
		uint8_t m_Pins = 0;

		// A transfer runs while CS is high: a command byte, then the bytes it
		// reads or writes, each sent low bit first on rising SCK.
		uint8_t m_Byte = 0;
		int m_BitCount = 0;
		bool m_HaveCommand = false;
		uint8_t m_Command = 0;
		bool m_Reading = false;
		int m_ByteIndex = 0;
		int m_ByteCount = 0;
		std::array<uint8_t, 7> m_Bytes = {};
	};
}
