// c++ -std=c++20 -pthread Android/tests/DisplayFramesTests.cpp -o /tmp/frame-test && /tmp/frame-test
#include "../app/src/main/cpp/DisplayFrames.h"
#include <algorithm>
#include <cassert>
#include <thread>
#include <vector>

int main() {
    DisplayFrames frames;
    std::vector<uint32_t> source(frames.MaxPixels), copy(frames.MaxPixels);
    const auto bytes = copy.size() * sizeof(uint32_t);
    assert(!frames.Copy(copy.data(), bytes).width);
    assert(!frames.Publish(source.data(), 257, 224));
    for (auto [w, h] : {std::pair{160, 144}, {256, 224}, {240, 160}}) {
        std::fill(source.begin(), source.end(), 42);
        assert(frames.Publish(source.data(), w, h));
        std::fill(source.begin(), source.end(), 0); // The core reuses its own pixels.
        assert(!frames.Copy(copy.data(), w * h * 4 - 1).width);
        const auto size = frames.Copy(copy.data(), bytes);
        assert(size.width == w && size.height == h);
        assert(std::all_of(copy.begin(), copy.begin() + w * h, [](auto p) { return p == 42; }));
    }
    frames.Clear();
    assert(!frames.Copy(copy.data(), bytes).width);

    // Emulation may outrun the GL thread, but a copy must never mix frames.
    std::thread producer([&] {
        for (uint32_t i = 1; i <= 2000; ++i) {
            std::fill(source.begin(), source.end(), i);
            assert(frames.Publish(source.data(), 256, 224));
        }
    });
    do {
        if (!frames.Copy(copy.data(), bytes).width) continue;
        assert(std::all_of(copy.begin(), copy.end(), [&](auto p) { return p == copy.front(); }));
    } while (copy.front() != 2000);
    producer.join();
}
