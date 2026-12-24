module;
#include <rstd/macro.hpp>
export module rstd:sync.mutex;
import rstd.sys.sync.mutex;
export import rstd.core;

using sys_mutex_t = rstd::sys::sync::mutex::Mutex;

namespace rstd::sync
{

export class Condvar;
export template<typename T>
class Mutex;

export enum class TryLockError { WouldBlock };

/// An RAII guard returned by `Mutex::lock`, providing access to the protected data.
///
/// The mutex is released when this guard is dropped.
/// \tparam T The type of the data protected by the mutex.
export template<typename T>
class [[safety::owner, safety::borrowed, clang::annotate("safety::lock_guard")]] MutexGuard {
    sys_mutex_t* m_lock;
    T*           m_data;

    friend class Condvar;
    friend class Mutex<T>;
    struct AdoptLock {};
    MutexGuard(sys_mutex_t* lock, T* data, AdoptLock): m_lock(lock), m_data(data) {}

    auto raw_lock() noexcept -> sys_mutex_t& { return *m_lock; }

public:
    USE_TRAIT(MutexGuard)

    /// The lock and its protected data must both remain alive for the guard's lifetime.
    [[unsafe]]
    MutexGuard(sys_mutex_t* l, T* d) noexcept(noexcept(l->lock()))
        : m_lock(l), m_data(d) {
        m_lock->lock();
    }

    ~MutexGuard() {
        if (m_lock) m_lock->unlock();
    }

    MutexGuard(const MutexGuard&)            = delete;
    MutexGuard& operator=(const MutexGuard&) = delete;

    MutexGuard(MutexGuard&& other) noexcept: m_lock(other.m_lock), m_data(other.m_data) {
        other.m_lock = nullptr;
    }

    MutexGuard& operator=(MutexGuard&& other) noexcept {
        if (this != &other) {
            if (m_lock) m_lock->unlock();
            m_lock       = other.m_lock;
            m_data       = other.m_data;
            other.m_lock = nullptr;
        }
        return *this;
    }

    [[safety::lifetimes(return = this)]]
    auto deref() const noexcept [[clang::lifetimebound]] -> ref<T> {
        if (m_lock == nullptr) rstd::panic { "mutex guard was moved from" };
        [[unsafe]] { return ref<T>::from_raw_parts(m_data); }
    }

    [[safety::lifetimes(return = this), safety::not_invalidating]]
    auto deref_mut() noexcept [[clang::lifetimebound]] -> mut_ref<T> {
        if (m_lock == nullptr) rstd::panic { "mutex guard was moved from" };
        [[unsafe]] { return mut_ref<T>::from_raw_parts(m_data); }
    }
};

/// A mutual exclusion primitive useful for protecting shared data.
/// \tparam T The type of the data protected by this mutex.
export template<typename T>
class Mutex {
    mutable sys_mutex_t m_lock;
    mutable T           m_data;

public:
    /// Creates a new mutex wrapping the given data.
    template<typename... Args>
    explicit Mutex(Args&&... args) noexcept(noexcept(sys_mutex_t::make()) &&
                                            mtp::noex_init_v<T, Args&&...>)
        : m_lock(sys_mutex_t::make()), m_data(rstd::forward<Args>(args)...) {}

    Mutex(const Mutex&)                    = delete;
    auto operator=(const Mutex&) -> Mutex& = delete;
    Mutex(Mutex&&)                         = delete;
    auto operator=(Mutex&&) -> Mutex&      = delete;

    /// Acquires the mutex, blocking the current thread until it is able to do so.
    /// \return A MutexGuard providing mutable access to the protected data.
    [[clang::annotate("safety::borrow_storage", -1, "", "Ok.value")]]
    auto lock_mut() const noexcept(noexcept(mtp::declval<sys_mutex_t&>().lock()))
        [[clang::lifetimebound]] -> Result<MutexGuard<T>, empty> {
        [[unsafe]] { return Ok<MutexGuard<T>, empty>(MutexGuard<T>(&m_lock, &m_data)); }
    }

    /// Acquires the mutex (alias for lock_mut; no poisoning support yet).
    [[clang::annotate("safety::borrow_storage", -1, "", "Ok.value")]]
    auto lock() const noexcept(noexcept(mtp::declval<sys_mutex_t&>().lock()))
        [[clang::lifetimebound]] -> Result<MutexGuard<T>, empty> {
        return lock_mut();
    }

    [[clang::annotate("safety::borrow_storage", -1, "", "Ok.value")]]
    auto try_lock() const [[clang::lifetimebound]] -> Result<MutexGuard<T>, TryLockError> {
        if (! m_lock.try_lock()) return Err(TryLockError::WouldBlock);
        return Ok(MutexGuard<T>(&m_lock, &m_data, typename MutexGuard<T>::AdoptLock {}));
    }
};

} // namespace rstd::sync

namespace rstd
{

template<typename T>
struct Impl<ops::Deref, sync::MutexGuard<T>> : ImplBase<sync::MutexGuard<T>> {
    using Target = T;

    auto deref() const noexcept -> ref<Target> { return this->self().deref(); }
};

template<typename T>
struct Impl<ops::DerefMut, sync::MutexGuard<T>> : ImplBase<sync::MutexGuard<T>> {
    auto deref_mut() noexcept -> mut_ref<ops::deref_target_t<sync::MutexGuard<T>>> {
        return this->self().deref_mut();
    }
};

} // namespace rstd
