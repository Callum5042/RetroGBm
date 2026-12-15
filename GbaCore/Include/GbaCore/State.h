#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <istream>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace Gba::State
{
	// A save state that can't be read: cut short, or holding values the
	// emulator can't be in.
	class InvalidState : public std::runtime_error
	{
	public:
		using std::runtime_error::runtime_error;
	};

	// Each component lists its fields once, in a Serialize function that
	// takes a Writer when saving and a Reader when loading, so the two can't
	// drift apart. Fields are little-endian at the width of their type, so
	// states move between 32-bit and 64-bit builds as long as no field is a
	// size_t or long, which change width between them: store those with As.
	template<class T>
	constexpr bool IsPortable = std::is_integral_v<T> || std::is_enum_v<T>;

	// The unsigned integer a field's bits are kept in.
	template<class T> struct Underlying { using Type = T; };
	template<class T> requires std::is_enum_v<T> struct Underlying<T> { using Type = std::underlying_type_t<T>; };
	template<class T> using UnsignedBits = std::make_unsigned_t<typename Underlying<T>::Type>;

	class Writer
	{
	public:
		explicit Writer(std::ostream& out) : m_Out(out) {}

		template<class T> requires IsPortable<T>
		void operator()(const T& value)
		{
			if constexpr (std::is_same_v<T, bool>)
			{
				Put(uint8_t(value ? 1 : 0));
			}
			else
			{
				Put(value);
			}
		}

		template<class T, std::size_t N>
		void operator()(const std::array<T, N>& values) { Range(values.data(), N); }

		// A vector whose size the hardware fixes.
		template<class T>
		void operator()(const std::vector<T>& values) { Range(values.data(), values.size()); }

		template<class T>
		void operator()(const std::optional<T>& value)
		{
			(*this)(value.has_value());
			if (value) (*this)(*value);
		}

		// A field kept as another width.
		template<class TStored, class T>
		void As(const T& value) { (*this)(static_cast<TStored>(value)); }

		// Bytes whose length varies, up to maxSize.
		void Block(const std::vector<uint8_t>& data, std::size_t /*maxSize*/)
		{
			Put(static_cast<uint32_t>(data.size()));
			Write(data.data(), data.size());
		}

	private:
		std::ostream& m_Out;

		template<class T>
		void Put(T value)
		{
			using Bits = UnsignedBits<T>;
			const auto bits = static_cast<Bits>(value);
			std::array<char, sizeof(T)> bytes;
			for (std::size_t i = 0; i < sizeof(T); ++i) bytes[i] = static_cast<char>(bits >> (i * 8));
			Write(bytes.data(), bytes.size());
		}

		template<class T>
		void Range(const T* values, std::size_t count)
		{
			if constexpr (sizeof(T) == 1 && std::is_integral_v<T> && !std::is_same_v<T, bool>)
			{
				Write(values, count);
			}
			else
			{
				for (std::size_t i = 0; i < count; ++i) (*this)(values[i]);
			}
		}

		void Write(const void* data, std::size_t size)
		{
			m_Out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
			if (!m_Out) throw std::runtime_error("Unable to write the save state");
		}
	};

	class Reader
	{
	public:
		explicit Reader(std::istream& in) : m_In(in) {}

		template<class T> requires IsPortable<T>
		void operator()(T& value)
		{
			if constexpr (std::is_same_v<T, bool>)
			{
				uint8_t byte = 0;
				Get(byte);
				if (byte > 1) throw InvalidState("Invalid flag in the save state");
				value = byte != 0;
			}
			else
			{
				Get(value);
			}
		}

		template<class T, std::size_t N>
		void operator()(std::array<T, N>& values) { Range(values.data(), N); }

		// A vector whose size the hardware fixes: it keeps its size.
		template<class T>
		void operator()(std::vector<T>& values) { Range(values.data(), values.size()); }

		template<class T>
		void operator()(std::optional<T>& value)
		{
			bool present = false;
			(*this)(present);
			if (!present)
			{
				value.reset();
				return;
			}
			T contents{};
			(*this)(contents);
			value = contents;
		}

		template<class TStored, class T>
		void As(T& value)
		{
			TStored stored{};
			(*this)(stored);
			value = static_cast<T>(stored);
		}

		void Block(std::vector<uint8_t>& data, std::size_t maxSize)
		{
			uint32_t size = 0;
			Get(size);
			if (size > maxSize) throw InvalidState("Invalid block size in the save state");
			data.resize(size);
			Read(data.data(), size);
		}

	private:
		std::istream& m_In;

		template<class T>
		void Get(T& value)
		{
			using Bits = UnsignedBits<T>;
			std::array<unsigned char, sizeof(T)> bytes;
			Read(bytes.data(), bytes.size());
			Bits bits = 0;
			for (std::size_t i = 0; i < sizeof(T); ++i) bits |= static_cast<Bits>(Bits(bytes[i]) << (i * 8));
			value = static_cast<T>(bits);
		}

		template<class T>
		void Range(T* values, std::size_t count)
		{
			if constexpr (sizeof(T) == 1 && std::is_integral_v<T> && !std::is_same_v<T, bool>)
			{
				Read(values, count);
			}
			else
			{
				for (std::size_t i = 0; i < count; ++i) (*this)(values[i]);
			}
		}

		void Read(void* data, std::size_t size)
		{
			m_In.read(static_cast<char*>(data), static_cast<std::streamsize>(size));
			if (m_In.gcount() != static_cast<std::streamsize>(size)) throw InvalidState("The save state is cut short");
		}
	};
}
