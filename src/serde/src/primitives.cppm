export module rstd.serde:primitives;
export import :traits;
export import rstd.alloc;

using namespace rstd::prelude;
using namespace rstd::literals;
using ::alloc::string::String;

export namespace rstd::serde
{

template<typename E>
inline constexpr bool error_transfer_nothrow =
    mtp::noex_move_v<E> && mtp::noex_drop_v<E> &&
    noexcept(mtp::declval<Result<empty, E>&>().unwrap_err_unchecked());

struct Ignored {};

} // namespace rstd::serde

namespace rstd
{

template<>
struct Impl<serde::Serialize, empty> {
    template<typename Serializer>
    static decltype(auto) serialize(Serializer& serializer,
                                    empty) noexcept(noexcept(serializer.serialize_unit())) {
        return serializer.serialize_unit();
    }
};

template<>
struct Impl<serde::Deserialize, empty> {
    template<typename Deserializer>
    static decltype(auto)
    deserialize(Deserializer& deserializer) noexcept(noexcept(deserializer.deserialize_unit())) {
        return deserializer.deserialize_unit();
    }
};

template<>
struct Impl<serde::Deserialize, serde::Ignored> {
    template<typename Deserializer>
    static auto deserialize(Deserializer& deserializer)
        -> Result<serde::Ignored, typename Deserializer::error_type> {
        auto result = deserializer.ignore_value();
        if (result.is_err()) return Err(rstd::move(result).unwrap_err_unchecked());
        return Ok(serde::Ignored {});
    }
};

template<>
struct Impl<serde::Serialize, bool> {
    template<typename Serializer>
    static decltype(auto)
    serialize(Serializer& serializer,
              bool        value) noexcept(noexcept(serializer.serialize_bool(value))) {
        return serializer.serialize_bool(value);
    }
};

template<>
struct Impl<serde::Deserialize, bool> {
    template<typename Deserializer>
    static decltype(auto)
    deserialize(Deserializer& deserializer) noexcept(noexcept(deserializer.deserialize_bool())) {
        return deserializer.deserialize_bool();
    }
};

template<num::SignedInteger T>
    requires(sizeof(T) <= sizeof(i64))
struct Impl<serde::Serialize, T> {
    template<typename Serializer>
    static decltype(auto)
    serialize(Serializer& serializer,
              T value) noexcept(noexcept(serializer.serialize_i64(rstd::as_cast<i64>(value)))) {
        return serializer.serialize_i64(rstd::as_cast<i64>(value));
    }
};

template<num::UnsignedInteger T>
    requires(sizeof(T) <= sizeof(u64))
struct Impl<serde::Serialize, T> {
    template<typename Serializer>
    static decltype(auto)
    serialize(Serializer& serializer,
              T value) noexcept(noexcept(serializer.serialize_u64(rstd::as_cast<u64>(value)))) {
        return serializer.serialize_u64(rstd::as_cast<u64>(value));
    }
};

template<num::SignedInteger T>
    requires(sizeof(T) <= sizeof(i64))
struct Impl<serde::Deserialize, T> {
    template<typename D>
    static constexpr bool decode_nothrow = requires(D& source) {
        requires serde::error_transfer_nothrow<typename D::error_type>;
        { source.deserialize_i64() } noexcept -> mtp::same_as<Result<i64, typename D::error_type>>;
        {
            source.invalid_value(mtp::declval<ref<str>>())
        } noexcept -> mtp::same_as<typename D::error_type>;
        { rstd::try_from<T>(mtp::declval<i64>()) } noexcept;
    };

