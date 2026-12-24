export module rstd.json:parser;
export import :value;
export import :error;

export namespace rstd::json
{

/// The result of parsing a JSON value.
using ParseResult = rstd::Result<Value, Error>;

/// Options that control accepted JSON syntax.
struct ParseOptions {
    /// Allows line and block comments when enabled.
    bool allow_comments { false };
    /// Rejects repeated keys in the same object when enabled.
    bool reject_duplicate_keys { false };
    /// Rejects integer tokens outside i64/u64 instead of converting them to f64.
    bool reject_integer_overflow { false };
    /// Sets the recursion budget, including the outermost value.
    usize max_depth { 128 };
};

/// Parses one JSON value from UTF-8 text.
auto from_str(ref<str> input) noexcept(! rstd::panic_::can_unwind) -> ParseResult;
/// Parses one JSON value from UTF-8 text using explicit options.
auto from_str(ref<str> input, ParseOptions options) noexcept(! rstd::panic_::can_unwind)
    -> ParseResult;
/// Validates UTF-8 bytes and parses one JSON value.
auto from_slice(slice<u8> input) noexcept(! rstd::panic_::can_unwind) -> ParseResult;
/// Validates UTF-8 bytes and parses one JSON value using explicit options.
auto from_slice(slice<u8> input, ParseOptions options) noexcept(! rstd::panic_::can_unwind)
    -> ParseResult;

} // namespace rstd::json

namespace rstd
{

template<>
struct Impl<str_::FromStr, json::Value> : ImplBase<json::Value> {
    using Err = json::Error;
    static auto from_str(ref<str> input) noexcept(! rstd::panic_::can_unwind) -> json::ParseResult {
        return json::from_str(input);
    }
};

} // namespace rstd
