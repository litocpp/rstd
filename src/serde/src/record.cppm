export module rstd.serde:record;
export import :containers;

using namespace rstd::prelude;
using namespace rstd::literals;
using ::alloc::string::String;
using ::alloc::vec::Vec;

export namespace rstd::serde
{

enum class UnknownFieldPolicy : rstd::uint8_t
{
    Reject,
    Ignore,
};

struct DeclaredRecordPolicy {
    UnknownFieldPolicy value;
};

template<typename D>
concept InternalVariantDeserializer = Deserializer<D> && requires(D& source, ref<str> tag) {
    typename decltype(source.begin_internal_enum(tag, UnknownFieldPolicy::Ignore))::value_type;
    requires EnumAccess<typename decltype(source.begin_internal_enum(
        tag, UnknownFieldPolicy::Ignore))::value_type>;
    {
        source.begin_internal_enum(tag, UnknownFieldPolicy::Ignore)
    } -> mtp::same_as<Result<typename decltype(source.begin_internal_enum(
                                 tag, UnknownFieldPolicy::Ignore))::value_type,
                             typename D::error_type>>;
};

template<typename D>
concept AdjacentVariantDeserializer =
    Deserializer<D> && requires(D& source, ref<str> tag, ref<str> content) {
        typename decltype(source.begin_adjacent_enum(
            tag, content, UnknownFieldPolicy::Ignore))::value_type;
        requires EnumAccess<typename decltype(source.begin_adjacent_enum(
            tag, content, UnknownFieldPolicy::Ignore))::value_type>;
        {
            source.begin_adjacent_enum(tag, content, UnknownFieldPolicy::Ignore)
        } -> mtp::same_as<Result<typename decltype(source.begin_adjacent_enum(
                                     tag, content, UnknownFieldPolicy::Ignore))::value_type,
                                 typename D::error_type>>;
    };

template<typename D>
concept HasUnknownFieldPolicy = requires(D& source, UnknownFieldPolicy policy) {
    { source.record_unknown_fields(policy) } -> mtp::same_as<UnknownFieldPolicy>;
};

template<typename D>
inline constexpr bool unknown_policy_nothrow = [] {
    if constexpr (HasUnknownFieldPolicy<D>)
        return noexcept(
            mtp::declval<D&>().record_unknown_fields(mtp::declval<UnknownFieldPolicy&>()));
    else
        return true;
}();

template<typename D>
auto record_unknown_fields(D&                 source,
                           UnknownFieldPolicy declared) noexcept(unknown_policy_nothrow<D>)
    -> UnknownFieldPolicy {
    if constexpr (HasUnknownFieldPolicy<D>)
        return source.record_unknown_fields(declared);
    else
        return declared;
}

class FieldNames {
    String      canonical_;
    Vec<String> aliases_;

public:
    explicit FieldNames(ref<str> canonical) noexcept(noexcept(String::make(canonical)) &&
                                                     noexcept(Vec<String> {}))
        : canonical_(String::make(canonical)) {}
    FieldNames(ref<str> canonical, slice<ref<str>> aliases) noexcept(
        noexcept(String::make(canonical)) && noexcept(Vec<String>::with_capacity(aliases.len())) &&
        noexcept(aliases_.push(String::make(canonical))))
        : canonical_(String::make(canonical)), aliases_(Vec<String>::with_capacity(aliases.len())) {
        for (auto alias : aliases) aliases_.push(String::make(alias));
    }

