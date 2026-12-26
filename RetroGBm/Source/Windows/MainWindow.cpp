#include "Windows/MainWindow.h"
#include "Application.h"
#include "FeatureFlags.h"
#include "Utilities/Utilities.h"
#include "../resource.h"
#include "Audio/XAudio2Output.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <RetroGBm/CgbEmulator.h>
#include <RetroGBm/Joypad.h>
#include <RetroGBm/SaveStateHeader.h>
#include <RetroGBm/Cpu.h>
#include <RetroGBm/Cartridge/BaseCartridge.h>
#include <RetroGBm/Disassembler.h>

#include <format>
#include <string>
#include <vector>
#include <shobjidl.h>
#include <wrl/client.h>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <sstream>
#include <stdexcept>

#include <RetroGBm\Logger.h>
#include <CommCtrl.h>
#include <windowsx.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <objidl.h>
#include <gdiplus.h>

#pragma comment(lib, "gdiplus.lib")

namespace
{
	// An image list holding one small gold star, drawn smooth so it needs no image file
	HIMAGELIST CreateFavouriteImageList()
	{
		const int size = GetSystemMetrics(SM_CXSMICON);
		HIMAGELIST list = ImageList_Create(size, size, ILC_COLOR32, 1, 0);

		// Top-down 32-bit DIB so GDI+ can draw straight into its pixels
		BITMAPINFO info = {};
		info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
		info.bmiHeader.biWidth = size;
		info.bmiHeader.biHeight = -size;
		info.bmiHeader.biPlanes = 1;
		info.bmiHeader.biBitCount = 32;
		info.bmiHeader.biCompression = BI_RGB;

		void* bits = nullptr;
		HBITMAP bitmap = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, &bits, NULL, 0);
		if (bitmap == NULL)
		{
			return list;
		}

		ULONG_PTR token = 0;
		Gdiplus::GdiplusStartupInput input;
		if (Gdiplus::GdiplusStartup(&token, &input, NULL) == Gdiplus::Ok)
		{
			{
				// Premultiplied alpha, which the image list expects for 32-bit images
				Gdiplus::Bitmap canvas(size, size, size * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits));
				Gdiplus::Graphics graphics(&canvas);
				graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
				graphics.Clear(Gdiplus::Color(0, 0, 0, 0));

				// Five points, alternating between the outer and inner radius
				const float centre_x = size / 2.0f;
				const float centre_y = size / 2.0f + size * 0.05f;
				const float outer = size * 0.48f;
				const float inner = outer * 0.42f;
				const float pi = 3.14159265f;

				Gdiplus::PointF points[10];
				for (int i = 0; i < 10; ++i)
				{
					const float radius = (i % 2 == 0) ? outer : inner;
					const float angle = -pi / 2.0f + i * pi / 5.0f;
					points[i] = Gdiplus::PointF(centre_x + radius * std::cos(angle), centre_y + radius * std::sin(angle));
				}

				Gdiplus::SolidBrush fill(Gdiplus::Color(255, 255, 193, 7));
				graphics.FillPolygon(&fill, points, 10);

				// A darker edge so the star stands out on a white or highlighted row
				Gdiplus::Pen edge(Gdiplus::Color(255, 196, 132, 0), 1.0f);
				edge.SetLineJoin(Gdiplus::LineJoinRound);
				graphics.DrawPolygon(&edge, points, 10);
			}

			Gdiplus::GdiplusShutdown(token);
		}

		ImageList_Add(list, bitmap, NULL);
		DeleteObject(bitmap);
		return list;
	}

	// "1 minute", "5 minutes"
	std::wstring CountOf(int64_t count, const std::wstring& unit)
	{
		return std::to_wstring(count) + L" " + unit + (count == 1 ? L"" : L"s");
	}

	MainWindow* GetWindow(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
	{
		MainWindow* window = nullptr;
		if (uMsg == WM_NCCREATE)
		{
			CREATESTRUCT* pCreate = reinterpret_cast<CREATESTRUCT*>(lParam);
			window = reinterpret_cast<MainWindow*>(pCreate->lpCreateParams);
			SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
		}
		else
		{
			window = reinterpret_cast<MainWindow*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
		}

		return window;
	}

	LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		MainWindow* window = GetWindow(hwnd, msg, wParam, lParam);
		if (window == nullptr)
		{
			return DefWindowProc(hwnd, msg, wParam, lParam);
		}

		return window->HandleMessage(hwnd, msg, wParam, lParam);
	}
}

MainWindow::MainWindow()
{
	m_Application = Application::Instance;

	m_Timer.Start();
}

MainWindow::~MainWindow()
{
	if (m_Hwnd != NULL)
	{
		DestroyWindow(m_Hwnd);
	}

	HINSTANCE hInstance = GetModuleHandle(NULL);
	UnregisterClassW(m_RegisterClassName.c_str(), hInstance);
}

