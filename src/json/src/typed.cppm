export module rstd.json:typed;
export import :parser;
export import :serialize;
export import rstd.serde;

using namespace rstd::prelude;
using namespace rstd::literals;
using ::alloc::collections::BTreeMapIter;
using ::alloc::string::String;

namespace rstd::json
{

class ValueSerializer;
class ValueSequenceSerializer;
class ValueMapSerializer;
class ValueEnumAccess;

template<typename S, typename T>
inline constexpr bool encode_nothrow = requires(S& sink, const T& value) {
    { serde::serialize(sink, value) } noexcept -> mtp::same_as<typename S::result_type>;
};

class ValueSerializer {
    serde::DataPath path_;

public:
    using value_type              = Value;
    using error_type              = serde::Error;
    using result_type             = Result<Value, serde::Error>;
    using sequence_type           = ValueSequenceSerializer;
    using direct_sequence_element = Value;
    using map_type                = ValueMapSerializer;

    ValueSerializer() = default;
    explicit ValueSerializer(serde::DataPath path) noexcept: path_(rstd::move(path)) {}

    auto serialize_none() noexcept(! rstd::panic_::can_unwind) -> result_type {
        return Ok(Value::Null());
    }
    auto serialize_unit() noexcept(! rstd::panic_::can_unwind) -> result_type {
        return Ok(Value::Null());
    }
    auto serialize_bool(bool value) noexcept(! rstd::panic_::can_unwind) -> result_type {
        return Ok(Value::Bool(value));
    }
    auto serialize_i64(i64 value) noexcept(! rstd::panic_::can_unwind) -> result_type {
        return Ok(Value::Number(Number::from_i64(value)));
    }
    auto serialize_u64(u64 value) noexcept(! rstd::panic_::can_unwind) -> result_type {
        return Ok(Value::Number(Number::from_u64(value)));
    }
    auto serialize_f64(f64 value) noexcept(! rstd::panic_::can_unwind) -> result_type {
        auto number = Number::from_f64(value);
        if (number.is_none()) return Err(invalid_value("JSON numbers must be finite"_str));
        return Ok(Value::Number(rstd::move(number).unwrap_unchecked()));
    }
    auto serialize_string(ref<str> value) noexcept(! rstd::panic_::can_unwind) -> result_type {
        return Ok(Value::String(String::make(value)));
    }
    auto serialize_bytes(slice<u8> value) noexcept(! rstd::panic_::can_unwind) -> result_type {
        auto bytes = Array::with_capacity(value.len());
        for (auto byte : value) {
            bytes.push(Value::Number(Number::from_u64(rstd::as_cast<u64>(byte))));
        }
        return Ok(Value::Array(rstd::move(bytes)));
    }

    template<typename T>
    auto serialize_some(const T& value) noexcept(encode_nothrow<ValueSerializer, T>)
        -> result_type {
        return serde::serialize(*this, value);
    }

    template<typename T>
    auto serialize_newtype(ref<str>, const T& value) noexcept(encode_nothrow<ValueSerializer, T>)
        -> result_type {
        return serde::serialize(*this, value);
    }

    auto serialize_unit_variant(ref<str> variant) noexcept(! rstd::panic_::can_unwind)
        -> result_type {
        return Ok(Value::String(String::make(variant)));
    }

    template<typename T>
    auto serialize_newtype_variant(ref<str> variant, const T& value) -> result_type {
        auto serializer = ValueSerializer(path_.with_variant(variant));
        auto encoded    = serde::serialize(serializer, value);
        if (encoded.is_err()) return encoded;
        auto object = Map::make();
        object.insert(String::make(variant), rstd::move(encoded).unwrap_unchecked());
        return Ok(Value::Object(rstd::move(object)));
    }

    auto begin_sequence(usize) noexcept(! rstd::panic_::can_unwind)
        -> Result<ValueSequenceSerializer, serde::Error>;
    auto begin_map(usize) noexcept(! rstd::panic_::can_unwind)
        -> Result<ValueMapSerializer, serde::Error>;
    auto invalid_value(ref<str> message) const noexcept(! rstd::panic_::can_unwind)
        -> serde::Error {
        return serde::Error::invalid_value(path_.clone(), message);
    }
    template<typename Source>
    auto invalid_value_with_source(ref<str> message, Source source) const -> serde::Error {
        return serde::Error::invalid_value_with_source(path_.clone(), message, rstd::move(source));
    }
    auto unsupported(ref<str> message) const noexcept(! rstd::panic_::can_unwind) -> serde::Error {
        return serde::Error::unsupported(path_.clone(), message);
    }

    template<typename T>
    auto serialize_extension(ref<str>, const T&) -> result_type {
        return Err(unsupported("JSON does not support this extension"_str));
    }
};

class ValueSequenceSerializer {
    Array           values_;
    serde::DataPath path_;
    bool            ended_ {};

public:
    using error_type = serde::Error;

