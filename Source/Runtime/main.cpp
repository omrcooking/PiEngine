// PiRuntime — Standalone native Win32 + Multi-Backend RHI + NVIDIA PhysX 5 + miniaudio + SDL3 + Lua/Muss player.
// ZERO Qt6 dependency, ZERO game-specific code, ZERO source-code coupling.
// Loads game.json + portable Data/ folder beside this executable.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shellapi.h>

#include "Core/Animator.hpp"
#include "Core/AudioEngine.hpp"
#include "Core/Camera.hpp"
#include "Core/CrashReporter.hpp"
#include "Core/DX12Renderer.hpp"
#include "Core/IRenderer.hpp"
#include "Core/ImageIO.hpp"
#include "Core/InputSystem.hpp"
#include "Core/Logger.hpp"
#include "Core/ModelLoader.hpp"
#include "Core/AiSystem.hpp"
#include "Core/EnhancedInput.hpp"
#include "Core/PakVfs.hpp"
#include "Core/NavGrid.hpp"
#include "Core/NetDriver.hpp"
#include "Core/SaveGame.hpp"
#include "Core/Spline.hpp"
#include "Core/TimeOfDay.hpp"
#include "Core/PhysicsWorld.hpp"
#include "Core/Scene.hpp"
#include "Core/SceneSerializer.hpp"
#include "Core/ScriptEngine.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

namespace {

struct GameConfig {
    std::string title = "Pi Engine Game";
    std::string startupScene = "Data/Scenes/Main.piscene";
    uint32_t width = 1280;
    uint32_t height = 720;
    bool fullscreen = false;
    uint32_t msaa = 4;
    std::string compilingText = "Compiling Shaders...";
    std::string loadingText = "Loading Shaders...";
    std::array<uint8_t, 3> loadingBgRgb{11, 14, 21};
    std::array<uint8_t, 3> loadingAccentRgb{57, 117, 214};
    std::string loadingBgImage;
};

struct RuntimeApp {
    HWND hwnd = nullptr;
    Pi::IRenderer* renderer = nullptr;
    Pi::InputSystem* input = nullptr;
    bool running = true;
    bool fullscreen = false;
    bool loading = true;
    float loadProgress = 0.02f;
    std::string loadTitle = "Pi Engine Game";
    std::string loadStatus = "Loading Shaders...";
    std::array<uint8_t, 3> bgRgb{11, 14, 21};
    std::array<uint8_t, 3> accentRgb{57, 117, 214};
    Pi::LoadingScreenStyle loadingStyle{};
    uint32_t gdiBgW = 0;
    uint32_t gdiBgH = 0;
    std::vector<uint8_t> gdiBgBgra;
    std::chrono::steady_clock::time_point launchTime = std::chrono::steady_clock::now();
    WINDOWPLACEMENT prevPlacement{sizeof(WINDOWPLACEMENT)};
    uint32_t width = 1280;
    uint32_t height = 720;
};

std::array<uint8_t, 3> ParseHexRgb(const std::string& hex, std::array<uint8_t, 3> fallback) {
    std::string s = hex;
    if (!s.empty() && s[0] == '#') s.erase(0, 1);
    if (s.size() != 6) return fallback;
    try {
        const unsigned long v = std::stoul(s, nullptr, 16);
        return {
            static_cast<uint8_t>((v >> 16) & 0xFFu),
            static_cast<uint8_t>((v >> 8) & 0xFFu),
            static_cast<uint8_t>(v & 0xFFu)
        };
    } catch (...) {
        return fallback;
    }
}

std::string ExtractJsonString(const std::string& json, const std::string& key, const std::string& defVal) {
    const std::regex re("\"" + key + R"RE("\s*:\s*"((?:[^"\\]|\\.)*)")RE");
    std::smatch m;
    if (std::regex_search(json, m, re)) {
        std::string s = m[1].str();
        std::string out;
        out.reserve(s.size());
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '\\' && i + 1 < s.size()) {
                const char n = s[++i];
                if (n == '\\') out.push_back('\\');
                else if (n == '"') out.push_back('"');
                else if (n == '/') out.push_back('/');
                else if (n == 'n') out.push_back('\n');
                else out.push_back(n);
            } else {
                out.push_back(s[i]);
            }
        }
        return out;
    }
    return defVal;
}

int ExtractJsonInt(const std::string& json, const std::string& key, int defVal) {
    const std::regex re("\"" + key + R"("\s*:\s*(-?\d+))");
    std::smatch m;
    if (std::regex_search(json, m, re)) {
        try { return std::stoi(m[1].str()); } catch (...) {}
    }
    return defVal;
}

bool ExtractJsonBool(const std::string& json, const std::string& key, bool defVal) {
    const std::regex re("\"" + key + R"("\s*:\s*(true|false))");
    std::smatch m;
    if (std::regex_search(json, m, re)) return m[1].str() == "true";
    return defVal;
}

