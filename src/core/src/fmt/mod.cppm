module;
#include <string_view>

export module rstd.core:fmt;
import :num.types;
export import :trait;
export import rstd.basic;
import :ops.deref;

export namespace rstd::str_
{
struct Str;
} // namespace rstd::str_

template<typename T>
struct FmtId {
    using type = T;
};

template<rstd::size_t N>
struct ArgumentsStorage;

namespace rstd::fmt

{

// Forward declaration of the formatter used during format output.
export struct Formatter;

// Forward declarations consumed by the `Arguments::make` factory below.
// `FormatString` is forward-declared; its definition lives further
// down once the consteval check helpers are in scope.
export template<typename... Args>
struct FormatString;
export template<typename... Args>
using format_string = FormatString<typename FmtId<Args>::type...>;

/// Text alignment options for formatted output.
export enum class Align : rstd::uint32_t { None = 0, Left = 1, Right = 2, Center = 3 };

/// Formatting trait selected by the placeholder's type specifier.
export enum class Presentation : rstd::uint8_t {
    Display,
    Debug,
    LowerExp,
    UpperExp,
    LowerHex,
    UpperHex,
    Octal
};

/// Options that control how values are formatted (fill, align, width, precision, flags).
///
/// Compact bit layout used by rstd's runtime parser:
///   [20: 0]  fill character (Unicode scalar, default U+0020 ' ')
///   [22:21]  alignment  0=none 1=left 2=right 3=center
///   [23]     sign_plus   (+)
///   [24]     sign_minus  (-)
///   [25]     alternate   (#)
///   [26]     zero_pad    (0)
///   [27,30,31] presentation discriminator (?, e, E, x, X, o)
///   [28]     has_width
///   [29]     has_precision
export struct FormattingOptions {
    rstd::uint32_t flags     = static_cast<rstd::uint32_t>(' ');
    rstd::uint16_t width     = 0;
    rstd::uint16_t precision = 0;

    static constexpr rstd::uint32_t FILL_MASK         = 0x1F'FFFFu;
    static constexpr rstd::uint32_t ALIGN_SHIFT       = 21u;
    static constexpr rstd::uint32_t ALIGN_MASK        = 0b11u << 21u;
    static constexpr rstd::uint32_t SIGN_PLUS         = 1u << 23u;
    static constexpr rstd::uint32_t SIGN_MINUS        = 1u << 24u;
    static constexpr rstd::uint32_t ALTERNATE         = 1u << 25u;
    static constexpr rstd::uint32_t ZERO_PAD          = 1u << 26u;
    static constexpr rstd::uint32_t DEBUG             = 1u << 27u;
    static constexpr rstd::uint32_t HAS_WIDTH         = 1u << 28u;
    static constexpr rstd::uint32_t HAS_PREC          = 1u << 29u;
    static constexpr rstd::uint32_t LOWER_EXP         = 1u << 30u;
    static constexpr rstd::uint32_t UPPER_EXP         = 1u << 31u;
    static constexpr rstd::uint32_t LOWER_HEX         = DEBUG | LOWER_EXP;
    static constexpr rstd::uint32_t UPPER_HEX         = DEBUG | UPPER_EXP;
    static constexpr rstd::uint32_t OCTAL             = LOWER_EXP | UPPER_EXP;
    static constexpr rstd::uint32_t PRESENTATION_MASK = DEBUG | LOWER_EXP | UPPER_EXP;

    constexpr auto fill() const noexcept -> char { return char(flags & FILL_MASK); }
    constexpr auto align() const noexcept -> Align { return Align((flags >> ALIGN_SHIFT) & 0b11u); }
    constexpr auto sign_plus() const noexcept -> bool { return bool(flags & SIGN_PLUS); }
    constexpr auto sign_minus() const noexcept -> bool { return bool(flags & SIGN_MINUS); }
    constexpr auto alternate() const noexcept -> bool { return bool(flags & ALTERNATE); }
    constexpr auto zero_pad() const noexcept -> bool { return bool(flags & ZERO_PAD); }
    constexpr auto is_debug() const noexcept -> bool {
        return presentation() == Presentation::Debug;
    }
    constexpr auto presentation() const noexcept -> Presentation {
        switch (flags & PRESENTATION_MASK) {
        case DEBUG: return Presentation::Debug;
        case LOWER_EXP: return Presentation::LowerExp;
        case UPPER_EXP: return Presentation::UpperExp;
        case LOWER_HEX: return Presentation::LowerHex;
        case UPPER_HEX: return Presentation::UpperHex;
        case OCTAL: return Presentation::Octal;
        default: return Presentation::Display;
        }
    }
    constexpr auto has_width() const noexcept -> bool { return bool(flags & HAS_WIDTH); }
    constexpr auto has_prec() const noexcept -> bool { return bool(flags & HAS_PREC); }