    ValueSequenceSerializer(usize len, serde::DataPath path) noexcept(! rstd::panic_::can_unwind)
        : values_(Array::with_capacity(len)), path_(rstd::move(path)) {}

    auto element(const Value& value) noexcept(! rstd::panic_::can_unwind)
        -> Result<empty, serde::Error> {
        if (ended_)
            return Err(serde::Error::invariant(path_.clone(), "sequence already ended"_str));
        values_.push(value.clone());
        return Ok(empty {});
    }

    template<typename T>
    auto element(const T& value) noexcept(! rstd::panic_::can_unwind &&
                                          encode_nothrow<ValueSerializer, T>)
        -> Result<empty, serde::Error> {
        if (ended_) {
            return Err(serde::Error::invariant(path_.clone(), "sequence already ended"_str));
        }
        auto serializer = ValueSerializer(path_.with_index(values_.len()));
        auto encoded    = serde::serialize(serializer, value);
        if (encoded.is_err()) return Err(rstd::move(encoded).unwrap_err_unchecked());
        values_.push(rstd::move(encoded).unwrap_unchecked());
        return Ok(empty {});
    }

    auto end() noexcept(! rstd::panic_::can_unwind) -> Result<Value, serde::Error> {
        if (ended_) {
            return Err(serde::Error::invariant(path_.clone(), "sequence already ended"_str));
        }
        ended_ = true;
        return Ok(Value::Array(rstd::move(values_)));
    }
};

class ValueKeySerializer {
    serde::DataPath path_;

public:
    using value_type  = String;
    using error_type  = serde::Error;
    using result_type = Result<String, serde::Error>;

    explicit ValueKeySerializer(serde::DataPath path) noexcept: path_(rstd::move(path)) {}

    auto serialize_string(ref<str> value) noexcept(! rstd::panic_::can_unwind) -> result_type {
        return Ok(String::make(value));
    }
    auto serialize_none() noexcept(! rstd::panic_::can_unwind) -> result_type {
        return unsupported();
    }
    auto serialize_bool(bool) noexcept(! rstd::panic_::can_unwind) -> result_type {
        return unsupported();
    }
    auto serialize_i64(i64) noexcept(! rstd::panic_::can_unwind) -> result_type {
        return unsupported();
    }
    auto serialize_u64(u64) noexcept(! rstd::panic_::can_unwind) -> result_type {
        return unsupported();
    }
    auto serialize_f64(f64) noexcept(! rstd::panic_::can_unwind) -> result_type {
        return unsupported();
    }

    template<typename T>
    auto serialize_some(const T&) -> result_type {
        return unsupported();
    }

    template<typename T>
    auto serialize_extension(ref<str>, const T&) -> result_type {
        return unsupported();
    }

private:
    auto unsupported() const -> result_type {
        return Err(serde::Error::unsupported(path_.clone(),
                                             "JSON object keys must serialize as strings"_str));
    }
};

class ValueMapSerializer {
    Map             values_;
    serde::DataPath path_;
    serde::DataPath value_path_;
    Option<String>  pending_key_;
    bool            ended_ {};

public:
    using error_type = serde::Error;

    ValueMapSerializer(serde::DataPath path) noexcept(! rstd::panic_::can_unwind)
        : values_(Map::make()), path_(path.clone()), value_path_(rstd::move(path)) {}

    template<typename T>
    auto key(const T& value) noexcept(! rstd::panic_::can_unwind &&
                                      encode_nothrow<ValueKeySerializer, T>)
        -> Result<empty, serde::Error> {
        if (ended_) return Err(serde::Error::invariant(path_.clone(), "map already ended"_str));
        if (pending_key_.is_some()) {
            return Err(serde::Error::invariant(path_.clone(), "map value is missing"_str));
        }
        auto serializer = ValueKeySerializer(path_.clone());
        auto encoded    = serde::serialize(serializer, value);
        if (encoded.is_err()) return Err(rstd::move(encoded).unwrap_err_unchecked());
        auto key_value = rstd::move(encoded).unwrap_unchecked();
        value_path_    = path_.with_map_key(key_value.as_str());
        pending_key_   = Some(rstd::move(key_value));
        return Ok(empty {});
    }

    template<typename T>
    auto value(const T& value) noexcept(! rstd::panic_::can_unwind &&
                                        encode_nothrow<ValueSerializer, T>)
        -> Result<empty, serde::Error> {
        if (ended_) return Err(serde::Error::invariant(path_.clone(), "map already ended"_str));
        if (pending_key_.is_none()) {
            return Err(serde::Error::invariant(path_.clone(), "map key is missing"_str));
        }
        auto serializer = ValueSerializer(value_path_.clone());
        auto encoded    = serde::serialize(serializer, value);
        if (encoded.is_err()) return Err(rstd::move(encoded).unwrap_err_unchecked());
        auto key      = rstd::move(pending_key_).unwrap_unchecked();
        auto key_name = key.clone();
        auto replaced = values_.insert(rstd::move(key), rstd::move(encoded).unwrap_unchecked());
        pending_key_  = None();
        if (replaced.is_some()) {
            return Err(serde::Error::duplicate_field(path_.clone(), key_name.as_str()));
        }
        return Ok(empty {});
    }

