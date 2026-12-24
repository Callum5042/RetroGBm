#include "GbaCore/Bios.h"
#include "GbaCore/Bus.h"
#include "GbaCore/Cpu.h"
#include "GbaCore/Instructions.h"

#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace Gba
{
	uint32_t BiosWord(uint32_t address)
	{
		switch (address & (BiosSize - 4))
		{
			case BiosStartupExit + 8: return 0xE129F000; // MSR CPSR_fc, R0
			case IrqVector: return 0xEA000042; // B 0x128
			case 0x128: return 0xE92D500F; // STMDB SP!, {R0-R3, R12, LR}
			case 0x12C: return 0xE3A00301; // MOV R0, #0x04000000
			case 0x130: return 0xE28FE000; // ADD LR, PC, #0
			case 0x134: return 0xE510F004; // LDR PC, [R0, #-4]
			case 0x138: return 0xE8BD500F; // LDMIA SP!, {R0-R3, R12, LR}
			case 0x13C: return 0xE25EF004; // SUBS PC, LR, #4
			case 0x144: return 0xE55EC002; // LDRB R12, [LR, #-2], prefetched by the IRQ return
			case BiosSwiExit + 8: return 0xE3A02004; // MOV R2, #4
			default: return 0;
		}
	}
}

namespace Gba::Op
{
	static bool Divide(Cpu& cpu)
	{
		const int64_t numerator = static_cast<int32_t>(cpu.Registers[0]);
		const int64_t denominator = static_cast<int32_t>(cpu.Registers[1]);
		if (!denominator)
		{
			// The BIOS shifts the denominator up until it passes half the
			// numerator, which zero never does unless the numerator is 0 or
			// +-1. Then one subtraction step leaves a quotient bit of 1.
			if (numerator < -1 || numerator > 1) return false;
			cpu.Registers[0] = numerator < 0 ? 0xFFFFFFFF : 1;
			cpu.Registers[1] = static_cast<uint32_t>(numerator);
			cpu.Registers[3] = 1;
			return true;
		}
		const int64_t quotient = numerator / denominator;
		cpu.Registers[0] = static_cast<uint32_t>(quotient);
		cpu.Registers[1] = static_cast<uint32_t>(numerator % denominator);
		cpu.Registers[3] = static_cast<uint32_t>(quotient < 0 ? -quotient : quotient);
		return true;
	}

	// The 32-bit product the BIOS's MUL gives, as a signed value.
	static int32_t Multiply(int32_t a, int32_t b)
	{
		return static_cast<int32_t>(static_cast<uint32_t>(a) * static_cast<uint32_t>(b));
	}

	struct ArcTanSteps
	{
		int32_t angle; // R0
		int32_t square; // -tan^2, left in R1
		int32_t series; // The polynomial, left in R3
	};

	// The BIOS evaluates arctan of a 1.14 fixed point tangent as tan times a
	// polynomial in -tan^2, with 14-bit fractions throughout. Angles are
	// 0x10000 to the turn.
	static ArcTanSteps ArcTanOf(int32_t tangent)
	{
		const int32_t square = -(Multiply(tangent, tangent) >> 14);
		int32_t series = (Multiply(0xA9, square) >> 14) + 0x390;
		for (const int32_t coefficient : { 0x91C, 0xFB6, 0x16AA, 0x2081, 0x3651, 0xA2F9 })
		{
			series = (Multiply(series, square) >> 14) + coefficient;
		}
		return { Multiply(tangent, series) >> 16, square, series };
	}

	static void ArcTan(Cpu& cpu)
	{
		const auto steps = ArcTanOf(static_cast<int32_t>(cpu.Registers[0]));
		cpu.Registers[0] = static_cast<uint32_t>(steps.angle);
		cpu.Registers[1] = static_cast<uint32_t>(steps.square);
		cpu.Registers[3] = static_cast<uint32_t>(steps.series);
	}