    auto canonical() const noexcept [[clang::lifetimebound]] -> ref<str> {
        return canonical_.as_str();
    }
    auto overlaps(const FieldNames& other) const noexcept -> bool {
        if (other.matches(canonical_.as_str())) return true;
        for (const auto& alias : aliases_) {
            if (other.matches(alias.as_str())) return true;
        }
        return false;
    }
    auto matches(ref<str> name) const noexcept -> bool {
        if (name == canonical_.as_str()) return true;
        for (const auto& alias : aliases_) {
            if (name == alias.as_str()) return true;
        }
        return false;
    }
};

template<typename Deserializer, typename Function>
auto deserialize_record(Deserializer& deserializer, Function function)
    -> Result<empty, typename Deserializer::error_type> {
    auto map = deserializer.begin_map();
    if (map.is_err()) return Err(rstd::move(map).unwrap_err_unchecked());
    auto input = rstd::move(map).unwrap_unchecked();
    for (;;) {
        auto key = input.template next_key<String>();
        if (key.is_err()) return Err(rstd::move(key).unwrap_err_unchecked());
        auto optional = rstd::move(key).unwrap_unchecked();
        if (optional.is_none()) break;
        auto name   = rstd::move(optional).unwrap_unchecked();
        auto result = function(name.as_str(), input);
        if (result.is_err()) return Err(rstd::move(result).unwrap_err_unchecked());
    }
    return input.end();
}

template<typename Map, typename T>
inline constexpr bool field_nothrow = requires(Map& map, ref<str> name, const T& value) {
    { map.key(name) } noexcept -> mtp::same_as<Result<empty, typename Map::error_type>>;
    { map.value(value) } noexcept -> mtp::same_as<Result<empty, typename Map::error_type>>;
    requires serde::error_transfer_nothrow<typename Map::error_type>;
};

template<typename Map, typename T>
auto field(Map& map, ref<str> name, const T& value) noexcept(field_nothrow<Map, T>)
    -> Result<empty, typename Map::error_type> {
    auto key = map.key(name);
    if (key.is_err()) return Err(rstd::move(key).unwrap_err_unchecked());
    return map.value(value);
}

template<typename T, typename D, typename M>
inline constexpr bool assign_nothrow = requires(D& source, M& input, Option<T>& target) {
    {
        source.duplicate_field(mtp::declval<ref<str>>())
    } noexcept -> mtp::same_as<typename D::error_type>;
    { input.template next_value<T>() } noexcept -> mtp::same_as<Result<T, typename D::error_type>>;
    {
        target = Some(mtp::declval<Result<T, typename D::error_type>&&>().unwrap_unchecked())
    } noexcept;
    requires serde::error_transfer_nothrow<typename D::error_type>;
};

template<typename T>
class RequiredField {
    FieldNames names_;
    Option<T>  value_;

public:
    explicit RequiredField(ref<str> name) noexcept(noexcept(FieldNames(name))): names_(name) {}
    RequiredField(ref<str>        name,
                  slice<ref<str>> aliases) noexcept(noexcept(FieldNames(name, aliases)))
        : names_(name, aliases) {}

    auto matches(ref<str> name) const noexcept -> bool { return names_.matches(name); }
    auto names() const noexcept [[clang::lifetimebound]] -> const FieldNames& { return names_; }

    template<typename Deserializer, typename Map>
    auto assign(Deserializer& deserializer, Map& map) noexcept(assign_nothrow<T, Deserializer, Map>)
        -> Result<empty, typename Deserializer::error_type> {
        if (value_.is_some()) return Err(deserializer.duplicate_field(names_.canonical()));
        auto value = map.template next_value<T>();
        if (value.is_err()) return Err(rstd::move(value).unwrap_err_unchecked());
        value_ = Some(rstd::move(value).unwrap_unchecked());
        return Ok(empty {});
    }

private:
    template<class D>
    static constexpr bool take_nothrow = requires(D& source, Option<T>& value) {
        {
            source.missing_field(mtp::declval<ref<str>>())
        } noexcept -> mtp::same_as<typename D::error_type>;
        { Ok(rstd::move(value).unwrap_unchecked()) } noexcept;
        requires serde::error_transfer_nothrow<typename D::error_type>;
    };

public:
    template<typename Deserializer>
    auto take(Deserializer& deserializer) noexcept(take_nothrow<Deserializer>)
        -> Result<T, typename Deserializer::error_type> {
        if (value_.is_none()) return Err(deserializer.missing_field(names_.canonical()));
        return Ok(rstd::move(value_).unwrap_unchecked());
    }
};

template<typename T>
class OptionalField {
    FieldNames names_;
    Option<T>  value_;
    bool       present_ {};

public:
    explicit OptionalField(ref<str> name) noexcept(noexcept(FieldNames(name))): names_(name) {}
    OptionalField(ref<str>        name,
                  slice<ref<str>> aliases) noexcept(noexcept(FieldNames(name, aliases)))
        : names_(name, aliases) {}

    auto matches(ref<str> name) const noexcept -> bool { return names_.matches(name); }
    auto names() const noexcept [[clang::lifetimebound]] -> const FieldNames& { return names_; }

    template<typename Deserializer, typename Map>
    auto assign(Deserializer& deserializer, Map& map) noexcept(assign_nothrow<T, Deserializer, Map>)
        -> Result<empty, typename Deserializer::error_type> {
        if (present_) return Err(deserializer.duplicate_field(names_.canonical()));
        auto value = map.template next_value<T>();
        if (value.is_err()) return Err(rstd::move(value).unwrap_err_unchecked());
        value_   = Some(rstd::move(value).unwrap_unchecked());
        present_ = true;
        return Ok(empty {});
    }

    auto take() noexcept(mtp::noex_move_v<Option<T>>) -> Option<T> { return rstd::move(value_); }
};

template<typename T>
class DefaultedField {
    FieldNames names_;
    Option<T>  value_;
    T          default_;

public:
    DefaultedField(ref<str> name,
                   T default_value) noexcept(noexcept(FieldNames(name)) && mtp::noex_move_v<T>)
        : names_(name), default_(rstd::move(default_value)) {}
    DefaultedField(ref<str> name, slice<ref<str>> aliases, T default_value) noexcept(
        noexcept(FieldNames(name, aliases)) && mtp::noex_move_v<T>)
        : names_(name, aliases), default_(rstd::move(default_value)) {}

