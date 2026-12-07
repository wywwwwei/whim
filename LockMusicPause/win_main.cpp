#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <tlhelp32.h>
#include <wtsapi32.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <csignal>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "sync_state.hpp"

#pragma comment(lib, "wtsapi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "user32.lib")

namespace {

constexpr wchar_t kProcessName[] = L"cloudmusic.exe";
constexpr wchar_t kRunRegPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValueName[] = L"LockMusicPause";

HWND g_hwnd = nullptr;

std::string timestamp_now() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm_now{};
    localtime_s(&tm_now, &t);
    std::ostringstream oss;
    oss << std::put_time(&tm_now, "%Y-%m-%d %H:%M:%S");
    return oss.str();
}

void log_info(const std::string& msg) {
    std::cout << timestamp_now() << " [INFO] " << msg << std::endl;
}

std::wstring to_lower_w(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    return s;
}

std::vector<DWORD> find_cloudmusic_pids() {
    std::vector<DWORD> pids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return pids;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snap, &entry)) {
        do {
            if (to_lower_w(entry.szExeFile) == kProcessName) {
                pids.push_back(entry.th32ProcessID);
            }
        } while (Process32NextW(snap, &entry));
    }
    CloseHandle(snap);
    return pids;
}

class WinNeteaseController final : public MusicController {
public:
    WinNeteaseController() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        com_initialized_ = SUCCEEDED(hr);
    }

    ~WinNeteaseController() override {
        if (com_initialized_) {
            CoUninitialize();
        }
    }

    bool is_running() override {
        return !find_cloudmusic_pids().empty();
    }

    bool is_playing() override {
        const auto pids = find_cloudmusic_pids();
        if (pids.empty()) {
            return false;
        }

        IMMDeviceEnumerator* enumerator = nullptr;
        HRESULT hr = CoCreateInstance(
            __uuidof(MMDeviceEnumerator),
            nullptr,
            CLSCTX_ALL,
            __uuidof(IMMDeviceEnumerator),
            reinterpret_cast<void**>(&enumerator));
        if (FAILED(hr) || !enumerator) {
            return false;
        }

        IMMDevice* device = nullptr;
        hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
        enumerator->Release();
        if (FAILED(hr) || !device) {
            return false;
        }

        IAudioSessionManager2* mgr = nullptr;
        hr = device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                              reinterpret_cast<void**>(&mgr));
        device->Release();
        if (FAILED(hr) || !mgr) {
            return false;
        }

        IAudioSessionEnumerator* sessions = nullptr;
        hr = mgr->GetSessionEnumerator(&sessions);
        mgr->Release();
        if (FAILED(hr) || !sessions) {
            return false;
        }

        int count = 0;
        sessions->GetCount(&count);
        bool playing = false;

        for (int i = 0; i < count && !playing; ++i) {
            IAudioSessionControl* ctrl = nullptr;
            if (FAILED(sessions->GetSession(i, &ctrl)) || !ctrl) {
                continue;
            }

            IAudioSessionControl2* ctrl2 = nullptr;
            if (SUCCEEDED(ctrl->QueryInterface(__uuidof(IAudioSessionControl2),
                                               reinterpret_cast<void**>(&ctrl2))) &&
                ctrl2) {
                DWORD pid = 0;
                ctrl2->GetProcessId(&pid);
                if (std::find(pids.begin(), pids.end(), pid) != pids.end()) {
                    AudioSessionState state = AudioSessionStateInactive;
                    if (SUCCEEDED(ctrl->GetState(&state)) && state == AudioSessionStateActive) {
                        IAudioMeterInformation* meter = nullptr;
                        if (SUCCEEDED(ctrl->QueryInterface(__uuidof(IAudioMeterInformation),
                                                           reinterpret_cast<void**>(&meter))) &&
                            meter) {
                            float peak = 0.0f;
                            if (SUCCEEDED(meter->GetPeakValue(&peak)) && peak > 1e-4f) {
                                playing = true;
                            }
                            meter->Release();
                        } else {
                            playing = true;
                        }
                    }
                }
                ctrl2->Release();
            }
            ctrl->Release();
        }

        sessions->Release();
        return playing;
    }

    bool pause() override {
        if (!is_running()) {
            return false;
        }
        send_media_play_pause();
        return true;
    }

    bool resume() override {
        if (!is_running()) {
            return false;
        }
        send_media_play_pause();
        return true;
    }