void MainWindow::Create(const std::string& title, int width, int height)
{
	CreateMainWindow(title, width, height);
	CreateMenuBar();
	CreateStatusBar();
	CreateRenderWindow();
	CreateRomListWindow();

	// Statusbar on draw on top of render
	SetWindowPos(m_HwndStatusbar, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
}

void MainWindow::Update()
{
	const auto gba = m_Application->GetGbaFrame();
	// Calculate FPS
	m_Timer.Tick();
	m_FrameCount++;

	if ((m_Timer.TotalTime() - m_TimeElapsed) >= 1.0f)
	{
		m_FramesPerSecond = m_FrameCount;

		// Reset for next average
		m_FrameCount = 0;
		m_TimeElapsed += 1.0f;

		// Update stats FPS
		CgbEmulator* emulator = m_Application->GetEmulator();
		if (emulator->IsRunning())
		{
			this->SetStatusBarStats(std::format("FPS: {} - VPS: {}", m_FramesPerSecond, emulator->GetFPS()));
		}
		else if (gba)
		{
			SetStatusBarStats(std::format("FPS: {} - VPS: {}", m_FramesPerSecond, gba->vps));
			SetStatusBarState(gba->blocked ? "Unsupported" : !gba->running ? "End of ROM" : m_Application->IsGbaPaused() ? "Paused" : "Running");
		}
	}

	// The debugger pauses and resumes the game too
	{
		CgbEmulator* emulator = m_Application->GetEmulator();
		if (emulator->IsRunning() && emulator->IsPaused() != m_StatusPaused)
		{
			m_StatusPaused = emulator->IsPaused();
			this->SetStatusBarState(m_StatusPaused ? "Paused" : "Playing");
		}
	}

	// Update texture
	m_MainRenderTarget->Clear();
	if (gba || m_Application->GetEmulator()->IsRunning())
	{
		DisplayOutput::Frame frame = gba
			? DisplayOutput::Frame{ gba->display.pixels.data(), Gba::Display::Width, Gba::Display::Height }
			: m_Application->m_DisplayOutput->GetFrame();

		if (frame.pixels != nullptr)
		{
			// Game Boy, Super Game Boy and GBA frames have different dimensions.
			if (frame.width != m_MainRenderTexture->GetWidth() || frame.height != m_MainRenderTexture->GetHeight())
			{
				m_MainRenderTexture->Create(frame.width, frame.height);
				m_Application->m_RenderShader->SetScreenSize(frame.width, frame.height);
			}

			m_MainRenderTexture->Update(frame.pixels, frame.width * sizeof(uint32_t));
			m_MainRenderTexture->Render();
		}
	}

	m_MainRenderTarget->Present();
}

LRESULT MainWindow::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_NOTIFY:
		{
			LPNMHDR nmhdr = (LPNMHDR)lParam;

			// Check if the message is from your ListView (ID = 1)
			if (nmhdr->idFrom == m_ListMenuId && nmhdr->code == NM_DBLCLK)
			{
				LPNMITEMACTIVATE item = (LPNMITEMACTIVATE)lParam;

				if (item->iItem != -1)
				{
					this->LoadRom(GetRomListItemPath(item->iItem).string());
				}
			}
			return 0;
		}
		break;

		case WM_CLOSE:
		{
			CgbEmulator* emulator = m_Application->GetEmulator();
			const bool gba = m_Application->HasGbaRom();
			if (gba || emulator->IsRunning())
			{
				// Hold the game while asking, and put it back as it was if the answer is no
				auto pause = [&](bool paused) { gba ? m_Application->SetGbaPaused(paused) : emulator->Pause(paused); };
				const bool was_paused = gba ? m_Application->IsGbaPaused() : emulator->IsPaused();
				pause(true);

				int result = MessageBox(m_Hwnd, L"Do you want to exit the emulator?", L"Exit Emulator", MB_OKCANCEL | MB_ICONQUESTION);
				if (result == IDOK)
				{
					OnClose();
				}
				else
				{
					pause(was_paused);
				}
			}
			else
			{
				PostQuitMessage(0);
			}

			return 0;
		}

		case WM_SETCURSOR:
		{
			if ((HWND)wParam == m_RenderHwnd)
			{
				SetCursor(NULL);
				return TRUE;
			}

			break;
		}

		case WM_SYSCHAR:
			// Disable beeping when we ALT key combo is pressed
			return 1;

		case WM_CONTEXTMENU:
			// Right-click, Shift+F10 or the menu key on the ROM list
			if (reinterpret_cast<HWND>(wParam) == m_ListHwnd)
			{
				ShowRomListContextMenu(lParam);
				return 0;
			}
			break;

		case WM_SIZE:
			OnResized(hwnd, msg, wParam, lParam);
			return 0;

		case WM_SYSKEYDOWN:
			// Alt+Enter. Other system keys, such as Alt+F4, keep their usual meaning
			if (wParam == VK_RETURN && (HIWORD(lParam) & KF_ALTDOWN) != 0)
			{
				if ((HIWORD(lParam) & KF_REPEAT) == 0)
				{
					SetFullScreen(!m_FullScreen);
				}
				return 0;
			}
			break;

		case WM_KEYDOWN:
		case WM_KEYUP:
			HandleKeyboardEvent(msg, wParam, lParam);
			return 0;

		case WM_KILLFOCUS:
			// The key ups go elsewhere, so let go of everything rather than leave a button or rewind held
			if (m_Application != nullptr)
			{
				m_Application->ReleaseKeyboardButtons();
			}
			break;

		case WM_COMMAND:
			HandleMenu(msg, wParam, lParam);
			break;

		case WM_INITMENUPOPUP:
		{
			// Frame/step advance only work while the game is paused
			if (reinterpret_cast<HMENU>(wParam) == m_ToolsMenuItem)
			{
				CgbEmulator* emulator = m_Application->GetEmulator();
				UINT state = (emulator->IsRunning() && emulator->IsPaused()) ? MF_ENABLED : MF_DISABLED;
				EnableMenuItem(m_ToolsMenuItem, m_MenuToolsFrameAdvance, MF_BYCOMMAND | state);
				EnableMenuItem(m_ToolsMenuItem, m_MenuToolsStepAdvance, MF_BYCOMMAND | state);
			}

			// The debugger can pause the game too
			if (reinterpret_cast<HMENU>(wParam) == m_EmulationMenuItem)
			{
				CgbEmulator* emulator = m_Application->GetEmulator();
				const bool paused = m_Application->HasGbaRom() ? m_Application->IsGbaPaused() : emulator->IsRunning() && emulator->IsPaused();
				CheckMenuItem(m_EmulationMenuItem, m_MenuEmulationPausePlay, MF_BYCOMMAND | (paused ? MF_CHECKED : MF_UNCHECKED));
			}
			break;
		}

		case WM_GETMINMAXINFO:
		{
			LPMINMAXINFO info = reinterpret_cast<LPMINMAXINFO>(lParam);
			info->ptMinTrackSize.x = 160 * 2;
			info->ptMinTrackSize.y = 144 * 2;
			break;
		}

		case WM_PAINT:
		{
			PAINTSTRUCT ps;
			HDC hdc = BeginPaint(hwnd, &ps);

			// Fill screen with colour to avoid horrible effect. The game is shown on black
			const HBRUSH background = hwnd == m_Hwnd ? reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1) : static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
			FillRect(hdc, &ps.rcPaint, background);

			// Text to display in place of the list
			if (hwnd == m_Hwnd && !m_ListMessage.empty())
			{
				// Create a modern font (Segoe UI, 20pt)
				HFONT hFont = CreateFontW(
					0, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
					DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
					DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
					L"Segoe UI"
				);

				// Select it into the DC
				HFONT hOldFont = (HFONT)SelectObject(hdc, hFont);

				// Get client rectangle of parent window
				RECT rect;
				GetClientRect(hwnd, &rect);

				// Several lines, wrapped to the window, so measure them to centre them. A folder name can hold an &
				const UINT format = DT_CENTER | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX;
				InflateRect(&rect, -20, 0);
				RECT text_rect = rect;
				DrawTextW(hdc, m_ListMessage.c_str(), -1, &text_rect, format | DT_CALCRECT);
				rect.top = (std::max)(0L, (rect.bottom - (text_rect.bottom - text_rect.top)) / 2);
				DrawTextW(hdc, m_ListMessage.c_str(), -1, &rect, format);

				// Clean up: restore old font and delete new font
				SelectObject(hdc, hOldFont);
				DeleteObject(hFont);
			}

			EndPaint(hwnd, &ps);

			return 0;
		}

		//case WM_NCHITTEST:
		//{
		//	// This allows for clicking the child render window to pass the events through to the main window
		//	if (hwnd == m_RenderHwnd)
		//	{
		//		return HTTRANSPARENT;
		//	}

		//	break;
		//}

		// Dragging, resizing and open menus all run their own modal message loop, which
		// starves the main loop, so keep the emulator going from a timer until they end
		case WM_ENTERSIZEMOVE:
		case WM_ENTERMENULOOP:
			SetTimer(m_Hwnd, m_RenderTimer, 1, NULL);
			break;

		case WM_EXITSIZEMOVE:
		case WM_EXITMENULOOP:
			KillTimer(m_Hwnd, m_RenderTimer);
			break;

		case WM_TIMER:
		{
			switch (wParam)
			{
				case m_RenderTimer:
					this->Update();
					break;
			}
		}
		break;

		case WM_APP_LINK_CHANGED:
			this->OnLinkChanged();
			return 0;

		case WM_APP_GAME_FAILED:
			OnGameFailed();
			return 0;
	}

	return DefWindowProc(hwnd, msg, wParam, lParam);
}

void MainWindow::HandleMenu(UINT msg, WPARAM wParam, LPARAM lParam)
{
	const UINT menu_id = LOWORD(wParam);
	switch (menu_id)
	{
		// File Menu
		case m_MenuFileOpenId:
			OpenDialog();
			break;
		case m_MenuFileOpenRomDirectoryId:
			OpenDialogRomDirectory();
			break;
		case m_MenuFileRefreshId:
			Refresh();
			break;
		case m_MenuFileCloseId:
			CloseGame();
			break;
		case m_MenuFileRestartId:
			RestartEmulation();
			break;
		case m_MenuFileExitId:
			// Asks first during a game, like the window's X
			SendMessageW(m_Hwnd, WM_CLOSE, 0, 0);
			break;

			// Emulation Menu
		case m_MenuEmulationPausePlay:
			ToggleEmulationPaused();
			break;

		// Tools Menu
		case m_MenuToolsFrameAdvance:
			if (m_Application->GetEmulator()->IsRunning())
			{
				m_Application->GetEmulator()->FrameAdvance();
			}
			break;
		case m_MenuToolsStepAdvance:
			if (m_Application->GetEmulator()->IsRunning())
			{
				m_Application->GetEmulator()->StepAdvance();
			}
			break;
		case m_MenuEmulationSaveState:
			// m_Application->SaveState();
			break;
		case m_MenuEmulationLoadState:
			// m_Application->LoadState();
			break;

		case m_MenuEmulationDoubleSpeed:
			this->ToggleEmulationDoubleSpeed();
			break;

		case m_MenuEmulationScreenshot:
			this->TakeScreenshot();
			break;

		// Options Menu
		case m_MenuOptionsEnableAudio:
		{
			auto& enabled = m_Application->AppSettings.enable_audio;
			enabled = !enabled;
			m_Application->SoundOutput->EnableAudio = enabled;
			CheckMenuItem(m_OptionsMenuItem, m_MenuOptionsEnableAudio, MF_BYCOMMAND | (enabled ? MF_CHECKED : MF_UNCHECKED));
			SaveSettings("settings.json", m_Application->AppSettings);
			break;
		}

		case m_MenuOptionsStretchDisplay:
		{
			auto& enabled = m_Application->AppSettings.stretch_display;
			enabled = !enabled;

			RECT rect;
			if (GetWindowRect(m_RenderHwnd, &rect))
			{
				int width = (rect.right - rect.left);
				int height = (rect.bottom - rect.top);

				m_Application->m_RenderShader->UpdateSize(width, height, enabled);
			}

			CheckMenuItem(m_OptionsMenuItem, m_MenuOptionsStretchDisplay, MF_BYCOMMAND | (enabled ? MF_CHECKED : MF_UNCHECKED));
			SaveSettings("settings.json", m_Application->AppSettings);
			break;
		}

		case m_MenuOptionsFullScreen:
			SetFullScreen(!m_FullScreen);
			break;

		case m_MenuOptionsLinearFilter:
		{
			auto& enabled = m_Application->AppSettings.linear_filtering;
			enabled = !enabled;
			m_Application->m_RenderShader->UseLinearFiltering = enabled;
			CheckMenuItem(m_OptionsMenuItem, m_MenuOptionsLinearFilter, MF_BYCOMMAND | (enabled ? MF_CHECKED : MF_UNCHECKED));
			SaveSettings("settings.json", m_Application->AppSettings);
			break;
		}

		case m_MenuOptionsSkipBootRom:
		{
			auto& enabled = m_Application->AppSettings.skip_boot_rom;
			enabled = !enabled;
			CheckMenuItem(m_GameBoyMenuItem, m_MenuOptionsSkipBootRom, MF_BYCOMMAND | (enabled ? MF_CHECKED : MF_UNCHECKED));
			SaveSettings("settings.json", m_Application->AppSettings);
			break;
		}

		case m_MenuOptionsDmgColours:
		{
			auto& enabled = m_Application->AppSettings.dmg_colourisation;
			enabled = !enabled;
			if (auto emulator = m_Application->GetEmulator()) emulator->SetDmgColourisation(enabled);
			CheckMenuItem(m_GameBoyMenuItem, m_MenuOptionsDmgColours, MF_BYCOMMAND | (enabled ? MF_CHECKED : MF_UNCHECKED));
			SaveSettings("settings.json", m_Application->AppSettings);
			break;
		}

		case m_MenuOptionsSgbBorder:
		{
			auto& enabled = m_Application->AppSettings.sgb_border;
			enabled = !enabled;
			if (auto emulator = m_Application->GetEmulator()) emulator->SetSgbBorderEnabled(enabled);
			CheckMenuItem(m_GameBoyMenuItem, m_MenuOptionsSgbBorder, MF_BYCOMMAND | (enabled ? MF_CHECKED : MF_UNCHECKED));
			SaveSettings("settings.json", m_Application->AppSettings);
			break;
		}

		case m_MenuOptionsControls:
			m_Application->ShowControlsWindow();
			break;

		case m_MenuOptionsLinkPlay:
		{
			m_Application->ShowLinkPlayWindow();
			break;
		}

		// Tools Menu
		case m_MenuToolsDebugger:
		{
			const bool checked = (GetMenuState(m_ToolsMenuItem, m_MenuToolsDebugger, MF_BYCOMMAND) & MF_CHECKED) != 0;
			ToggleDebuggerWindowMenuItem(!checked);
			if (checked)
			{
				m_Application->CloseDebuggerWindow();
			}
			else
			{
				m_Application->CreateDebuggerWindow();
			}
			break;
		}
		case m_MenuToolsTileData:
		{
			UINT menu_state = GetMenuState(m_ToolsMenuItem, m_MenuToolsTileData, MF_BYCOMMAND);
			if (menu_state & MF_CHECKED)
			{
				CheckMenuItem(m_ToolsMenuItem, m_MenuToolsTileData, MF_BYCOMMAND | MF_UNCHECKED);
				m_Application->CloseTileWindow();
			}
			else
			{
				CheckMenuItem(m_ToolsMenuItem, m_MenuToolsTileData, MF_BYCOMMAND | MF_CHECKED);
				m_Application->CreateTileWindow();
			}
			break;
		}
		case m_MenuToolsTileMap:
		{
			UINT menu_state = GetMenuState(m_ToolsMenuItem, m_MenuToolsTileMap, MF_BYCOMMAND);
			if (menu_state & MF_CHECKED)
			{
				CheckMenuItem(m_ToolsMenuItem, m_MenuToolsTileMap, MF_BYCOMMAND | MF_UNCHECKED);
				m_Application->CloseTileMapWindow();
			}
			else
			{
				CheckMenuItem(m_ToolsMenuItem, m_MenuToolsTileMap, MF_BYCOMMAND | MF_CHECKED);
				m_Application->CreateTileMapWindow();
			}
			break;
		}
		case m_MenuToolsOam:
		{
			const bool checked = (GetMenuState(m_ToolsMenuItem, m_MenuToolsOam, MF_BYCOMMAND) & MF_CHECKED) != 0;
			ToggleOamWindowMenuItem(!checked);
			if (checked)
			{
				m_Application->CloseOamWindow();
			}
			else
			{
				m_Application->CreateOamWindow();
			}
			break;
		}
		case m_MenuToolsMemory:
		{
			const bool checked = (GetMenuState(m_ToolsMenuItem, m_MenuToolsMemory, MF_BYCOMMAND) & MF_CHECKED) != 0;
			ToggleMemoryWindowMenuItem(!checked);
			if (checked)
			{
				m_Application->CloseMemoryWindow();
			}
			else
			{
				m_Application->CreateMemoryWindow();
			}
			break;
		}
		case m_MenuToolsExportAssembly:
			ExportAssembly();
			break;
		case m_MenuToolsProperties:
			ShowGameProperties();
			break;
		case m_MenuToolsCheats:
		{
			if (!m_Application->HasGbaRom() && !m_Application->GetEmulator()->IsRunning())
			{
				break;
			}

			if (m_Application->CheatsWindow != nullptr && m_Application->CheatsWindow->IsOpen())
			{
				m_Application->CheatsWindow->Focus();
			}
			else
			{
				m_Application->CheatsWindow = std::make_unique<CheatsWindow>(m_Application);
				m_Application->CheatsWindow->Create();
			}
			break;
		}
	}

	// Handle save state
	if (menu_id > m_MenuSaveSlot1 && menu_id <= m_MenuSaveSlot1 + 9)
	{
		int slot = menu_id - m_MenuSaveSlot1;

		std::string filename = std::filesystem::path(m_FilePath).filename().string();

		std::filesystem::path savestate_path = "SaveStates";
		savestate_path.append(filename);

		std::filesystem::create_directories(savestate_path);
		savestate_path.append("Save-" + std::to_string(slot) + ".state");
		m_Application->SaveState(savestate_path.string());

		UpdateSaveStateDetails();
	}

	// Handle load state
	if (menu_id > m_MenuLoadSlot1 && menu_id <= m_MenuLoadSlot1 + 9)
	{
		int slot = menu_id - m_MenuLoadSlot1;

		std::string filename = std::filesystem::path(m_FilePath).filename().string();

		std::filesystem::path savestate_path = "SaveStates";
		savestate_path.append(filename);

		savestate_path.append("Save-" + std::to_string(slot) + ".state");

		if (std::filesystem::exists(savestate_path))
		{
			m_Application->LoadState(savestate_path.string());
		}
		else
		{
			// The file has gone since the menu was filled in
			UpdateSaveStateDetails();
		}
	}
}