	// The angle of the point (R0, R1), from 0 to 0xFFFF. The BIOS takes the
	// arctan of the smaller coordinate over the larger, then adds the octant.
	static void ArcTan2(Cpu& cpu)
	{
		const auto x = static_cast<int32_t>(cpu.Registers[0]);
		const auto y = static_cast<int32_t>(cpu.Registers[1]);
		// The arctan of a / b, with R1 left as ArcTan leaves it.
		const auto arcTan = [&cpu](int32_t a, int32_t b)
		{
			const auto ratio = static_cast<int32_t>(int64_t(static_cast<int32_t>(static_cast<uint32_t>(a) << 14)) / b);
			const auto steps = ArcTanOf(ratio);
			cpu.Registers[1] = static_cast<uint32_t>(steps.square);
			return steps.angle;
		};

		int32_t angle;
		if (!y) angle = x >= 0 ? 0 : 0x8000;
		else if (!x) angle = y >= 0 ? 0x4000 : 0xC000;
		else if (y >= 0)
		{
			if (x >= 0 && x >= y) angle = arcTan(y, x);
			else if (x < 0 && -x >= y) angle = arcTan(y, x) + 0x8000;
			else angle = 0x4000 - arcTan(x, y);
		}
		else
		{
			if (x < 0 && -x > -y) angle = arcTan(y, x) + 0x8000;
			else if (x > 0 && x >= -y) angle = arcTan(y, x) + 0x10000;
			else angle = 0xC000 - arcTan(x, y);
		}
		cpu.Registers[0] = static_cast<uint16_t>(angle);
		// The BIOS leaves a pointer into itself in R3.
		cpu.Registers[3] = 0x170;
	}

	static void SquareRoot(Cpu& cpu)
	{
		// The largest root whose square fits in R0, bit by bit.
		const uint32_t value = cpu.Registers[0];
		uint32_t root = 0;
		for (uint32_t bit = 1u << 15; bit; bit >>= 1)
		{
			const uint32_t trial = root | bit;
			if (uint64_t(trial) * trial <= value) root = trial;
		}
		cpu.Registers[0] = root;
	}

	// The BIOS IRQ flags. The cartridge's IRQ handler sets the bits IntrWait checks.
	constexpr uint32_t BiosInterruptFlags = 0x03007FF8;
	constexpr uint32_t InterruptMasterEnable = 0x04000208;

	// Whether an IntrWait for the interrupts in mask has finished. If not, the
	// CPU halts and the SWI runs again once the IRQ it was waiting for returns.
	static bool IntrWait(Bus& bus, bool discard, uint16_t mask)
	{
		uint16_t flags = bus.ReadHalfword(BiosInterruptFlags).value();
		// Only the first run discards requests that came before the call.
		if (!bus.IntrWaitMask && discard) flags &= ~mask;
		bus.WriteHalfword(InterruptMasterEnable, 1);
		if (flags & mask)
		{
			bus.WriteHalfword(BiosInterruptFlags, flags & ~mask);
			bus.IntrWaitMask = 0;
			return true;
		}
		bus.WriteHalfword(BiosInterruptFlags, flags);
		bus.IntrWaitMask = mask;
		bus.Halt();
		return false;
	}

	// CpuSet and CpuFastSet copy nothing if their source starts or ends
	// outside RAM, I/O and the cartridge, which keeps the BIOS unreadable.
	static bool CanCopyFrom(uint32_t source, uint32_t bytes)
	{
		return (source & 0x0E000000) && ((source + bytes) & 0x0E000000);
	}

