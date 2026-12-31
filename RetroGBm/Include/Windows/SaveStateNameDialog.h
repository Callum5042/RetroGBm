#pragma once

#include "ModalWindow.h"

#include <functional>
#include <string>
#include <vector>

// Asks for the name of a new or renamed save state. Disables its owner while open.
class SaveStateNameDialog : public ModalWindow
{
public:
	// Called with the name, once the dialog has closed
	using Accept = std::function<void(const std::wstring& name)>;

	SaveStateNameDialog();

	// taken_names are the other save states, which the name can't match
	void Show(HWND owner, const std::wstring& title, const std::wstring& name, const std::wstring& confirm_text, std::vector<std::wstring> taken_names, Accept accept);

	// "Save 1", or the first number that isn't used yet
	static std::wstring GetNewName(const std::vector<std::wstring>& taken_names);

	LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) override;

private:
	std::vector<std::wstring> m_TakenNames;
	Accept m_Accept;

	void CreateControls(const std::wstring& name, const std::wstring& confirm_text);

	// The typed name without spaces around it
	std::wstring GetName() const;
	void UpdateError();
	void Submit();

	HWND m_EditName = NULL;
	HWND m_LabelError = NULL;
	HWND m_ButtonConfirm = NULL;

	static const int m_ControlNameId = 100;
};
