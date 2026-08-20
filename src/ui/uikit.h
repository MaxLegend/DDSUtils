// Thin Win32 helpers shared by both applications: DPI, fonts, controls, shell dialogs
// and the colour-coded log pane.
#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <string>
#include <vector>

#include "../core/job.h"

namespace ui {

// Per-monitor v2 when the OS supports it, plain system-DPI awareness otherwise.
void EnableDpiAwareness();
int  DpiForWindowOrSystem(HWND window);

// Scales a 96-dpi design measurement to the given dpi.
int Scale(int logicalPixels, int dpi);

struct Fonts
{
    HFONT ui = nullptr;
    HFONT mono = nullptr;

    void Create(int dpi);
    void Destroy();
};

HWND MakeControl(const wchar_t* className, const wchar_t* text, DWORD style,
                 HWND parent, int id, HFONT font);

std::wstring GetText(HWND control);
void SetText(HWND control, const std::wstring& text);
bool IsChecked(HWND control);
void SetChecked(HWND control, bool checked);

// Shell pickers. PickFiles allows a multiple selection.
bool PickFolder(HWND owner, const std::wstring& initial, std::wstring& out);
bool PickFile(HWND owner, const std::wstring& initial, std::wstring& out);
bool PickFiles(HWND owner, const std::wstring& initial, std::vector<std::wstring>& out);

// Read-only rich edit (falls back to a plain edit if Msftedit is unavailable) that
// colours lines by severity.
class LogView
{
public:
    void Create(HWND parent, HFONT font);
    HWND handle() const { return control_; }
    void Append(LogLevel level, const std::wstring& text);
    void Clear();

private:
    HWND control_ = nullptr;
    bool rich_ = false;
};

// Settings stored next to the user's profile, one INI per application.
class Settings
{
public:
    explicit Settings(const wchar_t* appFolderName);
    std::wstring Get(const wchar_t* key, const wchar_t* fallback) const;
    int GetInt(const wchar_t* key, int fallback) const;
    bool GetBool(const wchar_t* key, bool fallback) const;
    void Put(const wchar_t* key, const std::wstring& value) const;
    void PutInt(const wchar_t* key, int value) const;
    void PutBool(const wchar_t* key, bool value) const;

private:
    std::wstring file_;
};

}  // namespace ui
