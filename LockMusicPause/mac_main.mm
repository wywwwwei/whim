#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#import <Foundation/Foundation.h>

#include <csignal>
#include <cstdio>
#include <dlfcn.h>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "sync_state.hpp"

namespace {

constexpr const char* kBundleId = "com.netease.163music";
constexpr const char* kLaunchAgentLabel = "com.local.lockmusicpause";

using MRSendCmdFn = bool (*)(uint32_t, void*);

std::string timestamp_now() {
    NSDateFormatter* fmt = [[NSDateFormatter alloc] init];
    [fmt setDateFormat:@"yyyy-MM-dd HH:mm:ss"];
    return std::string([[fmt stringFromDate:[NSDate date]] UTF8String]);
}

void log_info(const std::string& msg) {
    std::cout << timestamp_now() << " [INFO] " << msg << std::endl;
}

class MacNeteaseController final : public MusicController {
public:
    MacNeteaseController() {
        void* handle = dlopen(
            "/System/Library/PrivateFrameworks/MediaRemote.framework/MediaRemote",
            RTLD_LAZY);
        if (handle) {
            mr_send_cmd_ = reinterpret_cast<MRSendCmdFn>(
                dlsym(handle, "MRMediaRemoteSendCommand"));
        }
    }

    bool is_running() override {
        return get_pid() > 0;
    }

    bool is_playing() override {
        const pid_t pid = get_pid();
        if (pid <= 0) {
            return false;
        }
        if (AXIsProcessTrusted()) {
            int menu_state = query_menu_state(pid);
            if (menu_state >= 0) {
                return menu_state == 1;
            }
        } else if (!warned_ax_) {
            warned_ax_ = true;
            log_info("未授予辅助功能权限，将使用 pmset + MediaRemote 备用方案。"
                     "如需专属控制，请在「系统设置 -> 隐私与安全性 -> 辅助功能」中允许本程序。");
        }
        return is_playing_via_pmset(pid);
    }

    bool pause() override {
        const pid_t pid = get_pid();
        if (pid <= 0) {
            return false;
        }
        if (AXIsProcessTrusted() && click_menu_action(pid, true)) {
            return true;
        }
        if (mr_send_cmd_) {
            return mr_send_cmd_(1 /* kMRPause */, nullptr);
        }
        return false;
    }

    bool resume() override {
        const pid_t pid = get_pid();
        if (pid <= 0) {
            return false;
        }
        if (AXIsProcessTrusted() && click_menu_action(pid, false)) {
            return true;
        }
        if (mr_send_cmd_) {
            return mr_send_cmd_(0 /* kMRPlay */, nullptr);
        }
        return false;
    }

private:
    static pid_t get_pid() {
        NSArray<NSRunningApplication*>* apps =
            [NSRunningApplication runningApplicationsWithBundleIdentifier:@(kBundleId)];
        if (apps.count == 0) {
            return -1;
        }
        return apps.firstObject.processIdentifier;
    }

    static NSString* copy_ax_title(AXUIElementRef elem) {
        CFTypeRef val = nullptr;
        if (AXUIElementCopyAttributeValue(elem, kAXTitleAttribute, &val) != kAXErrorSuccess || !val) {
            return nil;
        }
        NSString* title = nil;
        if (CFGetTypeID(val) == CFStringGetTypeID()) {
            title = [(__bridge NSString*)val copy];
        }
        CFRelease(val);
        return title;
    }

    static AXUIElementRef find_play_menu(AXUIElementRef app_elem) {
        CFTypeRef menubar_val = nullptr;
        if (AXUIElementCopyAttributeValue(app_elem, kAXMenuBarAttribute, &menubar_val) != kAXErrorSuccess || !menubar_val) {
            return nullptr;
        }
        AXUIElementRef menubar = (AXUIElementRef)menubar_val;
        CFTypeRef children_val = nullptr;
        AXError err = AXUIElementCopyAttributeValue(menubar, kAXChildrenAttribute, &children_val);
        CFRelease(menubar);
        if (err != kAXErrorSuccess || !children_val) {
            return nullptr;
        }

        AXUIElementRef result_menu = nullptr;
        CFArrayRef bar_items = (CFArrayRef)children_val;
        const CFIndex count = CFArrayGetCount(bar_items);
        for (CFIndex i = 0; i < count; ++i) {
            AXUIElementRef bar_item = (AXUIElementRef)CFArrayGetValueAtIndex(bar_items, i);
            NSString* title = copy_ax_title(bar_item);
            if ([title isEqualToString:@"播放"] || [title isEqualToString:@"Play"]) {
                CFTypeRef sub_val = nullptr;
                if (AXUIElementCopyAttributeValue(bar_item, kAXChildrenAttribute, &sub_val) == kAXErrorSuccess && sub_val) {
                    CFArrayRef sub_arr = (CFArrayRef)sub_val;
                    if (CFArrayGetCount(sub_arr) > 0) {
                        result_menu = (AXUIElementRef)CFRetain(CFArrayGetValueAtIndex(sub_arr, 0));
                    }
                    CFRelease(sub_val);
                }
                break;
            }
        }
        CFRelease(children_val);
        return result_menu;
    }