void MainWindow::ToggleEmulationPaused()
{
	if (m_Application->HasGbaRom())
	{
		const bool pause = !m_Application->IsGbaPaused();
		m_Application->SetGbaPaused(pause);
		CheckMenuItem(m_EmulationMenuItem, m_MenuEmulationPausePlay, MF_BYCOMMAND | (pause ? MF_CHECKED : MF_UNCHECKED));
		this->SetStatusBarState(pause ? "Paused" : "Running");
		return;
	}

	CgbEmulator* emulator = m_Application->GetEmulator();
	if (!emulator->IsRunning())
	{
		return;
	}

	bool paused = emulator->IsPaused();
	if (paused)
	{
		CheckMenuItem(m_EmulationMenuItem, m_MenuEmulationPausePlay, MF_BYCOMMAND | MF_UNCHECKED);
		emulator->Pause(false);
		this->SetStatusBarState("Playing");
	}
	else
	{
		CheckMenuItem(m_EmulationMenuItem, m_MenuEmulationPausePlay, MF_BYCOMMAND | MF_CHECKED);
		emulator->Pause(true);
		this->SetStatusBarState("Paused");
	}
}

void MainWindow::ToggleEmulationDoubleSpeed()
{
	CgbEmulator* emulator = m_Application->GetEmulator();
	if (!emulator->IsRunning() && !m_Application->HasGbaRom())
	{
		return;
	}

	m_DoubleSpeed = !m_DoubleSpeed;
	CheckMenuItem(m_EmulationMenuItem, m_MenuEmulationDoubleSpeed, MF_BYCOMMAND | (m_DoubleSpeed ? MF_CHECKED : MF_UNCHECKED));

	// The Game Boy takes a frame time multiplier, the GBA a speed
	if (emulator->IsRunning())
	{
		emulator->SetEmulationSpeedMultipler(m_DoubleSpeed ? 0.5f : 1.0f);
	}

	// Always set, so a GBA game loaded later runs at the ticked speed
	m_Application->SetGbaSpeed(m_DoubleSpeed ? 2.0 : 1.0);
}

void MainWindow::ToggleTileWindowMenuItem(bool checked)
{
	if (checked)
	{
		CheckMenuItem(m_ToolsMenuItem, m_MenuToolsTileData, MF_BYCOMMAND | MF_CHECKED);
	}
	else
	{
		CheckMenuItem(m_ToolsMenuItem, m_MenuToolsTileData, MF_BYCOMMAND | MF_UNCHECKED);
	}
}

void MainWindow::ToggleTileMapWindowMenuItem(bool checked)
{
	CheckMenuItem(m_ToolsMenuItem, m_MenuToolsTileMap, MF_BYCOMMAND | (checked ? MF_CHECKED : MF_UNCHECKED));
}

void MainWindow::ToggleOamWindowMenuItem(bool checked)
{
	CheckMenuItem(m_ToolsMenuItem, m_MenuToolsOam, MF_BYCOMMAND | (checked ? MF_CHECKED : MF_UNCHECKED));
}

void MainWindow::ToggleMemoryWindowMenuItem(bool checked)
{
	CheckMenuItem(m_ToolsMenuItem, m_MenuToolsMemory, MF_BYCOMMAND | (checked ? MF_CHECKED : MF_UNCHECKED));
}

void MainWindow::ToggleDebuggerWindowMenuItem(bool checked)
{
	CheckMenuItem(m_ToolsMenuItem, m_MenuToolsDebugger, MF_BYCOMMAND | (checked ? MF_CHECKED : MF_UNCHECKED));
}

void MainWindow::ShowGameProperties()
{
	if ((m_Application->GetEmulator()->IsRunning() || m_Application->HasGbaRom()) && !m_FilePath.empty())
	{
		m_Application->ShowPropertiesWindow(m_FilePath);
	}
}

void MainWindow::OpenDialog()
{
	std::string path;
	if (OpenFileDialog(&path))
	{
		this->LoadRom(path);
	}
}

void MainWindow::OpenDialogRomDirectory()
{
	std::string path;
	if (OpenFileDialogRomDirectory(&path))
	{
		m_Application->AppSettings.rom_directories = path;
		SaveSettings("settings.json", m_Application->AppSettings);
		this->RefreshRomList();
	}
}

void MainWindow::Refresh()
{
	this->RefreshRomList();
}

std::filesystem::path MainWindow::GetRomListItemPath(int row)
{
	WCHAR buf[MAX_PATH];
	ListView_GetItemText(m_ListHwnd, row, 0, buf, MAX_PATH);

	return GetRomDirectory() / buf;
}

std::filesystem::path MainWindow::GetRomDirectory() const
{
	// The ROM list checks, lists and loads from this one folder
	const std::string& directory = m_Application->AppSettings.rom_directories;
	return directory.empty() ? std::filesystem::path(Settings().rom_directories) : std::filesystem::path(directory);
}

