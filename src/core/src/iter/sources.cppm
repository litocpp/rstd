export module rstd.core:iter.sources;
import :num.types;
export import :iter.traits;
export import :ptr;

namespace rstd::iter
{

template<typename I, bool Reverse>
struct SliceDriver;
template<typename I>
struct SliceTraversal;

/// Iterator over `&T` of a contiguous range, yielding `ref<T>`.
export template<class T>
struct SliceIter : DefaultInClass<SliceIter<T>, Iterator> {
    using Item                                = ref<T>;
    using raw_pointer                         = typename ptr<T>::value_type*;
    static constexpr bool PROVEN_DOUBLE_ENDED = true;
    static constexpr bool PROVEN_EXACT_SIZE   = true;
    static constexpr bool PROVEN_FUSED        = true;
    static constexpr bool PROVEN_TRUSTED_LEN  = true;

private:
    template<typename, bool>
    friend struct SliceDriver;
    template<typename>
    friend struct SliceTraversal;

    ptr<T> cur;
    ptr<T> fin;

public:
    /// The pointers must bound one initialized range that remains live for the iterator.
    [[unsafe]]
    constexpr SliceIter(raw_pointer begin [[clang::lifetimebound]],
                        raw_pointer end [[clang::lifetimebound]])
        : cur(ptr<T>::from_raw_parts(begin)), fin(ptr<T>::from_raw_parts(end)) {}

    /// The pointers must bound one initialized range that remains live for the iterator.
    [[unsafe]]
    constexpr SliceIter(ptr<T> begin [[clang::lifetimebound]], ptr<T> end [[clang::lifetimebound]])
        : cur(begin), fin(end) {}

    /// Borrows the remaining elements without advancing the iterator.
    constexpr auto as_slice() const noexcept [[clang::lifetimebound]] -> slice<T> {
        if (cur == fin) return {};
        [[unsafe]] { return slice<T>::from_raw_parts(cur.as_raw_ptr(), len()); }
    }

    constexpr auto next() -> Option<Item> {
        if (cur == fin) return rstd::None();
        auto p = cur;
        [[unsafe]] {
            ++cur;
            return rstd::Some(p.as_ref());
        }
    }

    constexpr auto next_back() -> Option<Item> {
        if (cur == fin) return rstd::None();
        [[unsafe]] {
            --fin;
            return rstd::Some(fin.as_ref());
        }
    }

    constexpr auto size_hint() const -> SizeHint {
        auto n = len();
        return { n, rstd::Some(n) };
    }

    constexpr auto len() const -> usize {
        [[unsafe]] { return usize(static_cast<rstd::size_t>(cur.distance_to(fin))); }
    }
};

/// Iterator over `&mut T` of a contiguous range, yielding `mut_ref<T>`.
export template<class T>
struct SliceIterMut : DefaultInClass<SliceIterMut<T>, Iterator> {
    using Item                                = mut_ref<T>;
    using raw_pointer                         = typename mut_ptr<T>::value_type*;
    static constexpr bool PROVEN_DOUBLE_ENDED = true;
    static constexpr bool PROVEN_EXACT_SIZE   = true;
    static constexpr bool PROVEN_FUSED        = true;
    static constexpr bool PROVEN_TRUSTED_LEN  = true;

private:
    template<typename, bool>
    friend struct SliceDriver;
    template<typename>
    friend struct SliceTraversal;

    mut_ptr<T> cur;
    mut_ptr<T> fin;

public:
    /// The pointers must bound a live initialized range exclusively borrowed by the iterator.
    [[unsafe]]
    constexpr SliceIterMut(raw_pointer begin [[clang::lifetimebound]],
                           raw_pointer end [[clang::lifetimebound]])
        : cur(mut_ptr<T>::from_raw_parts(begin)), fin(mut_ptr<T>::from_raw_parts(end)) {}

    /// The pointers must bound a live initialized range exclusively borrowed by the iterator.
    [[unsafe]]
    constexpr SliceIterMut(mut_ptr<T> begin [[clang::lifetimebound]],
                           mut_ptr<T> end [[clang::lifetimebound]])
        : cur(begin), fin(end) {}

    /// Borrows the remaining elements without advancing the iterator.
    constexpr auto as_slice() const noexcept [[clang::lifetimebound]] -> slice<T> {
        if (cur == fin) return {};
        [[unsafe]] { return slice<T>::from_raw_parts(cur.as_raw_ptr(), len()); }
    }