    auto end() noexcept(! rstd::panic_::can_unwind) -> Result<Value, serde::Error> {
        if (ended_) return Err(serde::Error::invariant(path_.clone(), "map already ended"_str));
        if (pending_key_.is_some()) {
            return Err(serde::Error::invariant(path_.clone(), "map value is missing"_str));
        }
        ended_ = true;
        return Ok(Value::Object(rstd::move(values_)));
    }
};

inline auto ValueSerializer::begin_sequence(usize len) noexcept(! rstd::panic_::can_unwind)
    -> Result<ValueSequenceSerializer, serde::Error> {
    return Ok(ValueSequenceSerializer(len, path_.clone()));
}

inline auto ValueSerializer::begin_map(usize) noexcept(! rstd::panic_::can_unwind)
    -> Result<ValueMapSerializer, serde::Error> {
    return Ok(ValueMapSerializer(path_.clone()));
}

class ValueDeserializer;
class ValueSequenceAccess;
class ValueMapAccess;

export class CapturedValue {
    Value           value_;
    serde::DataPath path_;
    bool            reject_unknown_fields_ {};

public:
    CapturedValue(Value value, serde::DataPath path, bool reject_unknown_fields = false) noexcept
        : value_(rstd::move(value)),
          path_(rstd::move(path)),
          reject_unknown_fields_(reject_unknown_fields) {}

    auto replay() const& [[clang::lifetimebound]] -> ValueDeserializer;
    auto replay() const&& -> ValueDeserializer = delete;
};

class ValueTaggedPayload {
    Option<ref<Value>> value_;
    serde::PathTrace   path_;
    Option<String>     tag_;
    Option<String>     content_;

    ValueTaggedPayload(Option<ref<Value>> value,
                       serde::PathTrace   path,
                       Option<String>     tag,
                       Option<String>     content)
        : value_(value),
          path_(rstd::move(path)),
          tag_(rstd::move(tag)),
          content_(rstd::move(content)) {}
    friend class ValueDeserializer;

public:
    using error_type = serde::Error;

    auto is_internal() const noexcept -> bool { return tag_.is_some(); }
    auto is_present() const noexcept -> bool { return value_.is_some(); }
    auto deserializer(serde::UnknownFieldPolicy unknown) -> ValueDeserializer;
    auto unit(ValueDeserializer& source) -> Result<empty, serde::Error>;
    auto end(const ValueDeserializer&) const -> Result<empty, serde::Error> { return Ok(empty {}); }
    auto missing_value() const noexcept(! rstd::panic_::can_unwind) -> serde::Error {
        return serde::Error::missing_field(path_.snapshot(), content_->as_str());
    }
    auto invariant(ref<str> message) const noexcept(! rstd::panic_::can_unwind) -> serde::Error {
        return serde::Error::invariant(path_.snapshot(), message);
    }
};

using ValueTaggedEnumAccess = serde::TaggedEnumAccess<ValueTaggedPayload>;

template<typename T>
inline constexpr bool decode_nothrow =
    ! rstd::panic_::can_unwind && mtp::noex_move_v<T> && mtp::noex_drop_v<T> &&
    noexcept(mtp::declval<Result<T, serde::Error>&>().unwrap_unchecked()) &&
    requires(ValueDeserializer& source) {
        { serde::deserialize<T>(source) } noexcept -> mtp::same_as<Result<T, serde::Error>>;
    };

class ValueDeserializer {
    ref<Value>       value_;
    serde::PathTrace path_;
    Option<ref<str>> excluded_tag_;
    bool             reject_unknown_fields_ {};

    ValueDeserializer(const Value&     value,
                      serde::PathTrace path,
                      Option<ref<str>> excluded_tag,
                      bool             reject_unknown_fields) noexcept
        : value_(ref<Value>::from_ref(value)),
          path_(rstd::move(path)),
          excluded_tag_(excluded_tag),
          reject_unknown_fields_(reject_unknown_fields) {}

    static auto actual_kind(const Value& value) noexcept -> serde::ValueKind {
        if (value.is_null()) return serde::ValueKind::Null;
        if (value.is_boolean()) return serde::ValueKind::Boolean;
        if (value.is_string()) return serde::ValueKind::String;
        if (value.is_array()) return serde::ValueKind::Sequence;
        if (value.is_object()) return serde::ValueKind::Map;
        if (value.is_f64()) return serde::ValueKind::Float;
        if (value.is_u64()) return serde::ValueKind::UnsignedInteger;
        return serde::ValueKind::SignedInteger;
    }

    auto mismatch(serde::ValueKind expected) const noexcept(! rstd::panic_::can_unwind)
        -> serde::Error {
        return serde::Error::type_mismatch(path_.snapshot(), expected, actual_kind(*value_));
    }

