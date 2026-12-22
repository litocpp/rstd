export module rstd.alloc:collections.vec_deque;
export import :vec;

using namespace rstd::prelude;
using ::alloc::vec::Vec;
using rstd::slice_::RangeIndex;

export namespace alloc::collections
{

template<typename T, typename A = ::alloc::Global>
class [[safety::owner]] VecDeque {
    Vec<T, A> front_;
    Vec<T, A> back_;

    template<typename SliceIter>
    class [[safety::borrowed]] RangeIter
        : public rstd::iter::Iterator::Members<RangeIter<SliceIter>> {
        SliceIter front_;
        SliceIter back_;

    public:
        using Item                                = typename SliceIter::Item;
        static constexpr bool PROVEN_DOUBLE_ENDED = true;
        static constexpr bool PROVEN_EXACT_SIZE   = true;
        static constexpr bool PROVEN_FUSED        = true;
        static constexpr bool PROVEN_TRUSTED_LEN  = true;

        constexpr RangeIter(SliceIter front, SliceIter back)
            : front_(rstd::move(front)), back_(rstd::move(back)) {}

        constexpr auto next() -> Option<Item> {
            if (auto item = front_.next_back(); item.is_some()) return item;
            return back_.next();
        }

        constexpr auto next_back() -> Option<Item> {
            if (auto item = back_.next_back(); item.is_some()) return item;
            return front_.next();
        }

        constexpr auto len() const -> usize { return front_.len() + back_.len(); }

        constexpr auto size_hint() const -> rstd::iter::SizeHint {
            auto remaining = len();
            return { remaining, Some(remaining) };
        }
    };

    struct StorageRanges {
        Range<usize> front;
        Range<usize> back;
    };

    template<RangeIndex Index>
    auto storage_ranges(Index indices) const -> StorageRanges {
        auto front_len = front_.len();
        auto bounds    = rstd::slice_::try_range(indices, front_len + back_.len());
        if (bounds.is_none()) [[unlikely]]
            rstd::panic { "VecDeque range out of bounds" };

        auto start = bounds->start;
        auto end   = bounds->fin;
        // Logical positions in the front stack run opposite to its storage order.
        return {
            rstd::iter::range(front_len - end.min(front_len), front_len - start.min(front_len)),
            rstd::iter::range(start.saturating_sub(front_len), end.saturating_sub(front_len))
        };
    }

public:
    VecDeque() = default;

    explicit VecDeque(A allocator)
        requires rstd::Impled<A, rstd::alloc::AllocatorClone>
        : front_(rstd::alloc::clone_allocator(allocator)), back_(rstd::move(allocator)) {}

    auto len() const -> usize { return front_.len() + back_.len(); }
    auto is_empty() const -> bool { return front_.is_empty() && back_.is_empty(); }

    /// Borrows a logical range in deque order. Panics if the range is out of bounds.
    template<RangeIndex Index = Range<usize>>
    auto range(Index indices) const& [[clang::lifetimebound]]
    -> RangeIter<rstd::iter::SliceIter<T>> {
        auto ranges = storage_ranges(indices);
        [[unsafe]] {
            return { rstd::iter::from_slice(front_.get_unchecked(ranges.front)),
                     rstd::iter::from_slice(back_.get_unchecked(ranges.back)) };
        }
    }

    /// Borrows a logical range mutably. Panics if the range is out of bounds.
    template<RangeIndex Index = Range<usize>>
    [[safety::not_invalidating]]
    auto range_mut(Index indices) & [[clang::lifetimebound]]
    -> RangeIter<rstd::iter::SliceIterMut<T>> {
        auto ranges = storage_ranges(indices);
        [[unsafe]] {
            return { rstd::iter::from_slice_mut(front_.get_unchecked_mut(ranges.front)),
                     rstd::iter::from_slice_mut(back_.get_unchecked_mut(ranges.back)) };
        }
    }

    void push_back(T value) { back_.push(rstd::move(value)); }
    auto pop_front() -> Option<T> {
        if (front_.is_empty()) {
            while (auto item = back_.pop()) front_.push(rstd::move(*item));
        }
        return front_.pop();
    }
    void clear() {
        front_.clear();
        back_.clear();
    }
};

} // namespace alloc::collections
