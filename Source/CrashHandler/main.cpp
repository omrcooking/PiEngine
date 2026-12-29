// PiCrashHandler — Pure native Win32 Crash Reporter GUI & Out-of-Process Watchdog.
// ZERO Qt6 dependency. Catches both in-process minidumps/stack traces AND hard OS kills (e.g. 0xC0000374 heap corruption).

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <share.h>
#include <sstream>
#include <string>
#include <vector>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_CAPTION_COLOR
#define DWMWA_CAPTION_COLOR 35
#endif
#ifndef DWMWA_TEXT_COLOR
#define DWMWA_TEXT_COLOR 36
#endif

namespace {

constexpr COLORREF kColBg = RGB(15, 18, 25);         // #0F1219
constexpr COLORREF kColPanel = RGB(22, 27, 38);      // #161B26
constexpr COLORREF kColBorder = RGB(35, 43, 59);     // #232B3B
constexpr COLORREF kColThumb = RGB(58, 70, 96);      // #3A4660
constexpr COLORREF kColThumbHover = RGB(86, 104, 142); // #56688E
constexpr COLORREF kColAccent = RGB(57, 117, 214);   // #3975D6
constexpr COLORREF kColAccentHover = RGB(74, 134, 232);
constexpr COLORREF kColDanger = RGB(224, 79, 95);    // #E04F5F
constexpr COLORREF kColText = RGB(232, 236, 244);    // #E8ECF4
constexpr COLORREF kColSub = RGB(155, 165, 184);     // #9BA5B8
constexpr COLORREF kColBtn = RGB(32, 39, 54);
constexpr COLORREF kColBtnHover = RGB(46, 56, 76);

constexpr int kIdReportEdit = 1001;
constexpr int kIdBtnCopy = 1002;
constexpr int kIdBtnFolder = 1003;
constexpr int kIdBtnRestart = 1004;
constexpr int kIdBtnClose = 1005;
constexpr UINT_PTR kTimerCopyReset = 1;
constexpr UINT_PTR kTimerScreenshot = 2;

struct Args {
    // Watchdog mode
    DWORD watchPid = 0;
    std::wstring cleanEvent;
    std::wstring handledEvent;
    std::wstring logPath;
    std::wstring crashesDir;
    // Shared / GUI mode
    std::wstring reportPath;
    std::wstring dumpPath;
    std::wstring appName = L"Pi Engine";
    std::wstring exePath;
    std::wstring codeHex = L"0x00000000";
    std::wstring title = L"FATAL_ERROR";
    std::wstring screenshotBmp;
};

struct GuiState {
    Args args;
    std::wstring reportText;
    std::wstring reportDir;
    HFONT fontTitle = nullptr;
    HFONT fontUi = nullptr;
    HFONT fontSmall = nullptr;
    HFONT fontMono = nullptr;
    HBRUSH brushBg = nullptr;
    HBRUSH brushPanel = nullptr;
    HWND editReport = nullptr;
    HWND btnCopy = nullptr;
    HWND btnFolder = nullptr;
    HWND btnRestart = nullptr;
    HWND btnClose = nullptr;
    bool loadedInter = false;
    std::wstring interPath;
    int hoverBtnId = 0;
    bool copiedFlash = false;
    // Custom dark vertical scrollbar state
    RECT cardRect{};
    RECT scrollTrackRect{};
    RECT scrollThumbRect{};
    int lineHeight = 16;
    bool hasScrollbar = false;
    bool scrollHover = false;
    bool scrollDragging = false;
    int dragStartY = 0;
    int dragStartLine = 0;
};

GuiState gGui;

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::string DecodeExitCode(DWORD code) {
    switch (code) {
    case 0xC0000005u: return "EXCEPTION_ACCESS_VIOLATION";
    case 0xC000001Du: return "EXCEPTION_ILLEGAL_INSTRUCTION";
    case 0xC0000094u: return "EXCEPTION_INT_DIVIDE_BY_ZERO";
    case 0xC00000FDu: return "EXCEPTION_STACK_OVERFLOW";
    case 0xC0000374u: return "STATUS_HEAP_CORRUPTION";
    case 0xC0000409u: return "STATUS_STACK_BUFFER_OVERRUN";
    case 0xC0000135u: return "STATUS_DLL_NOT_FOUND";
    case 0xC0000142u: return "STATUS_DLL_INIT_FAILED";
    case 0xC0000417u: return "STATUS_INVALID_CRUNTIME_PARAMETER";
    case 0xC0000025u: return "STATUS_NONCONTINUABLE_EXCEPTION";
    case 0xE06D7363u: return "CXX_UNHANDLED_EXCEPTION";
    case 3u:          return "SIGNAL_ABORT (SIGABRT)";
    default:          return "ABNORMAL_PROCESS_TERMINATION";
    }
}

std::string ReadFileUtf8(const std::wstring& path) {
    FILE* fp = nullptr;
    if (_wfopen_s(&fp, path.c_str(), L"rb") != 0 || !fp) return {};
    std::fseek(fp, 0, SEEK_END);
    const long sz = std::ftell(fp);
    if (sz <= 0) {
        std::fclose(fp);
        return {};
    }
    std::fseek(fp, 0, SEEK_SET);
    std::string out(static_cast<size_t>(sz), '\0');
    const size_t r = std::fread(out.data(), 1, out.size(), fp);
    out.resize(r);
    std::fclose(fp);
    return out;
}

std::string ReadLogTail(const std::wstring& path, size_t maxLines) {
    if (path.empty()) return "(no session log path)";
    FILE* fp = _wfsopen(path.c_str(), L"rb", _SH_DENYNO);
    if (!fp) return "(session log unavailable)";
    std::fseek(fp, 0, SEEK_END);
    const long sz = std::ftell(fp);
    const long maxBytes = 65536;
    const long start = (sz > maxBytes) ? (sz - maxBytes) : 0;
    std::fseek(fp, start, SEEK_SET);
    std::string data;
    if (sz > start) {
        data.resize(static_cast<size_t>(sz - start));
        const size_t r = std::fread(data.data(), 1, data.size(), fp);
        data.resize(r);
    }
    std::fclose(fp);

    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos < data.size()) {
        size_t nl = data.find('\n', pos);
        if (nl == std::string::npos) nl = data.size();
        std::string line = data.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(std::move(line));
        pos = nl + 1;
    }
    if (lines.empty()) return "(session log is empty)";
    const size_t first = (lines.size() > maxLines) ? (lines.size() - maxLines) : 0;
    std::ostringstream oss;
    for (size_t i = first; i < lines.size(); ++i) oss << lines[i] << "\n";
    return oss.str();
}

