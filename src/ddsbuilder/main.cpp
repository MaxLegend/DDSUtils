// DDS Builder - assembles a game-ready DXT5 texture set (albedo / normal / surface /
// displacement) out of separate PBR maps. Win32 GUI, no external dependencies.

#include "../ui/uikit.h"

#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "../core/strutil.h"
#include "pipeline.h"

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' "                       "version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {

enum ControlId : int
{
    IdModeButton = 1000,
    IdSrcEdit,
    IdSrcBrowse,
    IdRecursive,
    IdScan,
    IdSetName,
    IdOutEdit,
    IdOutBrowse,
    IdIncludeDisp,
    IdOverwrite,
    IdForcePot,
    IdMaxSize,
    IdConvert,
    IdCancel,
    IdOpenOutput,
    IdClearLog,
    IdMapEditBase = 1100,   // + MapKind
    IdMapBrowseBase = 1120  // + MapKind
};

enum AppMessage : UINT
{
    WmLogLine = WM_APP + 1,
    WmProgress,
    WmJobDone
};

const wchar_t* const kWindowClass = L"DdsBuilderMainWindow";
const wchar_t* const kWindowTitle = L"DDS Builder";
const wchar_t* const kSettingsFolder = L"DDS Builder";

struct Ui
{
    HWND main = nullptr;

    HWND modeButton = nullptr;
    HWND modeHint = nullptr;

    HWND grpAuto = nullptr;
    HWND lblSrc = nullptr;
    HWND edSrc = nullptr;
    HWND btnSrc = nullptr;
    HWND chkRecursive = nullptr;
    HWND btnScan = nullptr;

    HWND grpManual = nullptr;
    HWND lblSetName = nullptr;
    HWND edSetName = nullptr;
    HWND lblMap[kMapKindCount] = {};
    HWND edMap[kMapKindCount] = {};
    HWND btnMap[kMapKindCount] = {};

    HWND grpOptions = nullptr;
    HWND chkDisp = nullptr;
    HWND chkOverwrite = nullptr;
    HWND chkPot = nullptr;
    HWND lblMaxSize = nullptr;
    HWND cbMaxSize = nullptr;

    HWND grpOutput = nullptr;
    HWND edOut = nullptr;
    HWND btnOut = nullptr;
    HWND lblOutHint = nullptr;

    HWND btnConvert = nullptr;
    HWND btnCancel = nullptr;
    HWND btnOpen = nullptr;
    HWND progress = nullptr;

    HWND lblLog = nullptr;
    HWND btnClearLog = nullptr;

    ui::LogView log;
};

Ui g_ui;
ui::Fonts g_fonts;
bool g_autoMode = true;
int g_dpi = 96;

std::thread g_worker;
std::atomic<bool> g_cancel{ false };
std::atomic<bool> g_running{ false };

int S(int logicalPixels) { return ui::Scale(logicalPixels, g_dpi); }

// Called from the worker; hands the line over to the UI thread.
void PostLog(LogLevel level, const std::wstring& text)
{
    auto* copy = new std::wstring(text);
    ::PostMessageW(g_ui.main, WmLogLine, static_cast<WPARAM>(level), reinterpret_cast<LPARAM>(copy));
}

// --------------------------------------------------------------------- layout

