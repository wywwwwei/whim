#include <cassert>
#include <iostream>

#include "sync_state.hpp"

class FakeController final : public MusicController {
public:
    FakeController(bool r, bool p) : running(r), playing(p) {}
    bool running = true;
    bool playing = false;
    int pause_calls = 0;
    int resume_calls = 0;

    bool is_running() override { return running; }
    bool is_playing() override { return running && playing; }

    bool pause() override {
        ++pause_calls;
        playing = false;
        return true;
    }

    bool resume() override {
        ++resume_calls;
        playing = true;
        return true;
    }
};

int main() {
    // 1. Playing before lock -> pauses on lock, resumes on unlock
    {
        FakeController ctrl{true, true};
        LockMusicSync sync(ctrl);
        sync.on_lock();
        assert(ctrl.pause_calls == 1);
        assert(!ctrl.playing);
        sync.on_unlock();
        assert(ctrl.resume_calls == 1);
        assert(ctrl.playing);
    }

    // 2. Paused before lock -> stays paused on unlock
    {
        FakeController ctrl{true, false};
        LockMusicSync sync(ctrl);
        sync.on_lock();
        assert(ctrl.pause_calls == 0);
        sync.on_unlock();
        assert(ctrl.resume_calls == 0);
        assert(!ctrl.playing);
    }

    // 3. Not running before lock -> stays off
    {
        FakeController ctrl{false, false};
        LockMusicSync sync(ctrl);
        sync.on_lock();
        assert(ctrl.pause_calls == 0);
        sync.on_unlock();
        assert(ctrl.resume_calls == 0);
    }

    // 4. App quit while locked -> does not resume on unlock
    {
        FakeController ctrl{true, true};
        LockMusicSync sync(ctrl);
        sync.on_lock();
        assert(ctrl.pause_calls == 1);
        ctrl.running = false;
        sync.on_unlock();
        assert(ctrl.resume_calls == 0);
    }

    // 5. State resets after unlock
    {
        FakeController ctrl{true, true};
        LockMusicSync sync(ctrl);
        sync.on_lock();
        sync.on_unlock();
        assert(ctrl.resume_calls == 1);
        ctrl.playing = false;
        sync.on_unlock();
        assert(ctrl.resume_calls == 1);
    }

    std::cout << "All 5 C++ LockMusicSync tests passed!" << std::endl;
    return 0;
}