std::wstring NormalizeCrLf(const std::wstring& in) {
    std::wstring out;
    out.reserve(in.size() + 128);
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == L'\n' && (i == 0 || in[i - 1] != L'\r')) {
            out.push_back(L'\r');
        }
        out.push_back(in[i]);
    }
    return out;
}

Args ParseCommandLine() {
    Args a;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return a;
    for (int i = 1; i < argc; ++i) {
        std::wstring k = argv[i];
        auto next = [&]() -> std::wstring {
            return (i + 1 < argc) ? std::wstring(argv[++i]) : std::wstring();
        };
        if (k == L"--watch-pid") a.watchPid = static_cast<DWORD>(std::wcstoul(next().c_str(), nullptr, 10));
        else if (k == L"--clean-event") a.cleanEvent = next();
        else if (k == L"--handled-event") a.handledEvent = next();
        else if (k == L"--log") a.logPath = next();
        else if (k == L"--crashes-dir") a.crashesDir = next();
        else if (k == L"--report") a.reportPath = next();
        else if (k == L"--dump") a.dumpPath = next();
        else if (k == L"--app") a.appName = next();
        else if (k == L"--exe") a.exePath = next();
        else if (k == L"--code") a.codeHex = next();
        else if (k == L"--title") a.title = next();
        else if (k == L"--screenshot-bmp") a.screenshotBmp = next();
    }
    LocalFree(argv);
    return a;
}

bool IsEventSignaled(const std::wstring& name) {
    if (name.empty()) return false;
    HANDLE ev = OpenEventW(SYNCHRONIZE, FALSE, name.c_str());
    if (!ev) return false;
    const bool sig = (WaitForSingleObject(ev, 0) == WAIT_OBJECT_0);
    CloseHandle(ev);
    return sig;
}