void MainWindow::ShowRomListProperties()
{
	int row = ListView_GetNextItem(m_ListHwnd, -1, LVNI_SELECTED);
	if (row != -1)
	{
		m_Application->ShowPropertiesWindow(GetRomListItemPath(row));
	}
}

void MainWindow::ShowRomListContextMenu(LPARAM lParam)
{
	POINT point = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
	int row = -1;

	if (lParam == -1)
	{
		// From the keyboard: open below the selected row
		row = ListView_GetNextItem(m_ListHwnd, -1, LVNI_SELECTED);
		if (row == -1)
		{
			return;
		}

		RECT item;
		ListView_GetItemRect(m_ListHwnd, row, &item, LVIR_LABEL);
		point = { item.left + 16, item.bottom };
		ClientToScreen(m_ListHwnd, &point);
	}
	else
	{
		// From the mouse: use the row under the cursor
		LVHITTESTINFO hit = {};
		hit.pt = point;
		ScreenToClient(m_ListHwnd, &hit.pt);
		row = ListView_HitTest(m_ListHwnd, &hit);
		if (row == -1)
		{
			return;
		}

		ListView_SetItemState(m_ListHwnd, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
	}

	const bool favourite = m_Application->IsFavourite(GetRomListItemPath(row));

	HMENU menu = CreatePopupMenu();
	AppendMenuW(menu, MF_STRING, m_ListMenuPlay, L"Play");
	AppendMenuW(menu, MF_STRING, m_ListMenuOpenLocation, L"Open file location");
	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
	AppendMenuW(menu, MF_STRING | (favourite ? MF_CHECKED : MF_UNCHECKED), m_ListMenuFavourite, L"Favourite");
	AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
	AppendMenuW(menu, MF_STRING, m_ListMenuProperties, L"Properties\tAlt+Enter");
	SetMenuDefaultItem(menu, m_ListMenuPlay, FALSE);

	UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, m_Hwnd, NULL);
	DestroyMenu(menu);

	switch (command)
	{
		case m_ListMenuPlay:
		{
			// Same as double-clicking the row
			NMITEMACTIVATE activate = {};
			activate.hdr.hwndFrom = m_ListHwnd;
			activate.hdr.idFrom = m_ListMenuId;
			activate.hdr.code = NM_DBLCLK;
			activate.iItem = row;
			SendMessage(m_Hwnd, WM_NOTIFY, m_ListMenuId, reinterpret_cast<LPARAM>(&activate));
			break;
		}
		case m_ListMenuOpenLocation:
		{
			const std::wstring path = std::filesystem::absolute(GetRomListItemPath(row)).wstring();
			const std::wstring args = L"/select,\"" + path + L"\"";
			ShellExecuteW(m_Hwnd, L"open", L"explorer.exe", args.c_str(), NULL, SW_SHOWNORMAL);
			break;
		}
		case m_ListMenuProperties:
			m_Application->ShowPropertiesWindow(GetRomListItemPath(row));
			break;
		case m_ListMenuFavourite:
		{
			// The game moves when the list re-sorts, so select it again where it lands
			const std::filesystem::path path = GetRomListItemPath(row);
			m_Application->ToggleFavourite(path);
			RefreshRomList();
			SelectRomListItem(path.filename().wstring());
			break;
		}
	}
}

void MainWindow::SelectRomListItem(const std::wstring& filename)
{
	if (m_ListHwnd == NULL)
	{
		return;
	}

	LVFINDINFOW find = {};
	find.flags = LVFI_STRING;
	find.psz = filename.c_str();

	int row = ListView_FindItem(m_ListHwnd, -1, &find);
	if (row != -1)
	{
		ListView_SetItemState(m_ListHwnd, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
		ListView_EnsureVisible(m_ListHwnd, row, FALSE);
		SetFocus(m_ListHwnd);
	}
}

LRESULT CALLBACK MainWindow::RomListSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
	MainWindow* window = reinterpret_cast<MainWindow*>(data);

	switch (msg)
	{
		case WM_SYSKEYDOWN:
			// Alt+Enter opens Properties for the selected ROM
			if (wParam == VK_RETURN)
			{
				window->ShowRomListProperties();
				return 0;
			}
			break;

		case WM_SYSCHAR:
			// Stops the beep after Alt+Enter
			if (wParam == VK_RETURN)
			{
				return 0;
			}
			break;

		case WM_NCDESTROY:
			RemoveWindowSubclass(hwnd, RomListSubclassProc, id);
			break;
	}

	return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void MainWindow::RefreshRomList()
{
	DestroyWindow(m_ListHwnd);
	this->CreateRomListWindow();
}

void MainWindow::OpenRom(const std::filesystem::path& path)
{
	std::error_code error;
	if (!std::filesystem::is_regular_file(path, error))
	{
		const std::wstring message = L"Could not find the ROM. Check that the file still exists.\n\n" + path.wstring();
		MessageBoxW(m_Hwnd, message.c_str(), L"Open ROM", MB_OK | MB_ICONERROR);
		return;
	}

	LoadRom(Utilities::ConvertToString(path.wstring()));
}

void MainWindow::LoadRom(const std::string& path)
{
	const bool gba = _wcsicmp(std::filesystem::path(path).extension().c_str(), L".gba") == 0;
	if (gba && !FeatureFlags::GameBoyAdvance)
	{
		MessageBoxW(m_Hwnd, L"Game Boy Advance games can't be played yet.", L"Open ROM", MB_OK | MB_ICONINFORMATION);
		return;
	}

	try
	{
		if (!gba)
		{
			m_Application->LoadRom(path);
		}
		else if (!m_Application->LoadGbaRom(path))
		{
			std::error_code error;
			throw std::runtime_error(std::filesystem::is_regular_file(path, error)
				? "This file isn't a Game Boy Advance game. They are between 192 bytes and 32 MiB."
				: "The file couldn't be found. Check that it still exists.");
		}
	}
	catch (const std::exception& e)
	{
		// The game that was running carries on, unless it had already been closed
		if (!m_Application->GetEmulator()->IsRunning() && !m_Application->HasGbaRom())
		{
			CloseGame();
		}

		const std::wstring message = std::filesystem::path(path).filename().wstring() + L"\n\n" + Utilities::ConvertToWString(e.what());
		MessageBoxW(m_Hwnd, message.c_str(), L"Open ROM", MB_OK | MB_ICONERROR);
		return;
	}

	RECT rect;
	if (GetWindowRect(m_RenderHwnd, &rect))
	{
		int width = (rect.right - rect.left);
		int height = (rect.bottom - rect.top);

		m_Application->m_RenderShader->UpdateSize(width, height, m_Application->AppSettings.stretch_display);
	}

	m_FilePath = path;
	if (!gba)
	{
		// The new game starts at normal speed, so carry on at the ticked one
		m_Application->GetEmulator()->SetEmulationSpeedMultipler(m_DoubleSpeed ? 0.5f : 1.0f);
	}
	EnableMenuItem(m_ToolsMenuItem, m_MenuToolsProperties, MF_ENABLED);
	EnableMenuItem(m_ToolsMenuItem, m_MenuToolsCheats, MF_ENABLED);
	EnableMenuItem(m_ToolsMenuItem, m_MenuToolsExportAssembly, gba ? MF_DISABLED : MF_ENABLED);
	EnableMenuItem(m_OptionsMenuItem, m_MenuOptionsFullScreen, MF_ENABLED);

	std::string filename = std::filesystem::path(m_FilePath).filename().string();

	this->SetStatusBarTitle(filename);
	this->SetStatusBarStats("");
	this->SetStatusBarState(gba ? "Running" : "Playing");
	m_StatusPaused = false;

	// Show savestate details
	UpdateSaveStateDetails();

	// Show render window
	ShowWindow(m_ListHwnd, SW_HIDE);
	ShowWindow(m_RenderHwnd, SW_SHOW);
}

void MainWindow::CloseGame()
{
	// The ROM list needs the menu bar
	SetFullScreen(false);
	EnableMenuItem(m_OptionsMenuItem, m_MenuOptionsFullScreen, MF_DISABLED);

	m_Application->StopEmulator();
	EnableMenuItem(m_ToolsMenuItem, m_MenuToolsProperties, MF_DISABLED);
	EnableMenuItem(m_ToolsMenuItem, m_MenuToolsCheats, MF_DISABLED);
	EnableMenuItem(m_ToolsMenuItem, m_MenuToolsExportAssembly, MF_DISABLED);
	this->SetStatusBarTitle("");
	this->SetStatusBarStats("");
	this->SetStatusBarState("");

	// The slots belong to the game that was closed
	m_FilePath.clear();
	UpdateSaveStateDetails();

	ShowWindow(m_RenderHwnd, SW_HIDE);
	ShowWindow(m_ListHwnd, SW_SHOW);
}

void MainWindow::OnGameFailed()
{
	// Another game may have been opened since
	if (!m_Application->HasGameFailed())
	{
		return;
	}

	CloseGame();

	const std::wstring message = L"The game stopped because of a problem and can't carry on.\n\nDetails: "
		+ Utilities::ConvertToWString(m_Application->GetGameError());
	MessageBoxW(m_Hwnd, message.c_str(), L"Game stopped", MB_OK | MB_ICONERROR);
}

void MainWindow::UpdateSaveStateDetails()
{
	const bool has_game = !m_FilePath.empty();
	const std::string filename = std::filesystem::path(m_FilePath).filename().string();

	for (int i = 1; i <= 9; ++i)
	{
		const std::filesystem::path savestate_path = std::filesystem::path("SaveStates") / filename / ("Save-" + std::to_string(i) + ".state");

		std::error_code error;
		const bool used = has_game && std::filesystem::exists(savestate_path, error);
		const std::wstring details = used ? GetSaveStateDetails(savestate_path) : L"Empty";
		const std::wstring title = L"Slot " + std::to_wstring(i) + L" - " + details;

		// Saving needs a game, and loading needs a state in the slot
		ModifyMenuW(m_SaveSlotMenuItem, m_MenuSaveSlot1 + i, MF_STRING | (has_game ? MF_ENABLED : MF_GRAYED), m_MenuSaveSlot1 + i, title.c_str());
		ModifyMenuW(m_LoadSlotMenuItem, m_MenuLoadSlot1 + i, MF_STRING | (used ? MF_ENABLED : MF_GRAYED), m_MenuLoadSlot1 + i, title.c_str());
	}
}

std::wstring MainWindow::GetSaveStateDetails(const std::filesystem::path& savestate_path) const
{
	// A state that can't be read still fills its slot, so it must not look empty
	const std::wstring unreadable = L"Unreadable";

	// The date modified and time played, from a GBA or Game Boy header
	std::time_t modified = 0;
	double played = 0;
	if (m_Application->HasGbaRom())
	{
		const auto info = Gba::GbaEmulator::ReadStateFileInfo(savestate_path);
		if (!info)
		{
			return unreadable;
		}
		modified = std::chrono::system_clock::to_time_t(info->modified);
		played = info->timePlayed.count();
	}
	else
	{
		std::ifstream file(savestate_path, std::ios::binary | std::ios::in);

		SaveStateHeader header;
		if (!file.read(reinterpret_cast<char*>(&header), sizeof(SaveStateHeader)))
		{
			return unreadable;
		}

		if (header.version < 1 || header.version > SaveStateVersion)
		{
			return unreadable;
		}

		const char identifier[8] = { 'R', 'E', 'T', 'R', 'O', 'G', 'B', 'M' };
		if (!std::equal(std::begin(header.identifier), std::end(header.identifier), std::begin(identifier)))
		{
			return unreadable;
		}
		modified = header.date_modified;
		played = header.time_played;
	}

	// Date modified string
	const std::tm* date_modified = std::localtime(&modified);
	if (date_modified == nullptr)
	{
		return unreadable;
	}

	char date_modified_str[11]; // Enough space for "yyyy/mm/dd\0"
	std::strftime(date_modified_str, sizeof(date_modified_str), "%Y/%m/%d", date_modified);

	// Time played
	std::chrono::duration<double> time_played(played);
	auto duration_in_hours = std::chrono::duration_cast<std::chrono::hours>(time_played);
	auto duration_in_minutes = std::chrono::duration_cast<std::chrono::minutes>(time_played) - duration_in_hours;

	std::wstringstream ss;
	ss << date_modified_str << " - ";

	// Hours and minutes
	const auto hours = duration_in_hours.count();
	const auto minutes = duration_in_minutes.count();
	if (hours == 0 && minutes == 0)
	{
		ss << L"Less than a minute";
	}
	else
	{
		if (hours != 0)
		{
			ss << CountOf(hours, L"hour") << (minutes != 0 ? L" " : L"");
		}

		if (minutes != 0)
		{
			ss << CountOf(minutes, L"minute");
		}
	}

	return ss.str();
}

bool MainWindow::OpenFileDialog(std::string* filepath)
{
	HRESULT hr = S_OK;

	// Initialize the COM library
	hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
	if (FAILED(hr))
	{
		throw std::exception("CoInitializeEx failed");
	}

	// Create the FileOpenDialog object
	IFileOpenDialog* file_open = NULL;
	hr = CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_ALL, IID_IFileOpenDialog, reinterpret_cast<void**>(&file_open));
	if (FAILED(hr))
	{
		CoUninitialize();
		throw std::exception("CoCreateInstance failed");
	}

	// Show the Open dialog box
	const COMDLG_FILTERSPEC filters[] =
	{
		{ L"Game Boy ROM", FeatureFlags::GameBoyAdvance ? L"*.gb;*.gbc;*.gba" : L"*.gb;*.gbc" },
		{ L"All Files",L"*.*" }
	};

	file_open->SetFileTypes(2, filters);
	file_open->SetTitle(L"Open ROM");

	hr = file_open->Show(m_Hwnd);
	if (FAILED(hr))
	{
		CoUninitialize();
		return false;
	}

	// Get the file name from the dialog box
	IShellItem* item = NULL;
	hr = file_open->GetResult(&item);
	if (SUCCEEDED(hr))
	{
		PWSTR path;
		hr = item->GetDisplayName(SIGDN_FILESYSPATH, &path);

		// Display the file name to the user
		if (SUCCEEDED(hr))
		{
			*filepath = Utilities::ConvertToString(path);
			CoTaskMemFree(path);
		}

		item->Release();
	}

	// Cleanup
	file_open->Release();
	CoUninitialize();

	return true;
}