    constexpr auto set_fill(char c) noexcept -> FormattingOptions& {
        flags = (flags & ~FILL_MASK) | static_cast<rstd::uint8_t>(c);
        return *this;
    }
    constexpr auto set_align(Align a) noexcept -> FormattingOptions& {
        flags = (flags & ~ALIGN_MASK) | (static_cast<rstd::uint32_t>(a) << ALIGN_SHIFT);
        return *this;
    }
    constexpr auto set_width(rstd::uint16_t w) noexcept -> FormattingOptions& {
        width = w;
        flags |= HAS_WIDTH;
        return *this;
    }
    constexpr auto set_precision(rstd::uint16_t p) noexcept -> FormattingOptions& {
        precision = p;
        flags |= HAS_PREC;
        return *this;
    }
    constexpr auto set_flag(rstd::uint32_t f) noexcept -> FormattingOptions& {
        flags |= f;
        return *this;
    }
    constexpr auto set_presentation(Presentation value) noexcept -> FormattingOptions& {
        flags &= ~PRESENTATION_MASK;
        switch (value) {
        case Presentation::Display: break;
        case Presentation::Debug: flags |= DEBUG; break;
        case Presentation::LowerExp: flags |= LOWER_EXP; break;
        case Presentation::UpperExp: flags |= UPPER_EXP; break;
        case Presentation::LowerHex: flags |= LOWER_HEX; break;
        case Presentation::UpperHex: flags |= UPPER_HEX; break;
        case Presentation::Octal: flags |= OCTAL; break;
        }
        return *this;
    }
};

/// Trait for user-facing output formatting, invoked via `{}`.
///
/// Implementors provide `fmt(Formatter&)` to write a human-readable representation.
/// The Formatter's options() provides access to format specifiers (width, fill, align, etc.).
export struct Display {
    using Trait                  = Display;
    static constexpr bool direct = false;

    template<typename Self, typename = void>
    struct Api {
        using Trait = Display;
        auto fmt(Formatter& f) const -> bool;
    };

    template<typename T>
    using Funcs = TraitFuncs<&T::fmt>;
};

/// Trait for programmer-facing debug output, invoked via `{:?}` or pretty-printed via `{:#?}`.
///
/// Implementors provide `fmt(Formatter&)` to write a debug representation.
/// Dispatched automatically by Argument when the format spec contains '?'.
export struct Debug {
    using Trait                  = Debug;
    static constexpr bool direct = false;

    template<typename Self, typename = void>
    struct Api {
        using Trait = Debug;
        auto fmt(Formatter& f) const -> bool;
    };

    template<typename T>
    using Funcs = TraitFuncs<&T::fmt>;
};

/// Scientific notation with a lower-case `e`, invoked via `{:e}`.
export struct LowerExp {
    using Trait                  = LowerExp;
    static constexpr bool direct = false;

    template<typename Self, typename = void>
    struct Api {
        using Trait = LowerExp;
        auto fmt(Formatter& f) const -> bool;
    };

    template<typename T>
    using Funcs = TraitFuncs<&T::fmt>;
};

/// Scientific notation with an upper-case `E`, invoked via `{:E}`.
export struct UpperExp {
    using Trait                  = UpperExp;
    static constexpr bool direct = false;

    template<typename Self, typename = void>
    struct Api {
        using Trait = UpperExp;
        auto fmt(Formatter& f) const -> bool;
    };

    template<typename T>
    using Funcs = TraitFuncs<&T::fmt>;
};

/// Lower-case hexadecimal formatting, invoked via `{:x}`.
export struct LowerHex {
    using Trait                  = LowerHex;
    static constexpr bool direct = false;

    template<typename Self, typename = void>
    struct Api {
        using Trait = LowerHex;
        auto fmt(Formatter& f) const -> bool;
    };

