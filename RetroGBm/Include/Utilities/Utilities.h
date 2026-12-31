#include <cstdint>
#include <string>

namespace Utilities
{
	std::string ConvertToString(const std::wstring& str);

	std::wstring ConvertToWString(const std::string& str);

	// "1 minute", "5 minutes"
	std::wstring CountOf(int64_t count, const std::wstring& unit);

	// "F5", "Space", or "Not set" for 0
	std::wstring GetKeyName(int vk);
}