bool MainWindow::OpenFileDialogRomDirectory(std::string* filepath)
{
	HRESULT hr = S_OK;

	// Initialize the COM library
	hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
	if (FAILED(hr))
	{
		throw std::exception("CoInitializeEx failed");
	}

	// Create the FileOpenDialog object
	IFileOpenDialog* file_open = NULL;
	hr = CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_ALL, IID_IFileOpenDialog, reinterpret_cast<void**>(&file_open));
	if (FAILED(hr))
	{
		CoUninitialize();
		throw std::exception("CoCreateInstance failed");
	}

	// Options
	DWORD dwOptions;
	hr = file_open->GetOptions(&dwOptions);

	// Show the Open dialog box
	file_open->SetTitle(L"Choose ROM Folder");
	file_open->SetOptions(dwOptions | FOS_PICKFOLDERS);

	hr = file_open->Show(m_Hwnd);
	if (FAILED(hr))
	{
		CoUninitialize();
		return false;
	}

	// Get the file name from the dialog box
	IShellItem* item = NULL;
	hr = file_open->GetResult(&item);
	if (SUCCEEDED(hr))
	{
		PWSTR path;
		hr = item->GetDisplayName(SIGDN_FILESYSPATH, &path);

		// Display the file name to the user
		if (SUCCEEDED(hr))
		{
			*filepath = Utilities::ConvertToString(path);
			CoTaskMemFree(path);
		}

		item->Release();
	}

	// Cleanup
	file_open->Release();
	CoUninitialize();

	return true;
}

void MainWindow::OnClose()
{
	m_Application->StopEmulator();
	PostQuitMessage(0);
}

void MainWindow::OnKeyPressed(UINT virtual_key_code)
{
	if (m_Application == nullptr)
	{
		return;
	}

	// Ctrl+D opens or closes the debugger, as in the Tools menu
	if (virtual_key_code == 'D' && (GetKeyState(VK_CONTROL) & 0x8000) != 0)
	{
		SendMessageW(m_Hwnd, WM_COMMAND, MAKEWPARAM(m_MenuToolsDebugger, 0), 0);
		return;
	}

	// F11 switches full screen and Esc leaves it
	if (virtual_key_code == VK_F11 || (virtual_key_code == VK_ESCAPE && m_FullScreen))
	{
		SetFullScreen(!m_FullScreen);
		return;
	}

	for (size_t i = 0; i < HotkeyCount; ++i)
	{
		int binding = m_Application->AppSettings.keyboard_hotkeys[i];
		if (binding != 0 && binding == static_cast<int>(virtual_key_code))
		{
			RunHotkey(static_cast<Hotkey>(i));
		}
	}
}

void MainWindow::RunHotkey(Hotkey hotkey)
{
	CgbEmulator* emulator = m_Application->GetEmulator();

	switch (hotkey)
	{
		case Hotkey::Pause:
			ToggleEmulationPaused();
			break;
		case Hotkey::Restart:
			RestartEmulation();
			break;
		case Hotkey::DoubleSpeed:
			ToggleEmulationDoubleSpeed();
			break;
		case Hotkey::FrameAdvance:
			if (emulator->IsRunning() && emulator->IsPaused())
			{
				emulator->FrameAdvance();
			}
			break;
		case Hotkey::Screenshot:
			if (emulator->IsRunning() || m_Application->HasGbaRom())
			{
				TakeScreenshot();
			}
			break;
		case Hotkey::Rewind:
			// Handled by Application while held
			break;
	}
}

void MainWindow::RestartEmulation()
{
	if (m_Application->HasGbaRom())
	{
		m_Application->RestartGba();
		return;
	}
	if (m_Application->GetEmulator()->IsRunning())
	{
		m_Application->GetEmulator()->Restart();
	}
}

void MainWindow::HandleKeyboardEvent(UINT msg, WPARAM wParam, LPARAM lParam)
{
	// Decode win32 message
	WORD key_flags = HIWORD(lParam);
	bool repeat = (key_flags & KF_REPEAT) == KF_REPEAT;
	bool alt_down = (key_flags & KF_ALTDOWN) == KF_ALTDOWN;
	WORD scan_code = LOBYTE(key_flags);
	BOOL extended_key = (key_flags & KF_EXTENDED) == KF_EXTENDED;

	if (extended_key)
	{
		scan_code = MAKEWORD(scan_code, 0xE0);
	}

	if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN)
	{
		if (!repeat)
		{
			HandleKey(true, scan_code);
		}
	}
	else if (msg == WM_KEYUP || msg == WM_SYSKEYUP)
	{
		HandleKey(false, scan_code);
	}
}

void MainWindow::HandleKey(bool state, WORD scancode)
{
	if (m_Application == nullptr)
	{
		return;
	}

	UINT key = MapVirtualKeyW(scancode, MAPVK_VSC_TO_VK_EX);
	if (state)
	{
		this->OnKeyPressed(key);
	}

	m_Application->OnKeyboardKey(key, state);
}