    template<typename Deserializer>
    static auto deserialize(Deserializer& deserializer) noexcept(decode_nothrow<Deserializer>)
        -> Result<T, typename Deserializer::error_type> {
        auto value = deserializer.deserialize_i64();
        if (value.is_err()) return Err(rstd::move(value).unwrap_err_unchecked());
        auto converted = rstd::try_from<T>(rstd::move(value).unwrap_unchecked());
        if (converted.is_err()) {
            return Err(deserializer.invalid_value("integer out of range"_str));
        }
        return Ok(rstd::move(converted).unwrap_unchecked());
    }
};

template<num::UnsignedInteger T>
    requires(sizeof(T) <= sizeof(u64))
struct Impl<serde::Deserialize, T> {
    template<typename D>
    static constexpr bool decode_nothrow = requires(D& source) {
        requires serde::error_transfer_nothrow<typename D::error_type>;
        { source.deserialize_u64() } noexcept -> mtp::same_as<Result<u64, typename D::error_type>>;
        {
            source.invalid_value(mtp::declval<ref<str>>())
        } noexcept -> mtp::same_as<typename D::error_type>;
        { rstd::try_from<T>(mtp::declval<u64>()) } noexcept;
    };

    template<typename Deserializer>
    static auto deserialize(Deserializer& deserializer) noexcept(decode_nothrow<Deserializer>)
        -> Result<T, typename Deserializer::error_type> {
        auto value = deserializer.deserialize_u64();
        if (value.is_err()) return Err(rstd::move(value).unwrap_err_unchecked());
        auto converted = rstd::try_from<T>(rstd::move(value).unwrap_unchecked());
        if (converted.is_err()) {
            return Err(deserializer.invalid_value("integer out of range"_str));
        }
        return Ok(rstd::move(converted).unwrap_unchecked());
    }
};

template<num::Float T>
struct Impl<serde::Serialize, T> {
    template<typename Serializer>
    static decltype(auto)
    serialize(Serializer& serializer,
              T value) noexcept(noexcept(serializer.serialize_f64(rstd::as_cast<f64>(value)))) {
        return serializer.serialize_f64(rstd::as_cast<f64>(value));
    }
};

template<num::Float T>
struct Impl<serde::Deserialize, T> {
    template<typename D>
    static constexpr bool decode_nothrow = requires(D& source) {
        requires serde::error_transfer_nothrow<typename D::error_type>;
        { source.deserialize_f64() } noexcept -> mtp::same_as<Result<f64, typename D::error_type>>;
        requires ! mtp::same_as<T, f32> || requires {
            {
                source.invalid_value(mtp::declval<ref<str>>())
            } noexcept -> mtp::same_as<typename D::error_type>;
        };
    };

    template<typename Deserializer>
    static auto deserialize(Deserializer& deserializer) noexcept(decode_nothrow<Deserializer>)
        -> Result<T, typename Deserializer::error_type> {
        auto value = deserializer.deserialize_f64();
        if (value.is_err()) return Err(rstd::move(value).unwrap_err_unchecked());
        auto source = rstd::move(value).unwrap_unchecked();
        if constexpr (mtp::same_as<T, f32>) {
            constexpr auto limit = rstd::as_cast<f64>(f32::MAX);
            if (source.is_finite() && (source < -limit || source > limit))
                return Err(deserializer.invalid_value("floating point out of range"_str));
        }
        return Ok(rstd::as_cast<T>(source));
    }
};

template<>
struct Impl<serde::Serialize, String> {
    template<typename Serializer>
    static decltype(auto)
    serialize(Serializer&   serializer,
              const String& value) noexcept(noexcept(serializer.serialize_string(value.as_str()))) {
        return serializer.serialize_string(value.as_str());
    }
};

template<>
struct Impl<serde::Deserialize, String> {
    template<typename Deserializer>
    static decltype(auto)
    deserialize(Deserializer& deserializer) noexcept(noexcept(deserializer.deserialize_string())) {
        return deserializer.deserialize_string();
    }
};

template<>
struct Impl<serde::Serialize, ref<str>> {
    template<typename Serializer>
    static decltype(auto)
    serialize(Serializer& serializer,
              ref<str>    value) noexcept(noexcept(serializer.serialize_string(value))) {
        return serializer.serialize_string(value);
    }
};

} // namespace rstd