void Layout()
{
    if (!g_ui.log.handle()) return;  // WM_SIZE can arrive before the controls exist

    RECT client{};
    ::GetClientRect(g_ui.main, &client);
    const int width = client.right;
    const int height = client.bottom;

    const int margin = S(12);
    const int gap = S(8);
    const int rowH = S(23);
    const int lineH = S(18);

    int leftWidth = static_cast<int>(width * 0.56);
    leftWidth = (std::max)(leftWidth, S(430));
    leftWidth = (std::min)(leftWidth, width - S(300));

    const int lx = margin;
    const int lw = leftWidth - margin - gap / 2;
    const int inner = lx + S(12);
    const int innerW = lw - S(24);
    int y = margin;

    ::MoveWindow(g_ui.modeButton, lx, y, S(230), S(32), TRUE);
    ::MoveWindow(g_ui.modeHint, lx + S(238), y + S(8), lw - S(238), lineH, TRUE);
    y += S(32) + gap;

    if (g_autoMode)
    {
        // Height follows the rows below verbatim; a short box would let the last row
        // spill over the next group.
        const int groupH = S(20) + lineH + S(2) + rowH + gap + S(2) + rowH + S(14);
        ::MoveWindow(g_ui.grpAuto, lx, y, lw, groupH, TRUE);
        int gy = y + S(20);
        ::MoveWindow(g_ui.lblSrc, inner, gy + S(4), S(150), lineH, TRUE);
        gy += lineH + S(2);
        ::MoveWindow(g_ui.edSrc, inner, gy, innerW - S(96), rowH, TRUE);
        ::MoveWindow(g_ui.btnSrc, inner + innerW - S(92), gy, S(92), rowH, TRUE);
        gy += rowH + gap;
        ::MoveWindow(g_ui.chkRecursive, inner, gy + S(2), S(200), rowH, TRUE);
        ::MoveWindow(g_ui.btnScan, inner + innerW - S(150), gy, S(150), rowH, TRUE);
        y += groupH + gap;
    }
    else
    {
        const int rowStep = rowH + S(6);
        const int groupH = S(20) + rowH + S(6) + kMapKindCount * rowStep + S(14);
        ::MoveWindow(g_ui.grpManual, lx, y, lw, groupH, TRUE);
        int gy = y + S(20);

        const int labelW = S(112);
        ::MoveWindow(g_ui.lblSetName, inner, gy + S(4), labelW, lineH, TRUE);
        ::MoveWindow(g_ui.edSetName, inner + labelW, gy, innerW - labelW, rowH, TRUE);
        gy += rowH + S(6);

        for (int i = 0; i < kMapKindCount; ++i)
        {
            ::MoveWindow(g_ui.lblMap[i], inner, gy + S(4), labelW, lineH, TRUE);
            ::MoveWindow(g_ui.edMap[i], inner + labelW, gy, innerW - labelW - S(34), rowH, TRUE);
            ::MoveWindow(g_ui.btnMap[i], inner + innerW - S(30), gy, S(30), rowH, TRUE);
            gy += rowStep;
        }
        y += groupH + gap;
    }

    {
        const int groupH = S(20) + 3 * (rowH + S(4)) + S(14);
        ::MoveWindow(g_ui.grpOptions, lx, y, lw, groupH, TRUE);
        int gy = y + S(20);
        ::MoveWindow(g_ui.chkDisp, inner, gy, innerW, rowH, TRUE);
        gy += rowH + S(4);
        ::MoveWindow(g_ui.chkOverwrite, inner, gy, innerW / 2 - S(4), rowH, TRUE);
        ::MoveWindow(g_ui.chkPot, inner + innerW / 2, gy, innerW / 2, rowH, TRUE);
        gy += rowH + S(4);
        ::MoveWindow(g_ui.lblMaxSize, inner, gy + S(4), S(120), lineH, TRUE);
        ::MoveWindow(g_ui.cbMaxSize, inner + S(120), gy, S(140), S(200), TRUE);
        y += groupH + gap;
    }

    {
        const int groupH = S(20) + rowH + S(4) + lineH + S(14);
        ::MoveWindow(g_ui.grpOutput, lx, y, lw, groupH, TRUE);
        int gy = y + S(20);
        ::MoveWindow(g_ui.edOut, inner, gy, innerW - S(96), rowH, TRUE);
        ::MoveWindow(g_ui.btnOut, inner + innerW - S(92), gy, S(92), rowH, TRUE);
        gy += rowH + S(4);
        ::MoveWindow(g_ui.lblOutHint, inner, gy, innerW, lineH, TRUE);
        y += groupH + gap;
    }

    {
        const int buttonH = S(34);
        ::MoveWindow(g_ui.btnConvert, lx, y, S(170), buttonH, TRUE);
        ::MoveWindow(g_ui.btnCancel, lx + S(178), y, S(100), buttonH, TRUE);
        ::MoveWindow(g_ui.btnOpen, lx + S(286), y, lw - S(286), buttonH, TRUE);
        y += buttonH + gap;
        ::MoveWindow(g_ui.progress, lx, y, lw, S(16), TRUE);
    }

    {
        const int rx = leftWidth + gap / 2;
        const int rw = width - rx - margin;
        const int buttonH = S(26);
        ::MoveWindow(g_ui.lblLog, rx, margin, rw, lineH, TRUE);
        const int logTop = margin + lineH + S(4);
        const int logH = height - logTop - margin - buttonH - gap;
        ::MoveWindow(g_ui.log.handle(), rx, logTop, rw, (std::max)(S(60), logH), TRUE);
        ::MoveWindow(g_ui.btnClearLog, rx + rw - S(150), height - margin - buttonH, S(150), buttonH, TRUE);
    }

    ::InvalidateRect(g_ui.main, nullptr, TRUE);
}