	// Copy or fill (bit 24) R2 bits 0-20 halfwords or words (bit 26) from R0 to R1.
	static bool CpuSet(Cpu& cpu, Bus& bus)
	{
		const uint32_t control = cpu.Registers[2];
		const uint32_t count = control & 0x1FFFFF;
		const bool fill = (control & (1u << 24)) != 0;
		const bool words = (control & (1u << 26)) != 0;
		uint32_t source = cpu.Registers[0];
		uint32_t destination = cpu.Registers[1];
		if (!CanCopyFrom(source, count * (words ? 4 : 2))) return true;

		for (uint32_t i = 0; i < count; ++i)
		{
			if (words)
			{
				// Word loads and stores ignore the low address bits, except on the save memory's 8-bit bus.
				const auto value = bus.LoadWord(source);
				if (!value || !bus.StoreWord(destination, *value)) return false;
			}
			else
			{
				// LDRH from an odd address rotates the halfword, so STRH stores its high byte.
				const auto value = bus.LoadHalfword(source);
				if (!value) return false;
				const auto stored = static_cast<uint16_t>((source & 1) ? *value >> 8 : *value);
				if (!bus.StoreHalfword(destination, stored)) return false;
			}
			if (!fill) source += words ? 4 : 2;
			destination += words ? 4 : 2;
		}
		return true;
	}

	// Copy or fill (bit 24) words from R0 to R1, 8 at a time: R2 bits 0-20
	// round up to a multiple of 8.
	static bool CpuFastSet(Cpu& cpu, Bus& bus)
	{
		const uint32_t control = cpu.Registers[2];
		const uint32_t count = ((control & 0x1FFFFF) + 7) & ~7u;
		const bool fill = (control & (1u << 24)) != 0;
		uint32_t source = cpu.Registers[0];
		uint32_t destination = cpu.Registers[1];
		if (!CanCopyFrom(source, count * 4)) return true;

		for (uint32_t i = 0; i < count; ++i)
		{
			const auto value = bus.LoadWord(source);
			if (!value || !bus.StoreWord(destination, *value)) return false;
			if (!fill) source += 4;
			destination += 4;
		}
		return true;
	}

	// Clear the memory and registers R0's bits select (GBATEK "RegisterRamReset").
	static void RegisterRamReset(Cpu& cpu, Bus& bus)
	{
		const uint32_t flags = cpu.Registers[0];
		const auto clear = [&bus](uint32_t start, uint32_t end)
		{
			for (uint32_t address = start; address < end; address += 4) bus.WriteWord(address, 0);
		};
		// The screen always goes into forced blank.
		bus.WriteHalfword(0x04000000, 0x80);
		if (flags & 0x01) clear(0x02000000, 0x02040000);
		// The top 512 bytes of IWRAM keep the stacks and the IRQ vector.
		if (flags & 0x02) clear(0x03000000, 0x03007E00);
		if (flags & 0x04) clear(0x05000000, 0x05000400);
		if (flags & 0x08) clear(0x06000000, 0x06018000);
		if (flags & 0x10) clear(0x07000000, 0x07000400);
		if (flags & 0x20)
		{
			for (uint32_t address = 0x04000120; address < 0x04000130; address += 2) bus.WriteHalfword(address, 0);
			bus.WriteHalfword(0x04000134, 0x8000);
			for (uint32_t address = 0x04000140; address < 0x0400015C; address += 2) bus.WriteHalfword(address, 0);
		}
		if (flags & 0x40)
		{
			// Sound registers take writes only while sound is on, and turning
			// it off clears them. The bias stays centred.
			bus.WriteHalfword(0x04000084, 0x80);
			for (uint32_t address = 0x04000060; address <= 0x04000084; address += 2) bus.WriteHalfword(address, 0);
			for (uint32_t address = 0x04000090; address < 0x040000A0; address += 2) bus.WriteHalfword(address, 0);
			bus.WriteHalfword(0x04000088, 0x200);
		}
		if (flags & 0x80)
		{
			for (uint32_t address = 0x04000002; address < 0x04000056; address += 2) bus.WriteHalfword(address, 0);
			// BG2 and BG3 get the identity transform: PA and PD are 1.0.
			for (const uint32_t address : { 0x04000020u, 0x04000026u, 0x04000030u, 0x04000036u }) bus.WriteHalfword(address, 0x100);
			for (uint32_t address = 0x040000B0; address < 0x040000E0; address += 2) bus.WriteHalfword(address, 0);
			for (uint32_t address = 0x04000100; address < 0x04000110; address += 2) bus.WriteHalfword(address, 0);
			bus.WriteHalfword(0x04000132, 0);
			bus.WriteHalfword(0x04000200, 0);
			bus.WriteHalfword(0x04000202, 0xFFFF);
			bus.WriteHalfword(0x04000204, 0);
			bus.WriteHalfword(0x04000208, 0);
		}
	}

