module;
#include <rstd/macro.hpp>
export module rstd.core:slice.iter;
export import :slice;
export import :iter.traits;
import :slice.ops;
import :panicking;

namespace rstd::slice_
{

template<typename T, bool Mutable>
class ChunkCursor {
public:
    using View = mtp::cond<Mutable, mut_ref<T[]>, slice<T>>;

private:
    View rest_;

    constexpr auto split(usize mid) const -> tuple<View, View> {
        if constexpr (Mutable) {
            return split_at_mut(rest_, mid);
        } else {
            // Keep the end pointer even for an empty exact remainder.
            return { rest_.subslice(usize(), mid), rest_.get(mid, len() - mid).unwrap() };
        }
    }

public:
    constexpr explicit ChunkCursor(View source = {}): rest_(source) {}
    constexpr ChunkCursor(const ChunkCursor&)
        requires(! Mutable)
    = default;
    constexpr auto operator=(const ChunkCursor&) -> ChunkCursor&
        requires(! Mutable)
    = default;
    constexpr ChunkCursor(ChunkCursor&& other) noexcept
        requires Mutable
        : rest_(other.take()) {}
    constexpr auto operator=(ChunkCursor&& other) noexcept -> ChunkCursor&
        requires Mutable
    {
        rest_ = other.take();
        return *this;
    }

    constexpr auto read() const -> slice<T> { return rest_.deref(); }
    constexpr auto len() const -> usize { return rest_.len(); }
    constexpr auto take() -> View { return rstd::exchange(rest_, {}); }

    constexpr auto take_front(usize count) -> View {
        auto [head, tail] = split(count);
        rest_             = tail;
        return head;
    }

    constexpr auto take_back(usize count) -> View {
        auto [head, tail] = split(len() - count);
        rest_             = head;
        return tail;
    }
};

} // namespace rstd::slice_

export namespace rstd::slice_
{

template<typename T, bool Exact, bool Mutable>
class SliceChunks : public DefaultInClass<SliceChunks<T, Exact, Mutable>, iter::Iterator> {
    using Cursor = ChunkCursor<T, Mutable>;
    Cursor                      chunks_;
    usize                       width_;
    RSTD_ATTR_NO_UNIQUE_ADDRESS mtp::cond<Exact, Cursor, empty> remainder_ {};

public:
    using Item                                = typename Cursor::View;
    static constexpr bool PROVEN_DOUBLE_ENDED = true;
    static constexpr bool PROVEN_EXACT_SIZE   = true;
    static constexpr bool PROVEN_FUSED        = true;

    constexpr SliceChunks(Item source [[clang::lifetimebound]], usize width)
        : chunks_(source), width_(width) {
        if (width == usize()) rstd::panic("chunks called with width 0");
        if constexpr (Exact) remainder_ = Cursor(chunks_.take_back(source.len() % width));
    }

    constexpr auto len() const -> usize {
        auto left = chunks_.len();
        if constexpr (Exact) return left / width_;
        return left / width_ + usize(left % width_ != usize());
    }
    constexpr auto size_hint() const -> iter::SizeHint { return { len(), Some(len()) }; }
    constexpr auto next() -> Option<Item> {
        if (chunks_.len() == usize()) return None();
        return Some(chunks_.take_front(cmp::min(chunks_.len(), width_)));
    }
    constexpr auto next_back() -> Option<Item> {
        if (chunks_.len() == usize()) return None();
        if constexpr (Exact) return Some(chunks_.take_back(width_));
        auto width = chunks_.len() % width_;
        return Some(chunks_.take_back(width == usize() ? width_ : width));
    }
    constexpr auto remainder() const -> slice<T>
        requires Exact && (! Mutable)
    {
        return remainder_.read();
    }
    /// Consumes the iterator and returns the elements outside its full chunks.
    constexpr auto into_remainder() && -> mut_ref<T[]>
        requires Exact && Mutable
    {
        chunks_.take();
        return remainder_.take();
    }
};

template<typename T>
class Windows : public DefaultInClass<Windows<T>, iter::Iterator> {
    slice<T> source_;
    usize    width_;
    usize    front_;
    usize    back_;

public:
    using Item                                = slice<T>;
    static constexpr bool PROVEN_DOUBLE_ENDED = true;
    static constexpr bool PROVEN_EXACT_SIZE   = true;
    static constexpr bool PROVEN_FUSED        = true;