void MainWindow::OnResized(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	UINT width = LOWORD(lParam);
	UINT height = HIWORD(lParam);

	// Resize statusbar
	SendMessage(m_HwndStatusbar, WM_SIZE, wParam, lParam);
	ComputeStatusBarSections();

	// Resize title window
	if (m_ListHwnd != NULL)
	{
		MoveWindow(m_ListHwnd, 0, 0, LOWORD(lParam), HIWORD(lParam), TRUE);
	}

	// Resize render window
	int render_width, render_height;
	ComputeRenderWindowSize(&render_width, &render_height);
	SetWindowPos(m_RenderHwnd, NULL, 0, 0, render_width, render_height, SWP_FRAMECHANGED | SWP_NOMOVE);

	// Don't resize on minimized
	if (wParam == SIZE_MINIMIZED)
		return;

	// Resize target
	if (m_MainRenderTarget != nullptr)
	{
		m_MainRenderTarget->Resize(render_width, render_height);
		m_Application->m_RenderShader->UpdateSize(render_width, render_height, m_Application->AppSettings.stretch_display);
	}
}

void MainWindow::CreateMainWindow(const std::string& title, int width, int height)
{
	HINSTANCE hInstance = GetModuleHandle(NULL);
	const std::wstring window_title = Utilities::ConvertToWString(title);
	m_RegisterClassName = window_title;

	// Setup window class
	WNDCLASS wc = {};
	wc.style = CS_VREDRAW | CS_HREDRAW;
	wc.lpfnWndProc = MainWndProc;
	wc.hInstance = hInstance;
	wc.hIcon = LoadIcon(hInstance, MAKEINTRESOURCE(IDI_ICON1));
	wc.hCursor = LoadCursor(0, IDC_ARROW);
	wc.lpszClassName = m_RegisterClassName.c_str();
	wc.lpszMenuName = NULL;

	if (!RegisterClass(&wc))
	{
		throw std::exception("RegisterClass Failed");
	}

	// Compute window rectangle dimensions based on requested client area dimensions.
	RECT window_rect = { 0, 0, width, height };
	AdjustWindowRect(&window_rect, WS_OVERLAPPEDWINDOW, false);
	int window_width = window_rect.right - window_rect.left;
	int window_height = window_rect.bottom - window_rect.top;

	// Create window
	m_Hwnd = CreateWindow(wc.lpszClassName, window_title.c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, window_width, window_height, NULL, NULL, hInstance, this);
	if (m_Hwnd == NULL)
	{
		throw std::exception("CreateWindow Failed");
	}

	// Show window
	ShowWindow(m_Hwnd, SW_SHOWNORMAL);
}

void MainWindow::CreateMenuBar()
{
	m_MenuBar = CreateMenu();

	// File menu
	m_FileMenuItem = CreateMenu();
	AppendMenuW(m_FileMenuItem, MF_STRING, m_MenuFileOpenId, L"Open ROM");
	AppendMenuW(m_FileMenuItem, MF_STRING, m_MenuFileOpenRomDirectoryId, L"Choose ROM Folder");
	AppendMenuW(m_FileMenuItem, MF_STRING, m_MenuFileRefreshId, L"Refresh");
	AppendMenuW(m_FileMenuItem, MF_SEPARATOR, NULL, NULL);
	AppendMenuW(m_FileMenuItem, MF_STRING, m_MenuFileCloseId, L"Close");
	AppendMenuW(m_FileMenuItem, MF_STRING, m_MenuFileRestartId, L"Restart");
	AppendMenuW(m_FileMenuItem, MF_SEPARATOR, NULL, NULL);
	AppendMenuW(m_FileMenuItem, MF_STRING, m_MenuFileExitId, L"Exit");
	AppendMenuW(m_MenuBar, MF_POPUP, reinterpret_cast<UINT_PTR>(m_FileMenuItem), L"&File");

	// Saveslot menu
	m_SaveSlotMenuItem = CreateMenu();
	for (int i = 1; i <= 9; ++i)
	{
		std::wstring title = L"Slot " + std::to_wstring(i) + L" - Empty";
		AppendMenuW(m_SaveSlotMenuItem, MF_STRING, m_MenuSaveSlot1 + i, title.c_str());
	}

	// m_LoadSlotMenuItem menu
	m_LoadSlotMenuItem = CreateMenu();
	for (int i = 1; i <= 9; ++i)
	{
		std::wstring title = L"Slot " + std::to_wstring(i) + L" - Empty";
		AppendMenuW(m_LoadSlotMenuItem, MF_STRING, m_MenuLoadSlot1 + i, title.c_str());
	}

	// Emulation menu
	m_EmulationMenuItem = CreateMenu();
	AppendMenuW(m_EmulationMenuItem, MF_UNCHECKED, m_MenuEmulationPausePlay, L"Pause");
	AppendMenuW(m_EmulationMenuItem, MF_SEPARATOR, NULL, NULL);
	AppendMenuW(m_EmulationMenuItem, MF_POPUP, reinterpret_cast<UINT_PTR>(m_SaveSlotMenuItem), L"Save State");
	AppendMenuW(m_EmulationMenuItem, MF_POPUP, reinterpret_cast<UINT_PTR>(m_LoadSlotMenuItem), L"Load State");
	AppendMenuW(m_EmulationMenuItem, MF_SEPARATOR, NULL, NULL);
	AppendMenuW(m_EmulationMenuItem, MF_UNCHECKED, m_MenuEmulationDoubleSpeed, L"Double Speed");
	AppendMenuW(m_EmulationMenuItem, MF_SEPARATOR, NULL, NULL);
	AppendMenuW(m_EmulationMenuItem, MF_UNCHECKED, m_MenuEmulationScreenshot, L"Screenshot");
	AppendMenuW(m_MenuBar, MF_POPUP, reinterpret_cast<UINT_PTR>(m_EmulationMenuItem), L"Emulation");

	// Game Boy settings, a submenu of Options
	m_GameBoyMenuItem = CreateMenu();
	AppendMenuW(m_GameBoyMenuItem, (m_Application->AppSettings.skip_boot_rom ? MF_CHECKED : MF_UNCHECKED), m_MenuOptionsSkipBootRom, L"Skip Boot ROM");
	AppendMenuW(m_GameBoyMenuItem, (m_Application->AppSettings.dmg_colourisation ? MF_CHECKED : MF_UNCHECKED), m_MenuOptionsDmgColours, L"CGB Colours for DMG Games");
	AppendMenuW(m_GameBoyMenuItem, (m_Application->AppSettings.sgb_border ? MF_CHECKED : MF_UNCHECKED), m_MenuOptionsSgbBorder, L"Super Game Boy Borders");

	// Options menu
	m_OptionsMenuItem = CreateMenu();
	AppendMenuW(m_OptionsMenuItem, MF_STRING, m_MenuOptionsControls, L"Controls");
	AppendMenuW(m_OptionsMenuItem, MF_SEPARATOR, NULL, NULL);
	AppendMenuW(m_OptionsMenuItem, (m_Application->AppSettings.enable_audio ? MF_CHECKED : MF_UNCHECKED), m_MenuOptionsEnableAudio, L"Enable Audio");
	AppendMenuW(m_OptionsMenuItem, MF_STRING | MF_DISABLED, m_MenuOptionsFullScreen, L"Full Screen\tF11");
	AppendMenuW(m_OptionsMenuItem, (m_Application->AppSettings.stretch_display ? MF_CHECKED : MF_UNCHECKED), m_MenuOptionsStretchDisplay, L"Stretch Display");
	AppendMenuW(m_OptionsMenuItem, (m_Application->AppSettings.linear_filtering ? MF_CHECKED : MF_UNCHECKED), m_MenuOptionsLinearFilter, L"Linear Filtering");
	AppendMenuW(m_OptionsMenuItem, MF_SEPARATOR, NULL, NULL);
	AppendMenuW(m_OptionsMenuItem, MF_POPUP, reinterpret_cast<UINT_PTR>(m_GameBoyMenuItem), L"Game Boy");
	AppendMenuW(m_OptionsMenuItem, MF_SEPARATOR, NULL, NULL);
	AppendMenuW(m_OptionsMenuItem, MF_STRING, m_MenuOptionsLinkPlay, L"Link Play");
	AppendMenuW(m_MenuBar, MF_POPUP, reinterpret_cast<UINT_PTR>(m_OptionsMenuItem), L"Options");

	// Tools menu
	m_ToolsMenuItem = CreateMenu();
	AppendMenuW(m_ToolsMenuItem, MF_STRING | MF_DISABLED, m_MenuToolsCheats, L"Cheats");
	AppendMenuW(m_ToolsMenuItem, MF_STRING | MF_DISABLED, m_MenuToolsProperties, L"Properties");
	AppendMenuW(m_ToolsMenuItem, MF_SEPARATOR, NULL, NULL);
	AppendMenuW(m_ToolsMenuItem, MF_STRING | MF_DISABLED, m_MenuToolsFrameAdvance, L"Frame Advance");
	AppendMenuW(m_ToolsMenuItem, MF_STRING | MF_DISABLED, m_MenuToolsStepAdvance, L"Step Advance");
	AppendMenuW(m_ToolsMenuItem, MF_SEPARATOR, NULL, NULL);
	AppendMenuW(m_ToolsMenuItem, MF_UNCHECKED, m_MenuToolsDebugger, L"Debugger\tCtrl+D");
	AppendMenuW(m_ToolsMenuItem, MF_UNCHECKED, m_MenuToolsMemory, L"Memory");
	AppendMenuW(m_ToolsMenuItem, MF_SEPARATOR, NULL, NULL);
	AppendMenuW(m_ToolsMenuItem, MF_UNCHECKED, m_MenuToolsTileData, L"Tile Data");
	AppendMenuW(m_ToolsMenuItem, MF_UNCHECKED, m_MenuToolsTileMap, L"Tile Map");
	AppendMenuW(m_ToolsMenuItem, MF_UNCHECKED, m_MenuToolsOam, L"Objects (OAM)");
	AppendMenuW(m_ToolsMenuItem, MF_SEPARATOR, NULL, NULL);
	AppendMenuW(m_ToolsMenuItem, MF_STRING | MF_DISABLED, m_MenuToolsExportAssembly, L"Export Assembly");
	AppendMenuW(m_MenuBar, MF_POPUP, reinterpret_cast<UINT_PTR>(m_ToolsMenuItem), L"Tools");

	// No game is loaded yet, so there is nothing to save or load
	UpdateSaveStateDetails();

	// Assign menubar to window
	SetMenu(m_Hwnd, m_MenuBar);
}

