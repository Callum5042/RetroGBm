#include "GbaCore/Timers.h"

#include <algorithm>

namespace Gba
{
	namespace
	{
		constexpr uint16_t CountUp = 0x04;
		constexpr uint16_t Interrupt = 0x40;
		constexpr uint16_t Enable = 0x80;
		// The prescaler counts 1, 64, 256 or 1024 cycles per tick.
		constexpr unsigned PrescalerShift[] = { 0, 6, 8, 10 };
	}

	void Timers::WriteHalfword(uint32_t address, uint16_t value)
	{
		Timer& timer = m_Timers[(address - Base) / 4];
		if (!(address & 2))
		{
			timer.reload = value;
			return;
		}
		// Starting a timer reloads the counter.
		if (!(timer.control & Enable) && (value & Enable))
		{
			timer.counter = timer.reload;
			timer.prescaler = 0;
			// A clocked timer skips the first cycle after the enable write.
			const bool cascade = address != Base + 2 && (value & CountUp);
			timer.startup = cascade ? 0 : 1;
		}
		timer.control = value & 0xC7;
		timer.prescaler &= (1u << PrescalerShift[timer.control & 3]) - 1;
	}

	uint16_t Timers::ReadHalfword(uint32_t address) const
	{
		const Timer& timer = m_Timers[(address - Base) / 4];
		return (address & 2) ? timer.control : timer.counter;
	}

	Timers::TickResult Timers::Tick(unsigned cycles)
	{
		TickResult result;
		// Overflows of the timer before, for a count-up timer.
		unsigned cascade = 0;
		for (size_t index = 0; index < m_Timers.size(); ++index)
		{
			Timer& timer = m_Timers[index];
			// Timer 0 has nothing before it, so it ignores count-up.
			const bool countUp = index && (timer.control & CountUp);
			unsigned counts;
			if (!(timer.control & Enable)) counts = 0;
			else if (countUp) counts = cascade;
			else
			{
				const unsigned shift = PrescalerShift[timer.control & 3];
				const unsigned idle = std::min(timer.startup, cycles);
				timer.startup -= idle;
				timer.prescaler += cycles - idle;
				counts = timer.prescaler >> shift;
				timer.prescaler &= (1u << shift) - 1;
			}

			unsigned overflows = 0;
			while (counts)
			{
				const unsigned room = 0x10000u - timer.counter;
				if (counts < room)
				{
					timer.counter = static_cast<uint16_t>(timer.counter + counts);
					break;
				}
				counts -= room;
				timer.counter = timer.reload;
				++overflows;
			}
			if (overflows && (timer.control & Interrupt)) result.interrupts |= static_cast<uint16_t>(0x08 << index);
			if (index < result.overflows.size()) result.overflows[index] = overflows;
			cascade = overflows;
		}
		return result;
	}

	unsigned Timers::CyclesToOverflow() const
	{
		unsigned cycles = ~0u;
		for (size_t index = 0; index < m_Timers.size(); ++index)
		{
			const Timer& timer = m_Timers[index];
			if (!(timer.control & Enable) || (index && (timer.control & CountUp))) continue;
			const unsigned shift = PrescalerShift[timer.control & 3];
			// At most 0x10000 counts of 1024 cycles, so it fits.
			const unsigned left = ((0x10000u - timer.counter) << shift) - timer.prescaler;
			cycles = std::min(cycles, left + timer.startup);
		}
		return cycles;
	}

	template<class Self, class Archive>
	void Timers::Serialize(Self& self, Archive& state)
	{
		for (auto& timer : self.m_Timers)
		{
			state(timer.reload);
			state(timer.counter);
			state(timer.control);
			state(timer.prescaler);
			state(timer.startup);
		}
	}

	void Timers::SaveState(State::Writer& state) const
	{
		Serialize(*this, state);
	}

	void Timers::LoadState(State::Reader& state)
	{
		Serialize(*this, state);
	}
}