    friend class ValueSequenceAccess;
    friend class ValueMapAccess;
    friend class ValueEnumAccess;
    friend class ValueTaggedPayload;
    friend class CapturedValue;

public:
    using error_type              = serde::Error;
    using sequence_type           = ValueSequenceAccess;
    using direct_sequence_element = Value;
    using map_type                = ValueMapAccess;
    using enum_type               = ValueEnumAccess;

    explicit ValueDeserializer(const Value& value) noexcept: value_(ref<Value>::from_ref(value)) {}
    ValueDeserializer(const Value& value, serde::PathTrace path) noexcept
        : value_(ref<Value>::from_ref(value)), path_(rstd::move(path)) {}

    auto deserialize_json_value() noexcept(! rstd::panic_::can_unwind)
        -> Result<Value, serde::Error> {
        auto value = value_->clone();
        if (excluded_tag_.is_some()) {
            auto values = value.as_object_mut();
            if (values.is_some()) (void)(*values)->remove(*excluded_tag_);
        }
        return Ok(rstd::move(value));
    }
    auto capture_value() noexcept(! rstd::panic_::can_unwind)
        -> Result<CapturedValue, serde::Error> {
        auto value = deserialize_json_value();
        return Ok(CapturedValue(
            rstd::move(value).unwrap_unchecked(), path_.snapshot(), reject_unknown_fields_));
    }
    auto record_unknown_fields(serde::UnknownFieldPolicy declared) const noexcept
        -> serde::UnknownFieldPolicy {
        return reject_unknown_fields_ ? serde::UnknownFieldPolicy::Reject : declared;
    }

    auto deserialize_bool() noexcept(! rstd::panic_::can_unwind) -> Result<bool, serde::Error> {
        auto value = value_->as_bool();
        if (value.is_none()) return Err(mismatch(serde::ValueKind::Boolean));
        return Ok(*value);
    }
    auto deserialize_unit() noexcept(! rstd::panic_::can_unwind) -> Result<empty, serde::Error> {
        if (! value_->is_null()) return Err(mismatch(serde::ValueKind::Unit));
        return Ok(empty {});
    }
    auto deserialize_i64() noexcept(! rstd::panic_::can_unwind) -> Result<i64, serde::Error> {
        auto value = value_->as_i64();
        if (value.is_none()) return Err(mismatch(serde::ValueKind::SignedInteger));
        return Ok(*value);
    }
    auto deserialize_u64() noexcept(! rstd::panic_::can_unwind) -> Result<u64, serde::Error> {
        auto value = value_->as_u64();
        if (value.is_none()) return Err(mismatch(serde::ValueKind::UnsignedInteger));
        return Ok(*value);
    }
    auto deserialize_f64() noexcept(! rstd::panic_::can_unwind) -> Result<f64, serde::Error> {
        auto value = value_->as_f64();
        if (value.is_none()) return Err(mismatch(serde::ValueKind::Float));
        return Ok(*value);
    }
    auto deserialize_string() noexcept(! rstd::panic_::can_unwind) -> Result<String, serde::Error> {
        auto value = value_->as_str();
        if (value.is_none()) return Err(mismatch(serde::ValueKind::String));
        return Ok(String::make(*value));
    }
    auto deserialize_bytes() -> Result<::alloc::vec::Vec<u8>, serde::Error> {
        auto values = value_->as_array();
        if (values.is_none()) return Err(mismatch(serde::ValueKind::Bytes));
        auto bytes = ::alloc::vec::Vec<u8>::make();
        for (usize index {}; index < values->get().len(); ++index) {
            auto child = ValueDeserializer(values->get()[index], path_.with_index(index));
            auto byte  = serde::deserialize<u8>(child);
            if (byte.is_err()) return Err(rstd::move(byte).unwrap_err_unchecked());
            bytes.push(rstd::move(byte).unwrap_unchecked());
        }
        return Ok(rstd::move(bytes));
    }

    template<typename T>
    auto deserialize_option() noexcept(decode_nothrow<T>) -> Result<Option<T>, serde::Error> {
        if (value_->is_null()) return Ok(None<T>());
        auto child =
            ValueDeserializer(*value_, path_.clone(), excluded_tag_, reject_unknown_fields_);
        auto value = serde::deserialize<T>(child);
        if (value.is_err()) return Err(rstd::move(value).unwrap_err_unchecked());
        return Ok(Some(rstd::move(value).unwrap_unchecked()));
    }

    template<typename T>
    auto deserialize_newtype(ref<str>) noexcept(decode_nothrow<T>) -> Result<T, serde::Error> {
        return serde::deserialize<T>(*this);
    }

