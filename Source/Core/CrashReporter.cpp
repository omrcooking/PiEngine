#include "Core/CrashReporter.hpp"
#include "Core/Logger.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <mutex>
#include <share.h>
#include <sstream>
#include <string>
#include <vector>

namespace Pi {

namespace {

constexpr DWORD kFatalHeapCorruption = 0xC0000374u;
constexpr DWORD kFatalStackBufOverrun = 0xC0000409u;
constexpr DWORD kFatalStackOverflow = 0xC00000FDu;

struct CrashState {
    bool installed = false;
    std::atomic<DWORD> handlingThreadId{0};
    using InvalidParamFn = void (*)(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t);
    using PureCallFn = void (*)();
    using SignalFn = void (*)(int);
    InvalidParamFn prevInvalidParam = nullptr;
    PureCallFn prevPureCall = nullptr;
    SignalFn prevSigAbrt = SIG_DFL;
    SignalFn prevSigSegv = SIG_DFL;
    SignalFn prevSigFpe = SIG_DFL;
    SignalFn prevSigIll = SIG_DFL;
    std::string appName = "Pi Engine";
    std::wstring appNameW = L"Pi Engine";
    std::wstring exePathW;
    std::wstring handlerPathW;
    std::wstring crashesDirW;
    std::wstring sessionLogPathW;
    std::string crashesDirUtf8;
    std::string sessionLogPathUtf8;
    std::wstring cleanEventNameW;
    std::wstring handledEventNameW;
    HANDLE cleanEvent = nullptr;
    HANDLE handledEvent = nullptr;
    PVOID vehHandle = nullptr;
    LPTOP_LEVEL_EXCEPTION_FILTER prevFilter = nullptr;
    std::terminate_handler prevTerminate = nullptr;
    uint32_t loggerListenerId = 0;
    std::mutex logMutex;
    FILE* logFile = nullptr;
};

CrashState gState;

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

std::wstring GetCurrentExePath() {
    std::wstring buf(MAX_PATH, L'\0');
    DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    while (len == buf.size() && buf.size() < 4096) {
        buf.resize(buf.size() * 2);
        len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    }
    buf.resize(len);
    return buf;
}

std::wstring GetLocalAppDataRoot() {
    wchar_t* val = nullptr;
    size_t len = 0;
    std::wstring out;
    if (_wdupenv_s(&val, &len, L"LOCALAPPDATA") == 0 && val && val[0] != L'\0') {
        out = val;
    }
    if (val) std::free(val);
    if (out.empty()) {
        std::error_code ec;
        out = std::filesystem::temp_directory_path(ec).wstring();
    }
    return out;
}

const char* ExceptionCodeName(DWORD code) {
    switch (code) {
    case 0xC0000005u: return "EXCEPTION_ACCESS_VIOLATION";
    case 0xC000001Du: return "EXCEPTION_ILLEGAL_INSTRUCTION";
    case 0xC0000094u: return "EXCEPTION_INT_DIVIDE_BY_ZERO";
    case 0xC000008Cu: return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
    case 0xC000008Du: return "EXCEPTION_FLT_DENORMAL_OPERAND";
    case 0xC000008Eu: return "EXCEPTION_FLT_DIVIDE_BY_ZERO";
    case 0xC0000090u: return "EXCEPTION_FLT_INVALID_OPERATION";
    case 0xC0000091u: return "EXCEPTION_FLT_OVERFLOW";
    case 0xC0000095u: return "EXCEPTION_INT_OVERFLOW";
    case 0xC0000096u: return "EXCEPTION_PRIV_INSTRUCTION";
    case 0xC0000006u: return "EXCEPTION_IN_PAGE_ERROR";
    case 0xC00000FDu: return "EXCEPTION_STACK_OVERFLOW";
    case 0xC0000374u: return "STATUS_HEAP_CORRUPTION";
    case 0xC0000409u: return "STATUS_STACK_BUFFER_OVERRUN";
    case 0xC0000135u: return "STATUS_DLL_NOT_FOUND";
    case 0xC0000142u: return "STATUS_DLL_INIT_FAILED";
    case 0x80000003u: return "EXCEPTION_BREAKPOINT";
    case 0xE06D7363u: return "CXX_UNHANDLED_EXCEPTION";
    default:          return "UNKNOWN_FATAL_EXCEPTION";
    }
}

const char* LogLevelTag(LogLevel lvl) {
    switch (lvl) {
    case LogLevel::Info:  return "INFO";
    case LogLevel::Warn:  return "WARN";
    case LogLevel::Error: return "ERROR";
    default:              return "LOG";
    }
}

std::string ReadLogTail(const std::wstring& path, size_t maxLines) {
    if (path.empty()) return "(no session log path)";
    FILE* fp = nullptr;
    if (_wfopen_s(&fp, path.c_str(), L"rb") != 0 || !fp) {
        return "(session log unavailable)";
    }
    std::fseek(fp, 0, SEEK_END);
    const long sz = std::ftell(fp);
    const long maxBytes = 65536;
    const long start = (sz > maxBytes) ? (sz - maxBytes) : 0;
    std::fseek(fp, start, SEEK_SET);
    std::string data;
    if (sz > start) {
        data.resize(static_cast<size_t>(sz - start));
        const size_t readN = std::fread(data.data(), 1, data.size(), fp);
        data.resize(readN);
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
    for (size_t i = first; i < lines.size(); ++i) {
        oss << lines[i] << "\n";
    }
    return oss.str();
}

std::string FormatModuleOffset(HANDLE hProc, DWORD64 addr) {
    HMODULE hMod = nullptr;
    char modPath[MAX_PATH]{};
    DWORD64 base = 0;
    if (GetModuleHandleExA(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(addr),
            &hMod) && hMod) {
        base = reinterpret_cast<DWORD64>(hMod);
        GetModuleFileNameA(hMod, modPath, MAX_PATH);
    } else {
        IMAGEHLP_MODULE64 modInfo{};
        modInfo.SizeOfStruct = sizeof(modInfo);
        if (SymGetModuleInfo64(hProc, addr, &modInfo)) {
            base = modInfo.BaseOfImage;
            strncpy_s(modPath, sizeof(modPath), modInfo.LoadedImageName, _TRUNCATE);
        }
    }
    if (modPath[0] == '\0') {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "0x%016llX", static_cast<unsigned long long>(addr));
        return buf;
    }
    const char* baseName = std::strrchr(modPath, '\\');
    baseName = baseName ? (baseName + 1) : modPath;
    char buf[512]{};
    std::snprintf(buf, sizeof(buf), "%s + 0x%llX", baseName, static_cast<unsigned long long>(addr - base));
    return buf;
}

std::string CaptureStackTrace(const CONTEXT* srcCtx) {
#if defined(_M_X64)
    if (!srcCtx) return "(no CPU context available)\n";
    HANDLE hProc = GetCurrentProcess();
    HANDLE hThread = GetCurrentThread();
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
    const bool symOk = (SymInitialize(hProc, nullptr, TRUE) == TRUE);

    CONTEXT ctx = *srcCtx;
    STACKFRAME64 frame{};
    frame.AddrPC.Offset = ctx.Rip;
    frame.AddrPC.Mode = AddrModeFlat;
    frame.AddrFrame.Offset = ctx.Rbp;
    frame.AddrFrame.Mode = AddrModeFlat;
    frame.AddrStack.Offset = ctx.Rsp;
    frame.AddrStack.Mode = AddrModeFlat;

    std::ostringstream oss;
    constexpr int kMaxFrames = 48;
    for (int i = 0; i < kMaxFrames; ++i) {
        if (!StackWalk64(
                IMAGE_FILE_MACHINE_AMD64,
                hProc,
                hThread,
                &frame,
                &ctx,
                nullptr,
                SymFunctionTableAccess64,
                SymGetModuleBase64,
                nullptr)) {
            break;
        }
        const DWORD64 addr = frame.AddrPC.Offset;
        if (addr == 0) break;

        oss << "  #" << (i < 10 ? "0" : "") << i << "  " << FormatModuleOffset(hProc, addr);

        if (symOk) {
            alignas(SYMBOL_INFO) char symBuf[sizeof(SYMBOL_INFO) + MAX_SYM_NAME]{};
            auto* sym = reinterpret_cast<SYMBOL_INFO*>(symBuf);
            sym->SizeOfStruct = sizeof(SYMBOL_INFO);
            sym->MaxNameLen = MAX_SYM_NAME;
            DWORD64 disp = 0;
            if (SymFromAddr(hProc, addr, &disp, sym)) {
                char dispBuf[64]{};
                std::snprintf(dispBuf, sizeof(dispBuf), "  %s + 0x%llX", sym->Name, static_cast<unsigned long long>(disp));
                oss << dispBuf;
            }
            IMAGEHLP_LINE64 lineInfo{};
            lineInfo.SizeOfStruct = sizeof(lineInfo);
            DWORD lineDisp = 0;
            if (SymGetLineFromAddr64(hProc, addr, &lineDisp, &lineInfo) && lineInfo.FileName) {
                oss << "  [" << lineInfo.FileName << ":" << lineInfo.LineNumber << "]";
            }
        }
        oss << "\n";
    }

    if (symOk) SymCleanup(hProc);
    const std::string out = oss.str();
    return out.empty() ? "  (stack trace empty)\n" : out;
#else
    (void)srcCtx;
    return "  (stack walk only implemented for x64)\n";
#endif
}

bool WriteMiniDump(const std::wstring& dumpPath, EXCEPTION_POINTERS* exInfo) {
    HANDLE hFile = CreateFileW(
        dumpPath.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        return false;
    }

    MINIDUMP_EXCEPTION_INFORMATION mei{};
    mei.ThreadId = GetCurrentThreadId();
    mei.ExceptionPointers = exInfo;
    mei.ClientPointers = FALSE;

    const MINIDUMP_TYPE dumpType = static_cast<MINIDUMP_TYPE>(
        MiniDumpWithIndirectlyReferencedMemory |
        MiniDumpScanMemory |
        MiniDumpWithThreadInfo);

    const BOOL ok = MiniDumpWriteDump(
        GetCurrentProcess(),
        GetCurrentProcessId(),
        hFile,
        dumpType,
        exInfo ? &mei : nullptr,
        nullptr,
        nullptr);

    CloseHandle(hFile);
    return ok == TRUE;
}

bool LaunchCrashHandlerGui(
    const std::wstring& reportPath,
    const std::wstring& dumpPath,
    DWORD exceptionCode,
    const char* exceptionName) {
    if (gState.handlerPathW.empty()) return false;
    DWORD attrs = GetFileAttributesW(gState.handlerPathW.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) return false;

    wchar_t codeBuf[32]{};
    swprintf_s(codeBuf, L"0x%08X", static_cast<unsigned>(exceptionCode));

    std::wstring cmd = L"\"" + gState.handlerPathW + L"\"";
    cmd += L" --report \"" + reportPath + L"\"";
    if (!dumpPath.empty()) {
        cmd += L" --dump \"" + dumpPath + L"\"";
    }
    cmd += L" --app \"" + gState.appNameW + L"\"";
    cmd += L" --exe \"" + gState.exePathW + L"\"";
    cmd += L" --code \"" + std::wstring(codeBuf) + L"\"";
    cmd += L" --title \"" + Utf8ToWide(exceptionName ? exceptionName : "FATAL_ERROR") + L"\"";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(
            gState.handlerPathW.c_str(),
            cmd.data(),
            nullptr,
            nullptr,
            FALSE,
            DETACHED_PROCESS,
            nullptr,
            nullptr,
            &si,
            &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return true;
    }
    return false;
}

void HandleFatalException(EXCEPTION_POINTERS* exInfo, const char* overrideTitle, DWORD overrideCode) {
    const DWORD code = (exInfo && exInfo->ExceptionRecord) ? exInfo->ExceptionRecord->ExceptionCode : overrideCode;
    const DWORD tid = GetCurrentThreadId();
    DWORD expected = 0;
    if (!gState.handlingThreadId.compare_exchange_strong(expected, tid)) {
        if (expected == tid) {
            // Recursive crash inside the crash handler: bail out immediately without signaling handledEvent so watchdog takes over.
            TerminateProcess(GetCurrentProcess(), code);
        }
        // Another thread is already writing the crash dump; wait for it to finish and terminate the process.
        Sleep(INFINITE);
        return;
    }

    {
        std::unique_lock<std::mutex> lock(gState.logMutex, std::try_to_lock);
        if (lock.owns_lock() && gState.logFile) {
            std::fflush(gState.logFile);
            std::fclose(gState.logFile);
            gState.logFile = nullptr;
        }
    }

    const char* name = overrideTitle ? overrideTitle : ExceptionCodeName(code);
    const DWORD pid = GetCurrentProcessId();
    const DWORD64 faultAddr = (exInfo && exInfo->ExceptionRecord)
        ? reinterpret_cast<DWORD64>(exInfo->ExceptionRecord->ExceptionAddress)
        : 0;

    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t folderName[128]{};
    swprintf_s(
        folderName,
        L"Crash_%04u%02u%02u_%02u%02u%02u_%lu",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
        static_cast<unsigned long>(pid));

    std::error_code ec;
    const std::filesystem::path crashDir = std::filesystem::path(gState.crashesDirW) / folderName;
    std::filesystem::create_directories(crashDir, ec);

    const std::filesystem::path dumpPath = crashDir / L"crash.dmp";
    const std::filesystem::path reportPath = crashDir / L"crash_report.txt";

    const bool dumpWritten = WriteMiniDump(dumpPath.wstring(), exInfo);

    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    GlobalMemoryStatusEx(&mem);

    std::ostringstream rep;
    char tsBuf[64]{};
    std::snprintf(tsBuf, sizeof(tsBuf), "%04u-%02u-%02u %02u:%02u:%02u",
                  st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    char codeBuf[32]{};
    std::snprintf(codeBuf, sizeof(codeBuf), "0x%08X", static_cast<unsigned>(code));
    char addrBuf[32]{};
    std::snprintf(addrBuf, sizeof(addrBuf), "0x%016llX", static_cast<unsigned long long>(faultAddr));

    rep << "=== Pi Engine Crash Report ===\n";
    rep << "Timestamp      : " << tsBuf << "\n";
    rep << "Application    : " << gState.appName << "\n";
    rep << "Executable     : " << WideToUtf8(gState.exePathW) << "\n";
    rep << "PID / TID      : " << pid << " / " << tid << "\n";
    rep << "Exception      : " << name << " (" << codeBuf << ")\n";
    rep << "Fault Address  : " << addrBuf << " (" << FormatModuleOffset(GetCurrentProcess(), faultAddr) << ")\n";
    rep << "Minidump       : " << (dumpWritten ? WideToUtf8(dumpPath.wstring()) : std::string("Failed to write crash.dmp")) << "\n";
    rep << "RAM Available  : " << (mem.ullAvailPhys / (1024ull * 1024ull)) << " MB / "
        << (mem.ullTotalPhys / (1024ull * 1024ull)) << " MB\n";

#if defined(_M_X64)
    if (exInfo && exInfo->ContextRecord) {
        const CONTEXT* c = exInfo->ContextRecord;
        char regBuf[512]{};
        std::snprintf(
            regBuf, sizeof(regBuf),
            "\n--- CPU Registers (x64) ---\n"
            "RIP=%016llX  RSP=%016llX  RBP=%016llX\n"
            "RAX=%016llX  RBX=%016llX  RCX=%016llX\n"
            "RDX=%016llX  RSI=%016llX  RDI=%016llX\n"
            "R8 =%016llX  R9 =%016llX  R10=%016llX\n"
            "R11=%016llX  R12=%016llX  R13=%016llX\n"
            "R14=%016llX  R15=%016llX  EFL=%08lX\n",
            static_cast<unsigned long long>(c->Rip), static_cast<unsigned long long>(c->Rsp), static_cast<unsigned long long>(c->Rbp),
            static_cast<unsigned long long>(c->Rax), static_cast<unsigned long long>(c->Rbx), static_cast<unsigned long long>(c->Rcx),
            static_cast<unsigned long long>(c->Rdx), static_cast<unsigned long long>(c->Rsi), static_cast<unsigned long long>(c->Rdi),
            static_cast<unsigned long long>(c->R8),  static_cast<unsigned long long>(c->R9),  static_cast<unsigned long long>(c->R10),
            static_cast<unsigned long long>(c->R11), static_cast<unsigned long long>(c->R12), static_cast<unsigned long long>(c->R13),
            static_cast<unsigned long long>(c->R14), static_cast<unsigned long long>(c->R15), static_cast<unsigned long>(c->EFlags));
        rep << regBuf;
    }
#endif

    rep << "\n--- Stack Trace ---\n";
    rep << CaptureStackTrace(exInfo ? exInfo->ContextRecord : nullptr);

    rep << "\n--- Engine Log (last 60 lines) ---\n";
    rep << ReadLogTail(gState.sessionLogPathW, 60);

    const std::string reportText = rep.str();
    FILE* rf = nullptr;
    if (_wfopen_s(&rf, reportPath.c_str(), L"wb") == 0 && rf) {
        std::fwrite(reportText.data(), 1, reportText.size(), rf);
        std::fflush(rf);
        std::fclose(rf);
    }

    const bool guiLaunched = LaunchCrashHandlerGui(reportPath.wstring(), dumpWritten ? dumpPath.wstring() : std::wstring(), code, name);
    if (guiLaunched && gState.handledEvent) {
        SetEvent(gState.handledEvent);
    }
    TerminateProcess(GetCurrentProcess(), code);
}

LONG WINAPI UnhandledFilter(EXCEPTION_POINTERS* exInfo) {
    HandleFatalException(exInfo, nullptr, 0xC0000001u);
    return EXCEPTION_EXECUTE_HANDLER;
}

LONG WINAPI FatalVectoredHandler(EXCEPTION_POINTERS* exInfo) {
    if (!exInfo || !exInfo->ExceptionRecord) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    const DWORD code = exInfo->ExceptionRecord->ExceptionCode;
    // ONLY catch fatal unrecoverable OS codes here; leave C++ (0xE06D7363) and normal SEH untouched.
    if (code == kFatalHeapCorruption || code == kFatalStackBufOverrun || code == kFatalStackOverflow) {
        HandleFatalException(exInfo, nullptr, code);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

void CaptureSyntheticCrash(const char* title, DWORD code) {
    CONTEXT ctx{};
    RtlCaptureContext(&ctx);
    EXCEPTION_RECORD rec{};
    rec.ExceptionCode = code;
#if defined(_M_X64)
    rec.ExceptionAddress = reinterpret_cast<PVOID>(ctx.Rip);
#endif
    EXCEPTION_POINTERS ep{};
    ep.ExceptionRecord = &rec;
    ep.ContextRecord = &ctx;
    HandleFatalException(&ep, title, code);
}

void TerminateHandler() {
    CaptureSyntheticCrash("STD_TERMINATE_UNHANDLED_EXCEPTION", 0xE06D7363u);
}

void InvalidParameterHandler(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t) {
    CaptureSyntheticCrash("CRT_INVALID_PARAMETER", 0xC0000417u);
}

void PureCallHandler() {
    CaptureSyntheticCrash("CRT_PURE_VIRTUAL_CALL", 0xC0000025u);
}

void SignalHandler(int sig) {
    const char* title = "SIGNAL_FATAL";
    DWORD code = 0xC0000001u;
    switch (sig) {
    case SIGABRT: title = "SIGNAL_ABORT (SIGABRT)"; code = 3u; break;
    case SIGSEGV: title = "SIGNAL_SEGV (SIGSEGV)"; code = 0xC0000005u; break;
    case SIGFPE:  title = "SIGNAL_FPE (SIGFPE)"; code = 0xC0000094u; break;
    case SIGILL:  title = "SIGNAL_ILL (SIGILL)"; code = 0xC000001Du; break;
    default: break;
    }
    CaptureSyntheticCrash(title, code);
}

void SpawnWatchdog() {
    if (gState.handlerPathW.empty()) return;
    if (GetFileAttributesW(gState.handlerPathW.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return;
    }

    const DWORD pid = GetCurrentProcessId();
    std::wstring cmd = L"\"" + gState.handlerPathW + L"\"";
    cmd += L" --watch-pid " + std::to_wstring(pid);
    cmd += L" --app \"" + gState.appNameW + L"\"";
    cmd += L" --exe \"" + gState.exePathW + L"\"";
    cmd += L" --log \"" + gState.sessionLogPathW + L"\"";
    cmd += L" --crashes-dir \"" + gState.crashesDirW + L"\"";
    cmd += L" --clean-event \"" + gState.cleanEventNameW + L"\"";
    cmd += L" --handled-event \"" + gState.handledEventNameW + L"\"";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(
            gState.handlerPathW.c_str(),
            cmd.data(),
            nullptr,
            nullptr,
            FALSE,
            CREATE_NO_WINDOW | DETACHED_PROCESS,
            nullptr,
            nullptr,
            &si,
            &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

} // namespace

void CrashReporter::Install(const CrashReporterConfig& cfg) {
    if (gState.installed) return;
    gState.installed = true;
    gState.handlingThreadId.store(0);
    gState.appName = cfg.appName.empty() ? "Pi Engine" : cfg.appName;
    gState.appNameW = Utf8ToWide(gState.appName);
    gState.exePathW = GetCurrentExePath();

    const std::filesystem::path exeDir = std::filesystem::path(gState.exePathW).parent_path();
    gState.handlerPathW = (exeDir / L"PiCrashHandler.exe").wstring();

    const std::filesystem::path baseDir = std::filesystem::path(GetLocalAppDataRoot()) / L"PiEngine";
    const std::filesystem::path logsDir = baseDir / L"Logs";
    const std::filesystem::path crashesDir = baseDir / L"Crashes";
    std::error_code ec;
    std::filesystem::create_directories(logsDir, ec);
    std::filesystem::create_directories(crashesDir, ec);
    gState.crashesDirW = crashesDir.wstring();
    gState.crashesDirUtf8 = WideToUtf8(gState.crashesDirW);

    const DWORD pid = GetCurrentProcessId();
    gState.sessionLogPathW = (logsDir / (L"session_" + std::to_wstring(pid) + L".log")).wstring();
    gState.sessionLogPathUtf8 = WideToUtf8(gState.sessionLogPathW);

    {
        std::lock_guard<std::mutex> lock(gState.logMutex);
        gState.logFile = _wfsopen(gState.sessionLogPathW.c_str(), L"wb", _SH_DENYNO);
        if (gState.logFile) {
            const std::string header = "[SESSION START] " + gState.appName + " (PID " + std::to_string(pid) + ")\n";
            std::fwrite(header.data(), 1, header.size(), gState.logFile);
            std::fflush(gState.logFile);
        }
    }

    gState.loggerListenerId = Logger::Instance().AddListener([](const LogEntry& entry) {
        std::lock_guard<std::mutex> lock(gState.logMutex);
        if (!gState.logFile) return;
        std::string line = "[" + entry.timestamp + "] [" + LogLevelTag(entry.level) + "] " + entry.message + "\n";
        std::fwrite(line.data(), 1, line.size(), gState.logFile);
        std::fflush(gState.logFile);
    });

    gState.cleanEventNameW = L"Local\\PiEngineCleanExit_" + std::to_wstring(pid);
    gState.handledEventNameW = L"Local\\PiEngineCrashHandled_" + std::to_wstring(pid);
    gState.cleanEvent = CreateEventW(nullptr, TRUE, FALSE, gState.cleanEventNameW.c_str());
    gState.handledEvent = CreateEventW(nullptr, TRUE, FALSE, gState.handledEventNameW.c_str());

    ULONG stackGuarantee = 32768;
    SetThreadStackGuarantee(&stackGuarantee);
    gState.prevFilter = SetUnhandledExceptionFilter(UnhandledFilter);
    gState.vehHandle = AddVectoredExceptionHandler(1, FatalVectoredHandler);
    gState.prevTerminate = std::set_terminate(TerminateHandler);
    gState.prevInvalidParam = _set_invalid_parameter_handler(InvalidParameterHandler);
    gState.prevPureCall = _set_purecall_handler(PureCallHandler);
    gState.prevSigAbrt = std::signal(SIGABRT, SignalHandler);
    gState.prevSigSegv = std::signal(SIGSEGV, SignalHandler);
    gState.prevSigFpe = std::signal(SIGFPE, SignalHandler);
    gState.prevSigIll = std::signal(SIGILL, SignalHandler);

    if (cfg.enableWatchdog) {
        SpawnWatchdog();
    }
}

void CrashReporter::Shutdown() {
    if (!gState.installed) return;
    gState.installed = false;

    if (gState.cleanEvent) {
        SetEvent(gState.cleanEvent);
    }
    if (gState.loggerListenerId != 0) {
        Logger::Instance().RemoveListener(gState.loggerListenerId);
        gState.loggerListenerId = 0;
    }
    if (gState.vehHandle) {
        RemoveVectoredExceptionHandler(gState.vehHandle);
        gState.vehHandle = nullptr;
    }
    SetUnhandledExceptionFilter(gState.prevFilter);
    if (gState.prevTerminate) {
        std::set_terminate(gState.prevTerminate);
        gState.prevTerminate = nullptr;
    }
    _set_invalid_parameter_handler(gState.prevInvalidParam);
    _set_purecall_handler(gState.prevPureCall);
    std::signal(SIGABRT, gState.prevSigAbrt);
    std::signal(SIGSEGV, gState.prevSigSegv);
    std::signal(SIGFPE, gState.prevSigFpe);
    std::signal(SIGILL, gState.prevSigIll);
    gState.prevInvalidParam = nullptr;
    gState.prevPureCall = nullptr;
    {
        std::lock_guard<std::mutex> lock(gState.logMutex);
        if (gState.logFile) {
            const char* footer = "[SESSION END] Clean shutdown.\n";
            std::fwrite(footer, 1, std::strlen(footer), gState.logFile);
            std::fflush(gState.logFile);
            std::fclose(gState.logFile);
            gState.logFile = nullptr;
        }
    }
    if (gState.cleanEvent) {
        CloseHandle(gState.cleanEvent);
        gState.cleanEvent = nullptr;
    }
    if (gState.handledEvent) {
        CloseHandle(gState.handledEvent);
        gState.handledEvent = nullptr;
    }
}

void CrashReporter::TriggerTestCrash() {
    Logger::Instance().Error("Triggering deliberate test crash (--test-crash).");
    volatile int* badPtr = nullptr;
    *badPtr = 42;
}

std::string CrashReporter::GetSessionLogPath() {
    return gState.sessionLogPathUtf8;
}

std::string CrashReporter::GetCrashesDir() {
    return gState.crashesDirUtf8;
}

} // namespace Pi
#else
namespace Pi {
void CrashReporter::Install(const CrashReporterConfig&) {}
void CrashReporter::Shutdown() {}
void CrashReporter::TriggerTestCrash() {
    Logger::Instance().Error("Triggering deliberate test crash (--test-crash).");
    volatile int* p = nullptr;
    *p = 42;
}
std::string CrashReporter::GetSessionLogPath() { return {}; }
std::string CrashReporter::GetCrashesDir() { return {}; }
} // namespace Pi
#endif