    constexpr Windows(slice<T> source [[clang::lifetimebound]], usize width)
        : source_(source), width_(width), front_(), back_() {
        if (width == usize()) rstd::panic("windows called with width 0");
        if (width <= source.len()) back_ = source.len() - width + usize(1);
    }
    constexpr auto len() const -> usize { return back_ - front_; }
    constexpr auto size_hint() const -> iter::SizeHint { return { len(), Some(len()) }; }
    constexpr auto next() -> Option<Item> {
        if (front_ == back_) return None();
        return Some(source_.subslice(front_++, width_));
    }
    constexpr auto next_back() -> Option<Item> {
        if (front_ == back_) return None();
        return Some(source_.subslice(--back_, width_));
    }
};

template<typename T, typename P, bool Mutable>
class ChunkBy : public DefaultInClass<ChunkBy<T, P, Mutable>, iter::Iterator> {
    ChunkCursor<T, Mutable> chunks_;
    P                       predicate_;

public:
    using Item                                = typename ChunkCursor<T, Mutable>::View;
    static constexpr bool PROVEN_DOUBLE_ENDED = true;
    static constexpr bool PROVEN_FUSED        = true;

    constexpr ChunkBy(Item source [[clang::lifetimebound]], P predicate)
        : chunks_(source), predicate_(rstd::move(predicate)) {}
    constexpr auto size_hint() const -> iter::SizeHint {
        return { usize(chunks_.len() != usize()), Some(chunks_.len()) };
    }
    constexpr auto next() -> Option<Item> {
        auto source = chunks_.read();
        if (source.is_empty()) return None();
        auto end = usize(1);
        while (end < source.len() && predicate_(source[end - usize(1)], source[end])) ++end;
        return Some(chunks_.take_front(end));
    }
    constexpr auto next_back() -> Option<Item> {
        auto source = chunks_.read();
        if (source.is_empty()) return None();
        auto start = source.len() - usize(1);
        while (start > usize() && predicate_(source[start - usize(1)], source[start])) --start;
        return Some(chunks_.take_back(source.len() - start));
    }
};

template<typename T, typename P>
ChunkBy(slice<T>, P) -> ChunkBy<T, P>;

template<typename T>
constexpr auto chunks(slice<T> source [[clang::lifetimebound]], usize width) -> Chunks<T> {
    return Chunks<T>(source, width);
}
template<typename T>
constexpr auto chunks_exact(slice<T> source [[clang::lifetimebound]], usize width)
    -> ChunksExact<T> {
    return ChunksExact<T>(source, width);
}
template<typename T>
constexpr auto windows(slice<T> source [[clang::lifetimebound]], usize width) -> Windows<T> {
    return Windows<T>(source, width);
}
template<typename T, typename P>
constexpr auto chunk_by(slice<T> source [[clang::lifetimebound]], P predicate) -> ChunkBy<T, P> {
    return ChunkBy<T, P>(source, rstd::move(predicate));
}

} // namespace rstd::slice_

namespace rstd
{

template<typename Self, typename T, bool Mutable>
constexpr auto ref_base<Self, T, Mutable>::windows(usize width) const
    -> slice_::Windows<element_type>
    requires mtp::DSTArray<T>
{
    return slice_::windows(self().deref(), width);
}

template<typename Self, typename T, bool Mutable>
constexpr auto ref_base<Self, T, Mutable>::chunks(usize width) const -> slice_::Chunks<element_type>
    requires mtp::DSTArray<T>
{
    return slice_::chunks(self().deref(), width);
}

template<typename Self, typename T, bool Mutable>
constexpr auto ref_base<Self, T, Mutable>::chunks_mut(usize width)
    -> slice_::ChunksMut<element_type>
    requires Mutable && mtp::DSTArray<T>
{
    return { self(), width };
}

template<typename Self, typename T, bool Mutable>
constexpr auto ref_base<Self, T, Mutable>::chunks_exact(usize width) const
    -> slice_::ChunksExact<element_type>
    requires mtp::DSTArray<T>
{
    return slice_::chunks_exact(self().deref(), width);
}

template<typename Self, typename T, bool Mutable>
constexpr auto ref_base<Self, T, Mutable>::chunks_exact_mut(usize width)
    -> slice_::ChunksExactMut<element_type>
    requires Mutable && mtp::DSTArray<T>
{
    return { self(), width };
}

template<typename Self, typename T, bool Mutable>
template<typename P>
constexpr auto ref_base<Self, T, Mutable>::chunk_by(P predicate) const
    -> slice_::ChunkBy<element_type, P>
    requires mtp::DSTArray<T>
{
    return { self().deref(), rstd::move(predicate) };
}

template<typename Self, typename T, bool Mutable>
template<typename P>
constexpr auto ref_base<Self, T, Mutable>::chunk_by_mut(P predicate)
    -> slice_::ChunkByMut<element_type, P>
    requires Mutable && mtp::DSTArray<T>
{
    return { self(), rstd::move(predicate) };
}

} // namespace rstd
