module;
#include <rstd/macro.hpp>

export module rstd.alloc:small_vec;
export import :alloc;
export import :collections.error;

using namespace rstd::prelude;
using rstd::alloc::Allocator;
using rstd::alloc::Layout;

export namespace alloc::vec
{

/// A contiguous vector that allocates only when its inline capacity is exceeded.
template<typename T, rstd::size_t N, typename A = ::alloc::Global>
class [[safety::owner]]
SmallVec {
    using TryReserveError = ::alloc::collections::TryReserveError;
    using Inline          = array<rstd::mem::MaybeUninit<T>, N>;
    using Slot            = typename mut_ptr<T>::storage_type;

    struct Heap {
        mut_ptr<byte> data;
        usize         capacity;
    };
    union Storage {
        Inline in;
        Heap   heap;

        constexpr Storage() noexcept: in {} {}
    };

    Storage                       storage_;
    usize                         len_ {};
    bool                          spilled_ {};
    RSTD_ATTR_NO_UNIQUE_ADDRESS A allocator_;

    explicit constexpr SmallVec(A allocator) noexcept(rstd::mtp::noex_move_v<A>)
        : allocator_(rstd::move(allocator)) {}

    static auto slot(mut_ptr<byte> data, usize index) noexcept -> mut_ptr<T> {
        [[unsafe]] { return data.add(index * usize(sizeof(Slot))).template cast<T>(); }
    }
    auto bytes() noexcept -> mut_ptr<byte> {
        return spilled_ ? storage_.heap.data : storage_.in.as_mut_ptr().template cast<byte>();
    }
    auto bytes() const noexcept -> const byte* {
        return spilled_ ? storage_.heap.data.as_byte_ptr() : storage_.in.as_ptr().as_byte_ptr();
    }
    static void drop_elements(mut_ptr<byte> data, usize len, usize start = {}) noexcept {
        if constexpr (! rstd::mtp::triv_drop<T>) {
            while (len > start) {
                --len;
                [[unsafe]] { rstd::ptr_::destroy(slot(data, len)); }
            }
        }
    }

    void drop_storage() noexcept {
        clear();
        if (spilled_) {
            auto layout = Layout::array<T>(storage_.heap.capacity).unwrap_unchecked();
            [[unsafe]] {
                as<Allocator>(allocator_).deallocate(storage_.heap.data.as_raw_ptr(), layout);
            }
        }
    }
    void set_inline() noexcept {
        [[unsafe]] { rstd::construct_at(rstd::addressof(storage_.in)); }
        spilled_ = false;
    }
    void set_heap(Heap heap) noexcept {
        [[unsafe]] { rstd::construct_at(rstd::addressof(storage_.heap), heap); }
        spilled_ = true;
    }
    void append_unchecked(T&& value) noexcept(rstd::mtp::noex_move_v<T>) {
        [[unsafe]] { rstd::ptr_::construct(slot(bytes(), len_), rstd::move(value)); }
        ++len_;
    }
    auto source_offset(slice<T> source) const noexcept -> Option<usize> {
        if (is_empty()) return None();
        auto address = reinterpret_cast<rstd::uintptr_t>(source.as_raw_ptr());
        auto base    = reinterpret_cast<rstd::uintptr_t>(bytes());
        if (address < base) return None();
        auto delta = address - base;
        if (delta % sizeof(Slot) != 0) return None();
        auto offset = usize(delta / sizeof(Slot));
        if (offset > len_ || source.len() > len_ - offset) return None();
        return Some(offset);
    }
    static constexpr bool transfer_nothrow =
        rstd::mtp::triv_copyable<T> || rstd::mtp::noex_move_v<T>;
    void take_elements(SmallVec& source) noexcept(transfer_nothrow) {
        if (source.spilled_) {
            set_heap(source.storage_.heap);
            len_        = source.len_;
            source.len_ = usize();
            source.set_inline();
        } else if (source.len_ != usize()) {
            if constexpr (rstd::mtp::triv_copyable<T>) {
                [[unsafe]] {
                    rstd::ptr_::copy_nonoverlapping(slot(source.bytes(), usize()).as_ptr(),
                                                    slot(bytes(), usize()),
                                                    source.len_);
                }
                len_ = source.len_;
            } else {
                for (usize i; i < source.len_; ++i)
                    append_unchecked(rstd::move(slot(source.bytes(), i).get()));
            }
            source.clear();
        }
    }

    auto try_grow(usize new_capacity) -> Result<empty, TryReserveError> {
        auto layout = Layout::array<T>(new_capacity);
        if (layout.is_none()) return Err(TryReserveError::CapacityOverflow);

        if constexpr (rstd::mtp::triv_copyable<T>) {
            if (spilled_) {
                auto old_layout = Layout::array<T>(storage_.heap.capacity).unwrap_unchecked();
                [[unsafe]] {
                    auto result = as<Allocator>(allocator_)
                                      .grow(storage_.heap.data.as_raw_ptr(), old_layout, *layout);
                    if (result.is_err()) return Err(TryReserveError::AllocError);
                    storage_.heap = Heap { result->template as_mut_ptr<byte>(), new_capacity };
                }
                return Ok(empty {});
            }
        }

        auto allocation = as<Allocator>(allocator_).allocate(*layout);
        if (allocation.is_err()) return Err(TryReserveError::AllocError);
        auto destination = allocation->template as_mut_ptr<byte>();
        auto old_len     = len_;
        // A throwing element move must not leak the new allocation or its initialized prefix.
        struct Guard {
            const A&      allocator;
            Layout        layout;
            mut_ptr<byte> data;
            usize         len;
            bool          armed = true;

            ~Guard() {
                if (! armed) return;
                SmallVec::drop_elements(data, len);
                [[unsafe]] { as<Allocator>(allocator).deallocate(data.as_raw_ptr(), layout); }
            }
        } guard { allocator_, *layout, destination, usize() };

        if (old_len != usize()) {
            if constexpr (rstd::mtp::triv_copyable<T>) {
                [[unsafe]] {
                    rstd::ptr_::copy_nonoverlapping(
                        slot(bytes(), usize()).as_ptr(), slot(destination, usize()), old_len);
                }
            } else {
                auto source = bytes();
                for (; guard.len < old_len; ++guard.len) {
                    [[unsafe]] {
                        auto original = slot(source, guard.len);
                        rstd::ptr_::construct(slot(destination, guard.len),
                                              rstd::move(original.get()));
                    }
                }
            }
        }
        drop_storage();
        set_heap(Heap { destination, new_capacity });
        len_        = old_len;
        guard.armed = false;
        return Ok(empty {});
    }

public:
    using value_type = T;

    constexpr SmallVec() noexcept(rstd::mtp::noex_init_v<A> && rstd::mtp::noex_move_v<A>)
        : SmallVec(A {}) {}
    SmallVec(const SmallVec&)                    = delete;
    auto operator=(const SmallVec&) -> SmallVec& = delete;

    SmallVec(SmallVec&& source) noexcept(rstd::mtp::noex_move_v<A> && transfer_nothrow)
        : SmallVec(rstd::move(source.allocator_)) {
        take_elements(source);
    }
    auto operator=(SmallVec&& source) noexcept(rstd::mtp::noex_assign_move_v<A> && transfer_nothrow)
        -> SmallVec& {
        if (this == rstd::addressof(source)) return *this;
        drop_storage();
        set_inline();
        allocator_ = rstd::move(source.allocator_);
        take_elements(source);
        return *this;
    }
    ~SmallVec() { drop_storage(); }

    static constexpr auto make() noexcept(noexcept(SmallVec())) -> SmallVec { return {}; }
    static constexpr auto make_in(A allocator) noexcept(rstd::mtp::noex_move_v<A>) -> SmallVec {
        return SmallVec(rstd::move(allocator));
    }

    static auto try_with_capacity_in(usize capacity, A allocator)
        -> Result<SmallVec, TryReserveError> {
        auto result = make_in(rstd::move(allocator));
        if (capacity > usize(N)) {
            auto reserved = result.try_grow(capacity);
            if (reserved.is_err()) return Err(reserved.unwrap_err_unchecked());
        }
        return Ok(rstd::move(result));
    }
    static auto try_with_capacity(usize capacity) -> Result<SmallVec, TryReserveError> {
        return try_with_capacity_in(capacity, A {});
    }
    static auto with_capacity_in(usize capacity, A allocator) -> SmallVec {
        auto result = make_in(rstd::move(allocator));
        if (capacity > usize(N) && result.try_grow(capacity).is_err())
            rstd::panic { "SmallVec allocation failed" };
        return result;
    }
    static auto with_capacity(usize capacity) -> SmallVec {
        return with_capacity_in(capacity, A {});
    }

    static auto from_slice_in(slice<T> values, A allocator) -> SmallVec
        requires Impled<T, Clone>
    {
        auto result = with_capacity_in(values.len(), rstd::move(allocator));
        result.extend_from_slice(values);
        return result;
    }
    static auto from_slice(slice<T> values) -> SmallVec
        requires Impled<T, Clone>
    {
        return from_slice_in(values, A {});
    }

    constexpr auto len() const noexcept -> usize { return len_; }
    constexpr auto is_empty() const noexcept -> bool { return len_ == usize(); }
    constexpr auto capacity() const noexcept -> usize {
        return spilled_ ? storage_.heap.capacity : usize(N);
    }
    constexpr auto spilled() const noexcept -> bool { return spilled_; }
    constexpr auto allocator() const noexcept [[clang::lifetimebound]] -> const A& {
        return allocator_;
    }

    auto try_reserve(usize additional) -> Result<empty, TryReserveError> {
        auto required = len_.checked_add(additional);
        if (required.is_none()) return Err(TryReserveError::CapacityOverflow);
        auto current = capacity();
        if (*required <= current) return Ok(empty {});
        auto grown = current.saturating_mul(usize(2));
        return try_grow(grown > *required ? grown : *required);
    }
    void reserve(usize additional) {
        if (try_reserve(additional).is_err()) rstd::panic { "SmallVec allocation failed" };
    }
    void push(T value) {
        if (len_ == capacity()) [[unlikely]]
            reserve(usize(1));
        append_unchecked(rstd::move(value));
    }
    [[clang::annotate("safety::borrow_transfer", -1, "Element", "Some.value")]]
    auto pop() -> Option<T> {
        if (is_empty()) return None();
        auto last = slot(bytes(), len_ - usize(1));
        [[unsafe]] {
            T value = rstd::ptr_::move_out(last);
            --len_;
            rstd::ptr_::destroy(last);
            return Some(rstd::move(value));
        }
    }

    auto try_extend_from_slice(slice<T> source) -> Result<empty, TryReserveError>
        requires Impled<T, Clone>
    {
        if (source.is_empty()) return Ok(empty {});
        auto count    = source.len();
        auto offset   = source_offset(source);
        auto reserved = try_reserve(count);
        if (reserved.is_err()) return reserved;
        if (offset) source = as_slice().subslice(*offset, count);
        if constexpr (Impled<T, Copy>) {
            [[unsafe]] {
                rstd::ptr_::copy_nonoverlapping(
                    ptr<T>::from_raw_parts(source.as_raw_ptr()), slot(bytes(), len_), count);
            }
            len_ += count;
        } else {
            for (const auto& value : source) append_unchecked(as<Clone>(value).clone());
        }
        return Ok(empty {});
    }
    void extend_from_slice(slice<T> source)
        requires Impled<T, Clone>
    {
        if (try_extend_from_slice(source).is_err()) rstd::panic { "SmallVec allocation failed" };
    }

    void truncate(usize length) noexcept {
        if (length >= len_) return;
        drop_elements(bytes(), len_, length);
        len_ = length;
    }
    void clear() noexcept { truncate(usize()); }

    auto as_slice() const noexcept [[clang::lifetimebound]] -> slice<T> {
        if (is_empty()) return {};
        [[unsafe]] {
            return slice<T>::from_raw_parts(reinterpret_cast<const Slot*>(bytes()), len_);
        }
    }
    auto as_mut_slice() noexcept [[clang::lifetimebound]] -> mut_ptr<T[]> {
        if (is_empty()) return {};
        return mut_ptr<T[]>::from_raw_parts(slot(bytes(), usize()).as_raw_ptr(), len_);
    }
    auto begin() noexcept [[clang::lifetimebound]] {
        [[unsafe]] { return as_mut_slice().as_mut_ref().begin(); }
    }
    auto end() noexcept [[clang::lifetimebound]] {
        [[unsafe]] { return as_mut_slice().as_mut_ref().end(); }
    }
    auto begin() const noexcept [[clang::lifetimebound]] { return as_slice().begin(); }
    auto end() const noexcept [[clang::lifetimebound]] { return as_slice().end(); }

    [[safety::not_invalidating]]
    decltype(auto) operator[](usize index) [[clang::lifetimebound]] {
        if (index >= len_) [[unlikely]]
            rstd::panic { "SmallVec index out of bounds" };
        return slot(bytes(), index).get();
    }
    decltype(auto) operator[](usize index) const [[clang::lifetimebound]] {
        return as_slice()[index];
    }
};

} // namespace alloc::vec