GameConfig LoadGameConfig(const std::filesystem::path& exeDir) {
    GameConfig cfg;
    std::string txt;
    std::string err;
    if (!Pi::PakVfs::ReadTextOrDisk("game.json", txt, err)) {
        const auto u8 = (exeDir / "game.json").u8string();
        std::string fallbackPath(reinterpret_cast<const char*>(u8.data()), u8.size());
        if (!Pi::PakVfs::ReadTextOrDisk(fallbackPath, txt, err)) {
            return cfg;
        }
    }
    cfg.title = ExtractJsonString(txt, "title", cfg.title);
    cfg.startupScene = ExtractJsonString(txt, "startupScene", cfg.startupScene);
    cfg.width = static_cast<uint32_t>(std::max(320, ExtractJsonInt(txt, "width", 1280)));
    cfg.height = static_cast<uint32_t>(std::max(240, ExtractJsonInt(txt, "height", 720)));
    cfg.fullscreen = ExtractJsonBool(txt, "fullscreen", false);
    cfg.msaa = static_cast<uint32_t>(std::clamp(ExtractJsonInt(txt, "msaa", 4), 1, 8));
    cfg.compilingText = ExtractJsonString(txt, "compilingText", cfg.compilingText);
    cfg.loadingText = ExtractJsonString(txt, "loadingText", cfg.loadingText);
    cfg.loadingBgRgb = ParseHexRgb(ExtractJsonString(txt, "loadingBgColor", "#0B0E15"), cfg.loadingBgRgb);
    cfg.loadingAccentRgb = ParseHexRgb(ExtractJsonString(txt, "loadingAccentColor", "#3975d6"), cfg.loadingAccentRgb);
    cfg.loadingBgImage = ExtractJsonString(txt, "loadingBgImage", cfg.loadingBgImage);
    return cfg;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

Pi::KeyCode VkToPiKey(WPARAM vk) {
    using K = Pi::KeyCode;
    if (vk >= 'A' && vk <= 'Z') return static_cast<K>(static_cast<int>(K::A) + (vk - 'A'));
    if (vk >= '0' && vk <= '9') return static_cast<K>(static_cast<int>(K::Num0) + (vk - '0'));
    if (vk >= VK_F1 && vk <= VK_F12) return static_cast<K>(static_cast<int>(K::F1) + (vk - VK_F1));
    switch (vk) {
    case VK_UP:     return K::Up;
    case VK_DOWN:   return K::Down;
    case VK_LEFT:   return K::Left;
    case VK_RIGHT:  return K::Right;
    case VK_SPACE:  return K::Space;
    case VK_SHIFT:
    case VK_LSHIFT:
    case VK_RSHIFT: return K::Shift;
    case VK_CONTROL:
    case VK_LCONTROL:
    case VK_RCONTROL: return K::Ctrl;
    case VK_MENU:
    case VK_LMENU:
    case VK_RMENU:  return K::Alt;
    case VK_RETURN: return K::Enter;
    case VK_ESCAPE: return K::Escape;
    case VK_TAB:    return K::Tab;
    case VK_BACK:   return K::Backspace;
    case VK_DELETE: return K::Delete;
    case VK_HOME:   return K::Home;
    default:        return K::Unknown;
    }
}

void ToggleFullscreen(RuntimeApp& app) {
    DWORD style = static_cast<DWORD>(GetWindowLongPtrW(app.hwnd, GWL_STYLE));
    if (!app.fullscreen) {
        MONITORINFO mi{sizeof(MONITORINFO)};
        if (GetWindowPlacement(app.hwnd, &app.prevPlacement) &&
            GetMonitorInfoW(MonitorFromWindow(app.hwnd, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            SetWindowLongPtrW(app.hwnd, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
            SetWindowPos(app.hwnd, HWND_TOP,
                         mi.rcMonitor.left, mi.rcMonitor.top,
                         mi.rcMonitor.right - mi.rcMonitor.left,
                         mi.rcMonitor.bottom - mi.rcMonitor.top,
                         SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            app.fullscreen = true;
        }
    } else {
        SetWindowLongPtrW(app.hwnd, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(app.hwnd, &app.prevPlacement);
        SetWindowPos(app.hwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        app.fullscreen = false;
    }
}

void PaintGdiLoadingScreen(HWND hwnd, const RuntimeApp& app) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int w = std::max(1, static_cast<int>(rc.right - rc.left));
    const int h = std::max(1, static_cast<int>(rc.bottom - rc.top));

    HDC wndDc = GetDC(hwnd);
    if (!wndDc) return;
    HDC memDc = CreateCompatibleDC(wndDc);
    HBITMAP bmp = CreateCompatibleBitmap(wndDc, w, h);
    HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(memDc, bmp));

    // Solid configured background color (or optional fullscreen PNG background image)
    HBRUSH bgBrush = CreateSolidBrush(RGB(app.bgRgb[0], app.bgRgb[1], app.bgRgb[2]));
    FillRect(memDc, &rc, bgBrush);
    DeleteObject(bgBrush);

    if (!app.gdiBgBgra.empty() && app.gdiBgW > 0 && app.gdiBgH > 0) {
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = static_cast<LONG>(app.gdiBgW);
        bmi.bmiHeader.biHeight = -static_cast<LONG>(app.gdiBgH); // top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        SetStretchBltMode(memDc, HALFTONE);
        StretchDIBits(memDc, 0, 0, w, h, 0, 0,
                      static_cast<int>(app.gdiBgW), static_cast<int>(app.gdiBgH),
                      app.gdiBgBgra.data(), &bmi, DIB_RGB_COLORS, SRCCOPY);
    }

    // Bottom-left rotating spinner circle at (34, h - 32)
    const int spinX = 34;
    const int spinY = std::max(24, h - 32);
    const int spinR = 10;
    HPEN trackPen = CreatePen(PS_SOLID, 2, RGB(
        std::min(255, app.bgRgb[0] + 18),
        std::min(255, app.bgRgb[1] + 23),
        std::min(255, app.bgRgb[2] + 33)));
    HGDIOBJ oldPen = SelectObject(memDc, trackPen);
    HGDIOBJ oldBrush = SelectObject(memDc, GetStockObject(NULL_BRUSH));
    Ellipse(memDc, spinX - spinR, spinY - spinR, spinX + spinR, spinY + spinR);
    SelectObject(memDc, oldPen);
    DeleteObject(trackPen);

    const float elapsed = std::chrono::duration<float>(std::chrono::steady_clock::now() - app.launchTime).count();
    const float a0 = elapsed * 4.9f;
    const float a1 = a0 + 2.0f;
    HPEN spinPen = CreatePen(PS_SOLID, 2, RGB(app.accentRgb[0], app.accentRgb[1], app.accentRgb[2]));
    oldPen = SelectObject(memDc, spinPen);
    Arc(memDc, spinX - spinR, spinY - spinR, spinX + spinR, spinY + spinR,
        spinX + static_cast<int>(std::cos(a1) * spinR), spinY - static_cast<int>(std::sin(a1) * spinR),
        spinX + static_cast<int>(std::cos(a0) * spinR), spinY - static_cast<int>(std::sin(a0) * spinR));
    SelectObject(memDc, oldPen);
    SelectObject(memDc, oldBrush);
    DeleteObject(spinPen);

    // Customizable loading label + percentage in Inter font directly to the right
    SetBkMode(memDc, TRANSPARENT);
    HFONT labelFont = CreateFontW(-16, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Inter");
    HGDIOBJ oldFont = SelectObject(memDc, labelFont);
    SetTextColor(memDc, RGB(228, 234, 245));
    const int pct = static_cast<int>(std::round(std::clamp(app.loadProgress, 0.0f, 1.0f) * 100.0f));
    const std::string baseText = app.loadStatus.empty() ? "Loading Shaders..." : app.loadStatus;
    const std::wstring wLabel = Utf8ToWide(baseText + " (" + std::to_string(pct) + "%)");
    RECT textRc{54, spinY - 14, std::max(80, w - 24), spinY + 14};
    DrawTextW(memDc, wLabel.c_str(), -1, &textRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(memDc, oldFont);
    DeleteObject(labelFont);

    BitBlt(wndDc, 0, 0, w, h, memDc, 0, 0, SRCCOPY);
    SelectObject(memDc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(memDc);
    ReleaseDC(hwnd, wndDc);
}

void UpdateLoadingUI(RuntimeApp& app, float progress01, const std::string& status, bool forceRedraw = false) {
    app.loadProgress = std::clamp(std::max(app.loadProgress, progress01), 0.0f, 1.0f);
    if (!status.empty()) app.loadStatus = status;

    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            app.running = false;
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (!app.running || !app.hwnd) return;

    const float elapsedSec = std::chrono::duration<float>(std::chrono::steady_clock::now() - app.launchTime).count();
    if (app.renderer && app.renderer->IsInitialized()) {
        app.renderer->RenderLoadingScreen(app.loadTitle, app.loadStatus, app.loadProgress, elapsedSec, app.loadingStyle);
    } else if (forceRedraw) {
        PaintGdiLoadingScreen(app.hwnd, app);
    } else {
        InvalidateRect(app.hwnd, nullptr, FALSE);
        UpdateWindow(app.hwnd);
    }
}

LRESULT CALLBACK RuntimeWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* app = reinterpret_cast<RuntimeApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return 0;
    }
    case WM_ERASEBKGND:
        if (app && app->loading) return 1;
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    case WM_PAINT:
        if (app && app->loading) {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            if (!app->renderer || !app->renderer->IsInitialized()) {
                PaintGdiLoadingScreen(hwnd, *app);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    case WM_SIZE:
        if (app && wParam != SIZE_MINIMIZED) {
            app->width = std::max(1u, static_cast<uint32_t>(LOWORD(lParam)));
            app->height = std::max(1u, static_cast<uint32_t>(HIWORD(lParam)));
            if (app->renderer && app->renderer->IsInitialized()) {
                app->renderer->Resize(app->width, app->height);
            }
        }
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (app) {
            if (wParam == VK_F11 || (wParam == VK_RETURN && (GetKeyState(VK_MENU) & 0x8000))) {
                ToggleFullscreen(*app);
                return 0;
            }
            if (app->input) {
                const auto k = VkToPiKey(wParam);
                if (k != Pi::KeyCode::Unknown) app->input->FeedKey(k, true);
            }
        }
        return 0;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (app && app->input) {
            const auto k = VkToPiKey(wParam);
            if (k != Pi::KeyCode::Unknown) app->input->FeedKey(k, false);
        }
        return 0;
    case WM_LBUTTONDOWN: if (app && app->input) app->input->FeedMouseButton(Pi::MouseButton::Left, true); return 0;
    case WM_LBUTTONUP:   if (app && app->input) app->input->FeedMouseButton(Pi::MouseButton::Left, false); return 0;
    case WM_RBUTTONDOWN: if (app && app->input) app->input->FeedMouseButton(Pi::MouseButton::Right, true); return 0;
    case WM_RBUTTONUP:   if (app && app->input) app->input->FeedMouseButton(Pi::MouseButton::Right, false); return 0;
    case WM_MBUTTONDOWN: if (app && app->input) app->input->FeedMouseButton(Pi::MouseButton::Middle, true); return 0;
    case WM_MBUTTONUP:   if (app && app->input) app->input->FeedMouseButton(Pi::MouseButton::Middle, false); return 0;
    case WM_MOUSEMOVE:
        if (app && app->input) {
            app->input->FeedMouseMove(static_cast<float>(GET_X_LPARAM(lParam)), static_cast<float>(GET_Y_LPARAM(lParam)));
        }
        return 0;
    case WM_MOUSEWHEEL:
        if (app && app->input) {
            app->input->FeedMouseWheel(static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / 120.0f);
        }
        return 0;
    case WM_KILLFOCUS:
        if (app && app->input) app->input->ClearKeyboardAndMouse();
        return 0;
    case WM_CLOSE:
        if (app) app->running = false;
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (app) app->running = false;
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int) {
    // Anchor working directory to the exported executable folder so Data/... always resolves portably.
    wchar_t exePathBuf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePathBuf, MAX_PATH);
    const std::filesystem::path exeDir = std::filesystem::path(exePathBuf).parent_path();
    SetCurrentDirectoryW(exeDir.c_str());

    // Mount all encrypted .pak archives beside the executable FIRST so game.json, Inter.ttf,
    // scenes, meshes, textures, audio, and scripts load strictly from RAM with zero loose files.
    const auto exeDirU8 = exeDir.u8string();
    const std::string exeDirUtf8(reinterpret_cast<const char*>(exeDirU8.data()), exeDirU8.size());
    Pi::PakVfs::Instance().MountDirectoryPaks(exeDirUtf8);

    // Register bundled Inter.ttf privately straight from encrypted .pak (or disk fallback) into Win32 GDI.
    HANDLE privateMemFont = nullptr;
    std::vector<uint8_t> interFontBytes;
    std::string fontLoadErr;
    for (const char* vpath : {"Resources/Inter.ttf", "Data/Fonts/Inter.ttf"}) {
        if (Pi::PakVfs::ReadFileOrDisk(vpath, interFontBytes, fontLoadErr) && !interFontBytes.empty()) {
            DWORD fontCount = 0;
            privateMemFont = AddFontMemResourceEx(
                interFontBytes.data(),
                static_cast<DWORD>(interFontBytes.size()),
                nullptr,
                &fontCount);
            if (privateMemFont) break;
        }
    }

    GameConfig cfg = LoadGameConfig(exeDir);
    Pi::DX12Renderer::SetShaderCacheAppName(
        cfg.title.empty() ? exeDir.filename().string() : cfg.title);
    const bool shadersCached = Pi::DX12Renderer::HasAllCachedShaders();
    const std::string activeShaderLabel = shadersCached ? cfg.loadingText : cfg.compilingText;

    // Optional CLI args (--scene <path>, --screenshot-loading <pngPath>, --screenshot-after <ms> <pngPath>)
    std::string cliScene;
    std::string cliBackend;
    std::string loadingShotPath;
    std::string screenshotPath;
    int screenshotDelayMs = -1;
    bool noCrashHandler = false;
    int argc = 0;
    if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; ++i) {
            const std::string a = WideToUtf8(argv[i]);
            if (a == "--scene" && i + 1 < argc) {
                cliScene = WideToUtf8(argv[++i]);
            } else if (a == "--backend" && i + 1 < argc) {
                cliBackend = WideToUtf8(argv[++i]);
            } else if (a == "--screenshot-loading" && i + 1 < argc) {
                loadingShotPath = WideToUtf8(argv[++i]);
            } else if (a == "--screenshot-after" && i + 2 < argc) {
                try {
                    screenshotDelayMs = std::max(100, std::stoi(WideToUtf8(argv[++i])));
                    screenshotPath = WideToUtf8(argv[++i]);
                } catch (...) {
                    screenshotDelayMs = -1;
                    screenshotPath.clear();
                    if (i + 1 < argc) ++i;
                }
            } else if (a == "--no-crash-handler") {
                noCrashHandler = true;
            }
        }
        LocalFree(argv);
    }
    if (!cliScene.empty()) cfg.startupScene = cliScene;

    const bool enableWatchdog = !noCrashHandler && loadingShotPath.empty() && screenshotDelayMs < 0;
    struct RuntimeCrashScope {
        ~RuntimeCrashScope() { Pi::CrashReporter::Shutdown(); }
    } runtimeCrashScope;
    Pi::CrashReporter::Install({cfg.title.empty() ? "Pi Engine Game" : cfg.title, enableWatchdog});

    // Register & create Win32 window with configured dark background brush (zero white flash on startup)
    HBRUSH darkBgBrush = CreateSolidBrush(RGB(cfg.loadingBgRgb[0], cfg.loadingBgRgb[1], cfg.loadingBgRgb[2]));
    const wchar_t* kClassName = L"PiRuntimeWindowClass";
    WNDCLASSEXW wc{sizeof(WNDCLASSEXW)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = RuntimeWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = darkBgBrush;
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    RuntimeApp app;
    app.width = cfg.width;
    app.height = cfg.height;
    app.loading = true;
    app.loadProgress = 0.04f;
    app.loadTitle = cfg.title;
    app.loadStatus = activeShaderLabel;
    app.bgRgb = cfg.loadingBgRgb;
    app.accentRgb = cfg.loadingAccentRgb;
    app.loadingStyle.bgColor = {cfg.loadingBgRgb[0] / 255.0f, cfg.loadingBgRgb[1] / 255.0f, cfg.loadingBgRgb[2] / 255.0f};
    app.loadingStyle.accentColor = {cfg.loadingAccentRgb[0] / 255.0f, cfg.loadingAccentRgb[1] / 255.0f, cfg.loadingAccentRgb[2] / 255.0f};
    app.loadingStyle.bgImagePath = cfg.loadingBgImage;
    app.launchTime = std::chrono::steady_clock::now();

    if (!cfg.loadingBgImage.empty()) {
        Pi::ImageRGBA bgImg;
        std::string bgErr;
        if (Pi::ImageIO::LoadImage(cfg.loadingBgImage, bgImg, bgErr) && bgImg.width > 0 && bgImg.height > 0) {
            app.gdiBgW = bgImg.width;
            app.gdiBgH = bgImg.height;
            app.gdiBgBgra.resize(bgImg.pixels.size());
            for (size_t i = 0; i + 3 < bgImg.pixels.size(); i += 4) {
                app.gdiBgBgra[i + 0] = bgImg.pixels[i + 2];
                app.gdiBgBgra[i + 1] = bgImg.pixels[i + 1];
                app.gdiBgBgra[i + 2] = bgImg.pixels[i + 0];
                app.gdiBgBgra[i + 3] = bgImg.pixels[i + 3];
            }
        }
    }

    RECT wr{0, 0, static_cast<LONG>(cfg.width), static_cast<LONG>(cfg.height)};
    AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
    const std::wstring wTitle = Utf8ToWide(cfg.title);

    HWND hwnd = CreateWindowExW(
        0, kClassName, wTitle.c_str(), WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, wr.right - wr.left, wr.bottom - wr.top,
        nullptr, nullptr, hInstance, &app);
    if (!hwnd) {
        UnregisterClassW(kClassName, hInstance);
        DeleteObject(darkBgBrush);
        MessageBoxW(nullptr, L"Failed to create game window.", L"Pi Runtime", MB_ICONERROR | MB_OK);
        return 1;
    }
    app.hwnd = hwnd;
    auto destroyRuntimeWindow = [&]() {
        if (hwnd && IsWindow(hwnd)) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            DestroyWindow(hwnd);
        }
        UnregisterClassW(kClassName, hInstance);
        DeleteObject(darkBgBrush);
        if (privateMemFont) RemoveFontMemResourceEx(privateMemFont);
    };

    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    if (cfg.fullscreen) ToggleFullscreen(app);
    UpdateLoadingUI(app, 0.04f, "Loading scene...", true);

    // Run heavy scene load, parallel DX12 shader compilation (+ DXBC disk cache), and mesh parsing
    // on a background worker thread so the loading spinner stays silky-smooth at 60 FPS!
    const Pi::GraphicsBackend chosenBackend = Pi::ParseGraphicsBackend(cliBackend, Pi::GraphicsBackend::DX12);
    Pi::Scene scene;
    std::string createErr;
    std::unique_ptr<Pi::IRenderer> rendererPtr = Pi::CreateRenderer(chosenBackend, createErr);
    if (!rendererPtr) {
        const std::wstring msg = Utf8ToWide("Failed to create renderer:\n" + createErr);
        MessageBoxW(hwnd, msg.c_str(), wTitle.c_str(), MB_ICONERROR | MB_OK);
        destroyRuntimeWindow();
        return 3;
    }
    Pi::IRenderer& renderer = *rendererPtr;
    renderer.SetMsaaSamples(cfg.msaa);

    std::atomic<float> workerProgress{0.04f};
    std::atomic<bool> workerDone{false};
    std::atomic<int> workerErrorCode{0};
    std::string workerErr;

    std::thread loadWorker([&]() {
        // 1. Decrypt & deserialize scene from encrypted .pak
        if (!Pi::SceneSerializer::LoadFromFile(scene, cfg.startupScene, workerErr)) {
            workerErrorCode.store(2);
            workerDone.store(true);
            return;
        }
        workerProgress.store(0.12f);

        // 2. For DX12, compile shaders & build PSOs off the UI thread
        if (chosenBackend == Pi::GraphicsBackend::DX12) {
            if (!renderer.InitializeDeviceAndPipelines(workerErr, [&](float p, const std::string&) {
                    workerProgress.store(0.12f + p * 0.50f);
                })) {
                workerErrorCode.store(3);
                workerDone.store(true);
                return;
            }
        }
        workerProgress.store(0.62f);

        // 3. Decrypt & parse all unique custom meshes into ModelLoader cache off the UI thread
        std::unordered_set<std::string> seenMeshes;
        std::vector<std::string> meshPaths;
        for (const Pi::Entity& e : scene.Entities()) {
            if (e.visible && e.primitive == Pi::PrimitiveType::CustomMesh && !e.meshPath.empty()) {
                if (seenMeshes.insert(e.meshPath).second) meshPaths.push_back(e.meshPath);
            }
        }
        for (size_t i = 0; i < meshPaths.size(); ++i) {
            std::string mErr;
            Pi::ModelLoader::LoadCached(meshPaths[i], mErr);
            const float frac = static_cast<float>(i + 1) / static_cast<float>(meshPaths.size());
            workerProgress.store(0.62f + frac * 0.16f);
        }
        workerProgress.store(0.78f);
        workerDone.store(true);
    });

    // Smooth 60 FPS non-blocking animation loop while the worker thread loads/compiles shaders & parses meshes
    float displayP = 0.04f;
    while (!workerDone.load()) {
        const float targetP = workerProgress.load();
        if (displayP < targetP) {
            displayP += (targetP - displayP) * 0.25f;
        } else if (displayP < std::min(0.76f, targetP + 0.06f)) {
            displayP += 0.0022f;
        }
        UpdateLoadingUI(app, displayP, activeShaderLabel, true);
        if (!app.running) break;
        Sleep(14);
    }
    loadWorker.join();

    if (!app.running) {
        renderer.Shutdown();
        destroyRuntimeWindow();
        return 0;
    }

    const int wErrCode = workerErrorCode.load();
    if (wErrCode != 0) {
        const std::wstring msg = Utf8ToWide(
            (wErrCode == 2 ? ("Failed to load scene:\n" + cfg.startupScene + "\n\n") : "DirectX 12 init failed:\n")
            + workerErr);
        MessageBoxW(hwnd, msg.c_str(), wTitle.c_str(), MB_ICONERROR | MB_OK);
        renderer.Shutdown();
        destroyRuntimeWindow();
        return wErrCode;
    }

    // Quickly attach swap chain & finalize upload buffers on the window thread
    std::string err;
    const bool initOk = (chosenBackend == Pi::GraphicsBackend::DX12)
        ? renderer.AttachSwapChainAndFinalize(hwnd, app.width, app.height, err)
        : renderer.Initialize(hwnd, app.width, app.height, err);
    if (!initOk) {
        const std::wstring msg = Utf8ToWide(std::string(Pi::GraphicsBackendName(chosenBackend)) + " init failed:\n" + err);
        MessageBoxW(hwnd, msg.c_str(), wTitle.c_str(), MB_ICONERROR | MB_OK);
        renderer.Shutdown();
        destroyRuntimeWindow();
        return 3;
    }
    app.renderer = &renderer;

    // Seamless transition to matching DX12 minimalist loading screen (meshes already parsed in RAM!)
    UpdateLoadingUI(app, 0.80f, activeShaderLabel, true);

    bool loadingShotCaptured = false;
    auto lastAssetDraw = std::chrono::steady_clock::now();
    renderer.PreloadSceneAssets(scene, [&](uint32_t done, uint32_t total, const std::string&) {
        if (!app.running) return;
        const float frac = total > 0 ? static_cast<float>(done) / static_cast<float>(total) : 1.0f;
        const auto now = std::chrono::steady_clock::now();
        const bool isLast = (done >= total);
        const bool captureNow = (!loadingShotPath.empty() && !loadingShotCaptured && (frac >= 0.45f || isLast));
        if (captureNow) {
            renderer.RequestScreenshot(loadingShotPath);
            loadingShotCaptured = true;
        }
        if (captureNow || isLast || std::chrono::duration_cast<std::chrono::milliseconds>(now - lastAssetDraw).count() >= 16) {
            lastAssetDraw = now;
            UpdateLoadingUI(app, 0.80f + frac * 0.10f, activeShaderLabel, true);
        }
    });
    if (!app.running) {
        renderer.Shutdown();
        destroyRuntimeWindow();
        return 0;
    }

    UpdateLoadingUI(app, 0.90f, activeShaderLabel, true);
    Pi::InputSystem input;
    input.Initialize(err);
    app.input = &input;

    Pi::AudioEngine audio;
    audio.Initialize(err);

    UpdateLoadingUI(app, 0.92f, activeShaderLabel, true);
    Pi::PhysicsWorld physics;
    physics.SetGravity(scene.Physics().gravity);
    physics.Start(scene, err);

    UpdateLoadingUI(app, 0.94f, activeShaderLabel, true);
    std::string pendingSceneSwitch;
    Pi::ScriptEngine scripts;
    scripts.BindContext(&scene, &physics, &audio, &input);
    scripts.SetLoadSceneCallback([&pendingSceneSwitch](const std::string& path) {
        if (!path.empty()) pendingSceneSwitch = path;
    });
    scripts.SetParticleCallback([&renderer](const Pi::ScriptParticleParams& p) {
        Pi::ParticleDesc d{};
        d.position = {p.position[0], p.position[1], p.position[2]};
        d.velocity = {p.velocity[0], p.velocity[1], p.velocity[2]};
        d.colorStart = {p.colorStart[0], p.colorStart[1], p.colorStart[2], p.colorStart[3]};
        d.colorEnd = {p.colorEnd[0], p.colorEnd[1], p.colorEnd[2], p.colorEnd[3]};
        d.sizeStart = p.sizeStart;
        d.sizeEnd = p.sizeEnd;
        d.lifeSec = p.lifeSec;
        d.gravity = p.gravity;
        d.drag = p.drag;
        d.additive = p.additive;
        renderer.EmitParticle(d);
    });
    scripts.SetHudCallback([&renderer](const Pi::ScriptHudCmd& c) {
        Pi::HudDrawCmd d{};
        d.kind = static_cast<Pi::HudCmdKind>(std::clamp(c.kind, 0, 4));
        d.x = c.x; d.y = c.y; d.w = c.w; d.h = c.h;
        d.r = c.r; d.g = c.g; d.b = c.b; d.a = c.a;
        d.p0 = c.p0; d.p1 = c.p1; d.p2 = c.p2;
        d.segments = c.segments;
        d.text = c.text;
        renderer.AddGameHudCmd(d);
    });
    scripts.SetViewportSizeCallback([&app]() -> std::pair<float, float> {
        return {static_cast<float>(app.width), static_cast<float>(app.height)};
    });
    scripts.SetRainCallback([&renderer](float a) { renderer.SetRainIntensity(a); });
    scripts.SetPostFxCallback([&renderer](float rb, float ca, float vig) { renderer.SetPostEffects(rb, ca, vig); });
    scripts.SetTechniqueCallback([&renderer](uint32_t i, bool en) { renderer.SetTechniqueEnabled(i, en); });
    scripts.SetGrassCallbacks(
        [&renderer](bool en) { renderer.SetGrassEnabled(en); },
        [&renderer](float x, float z, float r, float dx, float dz) { renderer.StampGrass(x, z, r, dx, dz); },
        [&renderer](const std::string& path, float half) { renderer.SetGrassMask(path, half); },
        [&renderer](const std::string& path, float half, float minY, float maxY) { renderer.SetGrassHeightmap(path, half, minY, maxY); });
    scripts.SetMirrorCallback([&renderer](bool en, const std::array<float, 3>& eye, const std::array<float, 3>& tgt,
                                          float rx, float ry, float rw, float rh,
                                          const std::vector<std::string>& excludeNames) {
        renderer.SetMirrorView(en, eye, tgt, rx, ry, rw, rh, excludeNames);
    });
    scripts.SetDeformCallbacks(
        [&renderer](uint32_t id, const std::string& path, const std::array<float, 3>& at, const std::array<float, 3>& dir,
                    float radius, float depth) {
            return renderer.DeformEntityMesh(id, path, at, dir, radius, depth);
        },
        [&renderer](uint32_t id) { renderer.ResetEntityDeform(id); });
    scripts.SetParciCallbacks(
        [&renderer](const Pi::Entity& e, uint32_t count) { renderer.TriggerParciBurst(e, count); },
        [&renderer]() { return renderer.ParciActiveCount(); });

    Pi::AnimationPlayer animPlayer;
    Pi::SplineRunner splineRunner;
    Pi::NavGrid navGrid;
    Pi::AiSystem aiSystem;
    Pi::EnhancedInputManager enhancedInput;
    Pi::SaveGame saveGame;
    Pi::NetDriver netDriver;
    scripts.SetNavGrid(&navGrid);
    scripts.SetAiSystem(&aiSystem);
    scripts.SetEnhancedInput(&enhancedInput);
    scripts.SetSaveGame(&saveGame);
    scripts.SetNetDriver(&netDriver);
    auto applyPersistentGrass = [&renderer](const Pi::Scene& sc) {
        const auto& l = sc.Lighting();
        if (l.grassEnabled) {
            if (!l.grassHeightmapPath.empty()) {
                renderer.SetGrassHeightmap(l.grassHeightmapPath, l.grassHalfExtent, l.grassMinY, l.grassMaxY);
            }
            renderer.SetGrassEnabled(true);
        } else {
            renderer.SetGrassEnabled(false);
        }
    };
    applyPersistentGrass(scene);
    scripts.SetAnimSetTimeCallback([&animPlayer](uint32_t entityId, float t) {
        animPlayer.SetEntityTime(entityId, t);
    });
    scripts.InitializeLua(err);
    audio.PlayStartClips(scene);
    animPlayer.Start(scene);
    scripts.RunStartScripts(scene);

    // Preload any dynamic meshes, textures, or grass mask spawned by OnStart scripts
    lastAssetDraw = std::chrono::steady_clock::now();
    renderer.PreloadSceneAssets(scene, [&](uint32_t done, uint32_t total, const std::string&) {
        if (!app.running) return;
        const float frac = total > 0 ? static_cast<float>(done) / static_cast<float>(total) : 1.0f;
        const auto now = std::chrono::steady_clock::now();
        const bool isLast = (done >= total);
        if (isLast || std::chrono::duration_cast<std::chrono::milliseconds>(now - lastAssetDraw).count() >= 16) {
            lastAssetDraw = now;
            UpdateLoadingUI(app, 0.96f + frac * 0.03f, activeShaderLabel, true);
        }
    });

    if (!loadingShotPath.empty() && !loadingShotCaptured && app.running) {
        renderer.RequestScreenshot(loadingShotPath);
        UpdateLoadingUI(app, 0.98f, activeShaderLabel, true);
        loadingShotCaptured = true;
    }

    UpdateLoadingUI(app, 1.0f, activeShaderLabel, true);
    app.loading = false;

    Pi::Camera camera;
    camera.SetClipPlanes(0.15f, 3400.0f);
    scripts.SetCameraShakeCallback([&camera](float trauma, float dur) {
        camera.AddShake(trauma, 22.0f, dur);
    });

    Pi::RenderOptions opts{};
    opts.showGrid = false;
    opts.showSelectionBounds = false;
    opts.showHud = false;
    opts.showAxisGizmo = false;
    opts.showTransformGizmo = false;
    opts.showEditorIcons = false;
    opts.frustumCulling = true;

    const auto startTime = std::chrono::steady_clock::now();
    auto lastTime = startTime;
    bool screenshotRequested = false;
    int screenshotExitCountdown = -1;

    while (app.running) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                app.running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!app.running) break;

        const auto now = std::chrono::steady_clock::now();
        const float dt = std::clamp(std::chrono::duration<float>(now - lastTime).count(), 0.001f, 0.05f);
        lastTime = now;

        input.Poll();
        renderer.ClearGameHud();
        physics.Step(scene, dt, &input);
        animPlayer.Step(scene, dt);
        splineRunner.Step(scene, dt);
        Pi::TimeOfDay::Step(scene, dt);
        enhancedInput.Evaluate(input, dt);
        aiSystem.Step(scene, navGrid.IsBaked() ? &navGrid : nullptr, dt);
        netDriver.Poll(scene, dt);
        scripts.CallLuaOnUpdate(dt);

        Pi::Camera::SyncLookAtEntities(scene);
        for (const Pi::Entity& e : scene.Entities()) {
            if (e.camera.enabled && e.camera.isMain) {
                camera.UpdateFromComponent(scene, e, dt);
                break;
            }
        }
        if (audio.IsInitialized()) {
            audio.UpdateListener(camera);
            audio.UpdateReverbVolumes(scene, camera);
            audio.SyncEntityPositions(scene);
        }

        if (screenshotDelayMs > 0 && !screenshotRequested) {
            const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - startTime).count();
            if (elapsedMs >= screenshotDelayMs) {
                renderer.RequestScreenshot(screenshotPath);
                screenshotRequested = true;
                screenshotExitCountdown = 4;
            }
        }

        camera.StepShake(dt);
        renderer.RenderFrame(scene, camera, 0, opts);
        input.EndFrame();

        // Runtime scene switching requested by Lua load_scene("Data/Scenes/...")
        if (!pendingSceneSwitch.empty()) {
            const std::string targetScene = std::move(pendingSceneSwitch);
            pendingSceneSwitch.clear();
            app.loading = true;
            app.loadProgress = 0.05f;
            UpdateLoadingUI(app, 0.15f, "Loading Scene...", true);

            Pi::Scene nextScene;
            std::string loadErr;
            if (Pi::SceneSerializer::LoadFromFile(nextScene, targetScene, loadErr)) {
                physics.Stop();
                audio.StopAll();
                animPlayer.Stop();
                splineRunner.Reset();
                aiSystem.Reset();
                scripts.ClearEntityScripts();
                scripts.ShutdownLua();
                renderer.ClearAllDeforms();
                renderer.ClearParticles();
                renderer.ClearGameHud();
                renderer.SetRainIntensity(0.0f);
                renderer.SetPostEffects(0.0f, 0.0f, 0.24f);
                renderer.SetMirrorView(false, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 0.0f, 0.0f, 0.0f, 0.0f, {});
                renderer.SetGrassMask("", 900.0f);

                scene = std::move(nextScene);
                applyPersistentGrass(scene);
                UpdateLoadingUI(app, 0.45f, "Loading Scene...", true);
                renderer.PreloadSceneAssets(scene, [&](uint32_t done, uint32_t total, const std::string&) {
                    const float frac = total > 0 ? static_cast<float>(done) / static_cast<float>(total) : 1.0f;
                    UpdateLoadingUI(app, 0.45f + frac * 0.40f, "Loading Scene...", true);
                });

                physics.SetGravity(scene.Physics().gravity);
                physics.Start(scene, loadErr);
                scripts.InitializeLua(loadErr);
                audio.PlayStartClips(scene);
                animPlayer.Start(scene);
                scripts.RunStartScripts(scene);
                scripts.CallLuaOnStart();
                renderer.PreloadSceneAssets(scene);
                UpdateLoadingUI(app, 1.0f, "Loading Scene...", true);
                lastTime = std::chrono::steady_clock::now();
            } else {
                Pi::Logger::Instance().Error("load_scene failed: " + loadErr);
            }
            app.loading = false;
        }

        if (screenshotExitCountdown > 0) {
            if (--screenshotExitCountdown == 0) {
                app.running = false;
            }
        }
    }

    animPlayer.Stop();
    physics.Stop();
    scripts.ShutdownLua();
    audio.Shutdown();
    renderer.Shutdown();
    input.Shutdown();
    if (hwnd && IsWindow(hwnd)) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        DestroyWindow(hwnd);
    }
    UnregisterClassW(kClassName, hInstance);
    DeleteObject(darkBgBrush);
    if (privateMemFont) {
        RemoveFontMemResourceEx(privateMemFont);
    }
    return 0;
}