    template<typename T>
    using Funcs = TraitFuncs<&T::fmt>;
};

/// Upper-case hexadecimal formatting, invoked via `{:X}`.
export struct UpperHex {
    using Trait                  = UpperHex;
    static constexpr bool direct = false;

    template<typename Self, typename = void>
    struct Api {
        using Trait = UpperHex;
        auto fmt(Formatter& f) const -> bool;
    };

    template<typename T>
    using Funcs = TraitFuncs<&T::fmt>;
};

/// Octal formatting, invoked via `{:o}`.
export struct Octal {
    using Trait                  = Octal;
    static constexpr bool direct = false;

    template<typename Self, typename = void>
    struct Api {
        using Trait = Octal;
        auto fmt(Formatter& f) const -> bool;
    };

    template<typename T>
    using Funcs = TraitFuncs<&T::fmt>;
};

/// Trait for a UTF-8 text sink used by the formatting machinery.
export struct Write {
    using Trait                  = Write;
    static constexpr bool direct = false;

    template<typename Self, typename = void>
    struct Api {
        using Trait = Write;
        auto write_str(ref<str_::Str> const& value) -> bool;
    };

    template<typename T>
    using Funcs = TraitFuncs<&T::write_str>;
};

/// The core formatting engine that drives output through a type-erased Write sink.
///
/// Holds a reference to the output writer and the current FormattingOptions.
/// Passed to Display::fmt and Debug::fmt to produce formatted output.
export struct Formatter {
private:
    void* _writer;
    auto (*_write_func)(void*, ref<str_::Str> const&) -> bool;
    auto (*_raw_write_func)(void*, const rstd::uint8_t*, rstd::size_t) -> bool;
    FormattingOptions _options {};

public:
    template<typename W>
        requires Impled<W, Write>
    constexpr Formatter(W& writer) noexcept
        : _writer(rstd::addressof(writer)),
          _write_func([](void* w, ref<str_::Str> const& value) {
              [[unsafe]] { return as<Write>(*static_cast<W*>(w)).write_str(value); }
          }),
          _raw_write_func(nullptr) {}

    // Raw construction from type-erased writer (used by panic infrastructure).
    Formatter(void* writer, bool (*write_func)(void*, const rstd::uint8_t*, rstd::size_t)) noexcept
        : _writer(writer), _write_func(nullptr), _raw_write_func(write_func) {}

    auto write_str(ref<str_::Str> const& value) -> bool;
    auto write_raw(const rstd::uint8_t* p, rstd::size_t len) -> bool;
    auto write_raw(const rstd::byte* p, rstd::size_t len) -> bool;
    auto write_raw(const char* p, rstd::size_t len) -> bool;
    auto write_fmt(struct Arguments args) -> bool;
    auto pad(ref<str_::Str> value) -> bool;

    // Read-only access to current format options (valid inside Display::fmt / Debug::fmt).
    auto options() const noexcept -> FormattingOptions const& { return _options; }
    auto fill() const noexcept -> char { return _options.fill(); }
    auto align() const noexcept -> Align { return _options.align(); }
    auto sign_plus() const noexcept -> bool { return _options.sign_plus(); }
    auto sign_minus() const noexcept -> bool { return _options.sign_minus(); }
    auto alternate() const noexcept -> bool { return _options.alternate(); }
    auto zero_pad() const noexcept -> bool { return _options.zero_pad(); }
    auto is_debug() const noexcept -> bool { return _options.is_debug(); }
    auto has_width() const noexcept -> bool { return _options.has_width(); }
    auto has_prec() const noexcept -> bool { return _options.has_prec(); }
    auto width() const noexcept -> rstd::uint16_t { return _options.width; }
    auto precision() const noexcept -> rstd::uint16_t { return _options.precision; }

    auto pad_numeric(const rstd::uint8_t* sign,
                     rstd::size_t         sign_len,
                     const rstd::uint8_t* significand,
                     rstd::size_t         significand_len,
                     rstd::size_t         zero_count,
                     const rstd::uint8_t* exponent,
                     rstd::size_t         exponent_len) -> bool;

