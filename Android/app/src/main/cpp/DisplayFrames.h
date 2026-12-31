#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <mutex>

// Core pixel storage is only valid during Draw. Keep one complete frame for the GL thread.
class DisplayFrames {
public:
    struct Size { int width = 0, height = 0; };
    static constexpr size_t MaxPixels = 256 * 224;

    bool Publish(const void* pixels, int width, int height) {
        if (!pixels || width <= 0 || height <= 0 || width > 256 || height > 224) return false;
        std::lock_guard lock(mutex);
        std::memcpy(latest.data(), pixels, width * height * sizeof(uint32_t));
        size = {width, height};
        return true;
    }

    void Clear() {
        std::lock_guard lock(mutex);
        size = {};
    }

    Size Copy(void* destination, size_t capacity) {
        std::lock_guard lock(mutex);
        const size_t bytes = size.width * size.height * sizeof(uint32_t);
        if (!bytes || !destination || capacity < bytes) return {};
        std::memcpy(destination, latest.data(), bytes);
        return size;
    }

private:
    std::mutex mutex;
    std::array<uint32_t, MaxPixels> latest;
    Size size;
};
