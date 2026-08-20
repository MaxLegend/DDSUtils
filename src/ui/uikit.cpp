#include "uikit.h"

#include <commctrl.h>
#include <richedit.h>
#include <shlobj.h>

#include <cstdlib>
#include <cwchar>

#include "../core/strutil.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")

namespace ui {

// --------------------------------------------------------------------- dpi

void EnableDpiAwareness()
{
    using SetContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    if (HMODULE user32 = ::GetModuleHandleW(L"user32.dll"))
    {
        auto setContext = reinterpret_cast<SetContextFn>(
            ::GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (setContext && setContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
            return;
    }
    ::SetProcessDPIAware();
}

int DpiForWindowOrSystem(HWND window)
{
    using GetDpiFn = UINT(WINAPI*)(HWND);
    if (HMODULE user32 = ::GetModuleHandleW(L"user32.dll"))
    {
        auto getDpi = reinterpret_cast<GetDpiFn>(::GetProcAddress(user32, "GetDpiForWindow"));
        if (getDpi && window)
        {
            const UINT dpi = getDpi(window);
            if (dpi > 0) return static_cast<int>(dpi);
        }
    }
    const HDC dc = ::GetDC(nullptr);
    const int dpi = ::GetDeviceCaps(dc, LOGPIXELSX);
    ::ReleaseDC(nullptr, dc);
    return dpi > 0 ? dpi : 96;
}

int Scale(int logicalPixels, int dpi)
{
    return ::MulDiv(logicalPixels, dpi, 96);
}

// ------------------------------------------------------------------- fonts

void Fonts::Create(int dpi)
{
    Destroy();

    NONCLIENTMETRICSW metrics = {};
    metrics.cbSize = sizeof(metrics);
    ::SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);

    LOGFONTW face = metrics.lfMessageFont;
    face.lfHeight = -Scale(12, dpi);
    ui = ::CreateFontIndirectW(&face);

    LOGFONTW monoFace = {};
    monoFace.lfHeight = -Scale(12, dpi);
    monoFace.lfCharSet = DEFAULT_CHARSET;
    monoFace.lfQuality = CLEARTYPE_QUALITY;
    wcscpy_s(monoFace.lfFaceName, L"Consolas");
    mono = ::CreateFontIndirectW(&monoFace);
}

void Fonts::Destroy()
{
    if (ui) { ::DeleteObject(ui); ui = nullptr; }
    if (mono) { ::DeleteObject(mono); mono = nullptr; }
}

// ---------------------------------------------------------------- controls

HWND MakeControl(const wchar_t* className, const wchar_t* text, DWORD style,
                 HWND parent, int id, HFONT font)
{
    HWND control = ::CreateWindowExW(0, className, text, style | WS_CHILD, 0, 0, 10, 10, parent,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                     ::GetModuleHandleW(nullptr), nullptr);
    if (control) ::SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return control;
}

std::wstring GetText(HWND control)
{
    const int length = ::GetWindowTextLengthW(control);
    if (length <= 0) return std::wstring();
    std::wstring text(static_cast<size_t>(length), L'\0');
    ::GetWindowTextW(control, &text[0], length + 1);
    return text;
}

void SetText(HWND control, const std::wstring& text)
{
    ::SetWindowTextW(control, text.c_str());
}

bool IsChecked(HWND control)
{
    return ::SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

void SetChecked(HWND control, bool checked)
{
    ::SendMessageW(control, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
}

// ---------------------------------------------------------------- dialogs

namespace {

const COMDLG_FILTERSPEC kImageFilters[] = {
    { L"Images", L"*.png;*.tga;*.jpg;*.jpeg;*.bmp;*.tif;*.tiff" },
    { L"All files", L"*.*" },
};

void ApplyStartFolder(IFileOpenDialog* dialog, const std::wstring& dir)
{
    if (dir.empty()) return;
    IShellItem* item = nullptr;
    if (SUCCEEDED(::SHCreateItemFromParsingName(dir.c_str(), nullptr, IID_PPV_ARGS(&item))))
    {
        dialog->SetFolder(item);
        item->Release();
    }
}

bool PathOf(IShellItem* item, std::wstring& out)
{
    PWSTR raw = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &raw))) return false;
    out = raw;
    ::CoTaskMemFree(raw);
    return true;
}

bool ShowPicker(HWND owner, DWORD extraFlags, bool fileMode, const std::wstring& initial,
                std::vector<std::wstring>& out)
{
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        return false;

    DWORD flags = 0;
    dialog->GetOptions(&flags);
    dialog->SetOptions(flags | FOS_FORCEFILESYSTEM | extraFlags);

    if (fileMode)
        dialog->SetFileTypes(ARRAYSIZE(kImageFilters), kImageFilters);

    ApplyStartFolder(dialog, fileMode ? ParentDirectory(initial) : initial);

    bool picked = false;
    if (SUCCEEDED(dialog->Show(owner)))
    {
        IShellItemArray* items = nullptr;
        if (SUCCEEDED(dialog->GetResults(&items)))
        {
            DWORD count = 0;
            items->GetCount(&count);
            for (DWORD i = 0; i < count; ++i)
            {
                IShellItem* item = nullptr;
                if (SUCCEEDED(items->GetItemAt(i, &item)))
                {
                    std::wstring path;
                    if (PathOf(item, path))
                    {
                        out.push_back(path);
                        picked = true;
                    }
                    item->Release();
                }
            }
            items->Release();
        }
    }
    dialog->Release();
    return picked;
}

}  // namespace

bool PickFolder(HWND owner, const std::wstring& initial, std::wstring& out)
{
    std::vector<std::wstring> picked;
    if (!ShowPicker(owner, FOS_PICKFOLDERS, false, initial, picked) || picked.empty()) return false;
    out = picked.front();
    return true;
}

bool PickFile(HWND owner, const std::wstring& initial, std::wstring& out)
{
    std::vector<std::wstring> picked;
    if (!ShowPicker(owner, 0, true, initial, picked) || picked.empty()) return false;
    out = picked.front();
    return true;
}

bool PickFiles(HWND owner, const std::wstring& initial, std::vector<std::wstring>& out)
{
    return ShowPicker(owner, FOS_ALLOWMULTISELECT, true, initial, out);
}

// -------------------------------------------------------------------- log

void LogView::Create(HWND parent, HFONT font)
{
    const DWORD style = WS_VISIBLE | WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL;

    rich_ = ::LoadLibraryW(L"Msftedit.dll") != nullptr;
    if (rich_)
        control_ = MakeControl(L"RICHEDIT50W", L"", style, parent, -1, font);

    if (!control_)
    {
        rich_ = false;
        control_ = MakeControl(L"EDIT", L"", style, parent, -1, font);
    }

    ::SendMessageW(control_, EM_SETLIMITTEXT, 0, 0);
    if (rich_)
        ::SendMessageW(control_, EM_EXLIMITTEXT, 0, 0x7FFFFF);
}

void LogView::Append(LogLevel level, const std::wstring& text)
{
    if (!control_) return;

    std::wstring line = text + L"\r\n";
    if (!rich_)
    {
        if (level == LogLevel::Warning) line = L"[!] " + line;
        else if (level == LogLevel::Error) line = L"[X] " + line;
    }

    // A read-only edit ignores EM_REPLACESEL, so the flag comes off for the insert.
    const LRESULT length = ::SendMessageW(control_, WM_GETTEXTLENGTH, 0, 0);
    ::SendMessageW(control_, EM_SETREADONLY, FALSE, 0);
    ::SendMessageW(control_, EM_SETSEL, static_cast<WPARAM>(length), static_cast<LPARAM>(length));

    if (rich_)
    {
        COLORREF color = RGB(30, 30, 30);
        switch (level)
        {
            case LogLevel::Good:    color = RGB(0, 120, 40); break;
            case LogLevel::Warning: color = RGB(180, 100, 0); break;
            case LogLevel::Error:   color = RGB(190, 30, 30); break;
            default: break;
        }
        CHARFORMAT2W format = {};
        format.cbSize = sizeof(format);
        format.dwMask = CFM_COLOR;
        format.crTextColor = color;
        ::SendMessageW(control_, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&format));
    }