    auto begin_sequence() noexcept(! rstd::panic_::can_unwind)
        -> Result<ValueSequenceAccess, serde::Error>;
    auto begin_map() noexcept(! rstd::panic_::can_unwind) -> Result<ValueMapAccess, serde::Error>;
    auto begin_enum() -> Result<ValueEnumAccess, serde::Error>;
    auto begin_internal_enum(ref<str> tag, serde::UnknownFieldPolicy unknown)
        -> Result<ValueTaggedEnumAccess, serde::Error>;
    auto begin_adjacent_enum(ref<str> tag, ref<str> content, serde::UnknownFieldPolicy unknown)
        -> Result<ValueTaggedEnumAccess, serde::Error>;
    auto ignore_value() noexcept(! rstd::panic_::can_unwind) -> Result<empty, serde::Error> {
        return Ok(empty {});
    }
    auto invalid_value(ref<str> message) const noexcept(! rstd::panic_::can_unwind)
        -> serde::Error {
        return serde::Error::invalid_value(path_.snapshot(), message);
    }
    template<typename Source>
    auto invalid_value_with_source(ref<str> message, Source source) const -> serde::Error {
        return serde::Error::invalid_value_with_source(
            path_.snapshot(), message, rstd::move(source));
    }
    auto missing_field(ref<str> field) const noexcept(! rstd::panic_::can_unwind) -> serde::Error {
        return serde::Error::missing_field(path_.snapshot(), field);
    }
    auto unknown_field(ref<str> field) const noexcept(! rstd::panic_::can_unwind) -> serde::Error {
        return serde::Error::unknown_field(path_.snapshot(), field);
    }
    auto unknown_variant(ref<str> variant) const noexcept(! rstd::panic_::can_unwind)
        -> serde::Error {
        return serde::Error::unknown_variant(path_.snapshot(), variant);
    }
    auto duplicate_field(ref<str> field) const noexcept(! rstd::panic_::can_unwind)
        -> serde::Error {
        return serde::Error::duplicate_field(path_.snapshot(), field);
    }
    auto invariant(ref<str> message) const noexcept(! rstd::panic_::can_unwind) -> serde::Error {
        return serde::Error::invariant(path_.snapshot(), message);
    }
    auto unsupported(ref<str> message) const noexcept(! rstd::panic_::can_unwind) -> serde::Error {
        return serde::Error::unsupported(path_.snapshot(), message);
    }

    template<typename T>
    auto deserialize_extension(ref<str>) -> Result<T, serde::Error> {
        return Err(unsupported("JSON does not support this extension"_str));
    }
};

class ValueSequenceAccess {
    slice<Value>     values_;
    serde::PathTrace path_;
    usize            index_ {};
    bool             ended_ {};

public:
    using error_type = serde::Error;

    ValueSequenceAccess(slice<Value> values, serde::PathTrace path)
        : values_(values), path_(rstd::move(path)) {}

    template<typename T>
    auto next() noexcept(decode_nothrow<T>) -> Result<Option<T>, serde::Error> {
        if (ended_) {
            return Err(serde::Error::invariant(path_.snapshot(), "sequence already ended"_str));
        }
        if (index_ == values_.len()) return Ok(None<T>());
        auto child = ValueDeserializer(values_[index_], path_.with_index(index_));
        auto value = serde::deserialize<T>(child);
        if (value.is_err()) return Err(rstd::move(value).unwrap_err_unchecked());
        ++index_;
        return Ok(Some(rstd::move(value).unwrap_unchecked()));
    }

    auto end() noexcept(! rstd::panic_::can_unwind) -> Result<empty, serde::Error> {
        if (ended_) {
            return Err(serde::Error::invariant(path_.snapshot(), "sequence already ended"_str));
        }
        if (index_ != values_.len()) {
            return Err(
                serde::Error::invariant(path_.snapshot(), "sequence has unread elements"_str));
        }
        ended_ = true;
        return Ok(empty {});
    }
};

class ValueMapAccess {
    BTreeMapIter<String, Value> entries_;
    serde::PathTrace            path_;
    Option<ref<str>>            pending_key_;
    Value                       key_value_;
    Option<ref<Value>>          pending_value_;
    bool                        finished_ {};
    bool                        ended_ {};
    Option<ref<str>>            excluded_tag_;

    auto next_entry() noexcept(! rstd::panic_::can_unwind)
        -> Option<BTreeMapIter<String, Value>::Item> {
        for (;;) {
            auto entry = entries_.next();
            if (entry.is_none()) return entry;
            auto [key, value] = *entry;
            if (excluded_tag_.is_none() || key->as_str() != *excluded_tag_) return entry;
        }
    }

public:
    using error_type = serde::Error;

    ValueMapAccess(const Map&       values,
                   serde::PathTrace path,
                   Option<ref<str>> excluded_tag = None()) noexcept(noexcept(values.iter()) &&
                                                                    noexcept(Value {}))
        : entries_(values.iter()), path_(rstd::move(path)), excluded_tag_(excluded_tag) {}