    constexpr auto next() -> Option<Item> {
        if (cur == fin) return rstd::None();
        auto p = cur;
        [[unsafe]] {
            ++cur;
            return rstd::Some(p.as_mut_ref());
        }
    }

    constexpr auto next_back() -> Option<Item> {
        if (cur == fin) return rstd::None();
        [[unsafe]] {
            --fin;
            return rstd::Some(fin.as_mut_ref());
        }
    }

    constexpr auto size_hint() const -> SizeHint {
        auto n = len();
        return { n, rstd::Some(n) };
    }

    constexpr auto len() const -> usize {
        [[unsafe]] { return usize(static_cast<rstd::size_t>(cur.distance_to(fin))); }
    }
};

template<typename I, bool Reverse>
struct SliceDriver {
    static constexpr auto take(I& iterator) -> typename I::Item {
        auto position = iterator.cur;
        [[unsafe]] {
            if constexpr (Reverse) {
                --iterator.fin;
                position = iterator.fin;
            } else {
                ++iterator.cur;
            }
            if constexpr (requires { position.as_mut_ref(); })
                return position.as_mut_ref();
            else
                return position.as_ref();
        }
    }

    template<typename B, typename F>
    static constexpr auto fold(I& iterator, B init, F& function) -> B {
        if (iterator.cur == iterator.fin) return init;
        auto remaining = iterator.len();
        while (remaining != usize()) {
            init = function(rstd::move(init), take(iterator));
            --remaining;
        }
        return init;
    }

    template<typename B, typename F>
    static constexpr auto try_fold(I& iterator, B init, F& function) {
        using R = decltype(function(rstd::move(init), take(iterator)));
        static_assert(try_::TrySource<R> && mtp::same_as<try_::output_t<R>, B>);
        if (iterator.cur == iterator.fin) return try_::from_output<R>(rstd::move(init));
        auto remaining = iterator.len();
        while (remaining != usize()) {
            auto result = function(rstd::move(init), take(iterator));
            if (! try_::is_success(result)) return result;
            init = try_::finish(try_::take_output(rstd::move(result)));
            --remaining;
        }
        return try_::from_output<R>(rstd::move(init));
    }
};

template<typename T>
struct IteratorDriver<SliceIter<T>> : SliceDriver<SliceIter<T>, false> {};
template<typename T>
struct ReverseIteratorDriver<SliceIter<T>> : SliceDriver<SliceIter<T>, true> {};
template<typename T>
struct IteratorDriver<SliceIterMut<T>> : SliceDriver<SliceIterMut<T>, false> {};
template<typename T>
struct ReverseIteratorDriver<SliceIterMut<T>> : SliceDriver<SliceIterMut<T>, true> {};

template<typename I>
struct SliceTraversal {
    static constexpr auto advance(I& iterator, usize n)
        -> Result<empty, num::nonzero::NonZero<usize>> {
        auto length = iterator.len();
        if (n > length) {
            iterator.cur = iterator.fin;
            return Err(num::nonzero::NonZero<usize>::make_unchecked(n - length));
        }
        if (n != usize()) {
            [[unsafe]] { iterator.cur = iterator.cur.add(n); }
        }
        return Ok(empty {});
    }
    static constexpr auto count(I& iterator) -> usize {
        auto length  = iterator.len();
        iterator.cur = iterator.fin;
        return length;
    }
    static constexpr auto last(I& iterator) -> Option<typename I::Item> {
        auto item    = iterator.next_back();
        iterator.cur = iterator.fin;
        return item;
    }
};

template<typename T>
struct IteratorTraversal<SliceIter<T>> : SliceTraversal<SliceIter<T>> {};
template<typename T>
struct IteratorTraversal<SliceIterMut<T>> : SliceTraversal<SliceIterMut<T>> {};

/// Iterator that yields nothing.
export template<class T>
struct Empty : DefaultInClass<Empty<T>, Iterator> {
    using Item                                = checked_item_t<T>;
    static constexpr bool PROVEN_DOUBLE_ENDED = true;
    static constexpr bool PROVEN_EXACT_SIZE   = true;
    static constexpr bool PROVEN_FUSED        = true;
    static constexpr bool PROVEN_TRUSTED_LEN  = true;
    constexpr Empty()                         = default;
    constexpr auto next() -> Option<Item> { return rstd::None(); }
    constexpr auto next_back() -> Option<Item> { return rstd::None(); }
    constexpr auto size_hint() const -> SizeHint { return { usize(), rstd::Some(usize()) }; }
    constexpr auto len() const -> usize { return usize(); }
};

/// Iterator that yields a single value exactly once.
export template<class T>
struct Once : DefaultInClass<Once<T>, Iterator> {
    using Item                                = checked_item_t<T>;
    static constexpr bool PROVEN_DOUBLE_ENDED = true;
    static constexpr bool PROVEN_EXACT_SIZE   = true;
    static constexpr bool PROVEN_FUSED        = true;
    static constexpr bool PROVEN_TRUSTED_LEN  = true;
    Option<T>             val;
    explicit constexpr Once(T v): val(rstd::Some(rstd::move(v))) {}
    constexpr auto next() -> Option<Item> { return val.take(); }
    constexpr auto next_back() -> Option<Item> { return val.take(); }
    constexpr auto size_hint() const -> SizeHint {
        usize n = val.is_some() ? usize(1) : usize();
        return { n, rstd::Some(n) };
    }
    constexpr auto len() const -> usize { return val.is_some() ? usize(1) : usize(); }
};

/// Iterator that calls a closure once, when its item is requested.
export template<class F>
struct OnceWith : DefaultInClass<OnceWith<F>, Iterator> {
    using Item                                = checked_item_t<decltype(mtp::declval<F&&>()())>;
    static constexpr bool PROVEN_DOUBLE_ENDED = true;
    static constexpr bool PROVEN_EXACT_SIZE   = true;
    static constexpr bool PROVEN_FUSED        = true;
    static constexpr bool PROVEN_TRUSTED_LEN  = true;

