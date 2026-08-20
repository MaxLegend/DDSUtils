// PNGtoDDS Converter - a plain image -> DXT5 converter: pick files or a whole folder,
// choose a size, or write a 512/256/128 pack in one go.

#include "../ui/uikit.h"

#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "../core/image.h"   // IsSupportedImageExtension, for filtering dropped files
#include "../core/strutil.h"
#include "convert.h"

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' "                       "version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {

enum ControlId : int
{
    IdAddFiles = 1000,
    IdAddFolder,
    IdRemove,
    IdClearList,
    IdFileList,
    IdRecursive,
    IdSize,
    IdDetect,
    IdOverwrite,
    IdOutEdit,
    IdOutBrowse,
    IdConvert,
    IdCreatePack,
    IdCancel,
    IdOpenOutput,
    IdClearLog
};

enum AppMessage : UINT
{
    WmLogLine = WM_APP + 1,
    WmProgress,
    WmJobDone
};

const wchar_t* const kWindowClass = L"PngToDdsMainWindow";
const wchar_t* const kWindowTitle = L"PNGtoDDS Converter";
const wchar_t* const kSettingsFolder = L"PNGtoDDS Converter";

struct Ui
{
    HWND main = nullptr;

    HWND grpSource = nullptr;
    HWND list = nullptr;
    HWND btnAddFiles = nullptr;
    HWND btnAddFolder = nullptr;
    HWND btnRemove = nullptr;
    HWND btnClearList = nullptr;
    HWND chkRecursive = nullptr;
    HWND lblCount = nullptr;

    HWND grpOptions = nullptr;
    HWND lblSize = nullptr;
    HWND cbSize = nullptr;
    HWND chkDetect = nullptr;
    HWND chkOverwrite = nullptr;

    HWND grpOutput = nullptr;
    HWND edOut = nullptr;
    HWND btnOut = nullptr;
    HWND lblOutHint = nullptr;

    HWND btnConvert = nullptr;
    HWND btnPack = nullptr;
    HWND btnCancel = nullptr;
    HWND btnOpen = nullptr;
    HWND progress = nullptr;

    HWND lblLog = nullptr;
    HWND btnClearLog = nullptr;

    ui::LogView log;
};

Ui g_ui;
ui::Fonts g_fonts;
int g_dpi = 96;
std::vector<std::wstring> g_files;

std::thread g_worker;
std::atomic<bool> g_cancel{ false };
std::atomic<bool> g_running{ false };

int S(int logicalPixels) { return ui::Scale(logicalPixels, g_dpi); }

void PostLog(LogLevel level, const std::wstring& text)
{
    auto* copy = new std::wstring(text);
    ::PostMessageW(g_ui.main, WmLogLine, static_cast<WPARAM>(level), reinterpret_cast<LPARAM>(copy));
}

// --------------------------------------------------------------- file queue

void RefreshList()
{
    ::SendMessageW(g_ui.list, LB_RESETCONTENT, 0, 0);
    for (const std::wstring& path : g_files)
        ::SendMessageW(g_ui.list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(path.c_str()));

    ui::SetText(g_ui.lblCount, g_files.empty()
                                   ? L"no files queued"
                                   : Format(L"%d file(s) queued", static_cast<int>(g_files.size())));
}

// Keeps the queue free of duplicates - adding a folder twice is an easy slip.
void AddPaths(const std::vector<std::wstring>& paths)
{
    for (const std::wstring& path : paths)
    {
        const std::wstring key = ToLower(path);
        bool known = false;
        for (const std::wstring& existing : g_files)
            if (ToLower(existing) == key) { known = true; break; }
        if (!known) g_files.push_back(path);
    }

    if (ui::GetText(g_ui.edOut).empty() && !g_files.empty())
        ui::SetText(g_ui.edOut, JoinPath(ParentDirectory(g_files.front()), L"export"));

    RefreshList();
}

