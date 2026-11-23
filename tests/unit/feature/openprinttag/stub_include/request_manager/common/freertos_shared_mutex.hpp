/// @file
#pragma once

#include <cstdint>
#include <cstdlib>

namespace freertos {

/// The tests run on one thread, so this only checks that no lock is taken twice, which would deadlock on the printer
class SharedMutex {
public:
    SharedMutex(uint8_t) {}

    void lock_shared() {
        check(!locked_);
        check(shared_count_ == 0);
        shared_count_++;
    }

    void unlock_shared() {
        check(shared_count_ > 0);
        shared_count_--;
    }

    void lock() {
        check(!locked_);
        check(shared_count_ == 0);
        locked_ = true;
    }

    void unlock() {
        check(locked_);
        locked_ = false;
    }

private:
    /// Also active in NDEBUG builds
    static void check(bool condition) {
        if (!condition) {
            std::abort();
        }
    }

    bool locked_ = false;
    int shared_count_ = 0;
};

} // namespace freertos