void ApplyMode()
{
    const int autoShow = g_autoMode ? SW_SHOW : SW_HIDE;
    const int manualShow = g_autoMode ? SW_HIDE : SW_SHOW;

    HWND autoControls[] = { g_ui.grpAuto, g_ui.lblSrc, g_ui.edSrc, g_ui.btnSrc, g_ui.chkRecursive, g_ui.btnScan };
    for (HWND control : autoControls) ::ShowWindow(control, autoShow);

    ::ShowWindow(g_ui.grpManual, manualShow);
    ::ShowWindow(g_ui.lblSetName, manualShow);
    ::ShowWindow(g_ui.edSetName, manualShow);
    for (int i = 0; i < kMapKindCount; ++i)
    {
        ::ShowWindow(g_ui.lblMap[i], manualShow);
        ::ShowWindow(g_ui.edMap[i], manualShow);
        ::ShowWindow(g_ui.btnMap[i], manualShow);
    }

    ui::SetText(g_ui.modeButton, g_autoMode ? L"Mode: automatic" : L"Mode: manual");
    ui::SetText(g_ui.modeHint, g_autoMode ? L"click to pick the maps by hand"
                                          : L"click to scan a whole folder");

    // The displacement slot only matters when displacement output is enabled.
    const bool dispEnabled = ui::IsChecked(g_ui.chkDisp);
    const int dispIndex = static_cast<int>(MapKind::Displacement);
    ::EnableWindow(g_ui.edMap[dispIndex], dispEnabled);
    ::EnableWindow(g_ui.btnMap[dispIndex], dispEnabled);
    ::EnableWindow(g_ui.lblMap[dispIndex], dispEnabled);

    Layout();
}

void SetBusy(bool busy)
{
    ::EnableWindow(g_ui.btnConvert, !busy);
    ::EnableWindow(g_ui.btnScan, !busy);
    ::EnableWindow(g_ui.modeButton, !busy);
    ::EnableWindow(g_ui.btnCancel, busy);
}

// ------------------------------------------------------------------- job glue