    ::SendMessageW(control_, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(line.c_str()));
    ::SendMessageW(control_, EM_SETREADONLY, TRUE, 0);
    ::SendMessageW(control_, EM_SCROLLCARET, 0, 0);
}

void LogView::Clear()
{
    if (control_) SetText(control_, L"");
}

// --------------------------------------------------------------- settings

Settings::Settings(const wchar_t* appFolderName)
{
    wchar_t appData[MAX_PATH] = {};
    if (::GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH) == 0) return;

    const std::wstring dir = JoinPath(appData, appFolderName);
    ::CreateDirectoryW(dir.c_str(), nullptr);
    file_ = JoinPath(dir, L"settings.ini");
}

std::wstring Settings::Get(const wchar_t* key, const wchar_t* fallback) const
{
    if (file_.empty()) return fallback;
    wchar_t buffer[1024] = {};
    ::GetPrivateProfileStringW(L"main", key, fallback, buffer, _countof(buffer), file_.c_str());
    return buffer;
}

int Settings::GetInt(const wchar_t* key, int fallback) const
{
    if (file_.empty()) return fallback;
    const std::wstring value = Get(key, std::to_wstring(fallback).c_str());
    return _wtoi(value.c_str());
}

bool Settings::GetBool(const wchar_t* key, bool fallback) const
{
    return Get(key, fallback ? L"1" : L"0") == L"1";
}

void Settings::Put(const wchar_t* key, const std::wstring& value) const
{
    if (file_.empty()) return;
    ::WritePrivateProfileStringW(L"main", key, value.c_str(), file_.c_str());
}

void Settings::PutInt(const wchar_t* key, int value) const
{
    Put(key, std::to_wstring(value));
}

void Settings::PutBool(const wchar_t* key, bool value) const
{
    Put(key, value ? L"1" : L"0");
}

}  // namespace ui
