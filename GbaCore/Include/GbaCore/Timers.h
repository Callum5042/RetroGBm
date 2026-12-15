#pragma once

#include "GbaCore/State.h"

#include <array>
#include <cstdint>

namespace Gba
{
	// The four timers at 0x04000100-0x0400010F (GBATEK "GBA Timers").
	class Timers
	{
	public:
		static constexpr uint32_t Base = 0x04000100;
		static constexpr uint32_t End = 0x04000110;
		static bool Contains(uint32_t address) { return address - Base < End - Base; }

		void Reset() { m_Timers = {}; }
		// Call with an even address that Contains. Writes to the low half
		// set the reload value, which a start or an overflow copies.
		void WriteHalfword(uint32_t address, uint16_t value);
		// The low half reads the counter.
		uint16_t ReadHalfword(uint32_t address) const;
		// The reload value last written, for byte stores to the low half.
		uint16_t Reload(uint32_t address) const { return m_Timers[(address - Base) / 4].reload; }
		struct TickResult
		{
			// Interrupt request bits for IF (bits 3-6) raised by overflows.
			uint16_t interrupts = 0;
			// How many times timers 0 and 1 overflowed, which can drive the sound FIFOs.
			std::array<unsigned, 2> overflows = {};
		};
		TickResult Tick(unsigned cycles);
		// Cycles until a timer on the prescaler overflows. A count-up timer
		// only overflows when the one before it does.
		unsigned CyclesToOverflow() const;

		void SaveState(State::Writer& state) const;
		void LoadState(State::Reader& state);

	private:
		struct Timer
		{
			uint16_t reload = 0;
			uint16_t counter = 0;
			uint16_t control = 0;
			unsigned prescaler = 0; // Cycles toward the next count
		};
		std::array<Timer, 4> m_Timers = {};
		template<class Self, class Archive> static void Serialize(Self& self, Archive& state);
	};
}
