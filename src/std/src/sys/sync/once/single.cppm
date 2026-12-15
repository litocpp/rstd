export module rstd:sys.sync.once.single;
import rstd.core;

export namespace rstd::sys::sync::once::single
{
enum class ExclusiveState
{
    Incomplete,
    Complete
};

class Once {
    mutable ExclusiveState state_ {};
    mutable bool           running_ {};

public:
    constexpr Once() noexcept            = default;
    Once(const Once&)                    = delete;
    auto operator=(const Once&) -> Once& = delete;

    auto is_completed() const noexcept -> bool { return state_ == ExclusiveState::Complete; }
    void wait() const {
        if (! is_completed()) rstd::panic { "cannot wait for initialization on a single thread" };
    }
    void call(void* context, void (*callback)(void*)) const noexcept {
        if (is_completed()) return;
        if (running_) rstd::panic { "recursive once initialization" };
        running_ = true;
        callback(context);
        running_ = false;
        state_   = ExclusiveState::Complete;
    }
    auto state() & noexcept -> ExclusiveState { return state_; }
    void set_state(ExclusiveState value) & noexcept { state_ = value; }
};
} // namespace rstd::sys::sync::once::single