void MainWindow::CreateStatusBar()
{
	// Ensure that the common control DLL is loaded
	InitCommonControls();

	// Create the status bar
	HINSTANCE hInstance = GetModuleHandle(NULL);
	m_HwndStatusbar = CreateWindow(STATUSCLASSNAME, NULL, SBARS_SIZEGRIP | WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, m_Hwnd, m_StatusBar, hInstance, NULL);
	ComputeStatusBarSections();
}

void MainWindow::ComputeStatusBarSections()
{
	// Calculate status bar
	RECT status_rect;
	GetClientRect(m_HwndStatusbar, &status_rect);

	// The link section is a fixed width at the end; the rest share what's left
	const int link_width = 230;
	int section_width = (status_rect.right - link_width) / 3;

	// Create sections
	std::vector<int> edges = { section_width * 1, section_width * 2, section_width * 3, status_rect.right };
	SendMessage(m_HwndStatusbar, SB_SETPARTS, (WPARAM)edges.size(), (LPARAM)edges.data());
}

void MainWindow::CreateRomListWindow()
{
	HINSTANCE hInstance = GetModuleHandle(NULL);

	// Init common controls
	INITCOMMONCONTROLSEX icex = { sizeof(INITCOMMONCONTROLSEX), ICC_LISTVIEW_CLASSES };
	InitCommonControlsEx(&icex);

	// Populate ROM paths
	m_ListHwnd = NULL;
	m_ListMessage.clear();
	const std::filesystem::path rom_directory = GetRomDirectory();
	std::error_code error;
	if (std::filesystem::is_directory(rom_directory, error))
	{
		// One row per ROM, sorted with favourites first and then by name
		struct RomRow
		{
			std::wstring title;
			std::wstring time_played;
			std::wstring last_played;
			bool favourite = false;
		};
		std::vector<RomRow> rows;

		// Stop at the first error, such as the folder going away, rather than throwing
		const std::filesystem::directory_iterator end;
		for (auto it = std::filesystem::directory_iterator(rom_directory, error); !error && it != end; it.increment(error))
		{
			const std::filesystem::directory_entry& entry = *it;
			const std::wstring extension = entry.path().extension().wstring();
			if (_wcsicmp(extension.c_str(), L".gb") == 0 || _wcsicmp(extension.c_str(), L".gbc") == 0 || (FeatureFlags::GameBoyAdvance && _wcsicmp(extension.c_str(), L".gba") == 0))
			{
				RomRow row;
				row.title = entry.path().filename().wstring();

				std::wstring total_time_played = L"No time played";
				std::wstring last_played = L"Never played";

				for (auto& gameData : m_Application->ProfileDataList.gameData)
				{
					if (entry.path().filename() == gameData.filename)
					{
						row.favourite = gameData.favourite;

						// Favouriting a game that has never been played gives it an entry with no play stats
						if (gameData.lastPlayed.empty())
						{
							continue;
						}

						// Total Play Time
						int time_played = gameData.totalPlayTimeMinutes;
						if (time_played >= 120)
						{
							total_time_played = CountOf(time_played / 60, L"hour");
							if (time_played % 60 != 0)
							{
								total_time_played += L" " + CountOf(time_played % 60, L"minute");
							}
						}
						else if (time_played > 0)
						{
							total_time_played = CountOf(time_played, L"minute");
						}
						else
						{
							total_time_played = L"Less than a minute";
						}

						// Last Played
						std::string last_played_json = gameData.lastPlayed;

						// Remove extra info to match format
						std::string trimmed = last_played_json.substr(0, 19);

						// Declare a sys_time object for parsing the datetime
						std::chrono::sys_time<std::chrono::seconds> tp;

						// Parse the datetime without milliseconds and timezone
						std::stringstream ss(trimmed);
						ss >> std::chrono::parse("%FT%T", tp);

						if (!ss.fail())
						{
							// Convert sys_time to year_month_day for formatting
							auto ymd = std::chrono::year_month_day{ std::chrono::floor<std::chrono::days>(tp) };
							last_played = Utilities::ConvertToWString(std::format("{:%d/%m/%Y}", ymd));
						}
					}
				}

				row.time_played = total_time_played;
				row.last_played = last_played;
				rows.push_back(row);
			}
		}

		std::sort(rows.begin(), rows.end(), [](const RomRow& a, const RomRow& b)
		{
			if (a.favourite != b.favourite)
			{
				return a.favourite;
			}

			return lstrcmpiW(a.title.c_str(), b.title.c_str()) < 0;
		});

		if (rows.empty())
		{
			// An empty list doesn't say what to do next
			const std::wstring extensions = FeatureFlags::GameBoyAdvance ? L".gb, .gbc or .gba" : L".gb or .gbc";
			ShowListMessage(L"No games found in:\n" + std::filesystem::absolute(rom_directory, error).wstring()
				+ L"\n\nAdd " + extensions + L" files there and choose File > Refresh,\nor choose another folder with File > Choose ROM Folder.");
			return;
		}

		int width, height;
		ComputeRenderWindowSize(&width, &height);

		// Create ListView
		m_ListHwnd = CreateWindow(WC_LISTVIEW, L"",
			WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_NOSORTHEADER,
			0, 0, width, height, m_Hwnd, reinterpret_cast<HMENU>((UINT_PTR)m_ListMenuId), hInstance, this);

		// Add columns
		LVCOLUMN lvCol = { 0 };
		lvCol.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;

		const wchar_t* title = L"Title";
		lvCol.pszText = const_cast<wchar_t*>(title);
		lvCol.cx = 400;
		ListView_InsertColumn(m_ListHwnd, 0, &lvCol);

		const wchar_t* time_played = L"Time Played";
		lvCol.pszText = const_cast<wchar_t*>(time_played);
		lvCol.cx = 200;
		ListView_InsertColumn(m_ListHwnd, 1, &lvCol);

		const wchar_t* last_played = L"Last Played";
		lvCol.pszText = const_cast<wchar_t*>(last_played);
		lvCol.cx = 200;
		ListView_InsertColumn(m_ListHwnd, 2, &lvCol);

		// Favourites show a star before the title. The list destroys the image list with itself
		ListView_SetImageList(m_ListHwnd, CreateFavouriteImageList(), LVSIL_SMALL);

		for (int i = 0; i < rows.size(); ++i)
		{
			LVITEM lvItem = { 0 };
			lvItem.mask = LVIF_TEXT | LVIF_IMAGE;
			lvItem.iItem = i;
			lvItem.iImage = rows[i].favourite ? 0 : I_IMAGENONE;
			lvItem.pszText = (LPWSTR)rows[i].title.c_str();
			ListView_InsertItem(m_ListHwnd, &lvItem);

			ListView_SetItemText(m_ListHwnd, i, 1, (LPWSTR)rows[i].time_played.c_str());
			ListView_SetItemText(m_ListHwnd, i, 2, (LPWSTR)rows[i].last_played.c_str());
		}

		ListView_SetExtendedListViewStyle(m_ListHwnd, LVS_EX_FULLROWSELECT);
		SetWindowSubclass(m_ListHwnd, RomListSubclassProc, 1, reinterpret_cast<DWORD_PTR>(this));

		ShowWindow(m_ListHwnd, SW_SHOW);
		UpdateWindow(m_ListHwnd);
	}
	else
	{
		ShowListMessage(L"ROM folder not found:\n" + std::filesystem::absolute(rom_directory, error).wstring()
			+ L"\n\nChoose the folder your games are in with File > Choose ROM Folder.");
	}
}

void MainWindow::ShowListMessage(const std::wstring& message)
{
	// The main window paints it in place of the list
	m_ListMessage = message;
	InvalidateRect(m_Hwnd, NULL, TRUE);
}

void MainWindow::CreateRenderWindow()
{
	HINSTANCE hInstance = GetModuleHandle(NULL);

	int width, height;
	ComputeRenderWindowSize(&width, &height);

	// Create render window as a child of the main window
	m_RenderHwnd = CreateWindow(m_RegisterClassName.c_str(), L"EmulatorWindow", WS_POPUP | WS_VISIBLE | WS_SYSMENU | WS_CHILD, 0, 0, width, height, NULL, NULL, hInstance, this);
	if (m_RenderHwnd == NULL)
	{
		throw std::exception("CreateWindow Failed");
	}

	SetParent(m_RenderHwnd, m_Hwnd);
	ShowWindow(m_RenderHwnd, SW_HIDE);

	// Target
	m_MainRenderTarget = m_Application->GetRenderDevice()->CreateRenderTarget();
	m_MainRenderTarget->Create(m_RenderHwnd);
	m_MainRenderTarget->DisableFullscreenAltEnter();

	// Texture
	m_MainRenderTexture = m_Application->GetRenderDevice()->CreateTexture();
	m_MainRenderTexture->Create(160, 144);

	// Shader
	m_Application->m_RenderShader->UpdateSize(width, height, m_Application->AppSettings.stretch_display);

	m_Application->m_DisplayOutput = std::make_unique<DisplayOutput>(m_MainRenderTexture.get());
}

