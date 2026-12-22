export module rstd.parse.cursor:source;
export import rstd.core;

using namespace rstd::prelude;

export namespace rstd::parse
{

/// A half-open range measured in input elements, without any encoding conversion.
template<typename Unit>
struct UnitSpan {
    usize begin {};
    usize end {};

    constexpr auto is_empty() const noexcept -> bool { return begin == end; }
    constexpr auto len() const noexcept -> usize { return end - begin; }
    constexpr auto operator==(const UnitSpan&) const noexcept -> bool = default;

    constexpr auto untyped() const noexcept -> UnitSpan<void> { return { begin, end }; }

    template<typename T>
    constexpr auto in_units() const noexcept -> UnitSpan<T>
        requires mtp::same_as<Unit, void>
    {
        return { begin, end };
    }
};

using Span      = UnitSpan<void>;
using ByteSpan  = UnitSpan<u8>;
using Utf16Span = UnitSpan<u16>;

struct SourcePosition {
    usize line { 1 };
    usize column { 1 };

    constexpr auto operator==(const SourcePosition&) const noexcept -> bool = default;
};

template<typename T>
struct InputTextState {};

template<>
struct InputTextState<u8> {
    bool validated {};
};

template<typename T>
class Input {
    slice<T> values_;
    [[no_unique_address]]
    InputTextState<T> text_;

public:
    constexpr explicit Input(slice<T> values) noexcept: values_(values) {}

    constexpr auto values() const noexcept [[clang::lifetimebound]] -> slice<T> { return values_; }
    constexpr auto len() const noexcept -> usize { return values_.len(); }
    constexpr auto is_empty() const noexcept -> bool { return values_.is_empty(); }

    static constexpr auto from_text(ref<str> text) noexcept -> Input
        requires mtp::same_as<T, u8>
    {
        auto result            = Input(text.as_bytes());
        result.text_.validated = true;
        return result;
    }

    template<typename Unit = void>
    constexpr auto text(UnitSpan<Unit> span) const noexcept [[clang::lifetimebound]]
    -> Result<ref<str>, str_::Utf8Error>
        requires(mtp::same_as<T, u8> && (mtp::same_as<Unit, void> || mtp::same_as<Unit, u8>))
    {
        if (span.begin > span.end || span.end > len()) rstd::panic("invalid parse span");
        auto bytes = values_.subslice(span.begin, span.len());
        if (text_.validated) {
            auto text     = str_::from_utf8_unchecked(values_);
            auto selected = text.get(span.begin, span.end);
            if (selected.is_some()) return Ok(*selected);
            // Even an empty byte range may split a code point.
            if (span.is_empty()) return Err(str_::Utf8Error(usize(), None()));
        }
        return str_::from_utf8(bytes);
    }
};

using TextInput = Input<u8>;

constexpr auto text_input(ref<str> input) noexcept -> TextInput {
    return TextInput::from_text(input);
}

struct UntrackedPosition {
    template<typename T>
    constexpr void advance(slice<T>) noexcept {}
};

class LinePosition {
    usize line_ { 1 };
    usize line_start_ {};
    bool  carriage_return_ {};

public:
    constexpr auto position(usize offset) const noexcept -> SourcePosition {
        return { line_, offset - line_start_ + usize(1) };
    }
    template<typename T>
    constexpr void advance(slice<T> bytes, usize start) noexcept
        requires(mtp::same_as<T, u8> || mtp::same_as<T, u16>)
    {
        for (usize index {}; index < bytes.len(); ++index) {
            auto value  = bytes[index];
            auto offset = start + index;
            if (value == T('\r')) {
                ++line_;
                line_start_      = offset + usize(1);
                carriage_return_ = true;
            } else if (value == T('\n')) {
                if (! carriage_return_ || line_start_ != offset) ++line_;
                line_start_      = offset + usize(1);
                carriage_return_ = false;
            }
        }
    }
};

template<typename Position>
class CursorCheckpoint {
    const void* owner_ {};
    usize       position_ {};
    [[no_unique_address]]
    Position tracking_;

    constexpr CursorCheckpoint(const void* owner, usize position, Position tracking) noexcept
        : owner_(owner), position_(position), tracking_(tracking) {}

    template<typename, typename>
    friend class Cursor;
};

using Checkpoint = CursorCheckpoint<UntrackedPosition>;

template<typename T, typename Position = UntrackedPosition>
class Cursor {
    Input<T> input_;
    usize    position_ {};
    usize    furthest_ {};
    [[no_unique_address]]
    Position tracking_;

public:
    using checkpoint_type = CursorCheckpoint<Position>;
    constexpr explicit Cursor(Input<T> input) noexcept: input_(input), tracking_() {}
    Cursor(const Cursor&)                    = delete;
    Cursor(Cursor&&)                         = delete;
    auto operator=(const Cursor&) -> Cursor& = delete;
    auto operator=(Cursor&&) -> Cursor&      = delete;

