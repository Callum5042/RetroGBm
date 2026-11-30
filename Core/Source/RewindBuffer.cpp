#include "RetroGBm/Pch.h"
#include "RetroGBm/RewindBuffer.h"

#include <stdexcept>

namespace
{
	// Runs of fewer zero bytes than this stay inside a literal run, as a new run costs at least 2 bytes
	constexpr size_t MinZeroRun = 4;

	void WriteVarint(std::vector<uint8_t>& out, size_t value)
	{
		while (value >= 0x80)
		{
			out.push_back(static_cast<uint8_t>(value | 0x80));
			value >>= 7;
		}

		out.push_back(static_cast<uint8_t>(value));
	}

	size_t ReadVarint(const std::vector<uint8_t>& in, size_t& position)
	{
		size_t value = 0;
		for (int shift = 0; shift < 64; shift += 7)
		{
			if (position >= in.size())
			{
				throw std::runtime_error("Invalid rewind delta");
			}

			uint8_t byte = in[position++];
			value |= size_t(byte & 0x7F) << shift;
			if ((byte & 0x80) == 0)
			{
				return value;
			}
		}

		throw std::runtime_error("Invalid rewind delta");
	}

	inline uint8_t ByteAt(const std::vector<uint8_t>& data, size_t index)
	{
		return index < data.size() ? data[index] : 0;
	}
}

RewindBuffer::RewindBuffer(size_t max_states, size_t max_bytes) : m_MaxStates(max_states), m_MaxBytes(max_bytes)
{
}

void RewindBuffer::SetLimits(size_t max_states, size_t max_bytes)
{
	m_MaxStates = max_states;
	m_MaxBytes = max_bytes;
	Trim();
}

void RewindBuffer::Push(std::vector<uint8_t> state)
{
	if (m_HasNewest)
	{
		std::vector<uint8_t> delta = Encode(state, m_Newest);
		m_DeltaBytes += delta.size();
		m_Deltas.push_back(std::move(delta));
	}

	m_Newest = std::move(state);
	m_HasNewest = true;
	Trim();
}

bool RewindBuffer::Pop(std::vector<uint8_t>& state)
{
	if (!m_HasNewest)
	{
		return false;
	}

	state = std::move(m_Newest);
	if (m_Deltas.empty())
	{
		m_Newest.clear();
		m_HasNewest = false;
		return true;
	}

	m_Newest = Decode(state, m_Deltas.back());
	m_DeltaBytes -= m_Deltas.back().size();
	m_Deltas.pop_back();
	return true;
}

void RewindBuffer::Clear()
{
	m_Newest.clear();
	m_HasNewest = false;
	m_Deltas.clear();
	m_DeltaBytes = 0;
}

void RewindBuffer::Trim()
{
	while (!m_Deltas.empty() && (Count() > m_MaxStates || MemoryUsed() > m_MaxBytes))
	{
		m_DeltaBytes -= m_Deltas.front().size();
		m_Deltas.pop_front();
	}
}

// Format: the length of `to`, then pairs of (zero run, literal run) lengths as varints, each literal run followed by its
// bytes. A byte is `to` XOR `from`, where bytes past the end of `from` count as 0. Bytes after the last pair are 0.
std::vector<uint8_t> RewindBuffer::Encode(const std::vector<uint8_t>& from, const std::vector<uint8_t>& to)
{
	std::vector<uint8_t> out;
	WriteVarint(out, to.size());

	size_t i = 0;
	while (i < to.size())
	{
		size_t zero_start = i;
		while (i < to.size() && (to[i] ^ ByteAt(from, i)) == 0)
		{
			++i;
		}

		if (i == to.size())
		{
			break;
		}

		// The literal run ends at the next long enough run of zeros
		size_t literal_start = i;
		size_t zeros = 0;
		while (i < to.size() && zeros < MinZeroRun)
		{
			zeros = (to[i] ^ ByteAt(from, i)) == 0 ? zeros + 1 : 0;
			++i;
		}

		size_t literal_end = i - zeros;
		i = literal_end;

		WriteVarint(out, literal_start - zero_start);
		WriteVarint(out, literal_end - literal_start);
		for (size_t n = literal_start; n < literal_end; ++n)
		{
			out.push_back(to[n] ^ ByteAt(from, n));
		}
	}

	return out;
}

std::vector<uint8_t> RewindBuffer::Decode(const std::vector<uint8_t>& from, const std::vector<uint8_t>& delta)
{
	size_t position = 0;
	const size_t size = ReadVarint(delta, position);

	std::vector<uint8_t> out(size);
	std::copy_n(from.begin(), std::min(size, from.size()), out.begin());

	size_t i = 0;
	while (position < delta.size())
	{
		i += ReadVarint(delta, position);
		size_t literal = ReadVarint(delta, position);
		if (i + literal > size || position + literal > delta.size())
		{
			throw std::runtime_error("Invalid rewind delta");
		}

		for (size_t n = 0; n < literal; ++n, ++i)
		{
			out[i] ^= delta[position++];
		}
	}

	return out;
}