    static AXUIElementRef find_menu_item(AXUIElementRef menu, NSArray<NSString*>* names) {
        CFTypeRef items_val = nullptr;
        if (AXUIElementCopyAttributeValue(menu, kAXChildrenAttribute, &items_val) != kAXErrorSuccess || !items_val) {
            return nullptr;
        }
        AXUIElementRef matched = nullptr;
        CFArrayRef items = (CFArrayRef)items_val;
        const CFIndex count = CFArrayGetCount(items);
        for (CFIndex i = 0; i < count; ++i) {
            AXUIElementRef item = (AXUIElementRef)CFArrayGetValueAtIndex(items, i);
            NSString* title = copy_ax_title(item);
            if (title && [names containsObject:title]) {
                matched = (AXUIElementRef)CFRetain(item);
                break;
            }
        }
        CFRelease(items_val);
        return matched;
    }

    // Returns 1 if playing, 0 if paused, -1 if unknown
    static int query_menu_state(pid_t pid) {
        AXUIElementRef app = AXUIElementCreateApplication(pid);
        if (!app) {
            return -1;
        }
        AXUIElementRef menu = find_play_menu(app);
        CFRelease(app);
        if (!menu) {
            return -1;
        }
        int state = -1;
        if (AXUIElementRef pause_item = find_menu_item(menu, @[ @"暂停", @"Pause" ])) {
            CFRelease(pause_item);
            state = 1;
        } else if (AXUIElementRef play_item = find_menu_item(menu, @[ @"播放", @"Play" ])) {
            CFRelease(play_item);
            state = 0;
        }
        CFRelease(menu);
        return state;
    }

    static bool click_menu_action(pid_t pid, bool pause) {
        AXUIElementRef app = AXUIElementCreateApplication(pid);
        if (!app) {
            return false;
        }
        AXUIElementRef menu = find_play_menu(app);
        CFRelease(app);
        if (!menu) {
            return false;
        }
        NSArray<NSString*>* targets = pause ? @[ @"暂停", @"Pause" ] : @[ @"播放", @"Play" ];
        AXUIElementRef item = find_menu_item(menu, targets);
        CFRelease(menu);
        if (!item) {
            return false;
        }
        AXError err = AXUIElementPerformAction(item, kAXPressAction);
        CFRelease(item);
        return err == kAXErrorSuccess;
    }

    static bool is_playing_via_pmset(pid_t pid) {
        FILE* pipe = popen("pmset -g assertions 2>/dev/null", "r");
        if (!pipe) {
            return false;
        }
        char buf[512];
        std::string output;
        while (fgets(buf, sizeof(buf), pipe)) {
            output += buf;
        }
        pclose(pipe);

        const std::string pid_str = std::to_string(pid);
        return output.find("pid " + pid_str + "(") != std::string::npos ||
               output.find("Created for PID: " + pid_str) != std::string::npos ||
               output.find("NeteaseMusic") != std::string::npos;
    }