	// The bytes a decompression writes, then stores them with byte stores
	// (WRAM) or halfword stores (VRAM, which ignores byte stores to OBJ tiles).
	static bool StoreDecompressed(Bus& bus, uint32_t destination, const std::vector<uint8_t>& data, bool halfwords)
	{
		if (!halfwords)
		{
			for (size_t i = 0; i < data.size(); ++i)
			{
				if (!bus.WriteByte(destination + static_cast<uint32_t>(i), data[i])) return false;
			}
			return true;
		}
		for (size_t i = 0; i < data.size(); i += 2)
		{
			const uint16_t value = static_cast<uint16_t>(data[i] | (i + 1 < data.size() ? data[i + 1] << 8 : 0));
			if (!bus.StoreHalfword(destination + static_cast<uint32_t>(i), value)) return false;
		}
		return true;
	}

	// LZ77: after the header word, each flag byte says for the next eight
	// blocks (high bit first) whether it is a literal byte or a two-byte
	// reference to 3-18 bytes 1-4096 bytes back.
	static bool Lz77UnComp(Cpu& cpu, Bus& bus, bool halfwords)
	{
		uint32_t source = cpu.Registers[0];
		const auto header = bus.LoadWord(source);
		if (!header) return false;
		const uint32_t size = *header >> 8;
		source += 4;
		std::vector<uint8_t> data;
		data.reserve(size);
		const auto next = [&bus, &source]() { return bus.ReadByte(source++).value_or(0); };
		while (data.size() < size)
		{
			const uint8_t flags = next();
			for (int block = 7; block >= 0 && data.size() < size; --block)
			{
				if (!(flags & (1 << block)))
				{
					data.push_back(next());
					continue;
				}
				const uint8_t high = next();
				const uint8_t low = next();
				const size_t length = (high >> 4) + 3;
				const size_t distance = (((high & 0xF) << 8) | low) + 1;
				for (size_t i = 0; i < length && data.size() < size; ++i)
				{
					data.push_back(distance <= data.size() ? data[data.size() - distance] : 0);
				}
			}
		}
		return StoreDecompressed(bus, cpu.Registers[1], data, halfwords);
	}

	// Run length: each flag byte gives 1-128 literal bytes, or with bit 7
	// set one byte repeated 3-130 times.
	static bool RlUnComp(Cpu& cpu, Bus& bus, bool halfwords)
	{
		uint32_t source = cpu.Registers[0];
		const auto header = bus.LoadWord(source);
		if (!header) return false;
		const uint32_t size = *header >> 8;
		source += 4;
		std::vector<uint8_t> data;
		data.reserve(size);
		const auto next = [&bus, &source]() { return bus.ReadByte(source++).value_or(0); };
		while (data.size() < size)
		{
			const uint8_t flag = next();
			if (flag & 0x80)
			{
				const uint8_t value = next();
				for (int i = 0; i < (flag & 0x7F) + 3 && data.size() < size; ++i) data.push_back(value);
			}
			else
			{
				for (int i = 0; i < (flag & 0x7F) + 1 && data.size() < size; ++i) data.push_back(next());
			}
		}
		return StoreDecompressed(bus, cpu.Registers[1], data, halfwords);
	}

