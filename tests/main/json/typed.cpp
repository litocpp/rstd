#include <rstd/test/gtest.hpp>
#include <string>

import rstd.json;

using namespace rstd::literals;
using ::alloc::string::String;
using ::alloc::vec::Vec;

namespace
{

struct JsonConfig {
    String               name;
    Vec<rstd::u64>       ports;
    rstd::Option<String> note;
};

struct DeferredJson {
    rstd::json::CapturedValue value;
};

struct MovedJsonMap {
    Vec<rstd::u64> values;
};

auto text(const String& value) -> std::string {
    [[unsafe]] {
        return { reinterpret_cast<const char*>(value.as_raw_ptr()), value.len().to_primitive() };
    }
}

} // namespace

template<>
struct rstd::Impl<rstd::serde::Serialize, JsonConfig> {
    template<typename Serializer>
    static auto serialize(Serializer& serializer, const JsonConfig& value) ->
        typename Serializer::result_type {
        auto map = serializer.begin_map(rstd::usize(3));
        if (map.is_err()) return rstd::Err(rstd::move(map).unwrap_err_unchecked());
        auto output = rstd::move(map).unwrap_unchecked();
        auto name   = rstd::serde::field(output, "name"_str, value.name);
        if (name.is_err()) return rstd::Err(rstd::move(name).unwrap_err_unchecked());
        auto ports = rstd::serde::field(output, "ports"_str, value.ports);
        if (ports.is_err()) return rstd::Err(rstd::move(ports).unwrap_err_unchecked());
        auto note = rstd::serde::field(output, "note"_str, value.note);
        if (note.is_err()) return rstd::Err(rstd::move(note).unwrap_err_unchecked());
        return output.end();
    }
};

template<>
struct rstd::Impl<rstd::serde::Deserialize, JsonConfig> {
    template<typename Deserializer>
    static auto deserialize(Deserializer& deserializer)
        -> rstd::Result<JsonConfig, typename Deserializer::error_type> {
        auto map = deserializer.begin_map();
        if (map.is_err()) return rstd::Err(rstd::move(map).unwrap_err_unchecked());
        auto input = rstd::move(map).unwrap_unchecked();
        auto name  = rstd::Option<String>();
        auto ports = rstd::Option<Vec<rstd::u64>>();
        auto note  = rstd::Option<rstd::Option<String>>();
        for (;;) {
            auto key = input.template next_key<String>();
            if (key.is_err()) return rstd::Err(rstd::move(key).unwrap_err_unchecked());
            auto optional = rstd::move(key).unwrap_unchecked();
            if (optional.is_none()) break;
            auto key_value = rstd::move(optional).unwrap_unchecked();
            if (key_value.as_str() == "name"_str) {
                if (name.is_some()) return rstd::Err(deserializer.duplicate_field("name"_str));
                auto value = input.template next_value<String>();
                if (value.is_err()) return rstd::Err(rstd::move(value).unwrap_err_unchecked());
                name = rstd::Some(rstd::move(value).unwrap_unchecked());
            } else if (key_value.as_str() == "ports"_str) {
                if (ports.is_some()) return rstd::Err(deserializer.duplicate_field("ports"_str));
                auto value = input.template next_value<Vec<rstd::u64>>();
                if (value.is_err()) return rstd::Err(rstd::move(value).unwrap_err_unchecked());
                ports = rstd::Some(rstd::move(value).unwrap_unchecked());
            } else if (key_value.as_str() == "note"_str) {
                if (note.is_some()) return rstd::Err(deserializer.duplicate_field("note"_str));
                auto value = input.template next_value<rstd::Option<String>>();
                if (value.is_err()) return rstd::Err(rstd::move(value).unwrap_err_unchecked());
                note = rstd::Some(rstd::move(value).unwrap_unchecked());
            } else {
                return rstd::Err(deserializer.unknown_field(key_value.as_str()));
            }
        }
        auto end = input.end();
        if (end.is_err()) return rstd::Err(rstd::move(end).unwrap_err_unchecked());
        if (name.is_none()) return rstd::Err(deserializer.missing_field("name"_str));
        if (ports.is_none()) return rstd::Err(deserializer.missing_field("ports"_str));
        if (note.is_none()) note = rstd::Some(rstd::None<String>());
        return rstd::Ok(JsonConfig { rstd::move(name).unwrap_unchecked(),
                                     rstd::move(ports).unwrap_unchecked(),
                                     rstd::move(note).unwrap_unchecked() });
    }
};

