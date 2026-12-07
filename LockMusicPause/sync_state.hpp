#pragma once

#include <functional>
#include <string>

class MusicController {
public:
    virtual ~MusicController() = default;
    virtual bool is_running() = 0;
    virtual bool is_playing() = 0;
    virtual bool pause() = 0;
    virtual bool resume() = 0;
};

class LockMusicSync {
public:
    using LogFn = std::function<void(const std::string&)>;

    explicit LockMusicSync(MusicController& controller, LogFn logger = nullptr)
        : controller_(controller), logger_(std::move(logger)) {}

    void on_lock() {
        if (!controller_.is_running()) {
            was_playing_before_lock_ = false;
            log("检测到锁屏：网易云音乐未运行，保持关闭状态。");
            return;
        }

        const bool playing = controller_.is_playing();
        was_playing_before_lock_ = playing;
        if (playing) {
            const bool ok = controller_.pause();
            log(std::string("检测到锁屏：网易云音乐正在播放，已暂停 (成功=") +
                (ok ? "true" : "false") + ")。");
        } else {
            log("检测到锁屏：网易云音乐原本已暂停，无需操作。");
        }
    }

    void on_unlock() {
        const bool should_resume = was_playing_before_lock_;
        was_playing_before_lock_ = false;

        if (!should_resume) {
            log("检测到解锁：锁屏前未在播放，保持暂停/关闭状态。");
            return;
        }

        if (!controller_.is_running()) {
            log("检测到解锁：网易云音乐已退出，跳过恢复。");
            return;
        }

        const bool ok = controller_.resume();
        log(std::string("检测到解锁：已恢复锁屏前的播放状态 (成功=") +
            (ok ? "true" : "false") + ")。");
    }

private:
    void log(const std::string& msg) const {
        if (logger_) {
            logger_(msg);
        }
    }

    MusicController& controller_;
    LogFn logger_;
    bool was_playing_before_lock_ = false;
};
