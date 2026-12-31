#include "Utilities/Utilities.h"
#include <Windows.h>
#include <vector>

namespace
{
	bool IsExtendedKey(int vk)
	{
		switch (vk)
		{
			case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT:
			case VK_PRIOR: case VK_NEXT: case VK_HOME: case VK_END:
			case VK_INSERT: case VK_DELETE: case VK_DIVIDE: case VK_NUMLOCK:
			case VK_RCONTROL: case VK_RMENU: case VK_LWIN: case VK_RWIN: case VK_APPS:
				return true;
		}

		return false;
	}
}

std::string Utilities::ConvertToString(const std::wstring& str)
{
	size_t size = WideCharToMultiByte(CP_UTF8, 0, str.data(), static_cast<int>(str.size()), NULL, 0, NULL, NULL);

	std::vector<char> buffer(size);
	int chars_converted = WideCharToMultiByte(CP_UTF8, 0, str.data(), static_cast<int>(str.size()), buffer.data(), static_cast<int>(buffer.size()), NULL, NULL);

	return std::string(buffer.data(), chars_converted);
}

std::wstring Utilities::ConvertToWString(const std::string& str)
{
	size_t size = MultiByteToWideChar(CP_UTF8, 0, str.data(), static_cast<int>(str.size()), NULL, 0);

	std::vector<wchar_t> buffer(size);
	int chars_converted = MultiByteToWideChar(CP_UTF8, 0, str.data(), static_cast<int>(str.size()), buffer.data(), static_cast<int>(buffer.size()));

	return std::wstring(buffer.data(), chars_converted);
}

std::wstring Utilities::CountOf(int64_t count, const std::wstring& unit)
{
	return std::to_wstring(count) + L" " + unit + (count == 1 ? L"" : L"s");
}

std::wstring Utilities::GetKeyName(int vk)
{
	if (vk == 0)
	{
		return L"Not set";
	}

	UINT scan_code = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC_EX);
	LONG lparam = static_cast<LONG>((scan_code & 0xFF) << 16);
	if ((scan_code & 0xFF00) == 0xE000 || IsExtendedKey(vk))
	{
		lparam |= 1 << 24;
	}

	wchar_t buffer[64] = {};
	if (GetKeyNameTextW(lparam, buffer, 64) > 0)
	{
		// Windows gives names like "PAGE UP", so show them as "Page Up"
		std::wstring name = buffer;
		bool word_start = true;
		for (wchar_t& c : name)
		{
			c = word_start ? towupper(c) : towlower(c);
			word_start = (c == L' ');
		}

		return name;
	}

	return L"Key " + std::to_wstring(vk);
}
