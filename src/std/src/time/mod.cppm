module;
#include <rstd/macro.hpp>
export module rstd:time;
export import rstd.core;
export import :time.calendar;
export import :time.parse;
import rstd.sys.pal;
#if ! RSTD_OS_UNKNOWN
import rstd.sys.libc;
#endif

namespace rstd::time
{

/// A span of time, with nanosecond precision.
export using rstd::time::Duration;

#if RSTD_WASM_SINGLE_THREAD
export inline void set_monotonic_clock(Duration (*clock)() noexcept) {
    sys::pal::Instant::clock = clock;
}
#endif

/// A measurement of a monotonically nondecreasing clock.
export struct Instant {
    sys::pal::Instant inner;

    /// Returns an instant corresponding to "now".
    static auto now() noexcept -> Instant { return { sys::pal::Instant::now() }; }

    /// Returns the duration from the platform monotonic clock's unspecified origin.
    /// Values are not wall-clock timestamps and must not be persisted across boots.
    auto duration_since_epoch() const noexcept -> Duration {
        return inner.duration_since(sys::pal::Instant {});
    }

    /// Returns the amount of time elapsed since this instant was created.
    auto elapsed() const noexcept -> Duration { return inner.elapsed(); }

    /// Returns the amount of time elapsed from another instant to this one.
    /// \param other The earlier instant.
    /// \return The duration between the two instants.
    auto duration_since(Instant other) const noexcept -> Duration {
        return inner.duration_since(other.inner);
    }

    /// Returns Some(instant) if the addition does not overflow, or None otherwise.
    /// \param dur The duration to add.
    auto checked_add(Duration dur) const noexcept -> Option<Instant> {
        return inner.checked_add_duration(dur).map([](sys::pal::Instant i) {
            return Instant { i };
        });
    }

    /// Returns Some(instant) if the subtraction does not underflow, or None otherwise.
    /// \param dur The duration to subtract.
    auto checked_sub(Duration dur) const noexcept -> Option<Instant> {
        return inner.checked_sub_duration(dur).map([](sys::pal::Instant i) {
            return Instant { i };
        });
    }

    friend auto operator==(Instant a, Instant b) noexcept -> bool { return a.inner == b.inner; }
    friend auto operator<=>(Instant a, Instant b) noexcept { return a.inner <=> b.inner; }

    friend auto operator+(Instant a, Duration b) noexcept -> Instant {
        return a.checked_add(b).unwrap();
    }

    friend auto operator-(Instant a, Duration b) noexcept -> Instant {
        return a.checked_sub(b).unwrap();
    }

    friend auto operator-(Instant a, Instant b) noexcept -> Duration { return a.duration_since(b); }
};

/// A measurement of the system clock, useful for talking to external entities like the filesystem or other processes.
export struct SystemTime {
    sys::pal::SystemTime inner;

    /// Returns the system time corresponding to "now".
    static auto now() noexcept -> SystemTime { return { sys::pal::SystemTime::now() }; }

    /// Returns the system time corresponding to 1970-01-01 00:00:00 UTC.
    static auto unix_epoch() noexcept -> SystemTime {
        return { sys::pal::SystemTime::unix_epoch() };
    }

    /// Creates a system time from a normalized Unix timestamp.
    static auto from_unix_time(i64 seconds, u32 nanoseconds) noexcept -> Option<SystemTime> {
        return sys::pal::SystemTime::from_unix_time(seconds, nanoseconds)
            .map([](sys::pal::SystemTime value) {
                return SystemTime { value };
            });
    }

    /// Returns the normalized Unix timestamp represented by this value.
    auto as_unix_time() const noexcept -> UnixTime {
        auto value = inner.as_unix_time();
        return { value.seconds, value.nanoseconds };
    }

    /// Returns the duration since an earlier SystemTime, or an Err if `other` is later.
    /// \param other The earlier system time.
    auto duration_since(SystemTime other) const noexcept -> Result<Duration, Duration> {
        return inner.sub_time(other.inner);
    }

    /// Returns the elapsed time since this SystemTime was created.
    auto elapsed() const noexcept -> Result<Duration, Duration> {
        return now().duration_since(*this);
    }

    /// Returns Some(time) if the addition does not overflow, or None otherwise.
    /// \param dur The duration to add.
    auto checked_add(Duration dur) const noexcept -> Option<SystemTime> {
        return inner.checked_add_duration(dur).map([](sys::pal::SystemTime s) {
            return SystemTime { s };
        });
    }

    /// Returns Some(time) if the subtraction does not underflow, or None otherwise.
    /// \param dur The duration to subtract.
    auto checked_sub(Duration dur) const noexcept -> Option<SystemTime> {
        return inner.checked_sub_duration(dur).map([](sys::pal::SystemTime s) {
            return SystemTime { s };
        });
    }

    friend auto operator==(SystemTime a, SystemTime b) noexcept -> bool {
        return a.inner == b.inner;
    }
    friend auto operator<=>(SystemTime a, SystemTime b) noexcept { return a.inner <=> b.inner; }

    friend auto operator+(SystemTime a, Duration b) noexcept -> SystemTime {
        return a.checked_add(b).unwrap();
    }

    friend auto operator-(SystemTime a, Duration b) noexcept -> SystemTime {
        return a.checked_sub(b).unwrap();
    }
};

inline auto OffsetDateTime::now_utc() noexcept -> OffsetDateTime {
    auto const timestamp = SystemTime::now().as_unix_time();
    return OffsetDateTime::from_unix_time(timestamp.seconds, timestamp.nanoseconds).unwrap();
}

/// `out` must hold 20 writable bytes for `YYYY-MM-DDTHH:MM:SSZ`, without a terminator.
export [[unsafe]]
inline auto format_rfc3339_utc_now(char out[20]) noexcept -> void {
#if RSTD_OS_UNKNOWN
    (void)out;
    rstd::panic { "system time is unsupported" };
#else
    auto secs = sys::libc::time(nullptr);
    auto tmv  = sys::libc::gmtime_utc(secs);

    auto w2 = [](char* p, int v) noexcept {
        [[unsafe]] {
            p[0] = char('0' + (v / 10) % 10);
            p[1] = char('0' + v % 10);
        }
    };
    int year = tmv.tm_year + 1900;
    [[unsafe]] {
        out[0] = char('0' + (year / 1000) % 10);
        out[1] = char('0' + (year / 100) % 10);
        out[2] = char('0' + (year / 10) % 10);
        out[3] = char('0' + year % 10);
        out[4] = '-';
        w2(out + 5, tmv.tm_mon + 1);
        out[7] = '-';
        w2(out + 8, tmv.tm_mday);
        out[10] = 'T';
        w2(out + 11, tmv.tm_hour);
        out[13] = ':';
        w2(out + 14, tmv.tm_min);
        out[16] = ':';
        w2(out + 17, tmv.tm_sec);
        out[19] = 'Z';
    }
#endif
}

} // namespace rstd::time

namespace rstd
{

template<>
struct Impl<convert::TryFrom<time::SystemTime>, time::OffsetDateTime> {
    using Error = time::ComponentRange;

    static auto try_from(time::SystemTime value) -> Result<time::OffsetDateTime, Error> {
        auto const timestamp = value.as_unix_time();
        return time::OffsetDateTime::from_unix_time(timestamp.seconds, timestamp.nanoseconds);
    }
};

} // namespace rstd