void MainWindow::ComputeRenderWindowSize(int* width, int* height)
{
	// Calculate main window rectangle
	RECT window_rect;
	GetClientRect(m_Hwnd, &window_rect);

	// Calculate status bar
	RECT status_rect;
	GetClientRect(m_HwndStatusbar, &status_rect);

	// Compute size. The status bar is hidden in full screen
	*width = (window_rect.right);
	*height = m_FullScreen ? window_rect.bottom : (window_rect.bottom - status_rect.bottom);
}

void MainWindow::SetFullScreen(bool full_screen)
{
	const bool has_game = !m_FilePath.empty();
	if (full_screen == m_FullScreen || (full_screen && !has_game))
	{
		return;
	}

	const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(m_Hwnd, GWL_STYLE));
	if (full_screen)
	{
		MONITORINFO monitor = { sizeof(MONITORINFO) };
		if (!GetWindowPlacement(m_Hwnd, &m_WindowPlacement) || !GetMonitorInfoW(MonitorFromWindow(m_Hwnd, MONITOR_DEFAULTTONEAREST), &monitor))
		{
			return;
		}

		// Set first, so the resizes below lay out without the status bar
		m_FullScreen = true;
		ShowWindow(m_HwndStatusbar, SW_HIDE);
		SetMenu(m_Hwnd, NULL);
		SetWindowLongPtrW(m_Hwnd, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
		SetWindowPos(m_Hwnd, HWND_TOP, monitor.rcMonitor.left, monitor.rcMonitor.top,
			monitor.rcMonitor.right - monitor.rcMonitor.left, monitor.rcMonitor.bottom - monitor.rcMonitor.top,
			SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
	}
	else
	{
		// Puts the window back where it was, maximised or not
		m_FullScreen = false;
		SetWindowLongPtrW(m_Hwnd, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
		ShowWindow(m_HwndStatusbar, SW_SHOW);
		SetMenu(m_Hwnd, m_MenuBar);
		SetWindowPlacement(m_Hwnd, &m_WindowPlacement);
		SetWindowPos(m_Hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
	}
}

void MainWindow::SetStatusBarTitle(const std::string& text)
{
	int section = 0;
	std::wstring str = Utilities::ConvertToWString(text);
	SendMessage(m_HwndStatusbar, SB_SETTEXT, section | SBT_POPOUT, reinterpret_cast<LPARAM>(str.data()));
}

void MainWindow::SetStatusBarStats(const std::string& text)
{
	int section = 1;
	std::wstring str = Utilities::ConvertToWString(text);
	SendMessage(m_HwndStatusbar, SB_SETTEXT, section | SBT_POPOUT, reinterpret_cast<LPARAM>(str.data()));
}

void MainWindow::SetStatusBarState(const std::string& text)
{
	int section = 2;
	std::wstring str = Utilities::ConvertToWString(text);
	SendMessage(m_HwndStatusbar, SB_SETTEXT, section | SBT_POPOUT, reinterpret_cast<LPARAM>(str.data()));
}

void MainWindow::SetStatusBarLink(const std::string& text)
{
	int section = 3;
	std::wstring str = Utilities::ConvertToWString(text);
	SendMessage(m_HwndStatusbar, SB_SETTEXT, section | SBT_POPOUT, reinterpret_cast<LPARAM>(str.data()));
}

void MainWindow::OnLinkChanged()
{
	// Shown whether or not the Link Play window is open, so a drop mid-game isn't missed.
	// Link lost stays until the next link action.
	LinkStatus status = m_Application->m_NetworkOutput->GetStatus();
	switch (status.state)
	{
		case LinkState::Hosting:
			SetStatusBarLink("Hosting, waiting for a player");
			break;
		case LinkState::Joining:
			SetStatusBarLink("Joining " + status.peer_address);
			break;
		case LinkState::Linked:
			SetStatusBarLink("Linked with " + status.peer_address);

			// Remember hosts this PC joined, for the Join tab's recent list
			if (!status.is_host)
			{
				AddRecentLinkAddress(&m_Application->AppSettings, status.peer_address);
				SaveSettings("settings.json", m_Application->AppSettings);
			}
			break;
		case LinkState::Lost:
			SetStatusBarLink("Link lost, other player left");
			break;
		default:
			SetStatusBarLink("");
			break;
	}

	if (LinkPlayWindow* window = m_Application->GetLinkPlayWindow())
	{
		window->OnLinkChanged();
	}
}

void MainWindow::ExportAssembly()
{
	CgbEmulator* emulator = m_Application->GetEmulator();
	if (emulator == nullptr || emulator->GetCartridge() == nullptr)
	{
		return;
	}

	const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
	if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE)
	{
		MessageBoxW(m_Hwnd, L"Could not open the save dialog.", L"Export Assembly", MB_OK | MB_ICONERROR);
		return;
	}

	// Release the dialog and shell item before balancing COM initialization.
	{
		Microsoft::WRL::ComPtr<IFileSaveDialog> dialog;
		HRESULT hr = CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dialog));
		if (SUCCEEDED(hr))
		{
			const COMDLG_FILTERSPEC filters[] = { { L"Assembly listing", L"*.asm" } };
			std::filesystem::path filename = std::filesystem::path(m_FilePath).filename();
			filename.replace_extension(L".asm");
			hr = dialog->SetFileTypes(1, filters);
			if (SUCCEEDED(hr)) hr = dialog->SetDefaultExtension(L"asm");
			if (SUCCEEDED(hr)) hr = dialog->SetFileName(filename.c_str());
			if (SUCCEEDED(hr)) hr = dialog->SetTitle(L"Export Assembly");
			if (SUCCEEDED(hr)) hr = dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT | FOS_PATHMUSTEXIST);
			if (SUCCEEDED(hr)) hr = dialog->Show(m_Hwnd);
		}

		if (SUCCEEDED(hr))
		{
			Microsoft::WRL::ComPtr<IShellItem> item;
			hr = dialog->GetResult(&item);
			PWSTR path = nullptr;
			if (SUCCEEDED(hr)) hr = item->GetDisplayName(SIGDN_FILESYSPATH, &path);
			if (SUCCEEDED(hr))
			{
				try
				{
					const std::filesystem::path destination(path);
					std::error_code error;
					if (std::filesystem::equivalent(destination, std::filesystem::path(m_FilePath), error))
					{
						throw std::runtime_error("Choose an assembly file other than the loaded ROM.");
					}

					std::ofstream output;
					output.exceptions(std::ios::failbit | std::ios::badbit);
					output.open(destination);
					Disassembler::Export(output, emulator->GetCartridge()->GetCartridgeData().data);
					output.close();
					MessageBoxW(m_Hwnd, L"Assembly exported successfully.", L"Export Assembly", MB_OK | MB_ICONINFORMATION);
				}
				catch (const std::exception& exception)
				{
					MessageBoxA(m_Hwnd, exception.what(), "Export Assembly", MB_OK | MB_ICONERROR);
				}
			}
			CoTaskMemFree(path);
		}

		if (FAILED(hr) && hr != HRESULT_FROM_WIN32(ERROR_CANCELLED))
		{
			MessageBoxW(m_Hwnd, L"Could not select an assembly file.", L"Export Assembly", MB_OK | MB_ICONERROR);
		}
	}
	if (SUCCEEDED(initialized)) CoUninitialize();
}

void MainWindow::TakeScreenshot()
{
	// A GBA frame is a finished copy, so the game needn't be paused to read it
	const auto gba = m_Application->GetGbaFrame();
	CgbEmulator* emulator = m_Application->GetEmulator();
	if (!gba && !emulator->IsRunning())
	{
		return;
	}

	if (!gba)
	{
		emulator->Pause(true);
	}

	// Generate a GUID for name
	GUID gidReference;
	HRESULT hCreateGuid = CoCreateGuid(&gidReference);

	WCHAR str[256];
	int len = StringFromGUID2(gidReference, str, 256);

	std::string guid(Utilities::ConvertToString(str));
	std::string filename = guid + ".png";

	// Save screenshots in /Screenshots/{filename} folder
	std::filesystem::path savepath("Screenshots");
	savepath.append(std::filesystem::path(m_FilePath).filename().string());

	if (!std::filesystem::exists(savepath))
	{
		std::filesystem::create_directories(savepath);
	}

	savepath.append(filename);

	// Both cores write pixels as RGBA bytes
	const int width = gba ? Gba::Display::Width : 160;
	const int height = gba ? Gba::Display::Height : 144;
	const uint8_t* videoBuffer = gba ? reinterpret_cast<const uint8_t*>(gba->display.pixels.data()) : static_cast<const uint8_t*>(emulator->GetVideoBuffer());
	const int videoPitch = gba ? width * 4 : emulator->GetVideoPitch();

	std::vector<uint8_t> imageData(width * height * 4);

	// Copy the video buffer into the imageData buffer, row by row
	for (int row = 0; row < height; ++row)
	{
		std::memcpy(imageData.data() + row * width * 4, videoBuffer + row * videoPitch, width * 4);
	}

	// Save the image as PNG
	stbi_write_png(savepath.string().c_str(), width, height, 4, imageData.data(), width * 4);

	if (!gba)
	{
		emulator->Pause(false);
	}
}