	// Huffman: a tree of byte nodes after the header, then the bit stream in
	// words, high bit first. Each leaf gives 4 or 8 bits of output.
	static bool HuffUnComp(Cpu& cpu, Bus& bus)
	{
		const uint32_t source = cpu.Registers[0];
		const auto header = bus.LoadWord(source);
		if (!header) return false;
		const uint32_t bits = *header & 15;
		if (bits != 4 && bits != 8) return false;
		const uint32_t size = *header >> 8;
		const uint32_t tree = source + 5;
		uint32_t stream = source + 4 + (bus.ReadByte(source + 4).value_or(0) + 1) * 2;
		std::vector<uint8_t> data;
		data.reserve(size);
		uint32_t node = tree;
		uint32_t output = 0;
		uint32_t outputBits = 0;
		while (data.size() < size)
		{
			const auto word = bus.LoadWord(stream);
			if (!word) return false;
			stream += 4;
			for (int bit = 31; bit >= 0 && data.size() < size; --bit)
			{
				const uint8_t current = bus.ReadByte(node).value_or(0);
				const bool right = (*word >> bit) & 1;
				const uint32_t child = (node & ~1u) + (current & 0x3F) * 2 + 2 + right;
				if (!(current & (right ? 0x40 : 0x80)))
				{
					node = child;
					continue;
				}
				output |= uint32_t(bus.ReadByte(child).value_or(0) & ((1u << bits) - 1)) << outputBits;
				outputBits += bits;
				node = tree;
				if (outputBits == 32)
				{
					for (int i = 0; i < 4; ++i) data.push_back(static_cast<uint8_t>(output >> (8 * i)));
					output = outputBits = 0;
				}
			}
		}
		for (size_t i = 0; i < data.size(); i += 4)
		{
			uint32_t value = 0;
			for (size_t j = 0; j < 4 && i + j < data.size(); ++j) value |= uint32_t(data[i + j]) << (8 * j);
			if (!bus.StoreWord(cpu.Registers[1] + static_cast<uint32_t>(i), value)) return false;
		}
		return true;
	}

	// Widen 1, 2, 4 or 8 bit units to 1-32 bit units, adding an offset to
	// non-zero units (or all of them with bit 31 of the offset set).
	static bool BitUnPack(Cpu& cpu, Bus& bus)
	{
		const uint32_t info = cpu.Registers[2];
		const uint32_t length = bus.ReadHalfword(info & ~1u).value_or(0);
		const uint32_t sourceWidth = bus.ReadByte(info + 2).value_or(0);
		const uint32_t destinationWidth = bus.ReadByte(info + 3).value_or(0);
		const uint32_t offset = bus.LoadWord(info + 4).value_or(0);
		if (!sourceWidth || sourceWidth > 8 || !destinationWidth || destinationWidth > 32) return false;
		uint32_t source = cpu.Registers[0];
		uint32_t destination = cpu.Registers[1];
		uint32_t output = 0;
		uint32_t outputBits = 0;
		for (uint32_t i = 0; i < length; ++i)
		{
			const uint8_t byte = bus.ReadByte(source++).value_or(0);
			for (uint32_t bit = 0; bit < 8; bit += sourceWidth)
			{
				uint32_t unit = (byte >> bit) & ((1u << sourceWidth) - 1);
				if (unit || (offset & 0x80000000u)) unit += offset & 0x7FFFFFFF;
				output |= (destinationWidth == 32 ? unit : unit & ((1u << destinationWidth) - 1)) << outputBits;
				outputBits += destinationWidth;
				if (outputBits == 32)
				{
					if (!bus.StoreWord(destination, output)) return false;
					destination += 4;
					output = outputBits = 0;
				}
			}
		}
		return true;
	}