int RunWatchdog(Args& args) {
    HANDLE hProc = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, args.watchPid);
    if (!hProc) {
        return 0;
    }

    // Keep handles open while target runs so named events don't vanish before we inspect them.
    HANDLE hClean = args.cleanEvent.empty() ? nullptr : CreateEventW(nullptr, TRUE, FALSE, args.cleanEvent.c_str());
    HANDLE hHandled = args.handledEvent.empty() ? nullptr : CreateEventW(nullptr, TRUE, FALSE, args.handledEvent.c_str());

    WaitForSingleObject(hProc, INFINITE);

    // Give any in-process handler a brief window to finish writing crash.dmp / signaling handled-event.
    Sleep(250);

    const bool clean = hClean && (WaitForSingleObject(hClean, 0) == WAIT_OBJECT_0);
    const bool handled = hHandled && (WaitForSingleObject(hHandled, 0) == WAIT_OBJECT_0);
    if (!clean && !handled) {
        // Also double check by name in case events were created separately.
        if (IsEventSignaled(args.cleanEvent) || IsEventSignaled(args.handledEvent)) {
            if (hClean) CloseHandle(hClean);
            if (hHandled) CloseHandle(hHandled);
            CloseHandle(hProc);
            return 0;
        }
    } else {
        if (hClean) CloseHandle(hClean);
        if (hHandled) CloseHandle(hHandled);
        CloseHandle(hProc);
        return 0;
    }

    DWORD exitCode = 0;
    GetExitCodeProcess(hProc, &exitCode);
    if (hClean) CloseHandle(hClean);
    if (hHandled) CloseHandle(hHandled);
    CloseHandle(hProc);

    if (exitCode == 0 || exitCode == 1) {
        return 0;
    }

    const std::string decoded = DecodeExitCode(exitCode);
    wchar_t codeHex[32]{};
    swprintf_s(codeHex, L"0x%08X", static_cast<unsigned>(exitCode));

    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t folderName[128]{};
    swprintf_s(
        folderName,
        L"Crash_%04u%02u%02u_%02u%02u%02u_%lu",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
        static_cast<unsigned long>(args.watchPid));

    std::filesystem::path baseDir = args.crashesDir.empty()
        ? (std::filesystem::temp_directory_path() / L"PiEngine" / L"Crashes")
        : std::filesystem::path(args.crashesDir);
    std::error_code ec;
    const std::filesystem::path crashDir = baseDir / folderName;
    std::filesystem::create_directories(crashDir, ec);
    const std::filesystem::path reportPath = crashDir / L"crash_report.txt";

    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    GlobalMemoryStatusEx(&mem);

    char tsBuf[64]{};
    std::snprintf(tsBuf, sizeof(tsBuf), "%04u-%02u-%02u %02u:%02u:%02u",
                  st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    char codeUtf8[32]{};
    std::snprintf(codeUtf8, sizeof(codeUtf8), "0x%08X", static_cast<unsigned>(exitCode));

    std::ostringstream rep;
    rep << "=== Pi Engine Watchdog Crash Report ===\n";
    rep << "Timestamp      : " << tsBuf << "\n";
    rep << "Application    : " << WideToUtf8(args.appName) << "\n";
    rep << "Executable     : " << WideToUtf8(args.exePath) << "\n";
    rep << "PID            : " << args.watchPid << "\n";
    rep << "Exit Code      : " << decoded << " (" << codeUtf8 << ")\n";
    rep << "Captured By    : Out-of-process watchdog (PiCrashHandler.exe)\n";
    rep << "Minidump       : Unavailable (Windows terminated the process before an in-process .dmp could be written)\n";
    rep << "RAM Available  : " << (mem.ullAvailPhys / (1024ull * 1024ull)) << " MB / "
        << (mem.ullTotalPhys / (1024ull * 1024ull)) << " MB\n";
    rep << "\n--- Engine Log (last 80 lines) ---\n";
    rep << ReadLogTail(args.logPath, 80);

    const std::string text = rep.str();
    FILE* rf = nullptr;
    if (_wfopen_s(&rf, reportPath.c_str(), L"wb") == 0 && rf) {
        std::fwrite(text.data(), 1, text.size(), rf);
        std::fflush(rf);
        std::fclose(rf);
    }

    args.reportPath = reportPath.wstring();
    args.dumpPath.clear();
    args.codeHex = codeHex;
    args.title = Utf8ToWide(decoded);
    return -1; // Signal caller to open GUI mode
}

bool SaveWindowToBmp(HWND hwnd, const std::wstring& path) {
    RECT rc{};
    GetWindowRect(hwnd, &rc);
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return false;

    HDC hdcScreen = GetDC(nullptr);
    HDC hdcMem = CreateCompatibleDC(hdcScreen);
    HBITMAP hBmp = CreateCompatibleBitmap(hdcScreen, w, h);
    HGDIOBJ oldObj = SelectObject(hdcMem, hBmp);

    PrintWindow(hwnd, hdcMem, PW_RENDERFULLCONTENT);
    // Deselect hBmp before GetDIBits per Win32 GDI contract.
    SelectObject(hdcMem, oldObj);

    BITMAPINFOHEADER bi{};
    bi.biSize = sizeof(bi);
    bi.biWidth = w;
    bi.biHeight = h; // bottom-up DIB
    bi.biPlanes = 1;
    bi.biBitCount = 24;
    bi.biCompression = BI_RGB;

    const int rowStride = ((w * 3 + 3) & ~3);
    const DWORD imgSize = static_cast<DWORD>(rowStride * h);
    std::vector<uint8_t> pixels(imgSize, 0);
    GetDIBits(hdcMem, hBmp, 0, static_cast<UINT>(h), pixels.data(), reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS);

    BITMAPFILEHEADER bf{};
    bf.bfType = 0x4D42; // 'BM'
    bf.bfOffBits = sizeof(bf) + sizeof(bi);
    bf.bfSize = bf.bfOffBits + imgSize;

    FILE* fp = nullptr;
    bool ok = false;
    if (_wfopen_s(&fp, path.c_str(), L"wb") == 0 && fp) {
        std::fwrite(&bf, 1, sizeof(bf), fp);
        std::fwrite(&bi, 1, sizeof(bi), fp);
        std::fwrite(pixels.data(), 1, pixels.size(), fp);
        std::fclose(fp);
        ok = true;
    }

    DeleteObject(hBmp);
    DeleteDC(hdcMem);
    ReleaseDC(nullptr, hdcScreen);
    return ok;
}