ConvertOptions CollectOptions()
{
    ConvertOptions options;
    options.outputDir = ui::GetText(g_ui.edOut);
    options.includeDisplacement = ui::IsChecked(g_ui.chkDisp);
    options.overwrite = ui::IsChecked(g_ui.chkOverwrite);
    options.recursive = ui::IsChecked(g_ui.chkRecursive);
    options.forcePowerOfTwo = ui::IsChecked(g_ui.chkPot);

    static const int kMaxSizes[] = { 0, 4096, 2048, 1024, 512, 256 };
    const LRESULT selection = ::SendMessageW(g_ui.cbMaxSize, CB_GETCURSEL, 0, 0);
    options.maxSize = (selection >= 0 && selection < static_cast<LRESULT>(_countof(kMaxSizes)))
                          ? kMaxSizes[selection]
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

void DescribeSets(const std::vector<TextureSet>& sets, bool includeDisplacement, const JobSink& sink)
{
    if (sets.empty())
    {
        sink.say(LogLevel::Warning, L"No texture sets found. Check the file name suffixes.");
        return;
    }

    sink.say(LogLevel::Info, L"Sets found: " + std::to_wstring(sets.size()));
    for (const TextureSet& set : sets)
    {
        std::wstring found;
        std::wstring missing;
        for (int i = 0; i < kMapKindCount; ++i)
        {
            const MapKind kind = static_cast<MapKind>(i);
            if (kind == MapKind::Displacement && !includeDisplacement) continue;
            const std::wstring name = MapKindLabel(kind);
            if (set.has(kind))
                found += (found.empty() ? L"" : L", ") + name;
            else
                missing += (missing.empty() ? L"" : L", ") + name;
        }
        sink.say(LogLevel::Info, L"  " + set.name + L": " + (found.empty() ? L"-" : found));
        if (!missing.empty())
            sink.say(LogLevel::Warning, L"    missing: " + missing);
    }
    sink.say(LogLevel::Info, L"");
}

void StartWorker(std::function<void(const JobSink&)> body)
{
    if (g_running.load()) return;
    if (g_worker.joinable()) g_worker.join();

    g_cancel.store(false);
    g_running.store(true);
    SetBusy(true);
    ::SendMessageW(g_ui.progress, PBM_SETPOS, 0, 0);

    g_worker = std::thread([body]() {
        const JobSink sink = MakeSink();
        body(sink);
        ::PostMessageW(g_ui.main, WmJobDone, 0, 0);
    });
}

void ReportResult(const JobResult& result, const JobSink& sink)
{
    sink.say(result.errors ? LogLevel::Error : LogLevel::Good,
             L"Done. Sets: " + std::to_wstring(result.setsProcessed) +
                 L", files written: " + std::to_wstring(result.filesWritten) +
                 L", warnings: " + std::to_wstring(result.warnings) +
                 L", errors: " + std::to_wstring(result.errors));
}

void DoScan()
{
    const std::wstring folder = ui::GetText(g_ui.edSrc);
    if (folder.empty())
    {
        ::MessageBoxW(g_ui.main, L"Choose a source folder first.", kWindowTitle, MB_ICONINFORMATION | MB_OK);
        return;
    }
    const bool recursive = ui::IsChecked(g_ui.chkRecursive);
    const bool includeDisp = ui::IsChecked(g_ui.chkDisp);

    StartWorker([folder, recursive, includeDisp](const JobSink& sink) {
        sink.say(LogLevel::Info, L"Scanning: " + folder);
        DescribeSets(ScanFolder(folder, recursive, sink), includeDisp, sink);
    });
}

void DoConvertAuto()
{
    const std::wstring folder = ui::GetText(g_ui.edSrc);
    if (folder.empty())
    {
        ::MessageBoxW(g_ui.main, L"Choose a source folder first.", kWindowTitle, MB_ICONINFORMATION | MB_OK);
        return;
    }

    ConvertOptions options = CollectOptions();
    if (options.outputDir.empty())
    {
        options.outputDir = JoinPath(folder, L"export");
        ui::SetText(g_ui.edOut, options.outputDir);
    }
    const bool recursive = options.recursive;

    StartWorker([folder, options, recursive](const JobSink& sink) {
        sink.say(LogLevel::Info, L"Scanning: " + folder);
        const std::vector<TextureSet> sets = ScanFolder(folder, recursive, sink);
        DescribeSets(sets, options.includeDisplacement, sink);
        if (sets.empty()) return;
        ReportResult(RunConversion(sets, options, sink), sink);
    });
}

void DoConvertManual()
{
    TextureSet set;
    set.name = ui::GetText(g_ui.edSetName);

    bool any = false;
    for (int i = 0; i < kMapKindCount; ++i)
    {
        const std::wstring path = ui::GetText(g_ui.edMap[i]);
        if (path.empty()) continue;
        if (static_cast<MapKind>(i) == MapKind::Displacement && !ui::IsChecked(g_ui.chkDisp)) continue;
        set.sourcePaths[i] = path;
        if (set.sourceDir.empty()) set.sourceDir = ParentDirectory(path);
        any = true;
    }

    if (!any)
    {
        ::MessageBoxW(g_ui.main, L"Specify at least one map.", kWindowTitle, MB_ICONINFORMATION | MB_OK);
        return;
    }

    if (set.name.empty())
    {
        for (int i = 0; i < kMapKindCount && set.name.empty(); ++i)
            if (!set.sourcePaths[i].empty())
                set.name = BaseNameFromFile(set.sourcePaths[i], nullptr);
    }
    if (set.name.empty())
    {
        ::MessageBoxW(g_ui.main, L"Could not work out the set name - fill in \"Set name\".",
                      kWindowTitle, MB_ICONINFORMATION | MB_OK);
        return;
    }
    ui::SetText(g_ui.edSetName, set.name);

    ConvertOptions options = CollectOptions();
    if (options.outputDir.empty())
    {
        options.outputDir = JoinPath(set.sourceDir, L"export");
        ui::SetText(g_ui.edOut, options.outputDir);
    }

    StartWorker([set, options](const JobSink& sink) {
        sink.say(LogLevel::Info, L"Manual mode, set: " + set.name);
        const std::vector<TextureSet> sets{ set };
        DescribeSets(sets, options.includeDisplacement, sink);
        ReportResult(RunConversion(sets, options, sink), sink);
    });
}

void OnPickMap(int mapIndex)
{
    std::wstring path;
    if (!ui::PickFile(g_ui.main, ui::GetText(g_ui.edMap[mapIndex]), path)) return;

    ui::SetText(g_ui.edMap[mapIndex], path);

    // Picking any map is enough to guess both the set name and a sane export folder.
    if (ui::GetText(g_ui.edSetName).empty())
        ui::SetText(g_ui.edSetName, BaseNameFromFile(path, nullptr));
    if (ui::GetText(g_ui.edOut).empty())
        ui::SetText(g_ui.edOut, JoinPath(ParentDirectory(path), L"export"));
}

// -------------------------------------------------------------------- window

void SaveSettings()
{
    const ui::Settings settings(kSettingsFolder);
    settings.Put(L"mode", g_autoMode ? L"auto" : L"manual");
    settings.Put(L"srcFolder", ui::GetText(g_ui.edSrc));
    settings.Put(L"outFolder", ui::GetText(g_ui.edOut));
    settings.PutBool(L"recursive", ui::IsChecked(g_ui.chkRecursive));
    settings.PutBool(L"displacement", ui::IsChecked(g_ui.chkDisp));
    settings.PutBool(L"overwrite", ui::IsChecked(g_ui.chkOverwrite));
    settings.PutBool(L"forcePot", ui::IsChecked(g_ui.chkPot));
    settings.PutInt(L"maxSize", static_cast<int>(::SendMessageW(g_ui.cbMaxSize, CB_GETCURSEL, 0, 0)));
}

void CreateControls(HWND parent)
{
    const DWORD editStyle = WS_BORDER | ES_AUTOHSCROLL;  // shown later by ApplyMode
    const DWORD visibleEdit = editStyle | WS_VISIBLE;

    g_ui.modeButton = ui::MakeControl(L"BUTTON", L"Mode: automatic", BS_PUSHBUTTON | WS_VISIBLE,
                                      parent, IdModeButton, g_fonts.ui);
    g_ui.modeHint = ui::MakeControl(L"STATIC", L"", WS_VISIBLE, parent, -1, g_fonts.ui);

    g_ui.grpAuto = ui::MakeControl(L"BUTTON", L" Automatic mode ", BS_GROUPBOX, parent, -1, g_fonts.ui);
    g_ui.lblSrc = ui::MakeControl(L"STATIC", L"Source folder:", 0, parent, -1, g_fonts.ui);
    g_ui.edSrc = ui::MakeControl(L"EDIT", L"", editStyle, parent, IdSrcEdit, g_fonts.ui);
    g_ui.btnSrc = ui::MakeControl(L"BUTTON", L"Browse...", BS_PUSHBUTTON, parent, IdSrcBrowse, g_fonts.ui);
    g_ui.chkRecursive = ui::MakeControl(L"BUTTON", L"Search subfolders", BS_AUTOCHECKBOX, parent,
                                        IdRecursive, g_fonts.ui);
    g_ui.btnScan = ui::MakeControl(L"BUTTON", L"Scan only", BS_PUSHBUTTON, parent, IdScan, g_fonts.ui);

    g_ui.grpManual = ui::MakeControl(L"BUTTON", L" Manual mode ", BS_GROUPBOX, parent, -1, g_fonts.ui);
    g_ui.lblSetName = ui::MakeControl(L"STATIC", L"Set name:", 0, parent, -1, g_fonts.ui);
    g_ui.edSetName = ui::MakeControl(L"EDIT", L"", editStyle, parent, IdSetName, g_fonts.ui);

    static const wchar_t* kMapLabels[kMapKindCount] = {
        L"basecolor:", L"normal:", L"ao:", L"roughness:", L"metallic:", L"displacement:"
    };
    for (int i = 0; i < kMapKindCount; ++i)
    {
        g_ui.lblMap[i] = ui::MakeControl(L"STATIC", kMapLabels[i], 0, parent, -1, g_fonts.ui);
        g_ui.edMap[i] = ui::MakeControl(L"EDIT", L"", editStyle, parent, IdMapEditBase + i, g_fonts.ui);
        g_ui.btnMap[i] = ui::MakeControl(L"BUTTON", L"...", BS_PUSHBUTTON, parent, IdMapBrowseBase + i, g_fonts.ui);
    }

    g_ui.grpOptions = ui::MakeControl(L"BUTTON", L" Options ", BS_GROUPBOX | WS_VISIBLE, parent, -1, g_fonts.ui);
    g_ui.chkDisp = ui::MakeControl(L"BUTTON", L"Create displacement map (_disp.dds)",
                                   BS_AUTOCHECKBOX | WS_VISIBLE, parent, IdIncludeDisp, g_fonts.ui);
    g_ui.chkOverwrite = ui::MakeControl(L"BUTTON", L"Overwrite existing", BS_AUTOCHECKBOX | WS_VISIBLE,
                                        parent, IdOverwrite, g_fonts.ui);
    g_ui.chkPot = ui::MakeControl(L"BUTTON", L"Snap to power of two", BS_AUTOCHECKBOX | WS_VISIBLE,
                                  parent, IdForcePot, g_fonts.ui);
    g_ui.lblMaxSize = ui::MakeControl(L"STATIC", L"Maximum size:", WS_VISIBLE, parent, -1, g_fonts.ui);
    g_ui.cbMaxSize = ui::MakeControl(L"COMBOBOX", L"", WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                                     parent, IdMaxSize, g_fonts.ui);
    static const wchar_t* kSizes[] = { L"Original", L"4096", L"2048", L"1024", L"512", L"256" };
    for (const wchar_t* size : kSizes)
        ::SendMessageW(g_ui.cbMaxSize, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(size));
    ::SendMessageW(g_ui.cbMaxSize, CB_SETCURSEL, 0, 0);

    g_ui.grpOutput = ui::MakeControl(L"BUTTON", L" Export folder ", BS_GROUPBOX | WS_VISIBLE, parent, -1, g_fonts.ui);
    g_ui.edOut = ui::MakeControl(L"EDIT", L"", visibleEdit, parent, IdOutEdit, g_fonts.ui);
    g_ui.btnOut = ui::MakeControl(L"BUTTON", L"Browse...", BS_PUSHBUTTON | WS_VISIBLE, parent,
                                  IdOutBrowse, g_fonts.ui);
    g_ui.lblOutHint = ui::MakeControl(L"STATIC", L"leave empty to create an export folder next to the source",
                                      WS_VISIBLE, parent, -1, g_fonts.ui);

    g_ui.btnConvert = ui::MakeControl(L"BUTTON", L"Convert", BS_PUSHBUTTON | WS_VISIBLE | BS_DEFPUSHBUTTON,
                                      parent, IdConvert, g_fonts.ui);
    g_ui.btnCancel = ui::MakeControl(L"BUTTON", L"Cancel", BS_PUSHBUTTON | WS_VISIBLE, parent,
                                     IdCancel, g_fonts.ui);
    g_ui.btnOpen = ui::MakeControl(L"BUTTON", L"Open export folder", BS_PUSHBUTTON | WS_VISIBLE, parent,
                                   IdOpenOutput, g_fonts.ui);
    g_ui.progress = ui::MakeControl(PROGRESS_CLASSW, L"", WS_VISIBLE, parent, -1, g_fonts.ui);
    ::SendMessageW(g_ui.progress, PBM_SETRANGE32, 0, 100);

    g_ui.lblLog = ui::MakeControl(L"STATIC", L"Log", WS_VISIBLE, parent, -1, g_fonts.ui);
    g_ui.log.Create(parent, g_fonts.mono);
    g_ui.btnClearLog = ui::MakeControl(L"BUTTON", L"Clear log", BS_PUSHBUTTON | WS_VISIBLE, parent,
                                       IdClearLog, g_fonts.ui);

    ::EnableWindow(g_ui.btnCancel, FALSE);
    ui::SetChecked(g_ui.chkOverwrite, true);

    const ui::Settings settings(kSettingsFolder);
    g_autoMode = settings.Get(L"mode", L"auto") != L"manual";
    ui::SetText(g_ui.edSrc, settings.Get(L"srcFolder", L""));
    ui::SetText(g_ui.edOut, settings.Get(L"outFolder", L""));
    ui::SetChecked(g_ui.chkRecursive, settings.GetBool(L"recursive", false));
    ui::SetChecked(g_ui.chkDisp, settings.GetBool(L"displacement", false));
    ui::SetChecked(g_ui.chkOverwrite, settings.GetBool(L"overwrite", true));
    ui::SetChecked(g_ui.chkPot, settings.GetBool(L"forcePot", false));
    const int sizeIndex = settings.GetInt(L"maxSize", 0);
    ::SendMessageW(g_ui.cbMaxSize, CB_SETCURSEL, static_cast<WPARAM>(sizeIndex < 0 ? 0 : sizeIndex), 0);
}

void PrintWelcome()
{
    g_ui.log.Append(LogLevel::Info, L"DDS Builder - DXT5 (BC3) texture sets with a full mip chain.");
    g_ui.log.Append(LogLevel::Info, L"");
    g_ui.log.Append(LogLevel::Info, L"File name suffixes recognised in automatic mode:");
    g_ui.log.Append(LogLevel::Info, L"  -basecolor -> _albedo      -normal -> _normal");
    g_ui.log.Append(LogLevel::Info, L"  -ao / -roughness / -metallic -> _surface (R=AO, G=roughness, B=metallic)");
    g_ui.log.Append(LogLevel::Info, L"  -displacement -> _disp (optional)");
    g_ui.log.Append(LogLevel::Info, L"");
}

void OnCommand(HWND hwnd, int id)
{
    if (id >= IdMapBrowseBase && id < IdMapBrowseBase + kMapKindCount)
    {
        OnPickMap(id - IdMapBrowseBase);
        return;
    }

    switch (id)
    {
        case IdModeButton:
            g_autoMode = !g_autoMode;
            ApplyMode();
            break;

        case IdSrcBrowse:
        {
            std::wstring folder;
            if (ui::PickFolder(hwnd, ui::GetText(g_ui.edSrc), folder))
            {
                ui::SetText(g_ui.edSrc, folder);
                if (ui::GetText(g_ui.edOut).empty())
                    ui::SetText(g_ui.edOut, JoinPath(folder, L"export"));
            }
            break;
        }

        case IdOutBrowse:
        {
            std::wstring folder;
            if (ui::PickFolder(hwnd, ui::GetText(g_ui.edOut), folder))
                ui::SetText(g_ui.edOut, folder);
            break;
        }

        case IdIncludeDisp:
            ApplyMode();
            break;

        case IdScan:
            DoScan();
            break;

        case IdConvert:
            if (g_autoMode) DoConvertAuto();
            else DoConvertManual();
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
            ApplyMode();
            PrintWelcome();
            return 0;

        case WM_SIZE:
            Layout();
            return 0;

        case WM_GETMINMAXINFO:
        {
            auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
            info->ptMinTrackSize.x = S(900);
            info->ptMinTrackSize.y = S(620);
            return 0;
        }

        case WM_DPICHANGED:
        {
            g_dpi = HIWORD(wParam);
            g_fonts.Create(g_dpi);
            ::EnumChildWindows(hwnd, [](HWND child, LPARAM) -> BOOL {
                if (child != g_ui.log.handle())
                    ::SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(g_fonts.ui), TRUE);
                return TRUE;
            }, 0);
            ::SendMessageW(g_ui.log.handle(), WM_SETFONT, reinterpret_cast<WPARAM>(g_fonts.mono), TRUE);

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
                                          ::MulDiv(1120, g_dpi, 96), ::MulDiv(760, g_dpi, 96),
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
