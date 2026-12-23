#include "Application.h"
#include <memory>

#include <WinSock2.h>
#include <shellapi.h>
#include <filesystem>
#include <iostream>

// Useful docs
// https://www.pastraiser.com/cpu/gameboy/gameboy_opcodes.html
// https://rgbds.gbdev.io/docs/v0.5.1/gbz80.7/#HALT
// https://archive.org/details/GameBoyProgManVer1.1/page/n1/mode/2up
// https://gekkio.fi/files/gb-docs/gbctr.pdf
// https://gbdev.io/pandocs/

namespace
{
	// The ROM passed to the app, as when opening one from Explorer or dropping one on the exe. Empty when there is none
	std::filesystem::path GetRomArgument()
	{
		std::filesystem::path rom;

		int count = 0;
		LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &count);
		if (arguments != nullptr)
		{
			if (count > 1)
			{
				std::error_code error;
				rom = std::filesystem::absolute(arguments[1], error);
			}

			LocalFree(arguments);
		}

		return rom;
	}

	// Saves, settings and the default ROM folder are kept beside the exe, wherever the app was started from
	void UseExeDirectory()
	{
		std::wstring path(MAX_PATH, L'\0');
		DWORD length = GetModuleFileNameW(NULL, path.data(), static_cast<DWORD>(path.size()));
		while (length == path.size())
		{
			// The path didn't fit
			path.resize(path.size() * 2);
			length = GetModuleFileNameW(NULL, path.data(), static_cast<DWORD>(path.size()));
		}

		path.resize(length);
		SetCurrentDirectoryW(std::filesystem::path(path).parent_path().c_str());
	}
}

#ifdef _CONSOLE
int main(int argc, char** argv)
#else
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PSTR pCmdLine, int nCmdShow)
#endif
{
#ifdef _DEBUG
	_CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
	// _CrtSetBreakAlloc(972);
#endif

	// Initialize Winsock
	WSADATA wsa_data = {};
	int startup_result = WSAStartup(MAKEWORD(2, 2), &wsa_data);
	if (startup_result != 0)
	{
		std::cerr << "WSAStartup failed: " << startup_result << "\n";
		return 1;
	}

	// A relative ROM path is from the folder the app was started in, so work it out before leaving
	const std::filesystem::path rom = GetRomArgument();
	UseExeDirectory();

	std::unique_ptr<Application> application = std::make_unique<Application>();
	return application->Start(rom);
}