void CopyReportToClipboard(HWND hwnd) {
    if (!OpenClipboard(hwnd)) return;
    EmptyClipboard();
    const size_t bytes = (gGui.reportText.size() + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (hMem) {
        void* ptr = GlobalLock(hMem);
        if (ptr) {
            std::memcpy(ptr, gGui.reportText.c_str(), bytes);
            GlobalUnlock(hMem);
            SetClipboardData(CF_UNICODETEXT, hMem);
        } else {
            GlobalFree(hMem);
        }
    }
    CloseClipboard();
    gGui.copiedFlash = true;
    if (gGui.btnCopy) {
        SetWindowTextW(gGui.btnCopy, L"Copied!");
        InvalidateRect(gGui.btnCopy, nullptr, FALSE);
    }
    SetTimer(hwnd, kTimerCopyReset, 1400, nullptr);
}

void UpdateScrollbarMetrics() {
    gGui.hasScrollbar = false;
    gGui.scrollThumbRect = RECT{};
    if (!gGui.editReport) return;

    RECT editRc{};
    GetClientRect(gGui.editReport, &editRc);
    const int editH = editRc.bottom - editRc.top;
    const int trackH = gGui.scrollTrackRect.bottom - gGui.scrollTrackRect.top;
    if (editH <= 0 || trackH <= 0 || gGui.lineHeight <= 0) return;

    const int totalLines = static_cast<int>(SendMessageW(gGui.editReport, EM_GETLINECOUNT, 0, 0));
    const int visibleLines = std::max(1, editH / gGui.lineHeight);
    if (totalLines <= visibleLines) return;

    const int firstLine = static_cast<int>(SendMessageW(gGui.editReport, EM_GETFIRSTVISIBLELINE, 0, 0));
    const int maxFirst = std::max(1, totalLines - visibleLines);
    const float ratio = static_cast<float>(visibleLines) / static_cast<float>(totalLines);
    const int thumbH = std::clamp(static_cast<int>(trackH * ratio), 28, trackH);
    const int maxTravel = std::max(0, trackH - thumbH);
    const float posFrac = std::clamp(static_cast<float>(firstLine) / static_cast<float>(maxFirst), 0.0f, 1.0f);
    const int thumbTop = gGui.scrollTrackRect.top + static_cast<int>(posFrac * maxTravel);

    const int cx = (gGui.scrollTrackRect.left + gGui.scrollTrackRect.right) / 2;
    gGui.scrollThumbRect = {cx - 3, thumbTop, cx + 3, thumbTop + thumbH};
    gGui.hasScrollbar = true;
}

void ScrollReportToLine(int targetLine) {
    if (!gGui.editReport) return;
    RECT editRc{};
    GetClientRect(gGui.editReport, &editRc);
    const int totalLines = static_cast<int>(SendMessageW(gGui.editReport, EM_GETLINECOUNT, 0, 0));
    const int visibleLines = std::max(1, static_cast<int>(editRc.bottom - editRc.top) / std::max(1, gGui.lineHeight));
    const int maxFirst = std::max(0, totalLines - visibleLines);
    const int clamped = std::clamp(targetLine, 0, maxFirst);
    const int cur = static_cast<int>(SendMessageW(gGui.editReport, EM_GETFIRSTVISIBLELINE, 0, 0));
    if (clamped != cur) {
        SendMessageW(gGui.editReport, EM_LINESCROLL, 0, clamped - cur);
    }
}

void LayoutControls(HWND hwnd) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    const int pad = 20;
    const int headerH = 92;
    const int footerH = 58;
    const int editY = headerH + 8;
    const int editH = std::max(100, h - editY - footerH - 8);
    gGui.cardRect = {pad, editY, w - pad, editY + editH};
    gGui.scrollTrackRect = {w - pad - 14, editY + 8, w - pad - 2, editY + editH - 8};
    if (gGui.editReport) {
        MoveWindow(gGui.editReport, pad + 10, editY + 8, w - pad * 2 - 26, editH - 16, TRUE);
    }
    UpdateScrollbarMetrics();
    const int btnY = h - footerH + 10;
    const int btnH = 34;
    if (gGui.btnCopy) MoveWindow(gGui.btnCopy, pad, btnY, 128, btnH, TRUE);
    if (gGui.btnFolder) MoveWindow(gGui.btnFolder, pad + 138, btnY, 154, btnH, TRUE);
    if (gGui.btnClose) MoveWindow(gGui.btnClose, w - pad - 100, btnY, 100, btnH, TRUE);
    if (gGui.btnRestart) MoveWindow(gGui.btnRestart, w - pad - 100 - 10 - 112, btnY, 112, btnH, TRUE);
}