    Option<F> function;

    explicit constexpr OnceWith(F f): function(rstd::Some(rstd::move(f))) {}

    constexpr auto next() -> Option<Item> {
        auto f = function.take();
        if (f.is_none()) return rstd::None();
        decltype(auto) value = rstd::move(*f)();
        return rstd::Some<Item>(rstd::forward<Item>(value));
    }

    constexpr auto next_back() -> Option<Item> { return next(); }

    constexpr auto size_hint() const -> SizeHint {
        auto length = function.is_some() ? usize(1) : usize();
        return { length, rstd::Some(length) };
    }

    constexpr auto len() const -> usize { return function.is_some() ? usize(1) : usize(); }
};

/// Iterator that endlessly repeats a value (clones each time).
export template<class T>
struct Repeat : DefaultInClass<Repeat<T>, Iterator> {
    using Item                                = checked_item_t<T>;
    static constexpr bool PROVEN_DOUBLE_ENDED = true;
    static constexpr bool PROVEN_FUSED        = true;
    static constexpr bool PROVEN_TRUSTED_LEN  = true;
    T                     val;
    explicit constexpr Repeat(T v): val(rstd::move(v)) {}
    constexpr auto next() -> Option<Item> { return rstd::Some(as<clone::Clone>(val).clone()); }
    constexpr auto next_back() -> Option<Item> { return next(); }
    constexpr auto size_hint() const -> SizeHint { return { usize::MAX, rstd::None() }; }
};

/// Iterator that calls a closure for every requested item.
export template<class F>
struct RepeatWith : DefaultInClass<RepeatWith<F>, Iterator> {
    using Item                               = checked_item_t<decltype(mtp::declval<F&>()())>;
    static constexpr bool PROVEN_FUSED       = true;
    static constexpr bool PROVEN_TRUSTED_LEN = true;

    F function;

    explicit constexpr RepeatWith(F f): function(rstd::move(f)) {}

    constexpr auto next() -> Option<Item> {
        decltype(auto) value = function();
        return rstd::Some<Item>(rstd::forward<Item>(value));
    }

