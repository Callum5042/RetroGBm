#include "GbaCore/Instructions.h"

#include <array>

// The ARM7TDMI multiplier is a radix-4 Booth array of carry-save adders
// that handles 8 multiplier bits a cycle and stops early once the rest of
// the multiplier is all zeros (or all ones, when signed). A flag-setting
// multiply leaves the top bit of its final carry word in C, which ARM calls
// unpredictable but games and test ROMs can see.
//
// This follows zaydlang's reverse-engineered model ("Solving the Mystery of
// ARM7TDMI Multiply Carry Flag", 2024, and the zlib-licensed
// github.com/zaydlang/multiplication-algorithm), which matches the mGBA
// suite's hardware results. Only the carry word is kept here: the products
// themselves are computed directly.
namespace Gba::Op
{
	namespace
	{
		constexpr uint64_t Mask33 = 0x1FFFFFFFF;
		constexpr uint64_t Mask34 = 0x3FFFFFFFF;

		constexpr uint64_t Bit(uint64_t value, int index)
		{
			return (value >> index) & 1;
		}

		// A 32-bit value with bit 31 copied into bits 32 and 33.
		constexpr uint64_t SignExtend(uint32_t value)
		{
			return (value & 0x80000000) ? (uint64_t(value) | 0x300000000) : value;
		}

		// Shift a 33-bit signed multiplier right by one cycle's worth of bits.
		constexpr uint64_t NextMultiplier(uint64_t multiplier)
		{
			return static_cast<uint64_t>(static_cast<int64_t>(multiplier << 31) >> 39) & Mask33;
		}

		// A 128-bit register that collects the bits each adder stage retires.
		struct Wide
		{
			uint64_t low = 0;
			uint64_t high = 0;

			void RotateRight(int amount)
			{
				const uint64_t newLow = (low >> amount) | (high << (64 - amount));
				high = (high >> amount) | (low << (64 - amount));
				low = newLow;
			}
		};
	}

	bool MultiplyCarry(MultiplyKind kind, uint32_t multiplicand, uint32_t multiplier, uint64_t accumulator)
	{
		const bool isSigned = kind != MultiplyKind::LongUnsigned;
		const uint64_t m = isSigned ? SignExtend(multiplicand) : multiplicand;
		uint64_t q = isSigned ? SignExtend(multiplier) & Mask33 : multiplier;

		// Multiplier bit 0 adds -M up front. Its +1 comes in through the ALU.
		uint64_t sum = accumulator;
		uint64_t carry = (q & 1) ? ~m : 0;
		uint64_t accumulatorBits = accumulator >> 34;
		Wide carries{ carry & 1, 0 };
		sum >>= 1;
		carry >>= 1;
		carries.RotateRight(1);

		int cycles = 0;
		while (true)
		{
			uint64_t cycleSum = 0;
			uint64_t cycleCarry = 0;
			for (int stage = 0; stage < 4; ++stage)
			{
				// Booth recoding of 3 multiplier bits into 0, M, 2M, -2M or -M.
				// A negative addend is inverted, and its +1 enters the carry word.
				const unsigned digit = (q >> (2 * stage)) & 7;
				uint64_t addend = 0;
				switch (digit)
				{
					case 1: case 2: addend = m; break;
					case 3: addend = m << 1; break;
					case 4: addend = ~(m << 1); break;
					case 5: case 6: addend = ~m; break;
				}
				addend &= Mask34;
				const uint64_t negative = digit >= 4 && digit <= 6;

				sum &= Mask33;
				carry &= Mask33;
				const uint64_t x = addend & Mask33;
				uint64_t out = sum ^ x ^ carry;
				uint64_t majority = (((sum & x) | (x & carry) | (carry & sum)) << 1) | negative;

				// The low 2 bits are final, as later addends are 4 times larger.
				cycleSum |= (out & 3) << (2 * stage);
				cycleCarry |= (majority & 3) << (2 * stage);
				out >>= 2;
				majority >>= 2;

				// Sign extension terms, and the accumulator's upper bits fed in 2 at a time.
				out |= (Bit(accumulatorBits, 0) + (1 - Bit(carry, 32)) + (1 - Bit(addend, 33))) << 31;
				majority |= (1 - Bit(accumulatorBits, 1)) << 32;
				accumulatorBits >>= 2;
				sum = out;
				carry = majority;
			}

			cycleSum |= sum << 8;
			cycleCarry |= carry << 8;
			carries.low |= cycleCarry & 0xFF;
			sum = cycleSum >> 8;
			carry = cycleCarry >> 8;
			carries.RotateRight(8);

			q = NextMultiplier(q);
			++cycles;
			if (cycles == 4 || q == 0 || (isSigned && q == Mask33)) break;
		}

		carries.low |= carry;
		constexpr std::array<int, 5> Alignment = { 0, 23, 15, 7, 31 };
		carries.RotateRight(Alignment[cycles]);
		const bool fullLength = cycles == 4;
		return Bit(carries.high, kind == MultiplyKind::Short && fullLength ? 31 : 63) != 0;
	}
}