void RemoveSelected()
{
    const int count = static_cast<int>(::SendMessageW(g_ui.list, LB_GETSELCOUNT, 0, 0));
    if (count <= 0) return;

    std::vector<int> indices(static_cast<size_t>(count));
    ::SendMessageW(g_ui.list, LB_GETSELITEMS, static_cast<WPARAM>(count),
                   reinterpret_cast<LPARAM>(indices.data()));

    // Erase from the back so the earlier indices stay valid.
    for (int i = count - 1; i >= 0; --i)
    {
        const size_t index = static_cast<size_t>(indices[static_cast<size_t>(i)]);
        if (index < g_files.size()) g_files.erase(g_files.begin() + static_cast<ptrdiff_t>(index));
    }
    RefreshList();
}

// ------------------------------------------------------------------- layout

void Layout()
{
    if (!g_ui.log.handle()) return;

    RECT client{};
    ::GetClientRect(g_ui.main, &client);
    const int width = client.right;
    const int height = client.bottom;

    const int margin = S(12);
    const int gap = S(8);
    const int rowH = S(23);
    const int lineH = S(18);

    int leftWidth = static_cast<int>(width * 0.55);
    leftWidth = (std::max)(leftWidth, S(430));
    leftWidth = (std::min)(leftWidth, width - S(300));

    const int lx = margin;
    const int lw = leftWidth - margin - gap / 2;
    const int inner = lx + S(12);
    const int innerW = lw - S(24);

    // Everything below the source group has a fixed height; the list soaks up the rest.
    const int optionsH = S(20) + 3 * (rowH + S(4)) + S(14);
    const int outputH = S(20) + rowH + S(4) + lineH + S(14);
    const int buttonH = S(34);
    const int tailH = optionsH + gap + outputH + gap + buttonH + gap + S(16);

    int y = margin;
    {
        const int groupH = (std::max)(S(200), height - margin - tailH - gap - margin);
        ::MoveWindow(g_ui.grpSource, lx, y, lw, groupH, TRUE);

        int gy = y + S(20);
        const int buttonRow = rowH + S(4);
        const int listH = groupH - S(20) - buttonRow - S(4) - lineH - S(14);

        ::MoveWindow(g_ui.list, inner, gy, innerW, (std::max)(S(80), listH), TRUE);
        gy += (std::max)(S(80), listH) + S(4);

        const int quarter = innerW / 4;
        ::MoveWindow(g_ui.btnAddFiles, inner, gy, quarter - S(4), rowH, TRUE);
        ::MoveWindow(g_ui.btnAddFolder, inner + quarter, gy, quarter - S(4), rowH, TRUE);
        ::MoveWindow(g_ui.btnRemove, inner + 2 * quarter, gy, quarter - S(4), rowH, TRUE);
        ::MoveWindow(g_ui.btnClearList, inner + 3 * quarter, gy, quarter - S(4), rowH, TRUE);
        gy += buttonRow;

        ::MoveWindow(g_ui.chkRecursive, inner, gy, innerW / 2, lineH, TRUE);
        ::MoveWindow(g_ui.lblCount, inner + innerW / 2, gy, innerW / 2, lineH, TRUE);

        y += groupH + gap;
    }

    {
        ::MoveWindow(g_ui.grpOptions, lx, y, lw, optionsH, TRUE);
        int gy = y + S(20);
        ::MoveWindow(g_ui.lblSize, inner, gy + S(4), S(110), lineH, TRUE);
        ::MoveWindow(g_ui.cbSize, inner + S(110), gy, S(140), S(200), TRUE);
        gy += rowH + S(4);
        ::MoveWindow(g_ui.chkDetect, inner, gy, innerW, rowH, TRUE);
        gy += rowH + S(4);
        ::MoveWindow(g_ui.chkOverwrite, inner, gy, innerW, rowH, TRUE);
        y += optionsH + gap;
    }

    {
        ::MoveWindow(g_ui.grpOutput, lx, y, lw, outputH, TRUE);
        int gy = y + S(20);
        ::MoveWindow(g_ui.edOut, inner, gy, innerW - S(96), rowH, TRUE);
        ::MoveWindow(g_ui.btnOut, inner + innerW - S(92), gy, S(92), rowH, TRUE);
        gy += rowH + S(4);
        ::MoveWindow(g_ui.lblOutHint, inner, gy, innerW, lineH, TRUE);
        y += outputH + gap;
    }

    {
        const int third = (lw - 2 * S(8)) / 3;
        ::MoveWindow(g_ui.btnConvert, lx, y, third, buttonH, TRUE);
        ::MoveWindow(g_ui.btnPack, lx + third + S(8), y, third, buttonH, TRUE);
        ::MoveWindow(g_ui.btnCancel, lx + 2 * (third + S(8)), y, third / 2 - S(4), buttonH, TRUE);
        ::MoveWindow(g_ui.btnOpen, lx + 2 * (third + S(8)) + third / 2 + S(4),
                     y, lw - (2 * (third + S(8)) + third / 2 + S(4)), buttonH, TRUE);
        y += buttonH + gap;
        ::MoveWindow(g_ui.progress, lx, y, lw, S(16), TRUE);
    }

    {
        const int rx = leftWidth + gap / 2;
        const int rw = width - rx - margin;
        const int clearH = S(26);
        ::MoveWindow(g_ui.lblLog, rx, margin, rw, lineH, TRUE);
        const int logTop = margin + lineH + S(4);
        const int logH = height - logTop - margin - clearH - gap;
        ::MoveWindow(g_ui.log.handle(), rx, logTop, rw, (std::max)(S(60), logH), TRUE);
        ::MoveWindow(g_ui.btnClearLog, rx + rw - S(150), height - margin - clearH, S(150), clearH, TRUE);
    }

    ::InvalidateRect(g_ui.main, nullptr, TRUE);
}