template<>
struct rstd::Impl<rstd::serde::Deserialize, DeferredJson> {
    template<typename Deserializer>
    static auto deserialize(Deserializer& source)
        -> rstd::Result<DeferredJson, typename Deserializer::error_type> {
        auto value = source.capture_value();
        if (value.is_err()) return rstd::Err(rstd::move(value).unwrap_err_unchecked());
        return rstd::Ok(DeferredJson { rstd::move(value).unwrap_unchecked() });
    }
};

template<>
struct rstd::Impl<rstd::serde::Deserialize, MovedJsonMap> {
    template<typename Deserializer>
    static auto deserialize(Deserializer& source)
        -> rstd::Result<MovedJsonMap, typename Deserializer::error_type> {
        auto begun = source.begin_map();
        if (begun.is_err()) return rstd::Err(rstd::move(begun).unwrap_err_unchecked());
        auto original = rstd::move(begun).unwrap_unchecked();
        auto key      = original.template next_key<String>();
        if (key.is_err()) return rstd::Err(rstd::move(key).unwrap_err_unchecked());
        if (key->is_none()) return rstd::Err(source.missing_field("values"_str));
        auto moved  = rstd::move(original);
        auto values = moved.template next_value<Vec<rstd::u64>>();
        if (values.is_err()) return rstd::Err(rstd::move(values).unwrap_err_unchecked());
        auto next = moved.template next_key<String>();
        if (next.is_err()) return rstd::Err(rstd::move(next).unwrap_err_unchecked());
        if (next->is_some()) return rstd::Err(source.unknown_field((**next).as_str()));
        auto ended = moved.end();
        if (ended.is_err()) return rstd::Err(rstd::move(ended).unwrap_err_unchecked());
        return rstd::Ok(MovedJsonMap { rstd::move(values).unwrap_unchecked() });
    }
};

TEST(JsonTyped, ValueAndTextUseTheSameExplicitImpl) {
    auto ports = Vec<rstd::u64>::make();
    ports.push(rstd::u64(80));
    ports.push(rstd::u64(443));
    auto config = JsonConfig { String::make("server"_str), rstd::move(ports), rstd::None() };

    auto value = rstd::json::to_value(config);
    ASSERT_TRUE(value.is_ok());
    auto decoded_value = rstd::json::decode_value<JsonConfig>(*value);
    ASSERT_TRUE(decoded_value.is_ok());
    EXPECT_EQ(decoded_value->name.as_str(), "server"_str);
    EXPECT_EQ(decoded_value->ports.len(), rstd::usize(2));

    auto encoded = rstd::json::encode(config);
    ASSERT_TRUE(encoded.is_ok());
    EXPECT_EQ(text(*encoded), R"({"name":"server","note":null,"ports":[80,443]})");
    auto decoded_text = rstd::json::decode<JsonConfig>(encoded->as_str());
    ASSERT_TRUE(decoded_text.is_ok());
    EXPECT_EQ(decoded_text->ports[rstd::usize(1)], rstd::u64(443));
}