	// sin(i / 256 of a turn) in 1.14 fixed point, as the BIOS's table holds it.
	static int32_t Sine(uint32_t index)
	{
		static const auto table = []
		{
			std::array<int16_t, 256> values = {};
			for (size_t i = 0; i < values.size(); ++i)
			{
				values[i] = static_cast<int16_t>(std::lround(std::sin(i * 6.283185307179586 / 256) * 0x4000));
			}
			return values;
		}();
		return table[index & 255];
	}

	struct AffineMatrix
	{
		int32_t pa, pb, pc, pd;
	};

	// Scale (8.8) then rotate by the top byte of the angle.
	static AffineMatrix Rotation(int16_t scaleX, int16_t scaleY, uint16_t angle)
	{
		const int32_t sine = Sine(angle >> 8);
		const int32_t cosine = Sine((angle >> 8) + 64);
		return { (scaleX * cosine) >> 14, -((scaleX * sine) >> 14), (scaleY * sine) >> 14, (scaleY * cosine) >> 14 };
	}

	// R2 sets of a 20-byte source (centre in the texture, centre on the
	// screen, scale and angle) to BG2PA-BG2Y style 16-byte results.
	static void BgAffineSet(Cpu& cpu, Bus& bus)
	{
		uint32_t source = cpu.Registers[0];
		uint32_t destination = cpu.Registers[1];
		for (uint32_t i = 0; i < cpu.Registers[2]; ++i)
		{
			const auto originX = static_cast<int32_t>(bus.LoadWord(source).value_or(0));
			const auto originY = static_cast<int32_t>(bus.LoadWord(source + 4).value_or(0));
			const auto half = [&bus](uint32_t address) { return static_cast<int16_t>(bus.LoadHalfword(address).value_or(0)); };
			const int32_t screenX = half(source + 8);
			const int32_t screenY = half(source + 10);
			const auto matrix = Rotation(half(source + 12), half(source + 14), static_cast<uint16_t>(half(source + 16)));
			bus.StoreHalfword(destination, static_cast<uint16_t>(matrix.pa));
			bus.StoreHalfword(destination + 2, static_cast<uint16_t>(matrix.pb));
			bus.StoreHalfword(destination + 4, static_cast<uint16_t>(matrix.pc));
			bus.StoreHalfword(destination + 6, static_cast<uint16_t>(matrix.pd));
			bus.StoreWord(destination + 8, static_cast<uint32_t>(originX - (matrix.pa * screenX + matrix.pb * screenY)));
			bus.StoreWord(destination + 12, static_cast<uint32_t>(originY - (matrix.pc * screenX + matrix.pd * screenY)));
			source += 20;
			destination += 16;
		}
	}

	// R2 sets of an 8-byte source (scale and angle) to PA-PD, R3 bytes apart.
	static void ObjAffineSet(Cpu& cpu, Bus& bus)
	{
		uint32_t source = cpu.Registers[0];
		uint32_t destination = cpu.Registers[1];
		const uint32_t stride = cpu.Registers[3];
		for (uint32_t i = 0; i < cpu.Registers[2]; ++i)
		{
			const auto half = [&bus](uint32_t address) { return static_cast<int16_t>(bus.LoadHalfword(address).value_or(0)); };
			const auto matrix = Rotation(half(source), half(source + 2), static_cast<uint16_t>(half(source + 4)));
			bus.StoreHalfword(destination, static_cast<uint16_t>(matrix.pa));
			bus.StoreHalfword(destination + stride, static_cast<uint16_t>(matrix.pb));
			bus.StoreHalfword(destination + 2 * stride, static_cast<uint16_t>(matrix.pc));
			bus.StoreHalfword(destination + 3 * stride, static_cast<uint16_t>(matrix.pd));
			source += 8;
			destination += 4 * stride;
		}
	}

	// The BIOS moves SOUNDBIAS to 0x200 (R0 set) or 0 a step at a time. The
	// result is the same once it settles.
	static void SoundBias(Cpu& cpu, Bus& bus)
	{
		const uint16_t bias = bus.ReadHalfword(0x04000088).value_or(0);
		bus.WriteHalfword(0x04000088, static_cast<uint16_t>((bias & ~0x3FEu) | (cpu.Registers[0] ? 0x200 : 0)));
	}