    template<typename T>
    auto next_key() noexcept(decode_nothrow<T>) -> Result<Option<T>, serde::Error> {
        if (ended_) return Err(serde::Error::invariant(path_.snapshot(), "map already ended"_str));
        if (pending_value_.is_some()) {
            return Err(serde::Error::invariant(path_.snapshot(), "map value is missing"_str));
        }
        auto entry = next_entry();
        if (entry.is_none()) {
            finished_ = true;
            return Ok(None<T>());
        }
        auto [key, value] = *entry;
        key_value_        = Value::String(key->clone());
        pending_key_      = Some(key->as_str());
        pending_value_    = Some<ref<Value>>(value);
        auto child        = ValueDeserializer(key_value_, path_.with_map_key(*pending_key_));
        auto decoded      = serde::deserialize<T>(child);
        if (decoded.is_err()) return Err(rstd::move(decoded).unwrap_err_unchecked());
        return Ok(Some(rstd::move(decoded).unwrap_unchecked()));
    }

    template<typename T>
    auto next_value() noexcept(decode_nothrow<T>) -> Result<T, serde::Error> {
        if (ended_) return Err(serde::Error::invariant(path_.snapshot(), "map already ended"_str));
        if (pending_value_.is_none()) {
            return Err(serde::Error::invariant(path_.snapshot(), "map key is missing"_str));
        }
        auto child   = ValueDeserializer(**pending_value_, path_.with_map_key(*pending_key_));
        auto decoded = serde::deserialize<T>(child);
        if (decoded.is_err()) return Err(rstd::move(decoded).unwrap_err_unchecked());
        pending_value_ = None();
        return decoded;
    }

    auto ignore_value() noexcept(! rstd::panic_::can_unwind) -> Result<empty, serde::Error> {
        if (ended_) return Err(serde::Error::invariant(path_.snapshot(), "map already ended"_str));
        if (pending_value_.is_none()) {
            return Err(serde::Error::invariant(path_.snapshot(), "map key is missing"_str));
        }
        pending_value_ = None();
        return Ok(empty {});
    }

    auto end() noexcept(! rstd::panic_::can_unwind) -> Result<empty, serde::Error> {
        if (ended_) return Err(serde::Error::invariant(path_.snapshot(), "map already ended"_str));
        if (pending_value_.is_some()) {
            return Err(serde::Error::invariant(path_.snapshot(), "map value is missing"_str));
        }
        if (! finished_ && next_entry().is_some()) {
            return Err(serde::Error::invariant(path_.snapshot(), "map has unread entries"_str));
        }
        ended_ = true;
        return Ok(empty {});
    }
};

class ValueEnumAccess {
    String             variant_;
    Option<ref<Value>> value_;
    serde::PathTrace   path_;
    bool               consumed_ {};

public:
    using error_type = serde::Error;

    ValueEnumAccess(String variant, Option<ref<Value>> value, serde::PathTrace path)
        : variant_(rstd::move(variant)), value_(value), path_(rstd::move(path)) {}

    auto variant() const noexcept [[clang::lifetimebound]] -> ref<str> { return variant_.as_str(); }

    auto unit() -> Result<empty, serde::Error> {
        if (consumed_) {
            return Err(serde::Error::invariant(path_.snapshot(), "enum already consumed"_str));
        }
        if (value_.is_some()) {
            return Err(serde::Error::invalid_value(path_.with_variant(variant_.as_str()).snapshot(),
                                                   "enum variant has an unexpected payload"_str));
        }
        consumed_ = true;
        return Ok(empty {});
    }