TEST(JsonTyped, SharedPathsKeepOwnedNamesAndIndependentBranches) {
    auto name    = String::make("tracks"_str);
    auto path    = rstd::serde::DataPath().with_field(name.as_str());
    auto shared  = path.clone();
    auto indexed = path.with_index(rstd::usize(3));
    auto keyed   = shared.with_map_key("title"_str);
    auto variant = shared.with_variant("Song"_str);
    name.clear();
    path = rstd::serde::DataPath();
    EXPECT_TRUE(path.segments().is_empty());
    ASSERT_EQ(shared.segments().len(), rstd::usize(1));
    EXPECT_EQ(shared.segments()[rstd::usize()].name().unwrap(), "tracks"_str);
    ASSERT_EQ(indexed.segments().len(), rstd::usize(2));
    EXPECT_EQ(indexed.segments()[rstd::usize(1)].index(), rstd::usize(3));
    ASSERT_EQ(keyed.segments().len(), rstd::usize(2));
    EXPECT_EQ(keyed.segments()[rstd::usize(1)].name().unwrap(), "title"_str);
    ASSERT_EQ(variant.segments().len(), rstd::usize(2));
    EXPECT_EQ(variant.segments()[rstd::usize(1)].name().unwrap(), "Song"_str);
}

TEST(JsonTyped, PathTraceSnapshotsOwnNamesAndPreserveRootAndSegmentKinds) {
    auto saved = [] {
        auto name    = String::make("headers"_str);
        auto root    = rstd::serde::PathTrace(rstd::serde::DataPath().with_field("cache"_str));
        auto field   = root.with_field(name.as_str());
        auto indexed = field.with_index(rstd::usize(3));
        auto variant = indexed.with_variant("Ready"_str);
        auto branch  = variant.clone();
        auto keyed   = branch.with_map_key("value"_str);
        return keyed.snapshot();
    }();
    auto path = saved.segments();
    ASSERT_EQ(path.len(), rstd::usize(5));
    EXPECT_EQ(path[rstd::usize()].name().unwrap(), "cache"_str);
    EXPECT_EQ(path[rstd::usize(1)].kind(), rstd::serde::PathSegmentKind::Field);
    EXPECT_EQ(path[rstd::usize(1)].name().unwrap(), "headers"_str);
    EXPECT_EQ(path[rstd::usize(2)].index(), rstd::usize(3));
    EXPECT_EQ(path[rstd::usize(3)].kind(), rstd::serde::PathSegmentKind::Variant);
    EXPECT_EQ(path[rstd::usize(3)].name().unwrap(), "Ready"_str);
    EXPECT_EQ(path[rstd::usize(4)].kind(), rstd::serde::PathSegmentKind::MapKey);
    EXPECT_EQ(path[rstd::usize(4)].name().unwrap(), "value"_str);
}

TEST(JsonTyped, NestedErrorsRetainCallerRootAfterInputDestruction) {
    auto result = [] {
        auto input = String::make(R"({"name":"server","ports":[80,"https"],"note":null})"_str);
        auto dom   = rstd::json::from_str(input.as_str()).unwrap();
        return rstd::json::decode_value<JsonConfig>(
            dom, rstd::serde::DataPath().with_field("cache"_str));
    }();
    ASSERT_TRUE(result.is_err());
    auto error = rstd::move(result).unwrap_err_unchecked();
    auto path  = error.path().segments();
    ASSERT_EQ(path.len(), rstd::usize(3));
    EXPECT_EQ(path[rstd::usize()].name().unwrap(), "cache"_str);
    EXPECT_EQ(path[rstd::usize(1)].name().unwrap(), "ports"_str);
    EXPECT_EQ(path[rstd::usize(2)].index(), rstd::usize(1));
}

