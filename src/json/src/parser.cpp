module rstd.json;
import :parser;
import :reader;
import rstd.parse.cursor;

using namespace rstd::prelude;
using namespace rstd::json;
using namespace rstd::literals;

class Parser {
    JsonReader& reader_;
    bool        reject_duplicate_keys_ {};

    auto parse_array() noexcept(! rstd::panic_::can_unwind) -> ParseResult {
        auto begun = reader_.begin_array();
        if (begun.is_err()) return Err(rstd::move(begun).unwrap_err_unchecked());
        auto values = Array::make();
        bool first  = true;
        for (;;) {
            auto next = reader_.next_array(first);
            if (next.is_err()) return Err(rstd::move(next).unwrap_err_unchecked());
            if (! *next) return Ok(Value::Array(rstd::move(values)));
            auto value = parse_value();
            if (value.is_err()) return value;
            values.push(rstd::move(value).unwrap_unchecked());
        }
    }

    auto parse_object() noexcept(! rstd::panic_::can_unwind) -> ParseResult {
        auto begun = reader_.begin_object();
        if (begun.is_err()) return Err(rstd::move(begun).unwrap_err_unchecked());
        auto values = Map::make();
        bool first  = true;
        for (;;) {
            auto key = reader_.next_object_key(first);
            if (key.is_err()) return Err(rstd::move(key).unwrap_err_unchecked());
            if (key->is_none()) return Ok(Value::Object(rstd::move(values)));
            auto value = parse_value();
            if (value.is_err()) return value;
            auto replaced = values.insert(rstd::move(key).unwrap_unchecked().unwrap_unchecked(),
                                          rstd::move(value).unwrap_unchecked());
            if ((reject_duplicate_keys_ || reader_.reject_duplicate_keys()) && replaced.is_some()) {
                return Err(reader_.duplicate_key_error());
            }
        }
    }

public:
    explicit Parser(JsonReader& reader) noexcept: reader_(reader) {}
    Parser(JsonReader& reader, bool reject_duplicate_keys) noexcept
        : reader_(reader), reject_duplicate_keys_(reject_duplicate_keys) {}

    static auto invalid_unicode_error(slice<u8> input, usize offset) noexcept -> Error {
        rstd::parse::TextCursor cursor { rstd::parse::Input<u8>(input) };
        auto                    location = cursor.source_position(offset);
        return Error(ErrorCode::InvalidUnicodeCodePoint, location.line, location.column, offset);
    }

    auto parse_value() noexcept(! rstd::panic_::can_unwind) -> ParseResult {
        auto kind = reader_.value_kind();
        if (kind.is_err()) return Err(rstd::move(kind).unwrap_err_unchecked());
        switch (*kind) {
        case JsonValueKind::Null: {
            auto parsed = reader_.parse_null();
            if (parsed.is_err()) return Err(rstd::move(parsed).unwrap_err_unchecked());
            return Ok(Value::Null());
        }
        case JsonValueKind::Boolean: {
            auto parsed = reader_.parse_bool();
            if (parsed.is_err()) return Err(rstd::move(parsed).unwrap_err_unchecked());
            return Ok(Value::Bool(*parsed));
        }
        case JsonValueKind::Number: {
            auto parsed = reader_.parse_number();
            if (parsed.is_err()) return Err(rstd::move(parsed).unwrap_err_unchecked());
            return Ok(Value::Number(*parsed));
        }
        case JsonValueKind::String: {
            auto parsed = reader_.parse_string();
            if (parsed.is_err()) return Err(rstd::move(parsed).unwrap_err_unchecked());
            return Ok(Value::String(rstd::move(parsed).unwrap_unchecked()));
        }
        case JsonValueKind::Array: return parse_array();
        case JsonValueKind::Object: return parse_object();
        }
        rstd::unreachable();
    }

    auto parse() noexcept(! rstd::panic_::can_unwind) -> ParseResult {
        auto value = parse_value();
        if (value.is_err()) return value;
        auto finished = reader_.finish();
        if (finished.is_err()) return Err(rstd::move(finished).unwrap_err_unchecked());
        return value;
    }
};

namespace rstd::json
{

auto from_str(ref<str> input) noexcept(! rstd::panic_::can_unwind) -> ParseResult {
    return from_str(input, {});
}

auto from_str(ref<str> input, ParseOptions options) noexcept(! rstd::panic_::can_unwind)
    -> ParseResult {
    JsonReader reader(input, options);
    return Parser(reader).parse();
}

auto read_value(Reader& reader) noexcept(! rstd::panic_::can_unwind) -> ParseResult {
    return Parser(reader).parse_value();
}

auto read_value(Reader& reader, bool reject_duplicate_keys) noexcept(! rstd::panic_::can_unwind)
    -> ParseResult {
    return Parser(reader, reject_duplicate_keys).parse_value();
}

auto from_slice(slice<u8> input) noexcept(! rstd::panic_::can_unwind) -> ParseResult {
    return from_slice(input, {});
}

auto from_slice(slice<u8> input, ParseOptions options) noexcept(! rstd::panic_::can_unwind)
    -> ParseResult {
    auto text = str_::from_utf8(input);
    if (text.is_err())
        return Err(Parser::invalid_unicode_error(input, text.unwrap_err_unchecked().valid_up_to()));
    return from_str(rstd::move(text).unwrap_unchecked(), options);
}

} // namespace rstd::json
