export module rstd.parse.cursor:consume;
export import :predicate;

using namespace rstd::prelude;

export namespace rstd::parse
{

/// Rewinds only the cursor and its position tracker unless committed.
template<typename T, typename Position>
class CursorAttempt {
    Cursor<T, Position>*       cursor_;
    CursorCheckpoint<Position> start_;

public:
    constexpr explicit CursorAttempt(Cursor<T, Position>& cursor [[clang::lifetimebound]]) noexcept
        : cursor_(&cursor), start_(cursor.checkpoint()) {}
    CursorAttempt(const CursorAttempt&)                    = delete;
    auto operator=(const CursorAttempt&) -> CursorAttempt& = delete;
    constexpr ~CursorAttempt() {
        if (cursor_) cursor_->rewind(start_);
    }

    constexpr void commit() noexcept { cursor_ = nullptr; }
};

template<typename T, typename Position>
[[nodiscard]]
constexpr auto attempt(Cursor<T, Position>& cursor [[clang::lifetimebound]]) noexcept
    -> CursorAttempt<T, Position> {
    return CursorAttempt<T, Position>(cursor);
}

template<typename T, typename Position>
    requires cmp::EqualityComparable<T>
constexpr auto starts_with(const Cursor<T, Position>& cursor,
                           slice<T>                   literal,
                           usize                      ahead = {}) noexcept -> bool {
    auto input = cursor.remaining_input();
    if (ahead > input.len() || literal.len() > input.len() - ahead) return false;
    return input.subslice(ahead, literal.len()) == literal;
}

template<typename Position>
constexpr auto
starts_with(const Cursor<u8, Position>& cursor, ref<str> text, usize ahead = {}) noexcept -> bool {
    return starts_with(cursor, text.as_bytes(), ahead);
}

template<typename T, typename Position, typename Predicate>
    requires PredicateFor<Predicate, T>
constexpr auto consume_if(Cursor<T, Position>& cursor, const Predicate& predicate) noexcept
    -> Option<Span> {
    auto start = cursor.checkpoint();
    auto value = cursor.peek();
    if (value.is_none() || ! predicate(value->get())) return None();
    (void)cursor.take();
    return Some(cursor.span_from(start));
}

template<typename T, typename Position, typename Predicate>
    requires PredicateFor<Predicate, T>
constexpr auto consume_while(Cursor<T, Position>& cursor, const Predicate& predicate) noexcept
    -> Span {
    auto start = cursor.checkpoint();
    while (true) {
        auto value = cursor.peek();
        if (value.is_none() || ! predicate(value->get())) break;
        (void)cursor.take();
    }
    return cursor.span_from(start);
}

template<typename T, typename Position, typename Predicate>
    requires PredicateFor<Predicate, T>
constexpr auto consume_while_one(Cursor<T, Position>& cursor, const Predicate& predicate) noexcept
    -> Option<Span> {
    auto span = consume_while(cursor, predicate);
    if (span.is_empty()) return None();
    return Some(span);
}

template<typename T, typename Position, typename Predicate>
    requires PredicateFor<Predicate, T>
constexpr auto consume_n(Cursor<T, Position>& cursor,
                         usize                count,
                         const Predicate&     predicate) noexcept -> Option<Span> {
    auto start = cursor.checkpoint();
    for (usize index {}; index < count; ++index) {
        auto value = cursor.take();
        if (value.is_none() || ! predicate(value->get())) {
            cursor.rewind(start);
            return None();
        }
    }
    return Some(cursor.span_from(start));
}

/// On mismatch, return the offset reached before rewinding this literal.
template<typename T, typename Position>
    requires cmp::EqualityComparable<T>
constexpr auto try_consume_literal(Cursor<T, Position>& cursor, slice<T> literal) noexcept
    -> Result<Span, usize> {
    usize index {};
    auto  matched = consume_n(cursor, literal.len(), [&](const T& actual) {
        return cmp::eq(actual, literal[index++]);
    });
    if (! matched) return Err(cursor.position() + index);
    return Ok(matched.unwrap_unchecked());
}

template<typename T, typename Position>
    requires cmp::EqualityComparable<T>
constexpr auto consume_literal(Cursor<T, Position>& cursor, slice<T> literal) noexcept
    -> Option<Span> {
    auto matched = try_consume_literal(cursor, literal);
    if (matched.is_err()) return None();
    return Some(matched.unwrap_unchecked());
}

template<typename Position>
constexpr auto consume_literal(Cursor<u8, Position>& cursor, ref<str> text) noexcept
    -> Option<Span> {
    return consume_literal(cursor, text.as_bytes());
}

/// Compares ASCII bytes directly to input units. Non-ASCII literals never match.
template<typename T, typename Position>
    requires(mtp::same_as<T, u8> || mtp::same_as<T, u16>)
constexpr auto consume_ascii_literal(Cursor<T, Position>& cursor, ref<str> text) noexcept
    -> Option<Span> {
    usize index {};
    return consume_n(cursor, text.len(), [&](T actual) {
        auto byte = text[index++];
        return byte <= u8(0x7f) && actual == rstd::as_cast<T>(byte);
    });
}

template<typename T, typename Position, typename Predicate>
    requires PredicateFor<Predicate, T>
constexpr auto consume_until(Cursor<T, Position>& cursor, const Predicate& predicate) noexcept
    -> Span {
    return consume_while(cursor, not_(predicate));
}

template<typename T, typename Position, typename Predicate>
    requires PredicateFor<Predicate, T>
constexpr auto skip_while(Cursor<T, Position>& cursor, const Predicate& predicate) noexcept
    -> usize {
    return consume_while(cursor, predicate).len();
}

} // namespace rstd::parse