    constexpr auto size_hint() const -> SizeHint { return { usize::MAX, rstd::None() }; }
};

/// Iterator that calls a closure returning `Option<T>` until it yields `None`.
export template<class F>
struct FromFn : DefaultInClass<FromFn<F>, Iterator> {
    using Item = checked_item_t<typename decltype(mtp::declval<F&>()())::value_type>;
    F f;
    explicit constexpr FromFn(F fn): f(rstd::move(fn)) {}
    constexpr auto next() -> Option<Item> { return f(); }
};

/// Iterator produced by repeatedly applying `succ` to the previous element.
export template<class T, class F>
struct Successors : DefaultInClass<Successors<T, F>, Iterator> {
    using Item                         = checked_item_t<T>;
    static constexpr bool PROVEN_FUSED = true;
    Option<T>             next_val;
    F                     succ;
    constexpr Successors(Option<T> first, F f): next_val(rstd::move(first)), succ(rstd::move(f)) {}
    constexpr auto next() -> Option<Item> {
        auto cur = next_val.take();
        if (cur.is_some()) next_val = succ(*cur);
        return cur;
    }
};

export template<class T>
constexpr auto empty() -> Empty<T> {
    return Empty<T>();
}

export template<class T>
constexpr auto once(T v) -> Once<T> {
    return Once<T>(rstd::move(v));
}

export template<class F>
constexpr auto once_with(F f) -> OnceWith<F> {
    return OnceWith<F>(rstd::move(f));
}

export template<class T>
    requires Impled<T, clone::Clone>
constexpr auto repeat(T v) -> Repeat<T> {
    return Repeat<T>(rstd::move(v));
}

export template<class F>
constexpr auto repeat_with(F f) -> RepeatWith<F> {
    return RepeatWith<F>(rstd::move(f));
}

export template<class F>
constexpr auto from_fn(F f) -> FromFn<F> {
    return FromFn<F>(rstd::move(f));
}

export template<class T, class F>
constexpr auto successors(Option<T> first, F f) -> Successors<T, F> {
    return Successors<T, F>(rstd::move(first), rstd::move(f));
}

/// Iterator over `&T` of a `slice<T>`.
export template<class T>
constexpr auto from_slice(slice<T> s [[clang::lifetimebound]]) -> SliceIter<T> {
    auto pointer = ptr<T>::from_raw_parts(s.as_raw_ptr());
    [[unsafe]] { return { pointer, pointer.add(s.len()) }; }
}

/// Iterator over `&mut T` of a mutable slice.
export template<class T>
constexpr auto from_slice_mut(mut_ref<T[]> s [[clang::lifetimebound]]) -> SliceIterMut<T> {
    auto pointer = mut_ptr<T>::from_raw_parts(s.as_raw_ptr());
    [[unsafe]] { return { pointer, pointer.add(s.len()) }; }
}

/// Iterator over `&T` of a C array.
export template<class T, rstd::size_t N>
constexpr auto from_array(const T (&arr [[clang::lifetimebound]])[N]) -> SliceIter<T> {
    auto pointer = ptr<T>::from_raw_parts(arr);
    [[unsafe]] { return { pointer, pointer.add(usize(N)) }; }
}

/// Iterator over `&mut T` of a C array.
export template<class T, rstd::size_t N>
constexpr auto from_array_mut(T (&arr [[clang::lifetimebound]])[N]) -> SliceIterMut<T> {
    auto pointer = mut_ptr<T>::from_raw_parts(arr);
    [[unsafe]] { return { pointer, pointer.add(usize(N)) }; }
}

} // namespace rstd::iter

namespace rstd
{

template<typename Self, typename T, bool Mutable>
constexpr auto ref_base<Self, T, Mutable>::iter() const -> iter::SliceIter<element_type>
    requires mtp::DSTArray<T>
{
    return iter::from_slice(self().deref());
}

template<typename Self, typename T, bool Mutable>
constexpr auto ref_base<Self, T, Mutable>::iter_mut() -> iter::SliceIterMut<element_type>
    requires Mutable && mtp::DSTArray<T>
{
    return iter::from_slice_mut(self());
}

template<typename T>
struct Impl<iter::IntoIterator, ref<T[]>> : ImplBase<ref<T[]>> {
    using IntoIter = iter::SliceIter<T>;

    constexpr auto into_iter() -> IntoIter { return iter::from_slice(this->self()); }
};

template<typename T>
struct Impl<iter::IntoIterator, mut_ref<T[]>> : ImplBase<mut_ref<T[]>> {
    using IntoIter = iter::SliceIterMut<T>;

    constexpr auto into_iter() -> IntoIter { return iter::from_slice_mut(this->self()); }
};

} // namespace rstd