    template<typename T>
    auto value() -> Result<T, serde::Error> {
        if (consumed_) {
            return Err(serde::Error::invariant(path_.snapshot(), "enum already consumed"_str));
        }
        if (value_.is_none()) {
            return Err(serde::Error::invalid_value(path_.with_variant(variant_.as_str()).snapshot(),
                                                   "enum variant payload is missing"_str));
        }
        consumed_  = true;
        auto child = ValueDeserializer(**value_, path_.with_variant(variant_.as_str()));
        return serde::deserialize<T>(child);
    }
};

inline auto CapturedValue::replay() const& -> ValueDeserializer {
    return ValueDeserializer(value_, path_.clone(), None(), reject_unknown_fields_);
}

inline auto ValueDeserializer::begin_sequence() noexcept(! rstd::panic_::can_unwind)
    -> Result<ValueSequenceAccess, serde::Error> {
    auto values = value_->as_array();
    if (values.is_none()) return Err(mismatch(serde::ValueKind::Sequence));
    return Ok(ValueSequenceAccess(values->get().as_slice(), path_.clone()));
}

inline auto ValueDeserializer::begin_map() noexcept(! rstd::panic_::can_unwind)
    -> Result<ValueMapAccess, serde::Error> {
    auto values = value_->as_object();
    if (values.is_none()) return Err(mismatch(serde::ValueKind::Map));
    return Ok(ValueMapAccess(values->get(), path_.clone(), excluded_tag_));
}

inline auto ValueDeserializer::begin_enum() -> Result<ValueEnumAccess, serde::Error> {
    auto name = value_->as_str();
    if (name.is_some()) {
        return Ok(ValueEnumAccess(String::make(*name), None(), path_.clone()));
    }
    auto values = value_->as_object();
    if (values.is_none()) return Err(mismatch(serde::ValueKind::Enum));
    auto entries = values->get().iter();
    auto entry   = entries.next();
    if (entry.is_none() || entries.next().is_some()) {
        return Err(invalid_value("externally tagged enum must contain exactly one variant"_str));
    }
    auto [variant, payload] = *entry;
    return Ok(ValueEnumAccess(variant->clone(), Some<ref<Value>>(payload), path_.clone()));
}

inline auto ValueTaggedPayload::deserializer(serde::UnknownFieldPolicy unknown)
    -> ValueDeserializer {
    auto path     = content_.is_some() ? path_.with_field(content_->as_str()) : path_.clone();
    auto excluded = tag_.is_some() ? Some(tag_->as_str()) : None<ref<str>>();
    return ValueDeserializer(**value_,
                             rstd::move(path),
                             excluded,
                             is_internal() && unknown == serde::UnknownFieldPolicy::Reject);
}

inline auto ValueTaggedPayload::unit(ValueDeserializer& source) -> Result<empty, serde::Error> {
    return source.deserialize_unit();
}

inline auto ValueDeserializer::begin_internal_enum(ref<str> tag, serde::UnknownFieldPolicy unknown)
    -> Result<ValueTaggedEnumAccess, serde::Error> {
    if (! value_->is_object()) return Err(mismatch(serde::ValueKind::Map));
    auto value = value_->get(tag);
    if (value.is_none()) return Err(missing_field(tag));
    auto source  = ValueDeserializer(**value, path_.with_field(tag));
    auto variant = source.deserialize_string();
    if (variant.is_err()) return Err(rstd::move(variant).unwrap_err_unchecked());
    return Ok(ValueTaggedEnumAccess(
        rstd::move(*variant),
        ValueTaggedPayload(Some(value_), path_.clone(), Some(String::make(tag)), None()),
        unknown));
}

inline auto ValueDeserializer::begin_adjacent_enum(ref<str>                  tag,
                                                   ref<str>                  content,
                                                   serde::UnknownFieldPolicy unknown)
    -> Result<ValueTaggedEnumAccess, serde::Error> {
    if (tag == content) return Err(invariant("adjacent tag and content must differ"_str));
    auto values = value_->as_object();
    if (values.is_none()) return Err(mismatch(serde::ValueKind::Map));
    auto value = value_->get(tag);
    if (value.is_none()) return Err(missing_field(tag));
    auto source  = ValueDeserializer(**value, path_.with_field(tag));
    auto variant = source.deserialize_string();
    if (variant.is_err()) return Err(rstd::move(variant).unwrap_err_unchecked());
    if (unknown == serde::UnknownFieldPolicy::Reject) {
        for (auto [key, payload] : values->get().iter()) {
            if (key->as_str() != tag && key->as_str() != content)
                return Err(unknown_field(key->as_str()));
        }
    }
    return Ok(ValueTaggedEnumAccess(
        rstd::move(*variant),
        ValueTaggedPayload(
            value_->get(content), path_.clone(), None(), Some(String::make(content))),
        unknown));
}

static_assert(serde::Serializer<ValueSerializer>);
static_assert(serde::Deserializer<ValueDeserializer>);
static_assert(serde::InternalVariantDeserializer<ValueDeserializer>);
static_assert(serde::AdjacentVariantDeserializer<ValueDeserializer>);

export class DecodeError {
    Option<Error>        syntax_;
    Option<serde::Error> data_;

    DecodeError(Option<Error> syntax, Option<serde::Error> data) noexcept
        : syntax_(rstd::move(syntax)), data_(rstd::move(data)) {}

public:
    static auto syntax(Error error) noexcept -> DecodeError {
        return DecodeError(Some(rstd::move(error)), None());
    }
    static auto data(serde::Error error) noexcept -> DecodeError {
        return DecodeError(None(), Some(rstd::move(error)));
    }

