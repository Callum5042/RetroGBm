#pragma once

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <array>
#include <string>
#include <vector>

#include "SettingsParser.h"

class Application;

// Options > Controls: edits the keyboard and controller bindings and hotkeys. Changes are applied and saved on Save.
// Disables the main window while open.
class ControlsWindow
{
public:
	ControlsWindow(Application* application);
	virtual ~ControlsWindow();

	void Show(HWND owner);
	void Close();

	inline bool IsOpen() const { return m_Hwnd != NULL; }

	// Captures the key for the binding being set, then handles Tab, Enter and Esc. Returns true if the message was consumed.
	bool HandleDialogMessage(MSG* msg);

	LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

private:
	enum class Device { Keyboard = 0, Controller = 1 };

	Application* m_Application = nullptr;
	HWND m_Hwnd = NULL;
	HWND m_Owner = NULL;

	// The bindings being edited, copied from the app's settings when the window opens
	Settings m_Edit;

	// One row per Game Boy button and hotkey, on each tab
	struct Row
	{
		Device device = Device::Keyboard;
		bool hotkey = false;
		size_t index = 0;
		const wchar_t* name = L"";

		HWND label = NULL;
		HWND binding = NULL;
		HWND clear = NULL;
		HWND warning = NULL;
	};

	std::vector<Row> m_Rows;
	int& GetBinding(const Row& row);
	std::wstring GetBindingName(const Row& row);

	// The tab on show
	Device m_Device = Device::Keyboard;
	void ShowDevice(Device device);

	// The row waiting for a key or button press, or -1
	int m_Listening = -1;
	void StartListening(int row);
	void StopListening();
	void SetBinding(int row, int value);

	// The key that finished listening. Its key up is swallowed so it doesn't press a button.
	WPARAM m_SwallowKeyUp = 0;

	// Controller buttons held when listening started, which don't count until released
	int m_HeldAtStart = 0;
	void PollController();

	void RefreshRows();
	void RefreshStick();
	void ResetToDefaults();
	void Save();

	// Layout
	static const int m_ClientWidth = 540;
	static const int m_Margin = 16;
	static const int m_ButtonHeight = 26;
	static const int m_RowPitch = 30;
	int m_ClientHeight = 0;
	RECT m_Page = {};

	HFONT m_Font = NULL;
	HFONT m_BoldFont = NULL;
	void ReleaseFonts();

	void CreateControls();
	void PaintBackground(HDC hdc);

	// Controls on both tabs, shown with their tab
	std::array<std::vector<HWND>, 2> m_PageControls;

	HWND m_Tabs = NULL;
	std::array<HWND, 2> m_LabelHint = {};
	HWND m_ButtonReset = NULL;
	HWND m_ButtonCancel = NULL;
	HWND m_ButtonSave = NULL;

	// Controller tab
	HWND m_ComboController = NULL;
	HWND m_LabelStatus = NULL;
	bool m_Connected = false;
	HWND m_CheckStick = NULL;
	HWND m_SliderDeadzone = NULL;
	HWND m_LabelDeadzone = NULL;

	static const int m_ControlTabsId = 100;
	static const int m_ControlResetId = 101;
	static const int m_ControlControllerId = 102;
	static const int m_ControlStickId = 103;
	static const int m_ControlDeadzoneId = 104;
	static const int m_ControlBindingId = 200;
	static const int m_ControlClearId = 300;
	static const int m_PollTimerId = 1;
};