TEST(JsonTyped, CapturedValuesSnapshotPathsAndReplayAfterSourceDestruction) {
    auto check = [](Vec<DeferredJson> captures) {
        auto error = [&] {
            auto rejected = captures[rstd::usize()].value.replay();
            EXPECT_TRUE(rstd::serde::deserialize<String>(rejected).is_err());
            auto replay = captures[rstd::usize()].value.replay();
            return rstd::serde::deserialize<JsonConfig>(replay).unwrap_err();
        }();
        captures.clear();
        auto path = error.path().segments();
        ASSERT_EQ(path.len(), rstd::usize(3));
        EXPECT_EQ(path[rstd::usize()].index(), rstd::usize());
        EXPECT_EQ(path[rstd::usize(1)].name().unwrap(), "ports"_str);
        EXPECT_EQ(path[rstd::usize(2)].index(), rstd::usize(1));
    };
    auto input = R"([{"name":"server","ports":[80,"https"],"note":null}])"_str;
    auto dom   = rstd::json::decode<Vec<DeferredJson>>(input);
    ASSERT_TRUE(dom.is_ok());
    check(rstd::move(dom).unwrap_unchecked());
    auto direct = rstd::json::decode_direct<Vec<DeferredJson>>(input);
    ASSERT_TRUE(direct.is_ok());
    check(rstd::move(direct).unwrap_unchecked());
}

TEST(JsonTyped, MovingMapAccessAfterKeyKeepsValuePath) {
    auto check = [](const rstd::serde::Error& error) {
        auto path = error.path().segments();
        ASSERT_EQ(path.len(), rstd::usize(3));
        EXPECT_EQ(path[rstd::usize()].index(), rstd::usize());
        EXPECT_EQ(path[rstd::usize(1)].name().unwrap(), "values"_str);
        EXPECT_EQ(path[rstd::usize(2)].index(), rstd::usize(1));
    };
    auto input = R"([{"values":[80,"https"]}])"_str;
    auto dom   = rstd::json::decode<Vec<MovedJsonMap>>(input);
    ASSERT_TRUE(dom.is_err());
    check(dom.unwrap_err().data_error()->get());
    auto direct = rstd::json::decode_direct<Vec<MovedJsonMap>>(input);
    ASSERT_TRUE(direct.is_err());
    check(direct.unwrap_err());
}

TEST(JsonTyped, SeparatesSyntaxAndDataErrors) {
    auto syntax = rstd::json::decode<JsonConfig>("{"_str);
    ASSERT_TRUE(syntax.is_err());
    EXPECT_TRUE(syntax.unwrap_err().is_syntax());

    auto data =
        rstd::json::decode<JsonConfig>(R"({"name":"server","ports":[80,"https"],"note":null})"_str);
    ASSERT_TRUE(data.is_err());
    auto error = rstd::move(data).unwrap_err_unchecked();
    ASSERT_TRUE(error.is_data());
    auto path = error.data_error()->get().path().segments();
    ASSERT_EQ(path.len(), rstd::usize(2));
    EXPECT_EQ(path[rstd::usize()].name().unwrap(), "ports"_str);
    EXPECT_EQ(path[rstd::usize(1)].index(), rstd::usize(1));
}

TEST(JsonTyped, DirectDecodeBuildsOnlyTheRequestedType) {
    auto decoded = rstd::json::decode_direct<JsonConfig>(
        R"({"name":"server","ports":[80,443],"note":null})"_str);
    ASSERT_TRUE(decoded.is_ok());
    EXPECT_EQ(decoded->name.as_str(), "server"_str);
    ASSERT_EQ(decoded->ports.len(), rstd::usize(2));
    EXPECT_EQ(decoded->ports[rstd::usize(1)], rstd::u64(443));
    EXPECT_TRUE(decoded->note.is_none());

    auto syntax = rstd::json::decode_direct<JsonConfig>("{"_str);
    ASSERT_TRUE(syntax.is_err());
    EXPECT_TRUE(syntax.unwrap_err().source().is_some());

    auto data = rstd::json::decode_direct<JsonConfig>(
        R"({"name":"server","ports":[80,"https"],"note":null})"_str);
    ASSERT_TRUE(data.is_err());
    auto error = rstd::move(data).unwrap_err_unchecked();
    auto path  = error.path().segments();
    ASSERT_EQ(path.len(), rstd::usize(2));
    EXPECT_EQ(path[rstd::usize()].name().unwrap(), "ports"_str);
    EXPECT_EQ(path[rstd::usize(1)].index(), rstd::usize(1));
}