    MRSendCmdFn mr_send_cmd_ = nullptr;
    bool warned_ax_ = false;
};

NSString* launch_agent_path() {
    return [NSHomeDirectory() stringByAppendingPathComponent:
        [NSString stringWithFormat:@"Library/LaunchAgents/%s.plist", kLaunchAgentLabel]];
}

int install_autostart(const char* argv0) {
    NSString* exe_path = [[NSBundle mainBundle] executablePath];
    if (!exe_path) {
        char resolved[PATH_MAX];
        if (realpath(argv0, resolved)) {
            exe_path = @(resolved);
        } else {
            exe_path = @(argv0);
        }
    }

    NSString* plist_path = launch_agent_path();
    NSString* agents_dir = [plist_path stringByDeletingLastPathComponent];
    NSString* logs_dir = [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Logs"];

    NSFileManager* fm = [NSFileManager defaultManager];
    [fm createDirectoryAtPath:agents_dir withIntermediateDirectories:YES attributes:nil error:nil];
    [fm createDirectoryAtPath:logs_dir withIntermediateDirectories:YES attributes:nil error:nil];

    NSDictionary* plist = @{
        @"Label": @(kLaunchAgentLabel),
        @"ProgramArguments": @[ exe_path ],
        @"RunAtLoad": @YES,
        @"KeepAlive": @YES,
        @"StandardOutPath": [logs_dir stringByAppendingPathComponent:@"lockmusicpause.out.log"],
        @"StandardErrorPath": [logs_dir stringByAppendingPathComponent:@"lockmusicpause.err.log"],
    };

    if (![plist writeToFile:plist_path atomically:YES]) {
        std::cerr << "写入 LaunchAgent plist 失败: " << [plist_path UTF8String] << std::endl;
        return 1;
    }

    std::string unload_cmd = "launchctl unload '" + std::string([plist_path UTF8String]) + "' >/dev/null 2>&1";
    std::string load_cmd = "launchctl load '" + std::string([plist_path UTF8String]) + "'";
    std::system(unload_cmd.c_str());
    if (std::system(load_cmd.c_str()) != 0) {
        std::cerr << "launchctl load 失败" << std::endl;
        return 1;
    }
    log_info(std::string("已启用开机自启: ") + [plist_path UTF8String]);
    return 0;
}

int uninstall_autostart() {
    NSString* plist_path = launch_agent_path();
    NSFileManager* fm = [NSFileManager defaultManager];
    if (![fm fileExistsAtPath:plist_path]) {
        log_info("未发现开机自启配置。");
        return 0;
    }
    std::string unload_cmd = "launchctl unload '" + std::string([plist_path UTF8String]) + "' >/dev/null 2>&1";
    std::system(unload_cmd.c_str());
    [fm removeItemAtPath:plist_path error:nil];
    log_info("已移除开机自启。");
    return 0;
}

void handle_signal(int sig) {
    log_info("收到退出信号 (" + std::to_string(sig) + ")，正在停止...");
    CFRunLoopStop(CFRunLoopGetMain());
}

}  // namespace

int main(int argc, char* argv[]) {
    @autoreleasepool {
        bool do_check = false;
        bool do_install = false;
        bool do_uninstall = false;

        for (int i = 1; i < argc; ++i) {
            std::string arg = argv[i];
            if (arg == "--check") {
                do_check = true;
            } else if (arg == "--install-autostart") {
                do_install = true;
            } else if (arg == "--uninstall-autostart") {
                do_uninstall = true;
            } else if (arg == "-h" || arg == "--help") {
                std::cout << "用法: " << argv[0] << " [--check | --install-autostart | --uninstall-autostart]\n";
                return 0;
            }
        }

        if (do_install) {
            return install_autostart(argv[0]);
        }
        if (do_uninstall) {
            return uninstall_autostart();
        }

        MacNeteaseController controller;
        if (do_check) {
            const bool running = controller.is_running();
            const bool playing = running ? controller.is_playing() : false;
            const bool ax = AXIsProcessTrusted();
            log_info(std::string("系统: macOS | 网易云音乐运行中: ") +
                     (running ? "true" : "false") +
                     " | 正在播放: " + (playing ? "true" : "false") +
                     " | 辅助功能权限: " + (ax ? "true" : "false"));
            return 0;
        }

        LockMusicSync sync(controller, log_info);
        LockMusicSync* sync_ptr = &sync;

        NSDistributedNotificationCenter* center = [NSDistributedNotificationCenter defaultCenter];
        id lock_obs = [center addObserverForName:@"com.apple.screenIsLocked"
                                          object:nil
                                           queue:[NSOperationQueue mainQueue]
                                      usingBlock:^(NSNotification*) {
                                          sync_ptr->on_lock();
                                      }];
        id unlock_obs = [center addObserverForName:@"com.apple.screenIsUnlocked"
                                            object:nil
                                             queue:[NSOperationQueue mainQueue]
                                        usingBlock:^(NSNotification*) {
                                            sync_ptr->on_unlock();
                                        }];

        std::signal(SIGINT, handle_signal);
        std::signal(SIGTERM, handle_signal);

        log_info("macOS 原生锁屏监听已启动 (NSDistributedNotificationCenter 事件驱动，待机 0% CPU)");
        CFRunLoopRun();

        [center removeObserver:lock_obs];
        [center removeObserver:unlock_obs];
    }
    return 0;
}