void SetBusy(bool busy)
{
    ::EnableWindow(g_ui.btnConvert, !busy);
    ::EnableWindow(g_ui.btnPack, !busy);
    ::EnableWindow(g_ui.btnAddFiles, !busy);
    ::EnableWindow(g_ui.btnAddFolder, !busy);
    ::EnableWindow(g_ui.btnCancel, busy);
}

// ----------------------------------------------------------------- job glue

SimpleOptions CollectOptions()
{
    SimpleOptions options;
    options.outputDir = ui::GetText(g_ui.edOut);
    options.detectMapType = ui::IsChecked(g_ui.chkDetect);
    options.overwrite = ui::IsChecked(g_ui.chkOverwrite);

    static const int kSizes[] = { 0, 512, 256, 128 };
    const LRESULT selection = ::SendMessageW(g_ui.cbSize, CB_GETCURSEL, 0, 0);
    options.size = (selection >= 0 && selection < static_cast<LRESULT>(_countof(kSizes)))
                       ? kSizes[selection]
                       : 0;
    return options;
}

JobSink MakeSink()
{
    JobSink sink;
    sink.log = [](LogLevel level, const std::wstring& text) { PostLog(level, text); };
    sink.progress = [](int done, int total) {
        ::PostMessageW(g_ui.main, WmProgress, static_cast<WPARAM>(done), static_cast<LPARAM>(total));
    };
    sink.cancel = &g_cancel;
    return sink;
}

void StartConversion(bool createPack)
{
    if (g_running.load()) return;

    if (g_files.empty())
    {
        ::MessageBoxW(g_ui.main, L"Add some files or a folder first.", kWindowTitle, MB_ICONINFORMATION | MB_OK);
        return;
    }

    SimpleOptions options = CollectOptions();
    options.createPack = createPack;
    if (options.outputDir.empty())
    {
        options.outputDir = JoinPath(ParentDirectory(g_files.front()), L"export");
        ui::SetText(g_ui.edOut, options.outputDir);
    }

    const std::vector<std::wstring> files = g_files;

    if (g_worker.joinable()) g_worker.join();
    g_cancel.store(false);
    g_running.store(true);
    SetBusy(true);
    ::SendMessageW(g_ui.progress, PBM_SETPOS, 0, 0);

    g_worker = std::thread([files, options]() {
        const JobSink sink = MakeSink();
        const SimpleResult result = RunSimpleConversion(files, options, sink);
        sink.say(result.errors ? LogLevel::Error : LogLevel::Good,
                 L"Done. Sources read: " + std::to_wstring(result.filesRead) +
                     L", DDS written: " + std::to_wstring(result.filesWritten) +
                     L", warnings: " + std::to_wstring(result.warnings) +
                     L", errors: " + std::to_wstring(result.errors));
        ::PostMessageW(g_ui.main, WmJobDone, 0, 0);
    });
}