TEST(JsonTyped, DirectTuplesConsumeClosingDelimitersWithoutSentinelReads) {
    using Pair = rstd::tuple<String, String>;
    auto pairs = rstd::json::decode_direct<Vec<Pair>>(R"([["first","one"],["second","two"]])"_str);
    ASSERT_TRUE(pairs.is_ok());
    ASSERT_EQ(pairs->len(), rstd::usize(2));
    EXPECT_EQ(rstd::get<0>((*pairs)[rstd::usize()]), "first"_str);
    EXPECT_EQ(rstd::get<1>((*pairs)[rstd::usize(1)]), "two"_str);

    using Nested = rstd::tuple<rstd::tuple<>, rstd::tuple<rstd::u64>>;
    auto nested  = rstd::json::decode_direct<Nested>("[[],[7]]"_str);
    ASSERT_TRUE(nested.is_ok());
    EXPECT_EQ(rstd::get<0>(rstd::get<1>(*nested)), rstd::u64(7));
    EXPECT_TRUE(rstd::json::decode_direct<rstd::tuple<>>("[]"_str).is_ok());
    EXPECT_TRUE(rstd::json::decode_direct<rstd::tuple<>>("[null]"_str).is_err());
    for (auto input : { "[]"_str,
                        R"(["one"])"_str,
                        R"(["one","two","extra"])"_str,
                        R"(["one","two",])"_str,
                        R"(["one","two")"_str,
                        R"(["one","two"})"_str,
                        R"(["one","two"] null)"_str })
        EXPECT_TRUE(rstd::json::decode_direct<Pair>(input).is_err());
}

TEST(JsonTyped, DirectEncodeStreamsExplicitFields) {
    auto ports = Vec<rstd::u64>::make();
    ports.push(rstd::u64(80));
    ports.push(rstd::u64(443));
    auto config = JsonConfig { String::make("server"_str), rstd::move(ports), rstd::None() };

    auto encoded = rstd::json::encode_direct(config);
    ASSERT_TRUE(encoded.is_ok());
    EXPECT_EQ(text(*encoded), R"({"name":"server","ports":[80,443],"note":null})");

    auto decoded = rstd::json::decode_direct<JsonConfig>(encoded->as_str());
    ASSERT_TRUE(decoded.is_ok());
    EXPECT_EQ(decoded->name.as_str(), "server"_str);
    EXPECT_EQ(decoded->ports[rstd::usize(1)], rstd::u64(443));
    EXPECT_TRUE(decoded->note.is_none());
}

TEST(JsonTyped, MissingAndUnknownFieldsAreOwnedByExplicitImpl) {
    auto missing = rstd::json::decode<JsonConfig>(R"({"ports":[]})"_str);
    ASSERT_TRUE(missing.is_err());
    EXPECT_EQ(missing.unwrap_err().data_error()->get().kind(),
              rstd::serde::ErrorKind::MissingField);

    auto unknown =
        rstd::json::decode<JsonConfig>(R"({"name":"server","ports":[],"extra":true})"_str);
    ASSERT_TRUE(unknown.is_err());
    EXPECT_EQ(unknown.unwrap_err().data_error()->get().kind(),
              rstd::serde::ErrorKind::UnknownField);
}
TEST(JsonTyped, DynamicValuesComposeWithTypedMaps) {
    auto input =
        R"({"data":{"integer":18446744073709551615,"values":[null,true,-3,0.5,"text"]}})"_str;
    auto decoded = rstd::json::decode_direct<rstd::json::Map>(input);
    ASSERT_TRUE(decoded.is_ok());
    auto& value = decoded->get("data"_str).unwrap().get();
    EXPECT_TRUE(value.get("integer"_str)->get().as_u64().unwrap() == rstd::u64::MAX);
    auto encoded = rstd::json::encode_direct(*decoded);
    ASSERT_TRUE(encoded.is_ok());
    auto roundtrip = rstd::json::from_str(encoded->as_str()).unwrap();
    EXPECT_TRUE(roundtrip == rstd::json::from_str(input).unwrap());
    auto dom = rstd::json::decode_value<rstd::json::Map>(roundtrip);
    ASSERT_TRUE(dom.is_ok());
    EXPECT_TRUE(rstd::json::to_value(*dom).unwrap() == roundtrip);
    EXPECT_TRUE(rstd::json::decode_direct<rstd::json::Value>("[0] trailing"_str).is_err());
    EXPECT_TRUE(
        rstd::json::decode_direct<rstd::json::Value>("[[0]]"_str, { .max_depth = rstd::usize(1) })
            .is_err());
    EXPECT_TRUE(rstd::json::decode_direct<rstd::json::Value>(R"({"x":1,"x":2})"_str,
                                                             { .reject_duplicate_keys = true })
                    .is_err());
}