    // write_fmt is the only one allowed to mutate _options.
    friend auto Formatter_set_options(Formatter& f, FormattingOptions opts) noexcept
        -> FormattingOptions {
        auto saved = f._options;
        f._options = opts;
        return saved;
    }
    friend auto Formatter_restore_options(Formatter& f, FormattingOptions opts) noexcept -> void {
        f._options = opts;
    }
};

/// A type-erased formatting argument dispatched by the selected presentation.
///
/// Created via `Argument::make(val)` and used internally by the format machinery.
export struct Argument {
private:
    const void* _ptr;
    auto (*_fmt_func)(const void*, Formatter&) -> bool;

public:
    // Construct from any type that implements a formatting trait.
    // Dispatches through the formatting trait selected by the placeholder.
    template<typename T>
        requires(Impled<T, Display> || Impled<T, Debug> || Impled<T, LowerExp> ||
                 Impled<T, UpperExp> || Impled<T, LowerHex> || Impled<T, UpperHex> ||
                 Impled<T, Octal>)
    static auto make(const T& val) noexcept -> Argument {
        return { rstd::addressof(val), [](const void* p, Formatter& f) -> bool {
                    const T& self = [p]() -> const T& {
                        [[unsafe]] { return *static_cast<const T*>(p); }
                    }();
                    switch (f.options().presentation()) {
                    case Presentation::Debug:
                        if constexpr (Impled<T, Debug>) {
                            return as<Debug>(self).fmt(f);
                        } else {
                            return false;
                        }
                    case Presentation::LowerExp:
                        if constexpr (Impled<T, LowerExp>) {
                            return as<LowerExp>(self).fmt(f);
                        } else {
                            return false;
                        }
                    case Presentation::UpperExp:
                        if constexpr (Impled<T, UpperExp>) {
                            return as<UpperExp>(self).fmt(f);
                        } else {
                            return false;
                        }
                    case Presentation::LowerHex:
                        if constexpr (Impled<T, LowerHex>) {
                            return as<LowerHex>(self).fmt(f);
                        } else {
                            return false;
                        }
                    case Presentation::UpperHex:
                        if constexpr (Impled<T, UpperHex>) {
                            return as<UpperHex>(self).fmt(f);
                        } else {
                            return false;
                        }
                    case Presentation::Octal:
                        if constexpr (Impled<T, Octal>) {
                            return as<Octal>(self).fmt(f);
                        } else {
                            return false;
                        }
                    case Presentation::Display:
                        if constexpr (Impled<T, Display>) {
                            return as<Display>(self).fmt(f);
                        } else {
                            return false;
                        }
                    }
                } };
    }

    // Legacy alias kept for backward compatibility.
    template<typename T>
        requires Impled<T, Display>
    static auto display(const T& val) noexcept -> Argument {
        return make(val);
    }

    auto fmt(Formatter& f) const -> bool {
        [[unsafe]] { return _fmt_func(_ptr, f); }
    }

private:
    constexpr Argument(const void* p, auto (*func)(const void*, Formatter&)->bool) noexcept
        : _ptr(p), _fmt_func(func) {}
};

/// A pre-compiled set of format arguments: a format string plus its type-erased Argument array.
export struct Arguments {
    const char*     fmt_ptr;
    rstd::size_t    fmt_len;
    const Argument* args_ptr;
    rstd::size_t    args_len;

    auto fmt(Formatter& f) const -> bool { return f.write_fmt(*this); }

    /// Build an `Arguments` view from a format string + variadic
    /// display-able args. Returns a small storage holder that owns the
    /// type-erased `Argument` array and converts implicitly to
    /// `Arguments`. Caller must keep the holder alive while the view
    /// is in use (same lifetime rule as `std::make_format_args`).
    template<typename... Args>
    static constexpr auto make(format_string<Args...> fmt_str, Args&&... args) noexcept
        -> ::ArgumentsStorage<sizeof...(Args)>;
};

} // namespace rstd::fmt

using namespace rstd::prelude;
using namespace rstd::fmt;

/// Storage holder for `Arguments::make`: owns the `Argument` array and
/// the format-string view; converts implicitly to a non-owning
/// `Arguments`. The N==0 branch sizes the array to 1 to keep the
/// trivial-copy POD valid for zero-arg formats.
template<rstd::size_t N>
struct ArgumentsStorage {
    Argument     storage[N == 0 ? 1 : N];
    const char*  fmt_ptr;
    rstd::size_t fmt_len;

