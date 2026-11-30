#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

// Rewind history: emulator states, oldest first. Only the newest state is kept whole. Each older one is stored as the
// run-length encoded XOR against the state after it, as states a few frames apart differ in few bytes.
class RewindBuffer
{
public:
	RewindBuffer() = default;
	RewindBuffer(size_t max_states, size_t max_bytes);

	// The oldest states are dropped to keep within both limits
	void SetLimits(size_t max_states, size_t max_bytes);

	void Push(std::vector<uint8_t> state);

	// Takes the newest state off, false when there are none left
	bool Pop(std::vector<uint8_t>& state);

	void Clear();

	inline size_t Count() const { return m_Deltas.size() + (m_HasNewest ? 1 : 0); }
	inline size_t MemoryUsed() const { return m_Newest.size() + m_DeltaBytes; }

	static std::vector<uint8_t> Encode(const std::vector<uint8_t>& from, const std::vector<uint8_t>& to);
	static std::vector<uint8_t> Decode(const std::vector<uint8_t>& from, const std::vector<uint8_t>& delta);

private:
	size_t m_MaxStates = 0;
	size_t m_MaxBytes = 0;

	std::vector<uint8_t> m_Newest;
	bool m_HasNewest = false;

	// m_Deltas.back() turns m_Newest into the state before it
	std::deque<std::vector<uint8_t>> m_Deltas;
	size_t m_DeltaBytes = 0;

	void Trim();
};