// ------------------------------------------------------------------- window

void SaveSettings()
{
    const ui::Settings settings(kSettingsFolder);
    settings.Put(L"outFolder", ui::GetText(g_ui.edOut));
    settings.PutInt(L"size", static_cast<int>(::SendMessageW(g_ui.cbSize, CB_GETCURSEL, 0, 0)));
    settings.PutBool(L"detect", ui::IsChecked(g_ui.chkDetect));
    settings.PutBool(L"overwrite", ui::IsChecked(g_ui.chkOverwrite));
    settings.PutBool(L"recursive", ui::IsChecked(g_ui.chkRecursive));
}

void CreateControls(HWND parent)
{
    g_ui.grpSource = ui::MakeControl(L"BUTTON", L" Source images ", BS_GROUPBOX | WS_VISIBLE, parent, -1, g_fonts.ui);
    g_ui.list = ui::MakeControl(L"LISTBOX", L"",
                                WS_VISIBLE | WS_BORDER | WS_VSCROLL | WS_HSCROLL |
                                    LBS_NOINTEGRALHEIGHT | LBS_EXTENDEDSEL,
                                parent, IdFileList, g_fonts.mono);
    g_ui.btnAddFiles = ui::MakeControl(L"BUTTON", L"Add files...", BS_PUSHBUTTON | WS_VISIBLE,
                                       parent, IdAddFiles, g_fonts.ui);
    g_ui.btnAddFolder = ui::MakeControl(L"BUTTON", L"Add folder...", BS_PUSHBUTTON | WS_VISIBLE,
                                        parent, IdAddFolder, g_fonts.ui);
    g_ui.btnRemove = ui::MakeControl(L"BUTTON", L"Remove", BS_PUSHBUTTON | WS_VISIBLE,
                                     parent, IdRemove, g_fonts.ui);
    g_ui.btnClearList = ui::MakeControl(L"BUTTON", L"Clear list", BS_PUSHBUTTON | WS_VISIBLE,
                                        parent, IdClearList, g_fonts.ui);
    g_ui.chkRecursive = ui::MakeControl(L"BUTTON", L"Add folder includes subfolders",
                                        BS_AUTOCHECKBOX | WS_VISIBLE, parent, IdRecursive, g_fonts.ui);
    g_ui.lblCount = ui::MakeControl(L"STATIC", L"no files queued", WS_VISIBLE | SS_RIGHT, parent, -1, g_fonts.ui);

    g_ui.grpOptions = ui::MakeControl(L"BUTTON", L" Options ", BS_GROUPBOX | WS_VISIBLE, parent, -1, g_fonts.ui);
    g_ui.lblSize = ui::MakeControl(L"STATIC", L"Output size:", WS_VISIBLE, parent, -1, g_fonts.ui);
    g_ui.cbSize = ui::MakeControl(L"COMBOBOX", L"", WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                                  parent, IdSize, g_fonts.ui);
    static const wchar_t* kSizeNames[] = { L"Original", L"512", L"256", L"128" };
    for (const wchar_t* name : kSizeNames)
        ::SendMessageW(g_ui.cbSize, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
    ::SendMessageW(g_ui.cbSize, CB_SETCURSEL, 0, 0);

    g_ui.chkDetect = ui::MakeControl(L"BUTTON", L"Detect map type from file name (correct mips for normal/roughness)",
                                     BS_AUTOCHECKBOX | WS_VISIBLE, parent, IdDetect, g_fonts.ui);
    g_ui.chkOverwrite = ui::MakeControl(L"BUTTON", L"Overwrite existing", BS_AUTOCHECKBOX | WS_VISIBLE,
                                        parent, IdOverwrite, g_fonts.ui);

    g_ui.grpOutput = ui::MakeControl(L"BUTTON", L" Export folder ", BS_GROUPBOX | WS_VISIBLE, parent, -1, g_fonts.ui);
    g_ui.edOut = ui::MakeControl(L"EDIT", L"", WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
                                 parent, IdOutEdit, g_fonts.ui);
    g_ui.btnOut = ui::MakeControl(L"BUTTON", L"Browse...", BS_PUSHBUTTON | WS_VISIBLE, parent,
                                  IdOutBrowse, g_fonts.ui);
    g_ui.lblOutHint = ui::MakeControl(L"STATIC", L"a pack writes into the subfolders 512, 256 and 128",
                                      WS_VISIBLE, parent, -1, g_fonts.ui);

    g_ui.btnConvert = ui::MakeControl(L"BUTTON", L"Convert", BS_PUSHBUTTON | WS_VISIBLE | BS_DEFPUSHBUTTON,
                                      parent, IdConvert, g_fonts.ui);
    g_ui.btnPack = ui::MakeControl(L"BUTTON", L"Create pack", BS_PUSHBUTTON | WS_VISIBLE,
                                   parent, IdCreatePack, g_fonts.ui);
    g_ui.btnCancel = ui::MakeControl(L"BUTTON", L"Cancel", BS_PUSHBUTTON | WS_VISIBLE, parent,
                                     IdCancel, g_fonts.ui);
    g_ui.btnOpen = ui::MakeControl(L"BUTTON", L"Open folder", BS_PUSHBUTTON | WS_VISIBLE, parent,
                                   IdOpenOutput, g_fonts.ui);
    g_ui.progress = ui::MakeControl(PROGRESS_CLASSW, L"", WS_VISIBLE, parent, -1, g_fonts.ui);
    ::SendMessageW(g_ui.progress, PBM_SETRANGE32, 0, 100);

    g_ui.lblLog = ui::MakeControl(L"STATIC", L"Log", WS_VISIBLE, parent, -1, g_fonts.ui);
    g_ui.log.Create(parent, g_fonts.mono);
    g_ui.btnClearLog = ui::MakeControl(L"BUTTON", L"Clear log", BS_PUSHBUTTON | WS_VISIBLE, parent,
                                       IdClearLog, g_fonts.ui);

    ::EnableWindow(g_ui.btnCancel, FALSE);

    const ui::Settings settings(kSettingsFolder);
    ui::SetText(g_ui.edOut, settings.Get(L"outFolder", L""));
    ::SendMessageW(g_ui.cbSize, CB_SETCURSEL,
                   static_cast<WPARAM>((std::max)(0, settings.GetInt(L"size", 0))), 0);
    ui::SetChecked(g_ui.chkDetect, settings.GetBool(L"detect", true));
    ui::SetChecked(g_ui.chkOverwrite, settings.GetBool(L"overwrite", true));
    ui::SetChecked(g_ui.chkRecursive, settings.GetBool(L"recursive", false));
}

void PrintWelcome()
{
    g_ui.log.Append(LogLevel::Info, L"PNGtoDDS Converter - DXT5 (BC3) with a full mip chain.");
    g_ui.log.Append(LogLevel::Info, L"");
    g_ui.log.Append(LogLevel::Info, L"Add single files or a whole folder, pick a size, press Convert.");
    g_ui.log.Append(LogLevel::Info, L"\"Create pack\" writes 512, 256 and 128 versions at once into");
    g_ui.log.Append(LogLevel::Info, L"subfolders of the same names.");
    g_ui.log.Append(LogLevel::Info, L"");
    g_ui.log.Append(LogLevel::Info, L"Sizes limit the longest side and keep the aspect ratio:");
    g_ui.log.Append(LogLevel::Info, L"a 512x256 source becomes 256x128 in \"256\" and 128x64 in \"128\".");
    g_ui.log.Append(LogLevel::Info, L"");
}

void OnCommand(HWND hwnd, int id)
{
    switch (id)
    {
        case IdAddFiles:
        {
            std::vector<std::wstring> picked;
            const std::wstring initial = g_files.empty() ? ui::GetText(g_ui.edOut) : g_files.back();
            if (ui::PickFiles(hwnd, initial, picked)) AddPaths(picked);
            break;
        }

        case IdAddFolder:
        {
            std::wstring folder;
            const std::wstring initial = g_files.empty() ? std::wstring() : ParentDirectory(g_files.back());
            if (!ui::PickFolder(hwnd, initial, folder)) break;

            const std::vector<std::wstring> found = ListImages(folder, ui::IsChecked(g_ui.chkRecursive));
            if (found.empty())
            {
                g_ui.log.Append(LogLevel::Warning, L"No supported images in " + folder);
                break;
            }
            AddPaths(found);
            g_ui.log.Append(LogLevel::Info, Format(L"Added %d file(s) from %s",
                                                   static_cast<int>(found.size()), folder.c_str()));
            break;
        }

        case IdRemove:
            RemoveSelected();
            break;

        case IdClearList:
            g_files.clear();
            RefreshList();
            break;

        case IdOutBrowse:
        {
            std::wstring folder;
            if (ui::PickFolder(hwnd, ui::GetText(g_ui.edOut), folder))
                ui::SetText(g_ui.edOut, folder);
            break;
        }

        case IdConvert:
            StartConversion(/*createPack=*/false);
            break;

        case IdCreatePack:
            StartConversion(/*createPack=*/true);
            break;

        case IdCancel:
            g_cancel.store(true);
            break;

        case IdOpenOutput:
        {
            const std::wstring folder = ui::GetText(g_ui.edOut);
            if (folder.empty())
                ::MessageBoxW(hwnd, L"No export folder set.", kWindowTitle, MB_ICONINFORMATION | MB_OK);
            else
                ::ShellExecuteW(hwnd, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            break;
        }

        case IdClearLog:
            g_ui.log.Clear();
            break;

        default:
            break;
    }
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
        case WM_CREATE:
            g_ui.main = hwnd;
            g_fonts.Create(g_dpi);
            CreateControls(hwnd);
            RefreshList();
            Layout();
            PrintWelcome();
            ::DragAcceptFiles(hwnd, TRUE);
            return 0;

        case WM_DROPFILES:
        {
            // Dropping files or folders straight onto the window is the fastest route in.
            auto drop = reinterpret_cast<HDROP>(wParam);
            const UINT count = ::DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            std::vector<std::wstring> added;
            for (UINT i = 0; i < count; ++i)
            {
                wchar_t path[MAX_PATH] = {};
                if (::DragQueryFileW(drop, i, path, MAX_PATH) == 0) continue;

                const DWORD attributes = ::GetFileAttributesW(path);
                if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY))
                {
                    const std::vector<std::wstring> found = ListImages(path, ui::IsChecked(g_ui.chkRecursive));
                    added.insert(added.end(), found.begin(), found.end());
                }
                else if (IsSupportedImageExtension(FileExtension(path)))
                {
                    added.push_back(path);
                }
            }
            ::DragFinish(drop);

            if (added.empty())
                g_ui.log.Append(LogLevel::Warning, L"Nothing supported in the dropped items.");
            else
                AddPaths(added);
            return 0;
        }

        case WM_SIZE:
            Layout();
            return 0;

        case WM_GETMINMAXINFO:
        {
            auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
            info->ptMinTrackSize.x = S(880);
            info->ptMinTrackSize.y = S(600);
            return 0;
        }

        case WM_DPICHANGED:
        {
            g_dpi = HIWORD(wParam);
            g_fonts.Create(g_dpi);
            ::EnumChildWindows(hwnd, [](HWND child, LPARAM) -> BOOL {
                if (child != g_ui.log.handle() && child != g_ui.list)
                    ::SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(g_fonts.ui), TRUE);
                return TRUE;
            }, 0);
            ::SendMessageW(g_ui.log.handle(), WM_SETFONT, reinterpret_cast<WPARAM>(g_fonts.mono), TRUE);
            ::SendMessageW(g_ui.list, WM_SETFONT, reinterpret_cast<WPARAM>(g_fonts.mono), TRUE);

            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            ::SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                           suggested->right - suggested->left, suggested->bottom - suggested->top,
                           SWP_NOZORDER | SWP_NOACTIVATE);
            Layout();
            return 0;
        }

        case WM_CTLCOLORSTATIC:
        {
            if (reinterpret_cast<HWND>(lParam) == g_ui.log.handle()) break;
            ::SetBkColor(reinterpret_cast<HDC>(wParam), ::GetSysColor(COLOR_BTNFACE));
            return reinterpret_cast<LRESULT>(::GetSysColorBrush(COLOR_BTNFACE));
        }

        case WM_COMMAND:
            OnCommand(hwnd, LOWORD(wParam));
            return 0;

        case WmLogLine:
        {
            std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(lParam));
            g_ui.log.Append(static_cast<LogLevel>(wParam), *text);
            return 0;
        }

        case WmProgress:
        {
            const int done = static_cast<int>(wParam);
            const int total = static_cast<int>(lParam);
            ::SendMessageW(g_ui.progress, PBM_SETPOS,
                           static_cast<WPARAM>(total > 0 ? done * 100 / total : 0), 0);
            return 0;
        }

        case WmJobDone:
            if (g_worker.joinable()) g_worker.join();
            g_running.store(false);
            SetBusy(false);
            ::SendMessageW(g_ui.progress, PBM_SETPOS, 100, 0);
            return 0;

        case WM_CLOSE:
            if (g_running.load())
            {
                g_cancel.store(true);
                if (::MessageBoxW(hwnd, L"A conversion is running. Close once it stops?", kWindowTitle,
                                  MB_ICONQUESTION | MB_YESNO) != IDYES)
                    return 0;
                if (g_worker.joinable()) g_worker.join();
                g_running.store(false);
            }
            SaveSettings();
            ::DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            ::PostQuitMessage(0);
            return 0;

        default:
            break;
    }
    return ::DefWindowProcW(hwnd, message, wParam, lParam);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int showCommand)
{
    ui::EnableDpiAwareness();
    g_dpi = ui::DpiForWindowOrSystem(nullptr);

    ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    INITCOMMONCONTROLSEX common = { sizeof(INITCOMMONCONTROLSEX), ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS };
    ::InitCommonControlsEx(&common);

    WNDCLASSEXW windowClass = {};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = WindowProc;
    windowClass.hInstance = instance;
    windowClass.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hbrBackground = ::GetSysColorBrush(COLOR_BTNFACE);
    windowClass.lpszClassName = kWindowClass;
    windowClass.hIcon = ::LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hIconSm = ::LoadIconW(nullptr, IDI_APPLICATION);
    ::RegisterClassExW(&windowClass);

    const HWND window = ::CreateWindowExW(0, kWindowClass, kWindowTitle, WS_OVERLAPPEDWINDOW,
                                          CW_USEDEFAULT, CW_USEDEFAULT,
                                          ::MulDiv(1060, g_dpi, 96), ::MulDiv(720, g_dpi, 96),
                                          nullptr, nullptr, instance, nullptr);
    if (!window)
    {
        ::MessageBoxW(nullptr, L"Could not create the window.", kWindowTitle, MB_ICONERROR | MB_OK);
        return 1;
    }

    ::ShowWindow(window, showCommand);
    ::UpdateWindow(window);

    MSG message;
    while (::GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        if (!::IsDialogMessageW(window, &message))
        {
            ::TranslateMessage(&message);
            ::DispatchMessageW(&message);
        }
    }

    if (g_worker.joinable()) g_worker.join();
    g_fonts.Destroy();
    ::CoUninitialize();
    return static_cast<int>(message.wParam);
}
