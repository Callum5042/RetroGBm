// From the repository root: c++ -std=c++20 -pthread Android/tests/DisplayFramesTests.cpp -o /tmp/frame-test && /tmp/frame-test
#include "../app/src/main/cpp/DisplayFrames.h"
#include <algorithm>
#include <atomic>
#include <cassert>
#include <thread>
#include <vector>

int main() {
    DisplayFrames frames;
    std::vector<uint32_t> source(DisplayFrames::MaxPixels), copy(source.size());
    const auto bytes = copy.size() * sizeof(copy[0]);
    assert(!frames.Copy(0, copy.data(), bytes));
    assert(!frames.Publish(nullptr, 160, 144));
    assert(!frames.Publish(source.data(), 257, 224));
    assert(!frames.Publish(source.data(), 160, -1));

    uint64_t previous = 0;
    for (auto [w, h] : {std::pair{160, 144}, {256, 224}, {240, 160}, {160, 144}}) {
        for (int i = 0; i < w * h; ++i) source[i] = i + 1;
        assert(frames.Publish(source.data(), w, h));
        std::fill(source.begin(), source.end(), 0); // the producer immediately reuses its pixels
        assert(!frames.Copy(previous, copy.data(), w * h * 4 - 1));
        auto ticket = frames.Copy(previous, copy.data(), bytes);
        assert(ticket && ticket != previous);
        assert(((ticket >> 16) & 0xffff) == unsigned(w) && (ticket & 0xffff) == unsigned(h));
        for (int i = 0; i < w * h; ++i) assert(copy[i] == unsigned(i + 1));
        assert(!frames.Copy(ticket, copy.data(), bytes)); // no redundant upload
        assert(frames.Copy(0, copy.data(), bytes) == ticket); // redraw paused frame in a new context
        previous = ticket;
    }
    frames.Clear();
    auto reset = frames.Copy(previous, copy.data(), bytes);
    assert(reset && uint32_t(reset) == 0);

    // Latest frame may skip numbers but must never tear across a concurrent publication.
    std::atomic<bool> done = false;
    std::thread producer([&] {
        for (uint32_t i = 1; i <= 2000; ++i) {
            std::fill(source.begin(), source.end(), i);
            assert(frames.Publish(source.data(), 256, 224));
        }
        done = true;
    });
    uint32_t value = 0;
    auto last = reset;
    do {
        const auto id = frames.Copy(last, copy.data(), bytes);
        if (id) {
            assert(copy.front() > value);
            value = copy.front();
            assert(std::all_of(copy.begin(), copy.end(), [value](auto p) { return p == value; }));
            last = id;
        }
        std::this_thread::yield();
    } while (!done || value != 2000);
    producer.join();
}
