#pragma once
#include <cstdint>
#include <istream>
#include <ostream>
#include <stdexcept>
#include <type_traits>
#include <vector>

// Fixed-width little-endian fields; never persist object layout or pointers.
namespace VideoState
{
template<class T> void Write(std::ostream& out, T value)
{
    static_assert(std::is_integral_v<T>);
    uint64_t bits = static_cast<uint64_t>(value);
    for (size_t i = 0; i < sizeof(T); ++i) out.put(static_cast<char>(bits >> (i * 8)));
    if (!out) throw std::runtime_error("Unable to write video state");
}
template<class T> void Read(std::istream& in, T& value)
{
    static_assert(std::is_integral_v<T>);
    uint64_t bits = 0;
    for (size_t i = 0; i < sizeof(T); ++i)
    {
        int byte = in.get();
        if (byte == std::char_traits<char>::eof()) throw std::runtime_error("Truncated video state");
        bits |= uint64_t(static_cast<uint8_t>(byte)) << (i * 8);
    }
    value = static_cast<T>(bits);
}

// A length-prefixed block of bytes
inline void WriteBlock(std::ostream& out, const std::vector<uint8_t>& data)
{
    Write(out, static_cast<uint32_t>(data.size()));
    out.write(reinterpret_cast<const char*>(data.data()), data.size());
    if (!out) throw std::runtime_error("Unable to write video state");
}

// Reads a block into a buffer whose size is fixed by the hardware or cartridge, so the stored length must match it.
// TSize is the width of the stored length; older formats used int or size_t
template<class TSize = uint32_t> void ReadBlock(std::istream& in, std::vector<uint8_t>& data)
{
    TSize size;
    Read(in, size);
    if (static_cast<uint64_t>(size) != data.size()) throw std::runtime_error("Invalid state block size");

    in.read(reinterpret_cast<char*>(data.data()), data.size());
    if (!in) throw std::runtime_error("Truncated video state");
}
}