private:
    static void send_media_play_pause() {
        keybd_event(VK_MEDIA_PLAY_PAUSE, 0, KEYEVENTF_EXTENDEDKEY, 0);
        keybd_event(VK_MEDIA_PLAY_PAUSE, 0, KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP, 0);
    }

    bool com_initialized_ = false;
};

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    auto* sync = reinterpret_cast<LockMusicSync*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_WTSSESSION_CHANGE && sync) {
        if (wparam == WTS_SESSION_LOCK) {
            sync->on_lock();
        } else if (wparam == WTS_SESSION_UNLOCK) {
            sync->on_unlock();
        }
        return 0;
    }
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

int install_autostart() {
    wchar_t exe_path[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        std::cerr << "获取可执行文件路径失败" << std::endl;
        return 1;
    }

    std::wstring cmd = L"\"" + std::wstring(exe_path) + L"\" --background";
    HKEY key = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, KEY_SET_VALUE, &key);
    if (rc != ERROR_SUCCESS) {
        std::cerr << "打开注册表失败 (code=" << rc << ")" << std::endl;
        return 1;
    }

    rc = RegSetValueExW(
        key,
        kRunValueName,
        0,
        REG_SZ,
        reinterpret_cast<const BYTE*>(cmd.c_str()),
        static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS) {
        std::cerr << "写入注册表失败 (code=" << rc << ")" << std::endl;
        return 1;
    }

    log_info("已启用开机自启: HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Run\\LockMusicPause");
    return 0;
}

int uninstall_autostart() {
    HKEY key = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, KEY_SET_VALUE, &key);
    if (rc != ERROR_SUCCESS) {
        log_info("未发现开机自启配置。");
        return 0;
    }
    rc = RegDeleteValueW(key, kRunValueName);
    RegCloseKey(key);
    if (rc == ERROR_SUCCESS) {
        log_info("已移除开机自启。");
    } else {
        log_info("未发现开机自启配置。");
    }
    return 0;
}

void handle_signal(int sig) {
    log_info("收到退出信号 (" + std::to_string(sig) + ")，正在停止...");
    if (g_hwnd) {
        PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    }
}

}  // namespace

int main(int argc, char* argv[]) {
    SetConsoleOutputCP(CP_UTF8);

    bool do_check = false;
    bool do_install = false;
    bool do_uninstall = false;
    bool do_background = false;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--check") {
            do_check = true;
        } else if (arg == "--install-autostart") {
            do_install = true;
        } else if (arg == "--uninstall-autostart") {
            do_uninstall = true;
        } else if (arg == "--background") {
            do_background = true;
        } else if (arg == "-h" || arg == "--help") {
            std::cout << "用法: " << argv[0]
                      << " [--check | --install-autostart | --uninstall-autostart | --background]\n";
            return 0;
        }
    }

    if (do_install) {
        return install_autostart();
    }
    if (do_uninstall) {
        return uninstall_autostart();
    }

    WinNeteaseController controller;
    if (do_check) {
        const bool running = controller.is_running();
        const bool playing = running ? controller.is_playing() : false;
        log_info(std::string("系统: Windows | 网易云音乐运行中: ") +
                 (running ? "true" : "false") +
                 " | 正在播放: " + (playing ? "true" : "false"));
        return 0;
    }

    if (do_background) {
        FreeConsole();
    }

    LockMusicSync sync(controller, log_info);

    HINSTANCE hinst = GetModuleHandleW(nullptr);
    const wchar_t* class_name = L"LockMusicPauseCppWatcher";

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hinst;
    wc.lpszClassName = class_name;
    RegisterClassExW(&wc);

    g_hwnd = CreateWindowExW(
        0,
        class_name,
        class_name,
        0,
        0,
        0,
        0,
        0,
        HWND_MESSAGE,
        nullptr,
        hinst,
        nullptr);
    if (!g_hwnd) {
        std::cerr << "创建监听窗口失败: " << GetLastError() << std::endl;
        return 1;
    }

    SetWindowLongPtrW(g_hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&sync));

    if (!WTSRegisterSessionNotification(g_hwnd, NOTIFY_FOR_THIS_SESSION)) {
        std::cerr << "注册锁屏监听失败: " << GetLastError() << std::endl;
        DestroyWindow(g_hwnd);
        return 1;
    }

    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);

    log_info("Windows 原生锁屏监听已启动 (WM_WTSSESSION_CHANGE，待机 0% CPU)");
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    WTSUnRegisterSessionNotification(g_hwnd);
    DestroyWindow(g_hwnd);
    g_hwnd = nullptr;
    return 0;
}