void DrawButton(const DRAWITEMSTRUCT* dis) {
    if (!dis) return;
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    const int id = static_cast<int>(dis->CtlID);
    const bool isPrimary = (id == kIdBtnRestart);
    const bool isHover = (gGui.hoverBtnId == id);
    const bool isPressed = (dis->itemState & ODS_SELECTED) != 0;

    COLORREF fill = isPrimary
        ? (isPressed ? RGB(45, 96, 182) : (isHover ? kColAccentHover : kColAccent))
        : (isPressed ? RGB(26, 31, 44) : (isHover ? kColBtnHover : kColBtn));

    // Clear corners with parent bg color first
    FillRect(hdc, &rc, gGui.brushBg);

    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, fill);
    HGDIOBJ oldBr = SelectObject(hdc, br);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, 6, 6);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(br);
    DeleteObject(pen);

    wchar_t label[64]{};
    GetWindowTextW(dis->hwndItem, label, 64);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, kColText);
    HGDIOBJ oldFont = SelectObject(hdc, gGui.fontUi);
    DrawTextW(hdc, label, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, oldFont);
}

LRESULT CALLBACK EditSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    HWND parent = GetParent(hwnd);
    if (msg == WM_MOUSEWHEEL) {
        const short delta = GET_WHEEL_DELTA_WPARAM(wp);
        const int lines = (delta > 0) ? -3 : 3;
        SendMessageW(hwnd, EM_LINESCROLL, 0, lines);
        if (parent) {
            UpdateScrollbarMetrics();
            InvalidateRect(parent, &gGui.scrollTrackRect, FALSE);
        }
        return 0;
    }
    const LRESULT res = DefSubclassProc(hwnd, msg, wp, lp);
    if (parent && (msg == WM_VSCROLL || msg == WM_KEYDOWN || msg == WM_LBUTTONUP || msg == WM_SIZE)) {
        UpdateScrollbarMetrics();
        InvalidateRect(parent, &gGui.scrollTrackRect, FALSE);
    }
    return res;
}

