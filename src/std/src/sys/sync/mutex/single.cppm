export module rstd.sys.sync.mutex:single;
import rstd.core;

export namespace rstd::sys::sync::mutex::single
{
class Mutex {
    bool locked_ {};
    Mutex() noexcept = default;

public:
    Mutex(const Mutex&)                           = delete;
    auto        operator=(const Mutex&) -> Mutex& = delete;
    static auto make() noexcept -> Mutex { return Mutex {}; }
    auto        try_lock() noexcept -> bool {
        if (locked_) return false;
        locked_ = true;
        return true;
    }
    void lock() noexcept {
        if (! try_lock()) rstd::panic { "recursive lock on a single thread" };
    }
    void unlock() noexcept {
        if (! locked_) rstd::panic { "unlock of an unlocked mutex" };
        locked_ = false;
    }
};
} // namespace rstd::sys::sync::mutex::single