    auto matches(ref<str> name) const noexcept -> bool { return names_.matches(name); }
    auto names() const noexcept [[clang::lifetimebound]] -> const FieldNames& { return names_; }

    template<typename Deserializer, typename Map>
    auto assign(Deserializer& deserializer, Map& map) noexcept(assign_nothrow<T, Deserializer, Map>)
        -> Result<empty, typename Deserializer::error_type> {
        if (value_.is_some()) return Err(deserializer.duplicate_field(names_.canonical()));
        auto value = map.template next_value<T>();
        if (value.is_err()) return Err(rstd::move(value).unwrap_err_unchecked());
        value_ = Some(rstd::move(value).unwrap_unchecked());
        return Ok(empty {});
    }

    auto take() noexcept(noexcept(rstd::move(value_).unwrap_unchecked())) -> T {
        if (value_.is_some()) return rstd::move(value_).unwrap_unchecked();
        return rstd::move(default_);
    }
};

template<typename T, auto Factory>
class DefaultFactoryField : public OptionalField<T> {
    static_assert(
        requires { T(Factory()); },
        "serde default factory must construct its field type without arguments");

public:
    using OptionalField<T>::OptionalField;

    auto take() noexcept(noexcept(OptionalField<T>::take()) &&
                         noexcept(mtp::declval<Option<T>&&>().unwrap_unchecked()) &&
                         noexcept(T(Factory()))) -> T {
        auto value = OptionalField<T>::take();
        if (value.is_some()) return rstd::move(value).unwrap_unchecked();
        return T(Factory());
    }
};

template<typename Field, typename Deserializer, typename Map>
concept RecordField = requires(Field&        field,
                               const Field&  const_field,
                               Deserializer& deserializer,
                               Map&          map,
                               ref<str>      name) {
    { const_field.matches(name) } -> mtp::same_as<bool>;
    { const_field.names() } -> mtp::same_as<const FieldNames&>;
    {
        field.assign(deserializer, map)
    } -> mtp::same_as<Result<empty, typename Deserializer::error_type>>;
};

template<typename D, typename... Fields>
inline constexpr bool validation_nothrow = requires(D& source) {
    requires error_transfer_nothrow<typename D::error_type>;
    requires(noexcept(mtp::declval<const Fields&>().names()) && ...);
    requires(mtp::same_as<decltype(mtp::declval<const Fields&>().names()), const FieldNames&> &&
             ...);
    { source.invariant(mtp::declval<ref<str>>()) } noexcept -> mtp::same_as<typename D::error_type>;
};

template<typename Deserializer, typename First, typename... Rest>
auto validate_record_fields(
    Deserializer& deserializer,
    const First&  first,
    const Rest&... rest) noexcept(validation_nothrow<Deserializer, First, Rest...>)
    -> Result<empty, typename Deserializer::error_type> {
    if constexpr (sizeof...(Rest) > 0) {
        if ((first.names().overlaps(rest.names()) || ...)) {
            return Err(deserializer.invariant("record field names overlap"_str));
        }
        return validate_record_fields(deserializer, rest...);
    }
    return Ok(empty {});
}

template<typename D, typename M, typename Field>
inline constexpr bool record_field_nothrow =
    requires(Field& field, D& source, M& map, ref<str> key) {
        { field.matches(key) } noexcept -> mtp::same_as<bool>;
        {
            field.assign(source, map)
        } noexcept -> mtp::same_as<Result<empty, typename D::error_type>>;
        requires serde::error_transfer_nothrow<typename D::error_type>;
    };

template<typename Deserializer, typename Map, typename First, typename... Rest>
auto assign_record_field(Deserializer& deserializer,
                         Map&          map,
                         ref<str>      name,
                         First&        first,
                         Rest&... rest) noexcept(record_field_nothrow<Deserializer, Map, First> &&
                                                 (record_field_nothrow<Deserializer, Map, Rest> &&
                                                  ...))
    -> Result<bool, typename Deserializer::error_type> {
    if (first.matches(name)) {
        auto assigned = first.assign(deserializer, map);
        if (assigned.is_err()) return Err(rstd::move(assigned).unwrap_err_unchecked());
        return Ok(true);
    }
    if constexpr (sizeof...(Rest) > 0) {
        return assign_record_field(deserializer, map, name, rest...);
    }
    return Ok(false);
}

template<typename D, typename... Fields>
inline constexpr bool record_nothrow = requires(D&                    source,
                                                typename D::map_type& input,
                                                const String&         name) {
    requires validation_nothrow<D, Fields...>;
    requires(record_field_nothrow<D, typename D::map_type, Fields> && ...);
    {
        source.begin_map()
    } noexcept -> mtp::same_as<Result<typename D::map_type, typename D::error_type>>;
    {
        mtp::declval<Result<typename D::map_type, typename D::error_type>&&>().unwrap_unchecked()
    } noexcept;
    {
        input.template next_key<String>()
    } noexcept -> mtp::same_as<Result<Option<String>, typename D::error_type>>;
    { source.unknown_field(name.as_str()) } noexcept -> mtp::same_as<typename D::error_type>;
    { input.ignore_value() } noexcept -> mtp::same_as<Result<empty, typename D::error_type>>;
    { input.end() } noexcept -> mtp::same_as<Result<empty, typename D::error_type>>;
};

template<typename Deserializer, typename... Fields>
    requires(sizeof...(Fields) > 0) &&
            (RecordField<Fields, Deserializer, typename Deserializer::map_type> && ...)
auto deserialize_record(Deserializer&        deserializer,
                        DeclaredRecordPolicy declared,
                        Fields&... fields) noexcept(record_nothrow<Deserializer, Fields...>)
    -> Result<empty, typename Deserializer::error_type> {
    auto policy = declared.value;
    auto valid  = validate_record_fields(deserializer, fields...);
    if (valid.is_err()) return Err(rstd::move(valid).unwrap_err_unchecked());
    auto map = deserializer.begin_map();
    if (map.is_err()) return Err(rstd::move(map).unwrap_err_unchecked());
    auto input = rstd::move(map).unwrap_unchecked();
    for (;;) {
        auto key = input.template next_key<String>();
        if (key.is_err()) return Err(rstd::move(key).unwrap_err_unchecked());
        auto optional = rstd::move(key).unwrap_unchecked();
        if (optional.is_none()) break;
        auto name    = rstd::move(optional).unwrap_unchecked();
        auto handled = assign_record_field(deserializer, input, name.as_str(), fields...);
        if (handled.is_err()) return Err(rstd::move(handled).unwrap_err_unchecked());
        if (*handled) continue;
        if (policy == UnknownFieldPolicy::Reject) {
            return Err(deserializer.unknown_field(name.as_str()));
        }
        auto ignored = input.ignore_value();
        if (ignored.is_err()) return Err(rstd::move(ignored).unwrap_err_unchecked());
    }
    return input.end();
}

template<typename Deserializer, typename... Fields>
    requires(sizeof...(Fields) > 0) &&
            (RecordField<Fields, Deserializer, typename Deserializer::map_type> && ...)
auto deserialize_record(Deserializer&      deserializer,
                        UnknownFieldPolicy policy,
                        Fields&... fields) noexcept(unknown_policy_nothrow<Deserializer> &&
                                                    record_nothrow<Deserializer, Fields...>)
    -> Result<empty, typename Deserializer::error_type> {
    return deserialize_record(deserializer,
                              DeclaredRecordPolicy { record_unknown_fields(deserializer, policy) },
                              fields...);
}

template<typename Payload>
class TaggedEnumAccess {
    String             variant_;
    Payload            payload_;
    UnknownFieldPolicy unknown_;
    bool               consumed_ {};

public:
    using error_type = typename Payload::error_type;