namespace
{
struct NestedJson {
    rstd::json::Value payload;
};
constexpr auto rstd_serde_definition(NestedJson*) {
    using namespace rstd::serde;
    return RecordDefinition<NestedJson,
                            "NestedJson",
                            Direction::Both,
                            UnknownFieldPolicy::Reject,
                            Member<&NestedJson::payload, "payload">> {};
}
static_assert(noexcept(rstd::json::from_str(rstd::mtp::declval<rstd::ref<rstd::str>>())) ==
              ! rstd::panic_::can_unwind);
static_assert(noexcept(rstd::json::decode<Vec<NestedJson>>(
                  rstd::mtp::declval<rstd::ref<rstd::str>>())) == ! rstd::panic_::can_unwind);
static_assert(
    ! noexcept(rstd::json::decode<JsonConfig>(rstd::mtp::declval<rstd::ref<rstd::str>>())));
static_assert(noexcept(rstd::json::to_value(rstd::mtp::declval<const Vec<NestedJson>&>())) ==
              ! rstd::panic_::can_unwind);
static_assert(noexcept(rstd::json::decode_value<Vec<NestedJson>>(
                  rstd::mtp::declval<const rstd::json::Value&>())) == ! rstd::panic_::can_unwind);
static_assert(noexcept(rstd::json::decode_value<Vec<NestedJson>>(
                  rstd::mtp::declval<const rstd::json::Value&>(),
                  rstd::serde::DataPath {})) == ! rstd::panic_::can_unwind);
static_assert(! noexcept(rstd::json::to_value(rstd::mtp::declval<const JsonConfig&>())));
static_assert(! noexcept(
    rstd::json::decode_value<JsonConfig>(rstd::mtp::declval<const rstd::json::Value&>())));
struct JsonArrayProbe {
    rstd::json::Array items;
};
} // namespace
template<>
struct rstd::Impl<rstd::serde::Serialize, JsonArrayProbe> {
    template<typename S>
    static auto serialize(S& sink, const JsonArrayProbe& probe) -> typename S::result_type {
        static_assert(
            noexcept(rstd::serde::serialize(sink, rstd::mtp::declval<const Vec<NestedJson>&>())) ==
            ! rstd::panic_::can_unwind);
        static_assert(noexcept(rstd::serde::serialize(sink, probe.items)) ==
                      ! rstd::panic_::can_unwind);
        static_assert(noexcept(rstd::serde::serialize(
                          sink, rstd::mtp::declval<const rstd::json::Value&>())) ==
                      ! rstd::panic_::can_unwind);
        return rstd::serde::serialize(sink, probe.items);
    }
};
template<>
struct rstd::Impl<rstd::serde::Deserialize, JsonArrayProbe> {
    template<typename D>
    static auto deserialize(D& input) -> rstd::Result<JsonArrayProbe, typename D::error_type> {
        static_assert(noexcept(rstd::serde::deserialize<Vec<NestedJson>>(input)) ==
                      ! rstd::panic_::can_unwind);
        auto items = rstd::serde::deserialize<rstd::json::Array>(input);
        if (items.is_err()) return rstd::Err(items.unwrap_err());
        return rstd::Ok(JsonArrayProbe { rstd::move(items).unwrap() });
    }
};
TEST(JsonTyped, EmbeddedValuesKeepIndependentNestedStorage) {
    auto input    = R"({"items":[null,true,-2,18446744073709551615,-0.0,{"nested":"text"}]})"_str;
    auto original = rstd::json::from_str(input).unwrap();
    JsonArrayProbe probe {};
    probe.items.push(original.clone());
    auto array = rstd::json::to_value(probe).unwrap();
    EXPECT_TRUE(rstd::json::decode_value<JsonArrayProbe>(array).unwrap().items[0_usize] ==
                original);
    auto copy = rstd::json::to_value(original).unwrap();
    EXPECT_TRUE(copy == original);
    EXPECT_TRUE(array[0_usize] == original);
    copy["items"_str][5_usize]["nested"_str] = rstd::json::Value::Null();
    array[0_usize]["items"_str][0_usize]     = rstd::json::Value::Bool(false);
    EXPECT_TRUE(original == rstd::json::from_str(input).unwrap());
    EXPECT_TRUE(probe.items[0_usize] == original);
    EXPECT_TRUE(copy["items"_str][3_usize].as_u64().unwrap() == rstd::u64::MAX);
    EXPECT_TRUE(copy["items"_str][4_usize].as_number()->get().is_f64());
}

