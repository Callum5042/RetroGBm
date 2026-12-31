#pragma once

#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>

namespace RetroSave
{
	// Reserve a private sibling directory so concurrent writers never share a temp file.
	template<class Writer>
	void WriteAtomically(const std::filesystem::path& target, Writer write)
	{
		namespace fs = std::filesystem;
		static std::atomic<unsigned> next{0};
		fs::path staging;
		do {
			staging = target.parent_path() / (".retrogbm-tmp-" + std::to_string(next++));
		} while (!fs::create_directory(staging));

		const auto part = staging / "data";
		std::error_code ignored;
		try
		{
			std::ofstream file;
			file.exceptions(std::ios::badbit | std::ios::failbit);
			file.open(part, std::ios::binary);
			write(file);
			file.close(); // A buffered write may fail here, not during serialization.
			fs::rename(part, target);
		}
		catch (...)
		{
			fs::remove(part, ignored);
			fs::remove(staging, ignored);
			throw;
		}
		fs::remove(staging, ignored);
	}
}