    constexpr operator Arguments() const noexcept { return { fmt_ptr, fmt_len, storage, N }; }
};

namespace rstd::fmt
{

template<typename... Args>
constexpr auto Arguments::make(format_string<Args...> fmt_str, Args&&... args) noexcept
    -> ::ArgumentsStorage<sizeof...(Args)> {
    return {
        { Argument::make(args)... },
        fmt_str.data(),
        fmt_str.size(),
    };
}

/// Checks whether a type implements a formatting trait.
/// \tparam Tp The type to check.
export template<typename Tp, typename CharT = char>
concept formattable =
    Impled<Tp, Display> || Impled<Tp, Debug> || Impled<Tp, LowerExp> || Impled<Tp, UpperExp> ||
    Impled<Tp, LowerHex> || Impled<Tp, UpperHex> || Impled<Tp, Octal>;

// ── Compile-time format string validation ─────────────────────────────────
// These sentinel functions are non-constexpr on purpose: calling them inside
// a consteval context causes a hard compile error.
} // namespace rstd::fmt

[[noreturn]]
inline void fmt_unmatched_left_brace() {
    rstd::unreachable();
}
[[noreturn]]
inline void fmt_unmatched_right_brace() {
    rstd::unreachable();
}
[[noreturn]]
inline void fmt_too_few_args() {
    rstd::unreachable();
}

[[noreturn]]
inline void fmt_invalid_argument() {
    rstd::unreachable();
}

struct FormatArgument {
    rstd::size_t spec;
    rstd::size_t index;
    bool         automatic;
    bool         valid;
};

constexpr auto parse_format_argument(std::string_view field,
                                     rstd::size_t     automatic,
                                     rstd::size_t     count) -> FormatArgument {
    rstd::size_t position = 0;
    rstd::size_t index    = 0;
    while (position < field.size() && field[position] >= '0' && field[position] <= '9') {
        auto digit = static_cast<rstd::size_t>(field[position] - '0');
        if (index > count / 10 || (index == count / 10 && digit > count % 10))
            return { field.size(), 0, false, false };
        index = index * 10 + digit;
        ++position;
    }
    bool implicit = position == 0;
    if (implicit) index = automatic;
    if (position != field.size()) {
        if (field[position] != ':') return { field.size(), 0, implicit, false };
        ++position;
    }
    return { position, index, implicit, index < count };
}

consteval void check_format_string(std::string_view text, rstd::size_t n_args) {
    const auto   n         = text.size();
    rstd::size_t automatic = 0;
    for (rstd::size_t i = 0; i < n; ++i) {
        if (text[i] == '{') {
            if (i + 1 < n && text[i + 1] == '{') {
                ++i; // skip {{
            } else {
                ++i;
                const auto begin = i;
                while (i < n && text[i] != '}') ++i;
                if (i >= n) fmt_unmatched_left_brace();
                auto argument =
                    parse_format_argument(text.substr(begin, i - begin), automatic, n_args);
                if (! argument.valid) fmt_invalid_argument();
                if (argument.automatic) ++automatic;
            }
        } else if (text[i] == '}') {
            if (i + 1 < n && text[i + 1] == '}') {
                ++i; // skip }}
            } else {
                fmt_unmatched_right_brace();
            }
        }
    }
}

namespace rstd::fmt
{

/// A compile-time validated format string that ensures argument count and brace matching.
/// \tparam Args The types of the format arguments.
template<typename... Args>
struct FormatString {
    const char*  _ptr;
    rstd::size_t _len;

    template<rstd::size_t N>
    consteval FormatString(const char (&s)[N]) noexcept: _ptr(s), _len(N - 1) {
        check_format_string(std::string_view(s, N - 1), sizeof...(Args));
    }

    auto data() const noexcept -> const char* { return _ptr; }
    auto size() const noexcept -> rstd::size_t { return _len; }
};

// `format_string` alias declared at the top of this namespace alongside
// other forward declarations.

} // namespace rstd::fmt

namespace rstd
{

// Arguments implements Display: writing it re-runs the format substitution.
// Enables format("{}", some_arguments) and format("{}", panic_info.message).
template<>
struct Impl<fmt::Display, fmt::Arguments> : ImplBase<fmt::Arguments> {
    auto fmt(fmt::Formatter& f) const -> bool { return f.write_fmt(this->self()); }
};

} // namespace rstd