    TaggedEnumAccess(String variant, Payload payload, UnknownFieldPolicy unknown)
        : variant_(rstd::move(variant)), payload_(rstd::move(payload)), unknown_(unknown) {}

    auto variant() const noexcept [[clang::lifetimebound]] -> ref<str> { return variant_.as_str(); }

    auto unit() -> Result<empty, error_type> {
        if (consumed_) return Err(payload_.invariant("enum already consumed"_str));
        consumed_ = true;
        if (! payload_.is_present()) return Ok(empty {});
        auto source = payload_.deserializer(unknown_);
        auto result = [&]() -> Result<empty, error_type> {
            if (! payload_.is_internal()) return payload_.unit(source);
            return deserialize_record(source,
                                      [&](ref<str> name, auto& map) -> Result<empty, error_type> {
                                          if (unknown_ == UnknownFieldPolicy::Reject)
                                              return Err(source.unknown_field(name));
                                          return map.ignore_value();
                                      });
        }();
        if (result.is_err()) return result;
        return payload_.end(source);
    }

    template<typename T>
    auto value() -> Result<T, error_type> {
        if (consumed_) return Err(payload_.invariant("enum already consumed"_str));
        consumed_ = true;
        if (! payload_.is_present()) return Err(payload_.missing_value());
        auto source = payload_.deserializer(unknown_);
        auto result = serde::deserialize<T>(source);
        if (result.is_err()) return result;
        auto ended = payload_.end(source);
        if (ended.is_err()) return Err(rstd::move(ended).unwrap_err_unchecked());
        return result;
    }
};

} // namespace rstd::serde
