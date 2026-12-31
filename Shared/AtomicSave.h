#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>

namespace RetroSave
{
	// No writer opens or removes the last good file. Use an exclusively-created sibling
	// directory (portable to Windows/Android) so overlapping writers cannot share a temp file.
	// Commit is one same-filesystem rename after a *checked close*. Errors leave the old slot.
	// This is atomic replacement, not a guarantee against device/hardware power loss.
	template <class Writer>
	void WriteAtomically(const std::filesystem::path& target, Writer write)
	{
		namespace fs = std::filesystem;
		static std::atomic<uint64_t> count{0};
		const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
		fs::path staging;
		for (unsigned attempt = 0; attempt != 64; ++attempt)
		{
			auto candidate = target.parent_path() / (".retrogbm-tmp-" + std::to_string(stamp) +
				"-" + std::to_string(count.fetch_add(1, std::memory_order_relaxed)));
			if (fs::create_directory(candidate)) { staging = candidate; break; }
		}
		if (staging.empty()) throw std::runtime_error("Could not create a temporary save file");
		const auto part = staging / "data";
		struct Cleanup
		{
			const fs::path& part;
			const fs::path& staging;
			~Cleanup() { std::error_code ec; fs::remove(part, ec); fs::remove(staging, ec); }
		} cleanup{part, staging};

		std::ofstream stream;
		stream.exceptions(std::ios::badbit | std::ios::failbit);
		stream.open(part, std::ios::binary | std::ios::trunc);
		write(stream);
		stream.flush();
		stream.close();
		fs::rename(part, target);
	}
}