namespace
{
struct MixedSlots {
    String      key;
    rstd::u64   skipped { 7 };
    Vec<String> entries;
    rstd::u64   count { 3 };
};
constexpr auto rstd_serde_definition(MixedSlots*) {
    using namespace rstd::serde;
    return RecordDefinition<MixedSlots,
                            "MixedSlots",
                            Direction::Both,
                            UnknownFieldPolicy::Reject,
                            Member<&MixedSlots::key, "key">,
                            Member<&MixedSlots::skipped, "skipped", FieldPolicy::Skip>,
                            Member<&MixedSlots::entries, "entries", FieldPolicy::Required, "items">,
                            Member<&MixedSlots::count, "count", FieldPolicy::Defaulted>> {};
}
static_assert(noexcept(rstd::json::to_value(rstd::mtp::declval<const Vec<MixedSlots>&>())) ==
              ! rstd::panic_::can_unwind);
static_assert(noexcept(rstd::mtp::declval<const rstd::json::Map&>().iter()) ==
              ! rstd::panic_::can_unwind);
static_assert(noexcept(rstd::mtp::declval<rstd::json::Map&>().iter_mut()) ==
              ! rstd::panic_::can_unwind);
} // namespace
TEST(JsonTyped, OrderedSlotsSkipFieldsAndPreserveDefaults) {
    auto input = rstd::json::from_str(
                     R"([{"items":["red"],"key":"a"},{"count":2,"key":"b","entries":[]}])"_str)
                     .unwrap();
    auto rows  = rstd::json::decode_value<Vec<MixedSlots>>(input).unwrap();
    EXPECT_EQ(rows[0_usize].skipped, rstd::u64(7));
    EXPECT_EQ(rows[0_usize].count, rstd::u64(3));
    EXPECT_EQ(rows[1_usize].count, rstd::u64(2));
    auto expected =
        rstd::json::from_str(
            R"([{"entries":["red"],"key":"a","count":3},{"count":2,"key":"b","entries":[]}])"_str)
            .unwrap();
    EXPECT_TRUE(rstd::json::to_value(rows).unwrap() == expected);
    input[1_usize]["count"_str] = rstd::json::Value::Null();
    EXPECT_TRUE(rstd::json::decode_value<Vec<MixedSlots>>(input).is_err());
}