LRESULT CALLBACK ButtonSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    if (msg == WM_MOUSEMOVE) {
        if (gGui.hoverBtnId != static_cast<int>(id)) {
            gGui.hoverBtnId = static_cast<int>(id);
            InvalidateRect(hwnd, nullptr, FALSE);
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tme);
        }
    } else if (msg == WM_MOUSELEAVE) {
        if (gGui.hoverBtnId == static_cast<int>(id)) {
            gGui.hoverBtnId = 0;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

void PaintWindow(HWND hwnd) {
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int w = rc.right - rc.left;
    const int pad = 20;

    FillRect(hdc, &rc, gGui.brushBg);

    // Top header accent bar
    RECT accentBar{0, 0, w, 3};
    HBRUSH dangerBr = CreateSolidBrush(kColDanger);
    FillRect(hdc, &accentBar, dangerBr);
    DeleteObject(dangerBr);

    // Header text
    SetBkMode(hdc, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(hdc, gGui.fontTitle);
    SetTextColor(hdc, kColText);
    std::wstring heading = gGui.args.appName + L" Crashed";
    RECT rHead{pad, 18, w - pad, 48};
    DrawTextW(hdc, heading.c_str(), -1, &rHead, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Danger exception badge
    std::wstring badge = gGui.args.title + L" (" + gGui.args.codeHex + L")";
    SelectObject(hdc, gGui.fontSmall);
    SIZE badgeSz{};
    GetTextExtentPoint32W(hdc, badge.c_str(), static_cast<int>(badge.size()), &badgeSz);
    RECT rBadge{pad, 52, pad + badgeSz.cx + 18, 76};
    HBRUSH badgeBr = CreateSolidBrush(RGB(56, 24, 30));
    HPEN badgePen = CreatePen(PS_SOLID, 1, kColDanger);
    HGDIOBJ oldBr = SelectObject(hdc, badgeBr);
    HGDIOBJ oldPen = SelectObject(hdc, badgePen);
    RoundRect(hdc, rBadge.left, rBadge.top, rBadge.right, rBadge.bottom, 5, 5);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(badgeBr);
    DeleteObject(badgePen);
    SetTextColor(hdc, RGB(255, 130, 142));
    DrawTextW(hdc, badge.c_str(), -1, &rBadge, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // Dump status text next to badge
    SetTextColor(hdc, kColSub);
    std::wstring dumpStatus = gGui.args.dumpPath.empty()
        ? L"No minidump captured (watchdog exit report)"
        : L"Minidump saved: crash.dmp";
    RECT rDump{rBadge.right + 14, 52, w - pad, 76};
    DrawTextW(hdc, dumpStatus.c_str(), -1, &rDump, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    // Rounded dark report card
    HPEN boxPen = CreatePen(PS_SOLID, 1, kColBorder);
    oldBr = SelectObject(hdc, gGui.brushPanel);
    oldPen = SelectObject(hdc, boxPen);
    RoundRect(hdc, gGui.cardRect.left, gGui.cardRect.top, gGui.cardRect.right, gGui.cardRect.bottom, 8, 8);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(boxPen);

    // Custom sleek dark vertical scrollbar thumb (no white Windows scrollbars!)
    UpdateScrollbarMetrics();
    if (gGui.hasScrollbar) {
        const COLORREF thumbCol = (gGui.scrollHover || gGui.scrollDragging) ? kColThumbHover : kColThumb;
        HBRUSH thumbBr = CreateSolidBrush(thumbCol);
        HPEN thumbPen = CreatePen(PS_SOLID, 1, thumbCol);
        oldBr = SelectObject(hdc, thumbBr);
        oldPen = SelectObject(hdc, thumbPen);
        RoundRect(hdc, gGui.scrollThumbRect.left, gGui.scrollThumbRect.top,
                  gGui.scrollThumbRect.right, gGui.scrollThumbRect.bottom, 6, 6);
        SelectObject(hdc, oldBr);
        SelectObject(hdc, oldPen);
        DeleteObject(thumbBr);
        DeleteObject(thumbPen);
    }

    SelectObject(hdc, oldFont);
    EndPaint(hwnd, &ps);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        const wchar_t* uiFace = gGui.loadedInter ? L"Inter" : L"Segoe UI";
        gGui.fontTitle = CreateFontW(-20, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                     OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, uiFace);
        gGui.fontUi = CreateFontW(-13, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                  OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, uiFace);
        gGui.fontSmall = CreateFontW(-12, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                     OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, uiFace);
        gGui.fontMono = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                    OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
        gGui.brushBg = CreateSolidBrush(kColBg);
        gGui.brushPanel = CreateSolidBrush(kColPanel);

        // Measure Consolas line height accurately for custom scrollbar math
        {
            HDC hdc = GetDC(hwnd);
            HGDIOBJ oldF = SelectObject(hdc, gGui.fontMono);
            TEXTMETRICW tm{};
            if (GetTextMetricsW(hdc, &tm) && tm.tmHeight > 0) {
                gGui.lineHeight = tm.tmHeight + tm.tmExternalLeading;
            }
            SelectObject(hdc, oldF);
            ReleaseDC(hwnd, hdc);
        }

        // NO WS_VSCROLL / WS_HSCROLL / ES_AUTOHSCROLL -> zero bright white OS scrollbars!
        gGui.editReport = CreateWindowExW(
            0, L"EDIT", gGui.reportText.c_str(),
            WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
            0, 0, 100, 100, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdReportEdit)),
            GetModuleHandleW(nullptr), nullptr);
        SendMessageW(gGui.editReport, WM_SETFONT, reinterpret_cast<WPARAM>(gGui.fontMono), TRUE);
        SetWindowSubclass(gGui.editReport, EditSubclassProc, 9001, 0);

        auto mkBtn = [&](int id, const wchar_t* text) -> HWND {
            HWND b = CreateWindowExW(
                0, L"BUTTON", text,
                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                0, 0, 100, 34, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                GetModuleHandleW(nullptr), nullptr);
            SetWindowSubclass(b, ButtonSubclassProc, static_cast<UINT_PTR>(id), 0);
            return b;
        };
        gGui.btnCopy = mkBtn(kIdBtnCopy, L"Copy Report");
        gGui.btnFolder = mkBtn(kIdBtnFolder, L"Open Crash Folder");
        gGui.btnRestart = mkBtn(kIdBtnRestart, L"Restart");
        gGui.btnClose = mkBtn(kIdBtnClose, L"Close");
        if (gGui.args.exePath.empty()) {
            EnableWindow(gGui.btnRestart, FALSE);
        }

        LayoutControls(hwnd);
        if (!gGui.args.screenshotBmp.empty()) {
            SetTimer(hwnd, kTimerScreenshot, 300, nullptr);
        }
        return 0;
    }

    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT: {
        HDC hdc = reinterpret_cast<HDC>(wp);
        SetTextColor(hdc, kColText);
        SetBkColor(hdc, kColPanel);
        return reinterpret_cast<LRESULT>(gGui.brushPanel);
    }

    case WM_DRAWITEM:
        DrawButton(reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
        return TRUE;

    case WM_SIZE:
        LayoutControls(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_LBUTTONDOWN: {
        POINT pt{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
        if (gGui.hasScrollbar && PtInRect(&gGui.scrollTrackRect, pt)) {
            if (PtInRect(&gGui.scrollThumbRect, pt)) {
                gGui.scrollDragging = true;
                gGui.dragStartY = pt.y;
                gGui.dragStartLine = static_cast<int>(SendMessageW(gGui.editReport, EM_GETFIRSTVISIBLELINE, 0, 0));
                SetCapture(hwnd);
                InvalidateRect(hwnd, &gGui.scrollTrackRect, FALSE);
            } else {
                RECT editRc{};
                GetClientRect(gGui.editReport, &editRc);
                const int totalLines = static_cast<int>(SendMessageW(gGui.editReport, EM_GETLINECOUNT, 0, 0));
                const int visibleLines = std::max(1, static_cast<int>(editRc.bottom - editRc.top) / std::max(1, gGui.lineHeight));
                const int maxFirst = std::max(1, totalLines - visibleLines);
                const int trackH = std::max(1, static_cast<int>(gGui.scrollTrackRect.bottom - gGui.scrollTrackRect.top));
                const float frac = std::clamp(static_cast<float>(pt.y - gGui.scrollTrackRect.top) / static_cast<float>(trackH), 0.0f, 1.0f);
                ScrollReportToLine(static_cast<int>(frac * maxFirst));
                UpdateScrollbarMetrics();
                InvalidateRect(hwnd, &gGui.scrollTrackRect, FALSE);
            }
            return 0;
        }
        break;
    }

    case WM_MOUSEMOVE: {
        POINT pt{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
        if (gGui.scrollDragging && gGui.editReport) {
            RECT editRc{};
            GetClientRect(gGui.editReport, &editRc);
            const int totalLines = static_cast<int>(SendMessageW(gGui.editReport, EM_GETLINECOUNT, 0, 0));
            const int visibleLines = std::max(1, static_cast<int>(editRc.bottom - editRc.top) / std::max(1, gGui.lineHeight));
            const int maxFirst = std::max(1, totalLines - visibleLines);
            const int thumbH = gGui.scrollThumbRect.bottom - gGui.scrollThumbRect.top;
            const int maxTravel = std::max(1, static_cast<int>((gGui.scrollTrackRect.bottom - gGui.scrollTrackRect.top) - thumbH));
            const int dy = pt.y - gGui.dragStartY;
            const int newLine = gGui.dragStartLine + static_cast<int>((static_cast<float>(dy) / static_cast<float>(maxTravel)) * maxFirst);
            ScrollReportToLine(newLine);
            UpdateScrollbarMetrics();
            InvalidateRect(hwnd, &gGui.scrollTrackRect, FALSE);
            return 0;
        }
        const bool over = gGui.hasScrollbar && PtInRect(&gGui.scrollTrackRect, pt);
        if (over != gGui.scrollHover) {
            gGui.scrollHover = over;
            InvalidateRect(hwnd, &gGui.scrollTrackRect, FALSE);
            if (over) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
            }
        }
        break;
    }

    case WM_LBUTTONUP:
        if (gGui.scrollDragging) {
            gGui.scrollDragging = false;
            ReleaseCapture();
            InvalidateRect(hwnd, &gGui.scrollTrackRect, FALSE);
            return 0;
        }
        break;

    case WM_MOUSELEAVE:
        if (gGui.scrollHover) {
            gGui.scrollHover = false;
            InvalidateRect(hwnd, &gGui.scrollTrackRect, FALSE);
        }
        break;

    case WM_PAINT:
        PaintWindow(hwnd);
        return 0;

    case WM_TIMER:
        if (wp == kTimerCopyReset) {
            KillTimer(hwnd, kTimerCopyReset);
            gGui.copiedFlash = false;
            if (gGui.btnCopy) {
                SetWindowTextW(gGui.btnCopy, L"Copy Report");
                InvalidateRect(gGui.btnCopy, nullptr, FALSE);
            }
        } else if (wp == kTimerScreenshot) {
            KillTimer(hwnd, kTimerScreenshot);
            UpdateWindow(hwnd);
            SaveWindowToBmp(hwnd, gGui.args.screenshotBmp);
            DestroyWindow(hwnd);
        }
        return 0;

    case WM_COMMAND: {
        const int id = LOWORD(wp);
        if (id == kIdBtnCopy) {
            CopyReportToClipboard(hwnd);
        } else if (id == kIdBtnFolder) {
            if (!gGui.reportDir.empty()) {
                ShellExecuteW(hwnd, L"open", gGui.reportDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
        } else if (id == kIdBtnRestart) {
            if (!gGui.args.exePath.empty()) {
                STARTUPINFOW si{};
                si.cb = sizeof(si);
                PROCESS_INFORMATION pi{};
                std::wstring cmd = L"\"" + gGui.args.exePath + L"\"";
                const std::wstring workDir = std::filesystem::path(gGui.args.exePath).parent_path().wstring();
                if (CreateProcessW(gGui.args.exePath.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                                   DETACHED_PROCESS, nullptr, workDir.c_str(), &si, &pi)) {
                    CloseHandle(pi.hThread);
                    CloseHandle(pi.hProcess);
                }
            }
            DestroyWindow(hwnd);
        } else if (id == kIdBtnClose) {
            DestroyWindow(hwnd);
        }
        return 0;
    }

    case WM_DESTROY:
        if (gGui.loadedInter && !gGui.interPath.empty()) {
            RemoveFontResourceExW(gGui.interPath.c_str(), FR_PRIVATE, nullptr);
        }
        if (gGui.fontTitle) DeleteObject(gGui.fontTitle);
        if (gGui.fontUi) DeleteObject(gGui.fontUi);
        if (gGui.fontSmall) DeleteObject(gGui.fontSmall);
        if (gGui.fontMono) DeleteObject(gGui.fontMono);
        if (gGui.brushBg) DeleteObject(gGui.brushBg);
        if (gGui.brushPanel) DeleteObject(gGui.brushPanel);
        PostQuitMessage(0);
        return 0;

    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    SetProcessDPIAware();
    Args args = ParseCommandLine();

    if (args.watchPid != 0) {
        const int rc = RunWatchdog(args);
        if (rc == 0) {
            return 0; // Clean exit or already handled in-process
        }
    }

    gGui.args = args;
    if (!args.reportPath.empty()) {
        gGui.reportDir = std::filesystem::path(args.reportPath).parent_path().wstring();
        const std::string raw = ReadFileUtf8(args.reportPath);
        gGui.reportText = raw.empty()
            ? L"Crash report file could not be loaded."
            : NormalizeCrLf(Utf8ToWide(raw));
    } else {
        gGui.reportText = L"No crash report path was provided.";
    }

    // Load bundled Inter.ttf if present beside PiCrashHandler.exe
    {
        wchar_t exeBuf[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
        const auto fontPath = std::filesystem::path(exeBuf).parent_path() / L"Resources" / L"Inter.ttf";
        if (GetFileAttributesW(fontPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
            gGui.interPath = fontPath.wstring();
            if (AddFontResourceExW(gGui.interPath.c_str(), FR_PRIVATE, nullptr) > 0) {
                gGui.loadedInter = true;
            }
        }
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hInstance, L"IDI_ICON1");
    wc.hIconSm = LoadIconW(hInstance, L"IDI_ICON1");
    wc.lpszClassName = L"PiCrashHandlerWindow";
    RegisterClassExW(&wc);

    const int winW = 780;
    const int winH = 560;
    const int screenW = GetSystemMetrics(SM_CXSCREEN);
    const int screenH = GetSystemMetrics(SM_CYSCREEN);
    const int posX = (screenW - winW) / 2;
    const int posY = (screenH - winH) / 2;

    std::wstring winTitle = gGui.args.appName + L" — Crash Reporter";
    HWND hwnd = CreateWindowExW(
        0,
        wc.lpszClassName,
        winTitle.c_str(),
        WS_OVERLAPPEDWINDOW,
        posX, posY, winW, winH,
        nullptr, nullptr, hInstance, nullptr);
    if (!hwnd) {
        return 1;
    }

    BOOL darkMode = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkMode, sizeof(darkMode));
    COLORREF captionCol = kColBg;
    COLORREF textCol = kColText;
    DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &captionCol, sizeof(captionCol));
    DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR, &textCol, sizeof(textCol));

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