    constexpr auto input() const noexcept [[clang::lifetimebound]] -> slice<T> {
        return input_.values();
    }
    constexpr auto position() const noexcept -> usize { return position_; }
    constexpr auto furthest_position() const noexcept -> usize {
        return position_ > furthest_ ? position_ : furthest_;
    }
    constexpr auto len() const noexcept -> usize { return input_.len(); }
    constexpr auto remaining() const noexcept -> usize { return len() - position_; }
    constexpr auto is_eof() const noexcept -> bool { return position_ == input_.values().len(); }

    constexpr auto remaining_input() const noexcept [[clang::lifetimebound]] -> slice<T> {
        return input_.values().subslice(position_, remaining());
    }

    constexpr auto checkpoint() const noexcept -> checkpoint_type {
        return checkpoint_type(this, position_, tracking_);
    }

    constexpr void rewind(checkpoint_type checkpoint) noexcept {
        if (checkpoint.owner_ != this || checkpoint.position_ > input_.values().len()) {
            rstd::panic("parse checkpoint belongs to another cursor");
        }
        furthest_ = furthest_position();
        position_ = checkpoint.position_;
        tracking_ = checkpoint.tracking_;
    }

    constexpr auto span_from(checkpoint_type checkpoint) const noexcept -> Span {
        if (checkpoint.owner_ != this || checkpoint.position_ > position_) {
            rstd::panic("invalid parse checkpoint span");
        }
        return Span { .begin = checkpoint.position_, .end = position_ };
    }

    constexpr auto unit_span_from(checkpoint_type checkpoint) const noexcept -> UnitSpan<T> {
        return span_from(checkpoint).template in_units<T>();
    }

    template<typename Unit = void>
        requires(mtp::same_as<Unit, void> || mtp::same_as<T, Unit>)
    constexpr auto view(UnitSpan<Unit> span) const noexcept [[clang::lifetimebound]] -> slice<T> {
        if (span.begin > span.end || span.end > len()) rstd::panic("invalid parse span");
        return input_.values().subslice(span.begin, span.len());
    }

    constexpr auto consumed(checkpoint_type checkpoint) const noexcept [[clang::lifetimebound]]
    -> slice<T> {
        return view(span_from(checkpoint));
    }

    constexpr auto peek(usize ahead = usize()) const noexcept -> Option<ref<T>> {
        if (ahead >= remaining()) return None();
        return input_.values().get(position_ + ahead);
    }

    constexpr auto take() noexcept -> Option<ref<T>> {
        auto value = peek();
        if (value.is_some()) {
            (void)advance(usize(1));
        }
        return value;
    }

    constexpr auto advance(usize count) noexcept -> bool {
        if (count > remaining()) return false;
        if (count == usize()) return true;
        if constexpr (! mtp::same_as<Position, UntrackedPosition>) {
            tracking_.advance(input_.values().subslice(position_, count), position_);
        }
        position_ += count;
        return true;
    }

    // The consumed bytes must contain neither CR nor LF; bounds remain checked.
    constexpr auto advance_single_line_unchecked(usize count) noexcept -> bool
        requires(mtp::same_as<T, u8> && mtp::same_as<Position, LinePosition>)
    {
        if (count > remaining()) return false;
        position_ += count;
        return true;
    }

    constexpr auto source_position(usize offset) const noexcept -> SourcePosition
        requires(mtp::same_as<T, u8> || mtp::same_as<T, u16>)
    {
        if (offset > input_.values().len()) rstd::panic("parse source offset is out of bounds");
        if constexpr (mtp::same_as<Position, LinePosition>) {
            auto result = LinePosition {};
            result.advance(view(Span { usize(), offset }), usize());
            return result.position(offset);
        } else {
            // Preserve LF-only diagnostics for existing untracked text parsers.
            auto result = SourcePosition {};
            for (usize index {}; index < offset; ++index) {
                if (input_.values()[index] == T('\n')) {
                    ++result.line;
                    result.column = usize(1);
                } else {
                    ++result.column;
                }
            }
            return result;
        }
    }

    constexpr auto source_position() const noexcept -> SourcePosition
        requires(mtp::same_as<T, u8> || mtp::same_as<T, u16>)
    {
        if constexpr (mtp::same_as<Position, LinePosition>)
            return tracking_.position(position_);
        else
            return source_position(position_);
    }

    template<typename Unit = void>
    constexpr auto text(UnitSpan<Unit> span) const noexcept [[clang::lifetimebound]]
    -> Result<ref<str>, str_::Utf8Error>
        requires(mtp::same_as<T, u8> && (mtp::same_as<Unit, void> || mtp::same_as<Unit, u8>))
    {
        return input_.text(span);
    }

    constexpr auto consumed_text(checkpoint_type checkpoint) const noexcept [[clang::lifetimebound]]
    -> Result<ref<str>, str_::Utf8Error>
        requires mtp::same_as<T, u8>
    {
        return text(span_from(checkpoint));
    }

    constexpr auto remaining_text() const noexcept [[clang::lifetimebound]]
    -> Result<ref<str>, str_::Utf8Error>
        requires mtp::same_as<T, u8>
    {
        return text(Span { position_, len() });
    }
};

using TextCursor       = Cursor<u8>;
using PositionedCursor = Cursor<u8, LinePosition>;

} // namespace rstd::parse