    auto is_syntax() const noexcept -> bool { return syntax_.is_some(); }
    auto is_data() const noexcept -> bool { return data_.is_some(); }
    auto syntax_error() const noexcept [[clang::lifetimebound]] -> Option<ref<Error>> {
        if (syntax_.is_none()) return None();
        return Some(ref<Error>::from_ref(*syntax_));
    }
    auto data_error() const noexcept [[clang::lifetimebound]] -> Option<ref<serde::Error>> {
        if (data_.is_none()) return None();
        return Some(ref<serde::Error>::from_ref(*data_));
    }
};

// A record may call these entry points before its trait specializations are declared.
template<typename T>
inline constexpr bool to_value_nothrow = [] {
    if constexpr (serde::known_acyclic<ValueSerializer, serde::Serialize, T>)
        return encode_nothrow<ValueSerializer, T>;
    else
        return false;
}();

template<typename T>
inline constexpr bool decode_value_nothrow = [] {
    if constexpr (serde::known_acyclic<ValueDeserializer, serde::Deserialize, T>)
        return decode_nothrow<T>;
    else
        return false;
}();

export template<typename T>
auto to_value(const T& value) noexcept(noexcept(ValueSerializer {}) && to_value_nothrow<T>)
    -> Result<Value, serde::Error> {
    auto serializer = ValueSerializer();
    return serde::serialize(serializer, value);
}

export template<typename T>
auto decode_value(const Value& value) noexcept(noexcept(ValueDeserializer(value)) &&
                                               decode_value_nothrow<T>) -> Result<T, serde::Error> {
    auto deserializer = ValueDeserializer(value);
    return serde::deserialize<T>(deserializer);
}

export template<typename T>
auto decode_value(const Value& value, serde::DataPath path) noexcept(
    noexcept(ValueDeserializer(value, rstd::move(path))) && decode_value_nothrow<T>)
    -> Result<T, serde::Error> {
    auto deserializer = ValueDeserializer(value, rstd::move(path));
    return serde::deserialize<T>(deserializer);
}

export template<typename T>
auto encode(const T& value, FormatOptions options = {}) -> Result<String, serde::Error> {
    auto encoded = to_value(value);
    if (encoded.is_err()) return Err(rstd::move(encoded).unwrap_err_unchecked());
    return Ok(to_string(encoded.unwrap_unchecked(), options));
}

export template<typename T>
auto decode(ref<str> input, ParseOptions options = {}) noexcept(
    noexcept(from_str(input, options)) && noexcept(decode_value<T>(mtp::declval<const Value&>())) &&
    mtp::noex_move_v<T> && mtp::noex_drop_v<T>) -> Result<T, DecodeError> {
    auto parsed = from_str(input, options);
    if (parsed.is_err()) return Err(DecodeError::syntax(rstd::move(parsed).unwrap_err_unchecked()));
    auto decoded = decode_value<T>(rstd::move(parsed).unwrap_unchecked());
    if (decoded.is_err()) {
        return Err(DecodeError::data(rstd::move(decoded).unwrap_err_unchecked()));
    }
    return Ok(rstd::move(decoded).unwrap_unchecked());
}

} // namespace rstd::json

namespace rstd
{

template<>
struct Impl<serde::Deserialize, json::Value> {
    template<typename Deserializer>
    static constexpr bool decode_nothrow = requires(Deserializer& input) {
        {
            input.deserialize_json_value()
        } noexcept -> mtp::same_as<Result<json::Value, typename Deserializer::error_type>>;
    };
    template<typename Deserializer>
        requires requires(Deserializer& input) { input.deserialize_json_value(); }
    static auto deserialize(Deserializer& input) noexcept(decode_nothrow<Deserializer>)
        -> Result<json::Value, typename Deserializer::error_type> {
        return input.deserialize_json_value();
    }
};

template<>
struct Impl<serde::Serialize, json::Value> {
    static auto serialize(json::ValueSerializer&,
                          const json::Value& value) noexcept(noexcept(value.clone()))
        -> json::ValueSerializer::result_type {
        return Ok(value.clone());
    }

    template<typename Serializer>
    static auto serialize(Serializer& output, const json::Value& value) ->
        typename Serializer::result_type {
        if (value.is_null()) {
            if constexpr (requires { output.serialize_json_null(); })
                return output.serialize_json_null();
            else
                return output.serialize_unit();
        }
        if (value.is_boolean()) return output.serialize_bool(*value.as_bool());
        if (value.is_string()) return output.serialize_string(*value.as_str());
        if (value.is_number()) {
            auto number = value.as_number().unwrap();
            if (number->is_u64()) return output.serialize_u64(*number->as_u64());
            if (number->is_f64()) return output.serialize_f64(*number->as_f64());
            return output.serialize_i64(*number->as_i64());
        }
        if (value.is_array()) return serde::serialize(output, value.as_array()->get());
        return serde::serialize(output, value.as_object()->get());
    }
};

template<>
struct Impl<fmt::Display, json::DecodeError> : ImplBase<json::DecodeError> {
    auto fmt(fmt::Formatter& formatter) const -> bool {
        auto syntax = this->self().syntax_error();
        if (syntax.is_some()) return as<fmt::Display>(syntax->get()).fmt(formatter);
        return as<fmt::Display>(this->self().data_error()->get()).fmt(formatter);
    }
};

template<>
struct Impl<fmt::Debug, json::DecodeError> : ImplBase<json::DecodeError> {
    auto fmt(fmt::Formatter& formatter) const -> bool {
        return as<fmt::Display>(this->self()).fmt(formatter);
    }
};

template<>
struct Impl<error::Error, json::DecodeError> : ImplBase<json::DecodeError> {
    auto source() const noexcept -> Option<error::ErrorRef> {
        auto syntax = this->self().syntax_error();
        if (syntax.is_some()) return Some(dyn<error::Error>::from_ref(syntax->get()));
        return Some(dyn<error::Error>::from_ref(this->self().data_error()->get()));
    }
};

} // namespace rstd
