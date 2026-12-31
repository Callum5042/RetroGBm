#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <mutex>

// The core owns its pixels only until Draw returns. Keep the newest complete frame;
// neither the UI nor the GL driver is called under this lock.
class DisplayFrames {
public:
    static constexpr size_t MaxPixels = 256 * 224;

    bool Publish(const void* pixels, int width, int height) {
        if (!pixels || width <= 0 || height <= 0 || width > 256 || height > 224) return false;
        std::lock_guard lock(mutex);
        std::memcpy(latest.data(), pixels, width * height * sizeof(uint32_t));
        changeSize(width, height);
        return true;
    }
    void Clear() {
        std::lock_guard lock(mutex);
        changeSize(0, 0);
    }
    // Upper half is a revision; lower half contains width:height. Zero means unchanged.
    uint64_t Copy(uint64_t previous, void* destination, size_t capacity) {
        std::lock_guard lock(mutex);
        if (!ticket || previous == ticket || !destination || capacity < bytes) return 0;
        std::memcpy(destination, latest.data(), bytes);
        return ticket;
    }
private:
    void changeSize(int width, int height) {
        // Never publish the zero sentinel on revision wrap.
        if (++revision == 0) ++revision;
        ticket = (uint64_t(revision) << 32) | (uint32_t(width) << 16) | uint32_t(height);
        bytes = size_t(width * height) * sizeof(uint32_t);
    }
    std::mutex mutex;
    std::array<uint32_t, MaxPixels> latest{};
    uint32_t revision{};
    uint64_t ticket{};
    size_t bytes{};
};