	// The rate to play a sound at for a MIDI key: the frequency in the header
	// at R0 (offset 4) is for key 180, and each key below is a semitone lower.
	// R1 is the key and R2 a fraction of a semitone in 256ths.
	static void MidiKey2Freq(Cpu& cpu, Bus& bus)
	{
		// The semitones of an octave, as 1.31 fixed point.
		static constexpr std::array<uint32_t, 12> Semitones = {
			2147483648, 2275179671, 2410468894, 2553802834, 2705659852, 2866546760,
			3037000500, 3217589947, 3408917802, 3611622603, 3826380858, 4053909305,
		};
		constexpr uint32_t HighestKey = 178;
		uint32_t key = static_cast<uint8_t>(cpu.Registers[1]);
		uint32_t fraction = static_cast<uint8_t>(cpu.Registers[2]);
		if (key > HighestKey)
		{
			key = HighestKey;
			fraction = 0xFF;
		}
		const auto scale = [](uint32_t semitone) { return Semitones[semitone % 12] >> (14 - semitone / 12); };
		const uint32_t low = scale(key);
		const uint32_t step = static_cast<uint32_t>((uint64_t(scale(key + 1) - low) * (fraction << 24)) >> 32);
		const uint32_t frequency = bus.LoadWord(cpu.Registers[0] + 4).value_or(0);
		cpu.Registers[0] = static_cast<uint32_t>((uint64_t(frequency) * (low + step)) >> 32);
	}

	bool SoftwareInterrupt(Cpu& cpu, Bus& bus, uint8_t function)
	{
		// The BIOS functions run here rather than as BIOS code, so the
		// caller's registers and stack are left as the BIOS would leave them.
		switch (function)
		{
			case 0x01:
				RegisterRamReset(cpu, bus);
				break;
			case 0x02:
				bus.Halt();
				break;
			case 0x05:
				// VBlankIntrWait is IntrWait(1, 1).
				cpu.Registers[0] = cpu.Registers[1] = 1;
				[[fallthrough]];
			case 0x04:
				if (!IntrWait(bus, cpu.Registers[0] != 0, static_cast<uint16_t>(cpu.Registers[1]))) return true;
				break;
			case 0x06:
				if (!Divide(cpu)) return false;
				break;
			case 0x07:
				// DivArm is Div with the numerator and denominator swapped.
				std::swap(cpu.Registers[0], cpu.Registers[1]);
				if (!Divide(cpu)) return false;
				break;
			case 0x08:
				SquareRoot(cpu);
				break;
			case 0x09:
				ArcTan(cpu);
				break;
			case 0x0A:
				ArcTan2(cpu);
				break;
			case 0x0B:
				if (!CpuSet(cpu, bus)) return false;
				break;
			case 0x0C:
				if (!CpuFastSet(cpu, bus)) return false;
				break;
			case 0x0E:
				BgAffineSet(cpu, bus);
				break;
			case 0x0F:
				ObjAffineSet(cpu, bus);
				break;
			case 0x10:
				if (!BitUnPack(cpu, bus)) return false;
				break;
			case 0x11:
			case 0x12:
				if (!Lz77UnComp(cpu, bus, function == 0x12)) return false;
				break;
			case 0x13:
				if (!HuffUnComp(cpu, bus)) return false;
				break;
			case 0x14:
			case 0x15:
				if (!RlUnComp(cpu, bus, function == 0x15)) return false;
				break;
			case 0x19:
				SoundBias(cpu, bus);
				break;
			case 0x1F:
				MidiKey2Freq(cpu, bus);
				break;
			default:
				return false;
		}
		bus.LeaveBios(BiosSwiExit);
		cpu.ProgramCounter += cpu.InstructionSize();
		return true;
	}
}
