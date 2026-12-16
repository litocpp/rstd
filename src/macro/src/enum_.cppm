export module rstd.macro:enum_;

import std;
import pmacro;
import :derive;
import :enum_syntax;

export namespace rstd::macro
{
struct EnumOutput {
    std::vector<pmacro::TokenSplice> splices;

    auto insert(pmacro::TokenStream tokens) -> std::string {
        auto name = std::format("rstd_enum_splice_{}", splices.size());
        splices.push_back({ name, tokens });
        return name;
    }
};
struct EnumHelper {
    std::string         owner;
    pmacro::TokenStream arguments;
    pmacro::Span        span;
};
auto enum_helper(const EnumAttribute& attribute) -> Checked<EnumHelper> {
    auto args = attribute.arguments;
    if (! args.valid() || args.size() < 3 || args[0].kind() != pmacro::TokenKind::Literal ||
        ! enum_punct(args[1], ","))
        return enum_fail(attribute.span, "helper requires an owner and options");
    auto name = string_literal(args[0].spelling());
    if (! name || name->empty()) return enum_fail(attribute.span, "helper requires an owner name");
    auto options = args.slice(2, args.size());
    if (! options) return enum_fail(attribute.span, "cannot retain the helper options");
    return EnumHelper { *name, *options, attribute.span };
}
auto enum_helpers(const std::vector<EnumAttribute>& attributes)
    -> Checked<std::vector<EnumHelper>> {
    std::vector<EnumHelper> result;
    for (const auto& attribute : attributes) {
        if (attribute.name != "helper") continue;
        auto parsed = enum_helper(attribute);
        if (! parsed) return std::unexpected(parsed.error());
        result.push_back(std::move(*parsed));
    }
    return result;
}
auto enum_has_derive(const EnumDeclaration& declaration, std::string_view name) -> bool {
    return std::ranges::find(declaration.derives, name) != declaration.derives.end();
}
auto enum_foreign(const EnumDeclaration& declaration) -> std::vector<std::string> {
    std::vector<std::string> result;
    for (const auto& trait : declaration.derives)
        if (! trait.starts_with("rstd::")) result.push_back(trait);
    return result;
}
auto enum_template(const EnumDeclaration& declaration) -> std::string {
    if (declaration.parameters.empty()) return {};
    std::string result = "template<";
    for (const auto& parameter : declaration.parameters) {
        if (result.back() != '<') result += ',';
        result += "class " + parameter;
    }
    return result + '>';
}
auto enum_arguments(const EnumDeclaration& declaration) -> std::string {
    if (declaration.parameters.empty()) return {};
    std::string result = "<";
    for (const auto& parameter : declaration.parameters) {
        if (result.back() != '<') result += ',';
        result += parameter;
    }
    return result + '>';
}
auto enum_payload_name(const EnumDeclaration& declaration, const EnumVariant& variant)
    -> std::string {
    return std::format(
        "rstd_enum_{}_{}_{}", declaration.name.size(), declaration.name, variant.name);
}
auto enum_type(const EnumDeclaration& declaration) -> std::string {
    return declaration.name + enum_arguments(declaration);
}
auto enum_payload_type(const EnumDeclaration& declaration, const EnumVariant& variant)
    -> std::string {
    return enum_payload_name(declaration, variant) + enum_arguments(declaration);
}
auto enum_helper_arguments(const std::vector<EnumHelper>& helpers,
                           std::string_view               owner,
                           EnumOutput&                    output) -> std::string {
    std::string result;
    for (const auto& helper : helpers) {
        if (helper.owner != owner) continue;
        if (! result.empty()) result += ',';
        result += output.insert(helper.arguments);
    }
    return result;
}
auto enum_owner_options(const std::vector<EnumAttribute>& attributes,
                        Trait                             trait,
                        Target                            target,
                        pmacro::Context&                  context) -> Checked<Options> {
    auto helpers = enum_helpers(attributes);
    if (! helpers) return std::unexpected(helpers.error());
    std::vector<HelperTokens> inputs;
    for (const auto& helper : *helpers)
        if (matches_helper(trait, helper.owner))
            inputs.push_back({ helper.arguments, enum_source(helper.span) });
    for (const auto& attribute : attributes) {
        std::string code;
        if (trait == Trait::Error) {
            if (attribute.name == "error") {
                const auto args = attribute.arguments;
                if (! args.valid() || args.size() != 1)
                    return enum_fail(attribute.span,
                                     "error requires one format string or transparent");
                if (enum_ident(args[0], "transparent"))
                    code = "transparent";
                else if (args[0].kind() == pmacro::TokenKind::Literal)
                    code = "format(" + std::string(args[0].spelling()) + ')';
                else
                    return enum_fail(attribute.span,
                                     "error requires one format string or transparent");
            } else if (attribute.name == "transparent" || attribute.name == "source" ||
                       attribute.name == "from")
                code = attribute.name;
        } else if (trait == Trait::Display && attribute.name == "display") {
            if (! attribute.arguments.valid() || attribute.arguments.size() != 1 ||
                attribute.arguments[0].kind() != pmacro::TokenKind::Literal)
                return enum_fail(attribute.span, "display requires one format string");
            code = "format(" + std::string(attribute.arguments[0].spelling()) + ')';
        } else if (trait == Trait::Debug && attribute.name == "debug") {
            if (! attribute.arguments.valid())
                return enum_fail(attribute.span, "debug requires options");
            inputs.push_back({ attribute.arguments, enum_source(attribute.span) });
        } else if (comparison(trait) && attribute.name == "cmp") {
            if (! attribute.arguments.valid())
                return enum_fail(attribute.span, "cmp requires options");
            inputs.push_back({ attribute.arguments, enum_source(attribute.span) });
        }
        if (code.empty()) continue;
        auto parsed = context.parse(code);
        if (! parsed) return enum_fail(attribute.span, "cannot read attribute options");
        inputs.push_back({ *parsed, enum_source(attribute.span) });
    }
    auto parsed = options(inputs, trait, target);
    if (! parsed) return std::unexpected(parsed.error());
    if (parsed->variants || ! parsed->units.empty())
        return enum_fail(attributes.empty() ? pmacro::Span {} : attributes.front().span,
                         "declare variants and unit formats in the enum body");
    return parsed;
}
auto enum_validate_attributes(const EnumDeclaration&            declaration,
                              const std::vector<EnumAttribute>& attributes,
                              std::string_view                  scope) -> Checked<bool> {
    for (const auto& attribute : attributes) {
        if (attribute.name == "helper") {
            auto helper = enum_helper(attribute);
            if (! helper) return std::unexpected(helper.error());
            if (! enum_has_derive(declaration, helper->owner))
                return enum_fail(attribute.span,
                                 "helper owner '" + helper->owner + "' is not derived");
            if (comparison(helper->owner)) {
                if (scope != "field")
                    return enum_fail(attribute.span, "comparison options require a field");
                continue;
            }
            if (helper->owner.starts_with("rstd::") &&
                (scope == "type" || helper->owner == "rstd::Clone" ||
                 (scope == "field" && helper->owner != "rstd::Debug" &&
                  helper->owner != "rstd::Error")))
                return enum_fail(attribute.span,
                                 "this derive does not accept " + std::string(scope) +
                                     " helper options");
            continue;
        }
        const bool error   = enum_has_derive(declaration, "rstd::Error");
        const bool debug   = enum_has_derive(declaration, "rstd::Debug");
        const bool display = enum_has_derive(declaration, "rstd::Display");
        if (scope == "variant" && attribute.name == "default") {
            if (attribute.arguments.valid())
                return enum_fail(attribute.span, "default does not accept arguments");
            continue;
        }
        if (scope == "variant" && error &&
            (attribute.name == "error" || attribute.name == "transparent")) {
            if (attribute.name == "transparent" && attribute.arguments.valid())
                return enum_fail(attribute.span, "transparent does not accept arguments");
            continue;
        }
        if (scope == "variant" && display && attribute.name == "display") continue;
        if (scope == "field" && error && (attribute.name == "source" || attribute.name == "from")) {
            if (attribute.arguments.valid())
                return enum_fail(attribute.span, attribute.name + " does not accept arguments");
            continue;
        }
        if (scope != "type" && debug && attribute.name == "debug") continue;
        if (scope == "field" && attribute.name == "cmp" &&
            std::ranges::any_of(declaration.derives, [](const auto& name) {
                return comparison(name);
            }))
            continue;
        return enum_fail(attribute.span,
                         "unknown or invalid " + std::string(scope) + " attribute '" +
                             attribute.name + "'");
    }
    return true;
}
auto enum_foreign_attributes(const std::vector<EnumHelper>&  helpers,
                             const std::vector<std::string>& derives,
                             EnumOutput&                     output) -> std::string {
    std::string result;
    for (const auto& helper : helpers) {
        if (std::ranges::find(derives, helper.owner) == derives.end()) continue;
        result += std::format(
            "[[pmacro::helper({},{})]]", quote(helper.owner), output.insert(helper.arguments));
    }
    return result;
}
auto enum_payload_metadata(const EnumDeclaration& declaration, const EnumVariant& variant)
    -> std::string {
    const auto name       = enum_payload_name(declaration, variant);
    auto       definition = std::format("::rstd::VariantPayload<{},::rstd::VariantKind::{},{}",
                                        name,
                                        variant.shape == EnumShape::Tuple ? "Tuple" : "Record",
                                        quote(variant.name));
    for (std::size_t i = 0; i < variant.fields.size(); ++i) {
        const auto& field = variant.fields[i];
        definition += std::format(",::rstd::PayloadField<{},&{}::{}>",
                                  quote(field.named ? field.name : std::to_string(i)),
                                  name,
                                  field.name);
    }
    definition += '>';
    return std::format(
        "friend constexpr auto rstd_payload_definition({}*){{return {}{{}};}}", name, definition);
}
auto enum_getters(const EnumVariant& variant) -> std::string {
    std::string result;
    for (const auto& [ref, cast] : std::array<std::pair<std::string_view, std::string_view>, 4> {
             { { "&", "" },
               { "const&", "" },
               { "&&", "::rstd::move" },
               { "const&&", "::rstd::move" } } }) {
        result += std::format(
            "template<::rstd::size_t rstd_enum_index> constexpr decltype(auto) get() {} noexcept "
            "{{ "
            "static_assert(rstd_enum_index<{},\"tuple payload index is out of range\");",
            ref,
            variant.fields.size());
        for (std::size_t i = 0; i < variant.fields.size(); ++i) {
            if (i != 0) result += "else ";
            result += std::format("if constexpr(rstd_enum_index=={}) return {}(this->{});",
                                  i,
                                  cast,
                                  variant.fields[i].name);
        }
        result += '}';
    }
    return result;
}
auto enum_emit_payload(const EnumDeclaration&         declaration,
                       const EnumVariant&             variant,
                       const std::vector<EnumHelper>& root_helpers,
                       EnumOutput&                    output) -> Checked<std::string> {
    if (variant.shape == EnumShape::Unit || variant.shape == EnumShape::External)
        return std::string();
    const auto foreign = enum_foreign(declaration);
    auto       helpers = enum_helpers(variant.attributes);
    if (! helpers) return std::unexpected(helpers.error());
    std::string result = enum_template(declaration) + "struct ";
    for (const auto& derive : foreign) {
        result +=
            std::format("[[pmacro::derive({0}),pmacro::helper({0},described_payload,name({1})",
                        quote(derive),
                        quote(variant.name));
        auto parent = enum_helper_arguments(root_helpers, derive, output);
        auto own    = enum_helper_arguments(*helpers, derive, output);
        if (! parent.empty()) result += ",parent(" + parent + ')';
        if (! own.empty()) result += ",variant(" + own + ')';
        result += ")]]";
    }
    const auto name = enum_payload_name(declaration, variant);
    result += std::format("{}{{using Self={};", name, enum_type(declaration));
    for (std::size_t i = 0; i < variant.fields.size(); ++i) {
        const auto& field         = variant.fields[i];
        auto        field_helpers = enum_helpers(field.attributes);
        if (! field_helpers) return std::unexpected(field_helpers.error());
        const auto type = std::format("rstd_enum_field_{}_type", i);
        result += std::format("using {}={};", type, output.insert(field.type));
        result += enum_foreign_attributes(*field_helpers, foreign, output);
        result += type + ' ' + field.name;
        if (field.initializer.valid()) result += '=' + output.insert(field.initializer);
        result += ';';
    }
    if (variant.shape == EnumShape::Tuple && ! variant.fields.empty())
        result += enum_getters(variant);
    result += enum_payload_metadata(declaration, variant) + "};";
    return result;
}
auto enum_factory(const EnumVariant& variant) -> std::string {
    const auto& name = variant.name;
    if (variant.shape == EnumShape::Unit)
        return std::format("[[nodiscard]]static constexpr auto {0}() noexcept->Self"
                           "{{return Self(rstd_enum_in_place_t<Tag::{0}>{{}});}}",
                           name);
    return std::format(
        "template<class...rstd_enum_args> requires "
        "::rstd::mtp::init<{0}_payload,rstd_enum_args...> "
        "[[nodiscard]]static constexpr auto {0}(rstd_enum_args&&...rstd_enum_values) "
        "noexcept(::rstd::mtp::noex_init_v<{0}_payload,rstd_enum_args...>)->Self"
        "{{return Self(rstd_enum_in_place_t<Tag::{0}>{{}},"
        "::rstd::forward<rstd_enum_args>(rstd_enum_values)...);}}",
        name);
}
auto enum_accessors(const EnumVariant& variant) -> std::string {
    const auto& name   = variant.name;
    auto        result = std::format("[[nodiscard]]constexpr auto is_{0}()const noexcept->bool"
                                     "{{return rstd_enum_choice_.template is<Tag::{0}>();}}",
                                     name);
    if (variant.shape == EnumShape::Unit) {
        result += std::format("constexpr void replace_{0}()noexcept"
                              "{{rstd_enum_choice_.template set<Tag::{0}>();}}",
                              name);
        return result;
    }
    result += std::format(
        "template<class...rstd_enum_args> requires requires(rstd_enum_choice_type& "
        "rstd_enum_choice,rstd_enum_args&&...rstd_enum_values)"
        "{{rstd_enum_choice.template "
        "set<Tag::{0}>(::rstd::forward<rstd_enum_args>(rstd_enum_values)...);}}"
        "constexpr void replace_{0}(rstd_enum_args&&...rstd_enum_values)noexcept(noexcept("
        "rstd_enum_choice_.template "
        "set<Tag::{0}>(::rstd::forward<rstd_enum_args>(rstd_enum_values)...)))"
        "{{rstd_enum_choice_.template "
        "set<Tag::{0}>(::rstd::forward<rstd_enum_args>(rstd_enum_values)...);}}",
        name);
    for (const auto& [ref, cast] : std::array<std::pair<std::string_view, std::string_view>, 4> {
             { { "&", "" },
               { "const&", "" },
               { "&&", "::rstd::move" },
               { "const&&", "::rstd::move" } } }) {
        const auto receiver =
            cast.empty() ? "rstd_enum_choice_" : std::format("{}(rstd_enum_choice_)", cast);
        result += std::format("[[nodiscard]]constexpr decltype(auto) as_{0}(){1} noexcept"
                              "{{return {2}.template as<Tag::{0}>();}}",
                              name,
                              ref,
                              receiver);
    }
    return result;
}
auto enum_visitors() -> std::string {
    std::string result;
    for (const auto& method : { "visit", "visit_mut" }) {
        for (const auto& [ref, cast, type] : std::array<std::array<std::string_view, 3>, 4> {
                 { { { "&", "", "rstd_enum_choice_type&" } },
                   { { "const&", "", "const rstd_enum_choice_type&" } },
                   { { "&&", "::rstd::move", "rstd_enum_choice_type&&" } },
                   { { "const&&", "::rstd::move", "const rstd_enum_choice_type&&" } } } }) {
            if (std::string_view(method) == "visit_mut" && ref.starts_with("const")) continue;
            const auto receiver =
                cast.empty() ? "rstd_enum_choice_" : std::format("{}(rstd_enum_choice_)", cast);
            const auto check_receiver =
                cast.empty() ? "rstd_enum_choice" : std::format("{}(rstd_enum_choice)", cast);
            const auto call =
                std::format("{}(::rstd::forward<rstd_enum_function>(rstd_enum_callable))", method);
            result += std::format("template<class rstd_enum_function> requires requires("
                                  "{0} rstd_enum_choice,rstd_enum_function&&rstd_enum_callable){{"
                                  "{1}.{2};}} constexpr decltype(auto) "
                                  "{3}(rstd_enum_function&&rstd_enum_callable){4} "
                                  "noexcept(noexcept({5}.{2})){{return {5}.{2};}}",
                                  type,
                                  check_receiver,
                                  call,
                                  method,
                                  ref,
                                  receiver);
        }
    }
    return result;
}
auto enum_descriptor(const EnumDeclaration& declaration, const EnumVariant& variant)
    -> std::string {
    const auto& name = variant.name;
    const auto  kind = variant.shape == EnumShape::Unit     ? "Unit"
                       : variant.shape == EnumShape::Tuple  ? "Tuple"
                       : variant.shape == EnumShape::Record ? "Record"
                                                            : "External";
    auto        result =
        std::format("struct {0}_variant{{using payload_type={1};"
                    "static constexpr auto kind=::rstd::VariantKind::{2};"
                    "static constexpr char name[]={3};"
                    "static constexpr bool matches(const Self& rstd_enum_value)noexcept"
                    "{{return rstd_enum_value.is_{0}();}}"
                    "template<class...rstd_enum_args>static constexpr auto "
                    "make(rstd_enum_args&&...rstd_enum_values)->Self"
                    "{{return Self::{0}(::rstd::forward<rstd_enum_args>(rstd_enum_values)...);}}",
                    name,
                    variant.shape == EnumShape::Unit ? "void" : name + "_payload",
                    kind,
                    quote(name));
    if (variant.shape != EnumShape::Unit)
        result += std::format("static constexpr auto get(const Self&rstd_enum_value)->const "
                              "payload_type&{{return rstd_enum_value.as_{}();}}",
                              name);
    return result + "};";
}
auto enum_foreign_root(const EnumDeclaration&         declaration,
                       const std::vector<EnumHelper>& helpers,
                       EnumOutput&                    output) -> Checked<std::string> {
    std::string result;
    for (const auto& derive : enum_foreign(declaration)) {
        result +=
            std::format("[[pmacro::derive({0}),pmacro::helper({0},described_enum", quote(derive));
        auto root = enum_helper_arguments(helpers, derive, output);
        if (! root.empty()) result += ',' + root;
        for (const auto& variant : declaration.variants) {
            auto attrs = enum_helpers(variant.attributes);
            if (! attrs) return std::unexpected(attrs.error());
            auto options = enum_helper_arguments(*attrs, derive, output);
            if (! options.empty())
                result += std::format(",variant({},{})", quote(variant.name), options);
        }
        result += ")]]";
    }
    return result;
}
auto enum_emit_class(const EnumDeclaration&         declaration,
                     const std::vector<EnumHelper>& helpers,
                     EnumOutput&                    output) -> Checked<std::string> {
    auto attrs = enum_foreign_root(declaration, helpers, output);
    if (! attrs) return std::unexpected(attrs.error());
    const auto count = declaration.variants.size();
    auto       result =
        std::format("{0}class [[pmacro::derive(\"rstd::EnumCheck\")]]{1}{2}{{public:using Self={2};"
                    "static constexpr ::rstd::size_t rstd_enum_variant_count={3};",
                    enum_template(declaration),
                    *attrs,
                    declaration.name,
                    count);
    for (const auto& variant : declaration.variants)
        if (variant.shape != EnumShape::Unit)
            result += std::format("using {}_payload={};",
                                  variant.name,
                                  variant.shape == EnumShape::External
                                      ? output.insert(variant.external)
                                      : enum_payload_type(declaration, variant));
    result += "enum class Tag: ";
    result += count <= 0xff     ? "::rstd::uint8_t"
              : count <= 0xffff ? "::rstd::uint16_t"
                                : "::rstd::uint32_t";
    result += '{';
    for (const auto& variant : declaration.variants) result += variant.name + ',';
    result += "};private:using rstd_enum_choice_type=::rstd::Choice<";
    for (std::size_t i = 0; i < count; ++i) {
        const auto& variant = declaration.variants[i];
        if (i != 0) result += ',';
        result +=
            std::format("::rstd::choice_case<Tag::{},{}>",
                        variant.name,
                        variant.shape == EnumShape::Unit ? "void" : variant.name + "_payload");
    }
    result += ">;template<Tag rstd_enum_tag>struct rstd_enum_in_place_t{};rstd_enum_choice_type "
              "rstd_enum_choice_;";
    result += std::format(
        "template<Tag rstd_enum_tag,class...rstd_enum_args>explicit constexpr {}"
        "(rstd_enum_in_place_t<rstd_enum_tag>,rstd_enum_args&&...rstd_enum_values)"
        "noexcept(noexcept(rstd_enum_choice_type::template "
        "with<rstd_enum_tag>(::rstd::forward<rstd_enum_args>(rstd_enum_values)...)))"
        ":rstd_enum_choice_(rstd_enum_choice_type::template "
        "with<rstd_enum_tag>(::rstd::forward<rstd_enum_args>(rstd_enum_values)...)){{}}public:",
        declaration.name);
    for (const auto& variant : declaration.variants) result += enum_factory(variant);
    for (const auto& variant : declaration.variants) result += enum_accessors(variant);
    result += enum_visitors();
    for (const auto& variant : declaration.variants)
        result += enum_descriptor(declaration, variant);
    result += "using Variants=::rstd::VariantList<";
    for (std::size_t i = 0; i < count; ++i) {
        if (i != 0) result += ',';
        result += declaration.variants[i].name + "_variant";
    }
    result +=
        ">;[[nodiscard]]constexpr auto index()const noexcept->::rstd::size_t{return "
        "rstd_enum_choice_.index();}"
        "[[nodiscard]]constexpr auto tag()const noexcept->Tag{return rstd_enum_choice_.which();}";
    std::optional<std::reference_wrapper<const EnumVariant>> default_variant;
    for (const auto& variant : declaration.variants)
        for (const auto& attribute : variant.attributes)
            if (attribute.name == "default") {
                if (default_variant) return enum_fail(attribute.span, "multiple default variants");
                default_variant = std::cref(variant);
            }
    if (default_variant) {
        result += std::format(
            "template<class rstd_enum_default_choice=rstd_enum_choice_type>requires "
            "requires{{rstd_enum_default_choice::template with<Tag::{0}>();}}constexpr {1}"
            "()noexcept(noexcept(rstd_enum_default_choice::template with<Tag::{0}>()))"
            ":rstd_enum_choice_(rstd_enum_default_choice::template with<Tag::{0}>()){{}}",
            default_variant->get().name,
            declaration.name);
    }
    if (declaration.members.valid()) result += output.insert(declaration.members);
    return result + "};";
}
auto enum_fields_definition(const EnumDeclaration& declaration, const EnumVariant& variant)
    -> std::vector<Field> {
    std::vector<Field> result;
    const auto         payload = enum_payload_type(declaration, variant);
    for (std::size_t i = 0; i < variant.fields.size(); ++i) {
        const auto& field = variant.fields[i];
        result.push_back(
            { field.named ? field.name : std::to_string(i),
              std::format(
                  "typename ::rstd::PayloadDefinition<{}>::template field_at<{}>", payload, i) });
    }
    return result;
}
auto enum_adl(const EnumDeclaration& declaration,
              std::string_view       type,
              std::string_view       function,
              std::string_view       definition) -> std::string {
    return std::format("{}constexpr auto {}({}*){{return {}{{}};}}",
                       enum_template(declaration),
                       function,
                       type,
                       definition);
}
auto enum_emit_derives(const EnumDeclaration& declaration, pmacro::Context& context)
    -> Checked<std::string> {
    std::string        result;
    const bool         debug   = enum_has_derive(declaration, "rstd::Debug");
    const bool         clone   = enum_has_derive(declaration, "rstd::Clone");
    const bool         error   = enum_has_derive(declaration, "rstd::Error");
    const bool         display = enum_has_derive(declaration, "rstd::Display");
    std::vector<Trait> compared;
    for (auto trait : comparisons)
        if (enum_has_derive(declaration, owner(trait))) compared.push_back(trait);
    if (error && display) return enum_fail(declaration.span, "Error already derives Display");
    std::string units;
    std::string debug_names;
    for (const auto& variant : declaration.variants) {
        auto checked = enum_validate_attributes(declaration, variant.attributes, "variant");
        if (! checked) return std::unexpected(checked.error());
        for (const auto& field : variant.fields) {
            checked = enum_validate_attributes(declaration, field.attributes, "field");
            if (! checked) return std::unexpected(checked.error());
        }
        if (debug) {
            auto config =
                enum_owner_options(variant.attributes, Trait::Debug, Target::Record, context);
            if (! config) return std::unexpected(config.error());
            if (config->tuple &&
                (variant.shape == EnumShape::Unit || variant.shape == EnumShape::External))
                return enum_fail(variant.span,
                                 "tuple Debug requires an owned tuple or record payload");
            if (config->rename)
                debug_names += std::format(",::rstd::derive::DebugVariantName<{},{}>",
                                           quote(variant.name),
                                           quote(*config->rename));
        }
        if (variant.shape == EnumShape::External) {
            auto config = enum_owner_options(
                variant.attributes, error ? Trait::Error : Trait::Display, Target::Record, context);
            if (! config) return std::unexpected(config.error());
            if (config->format || config->transparent)
                return enum_fail(variant.span, "external payload formatting belongs to its owner");
            continue;
        }
        if (variant.shape == EnumShape::Unit) {
            if (error || display) {
                auto config = enum_owner_options(variant.attributes,
                                                 error ? Trait::Error : Trait::Display,
                                                 Target::Record,
                                                 context);
                if (! config) return std::unexpected(config.error());
                if (! config->format || config->transparent)
                    return enum_fail(variant.span,
                                     "unit variant '" + variant.name + "' requires a format");
                auto mapped = map_format(*config->format, {});
                if (! mapped) return enum_fail(variant.span, mapped.error());
                units += std::format(
                    ",::rstd::derive::UnitFormat<{},{}>", quote(variant.name), quote(mapped->text));
            }
            continue;
        }
        const auto payload = enum_payload_type(declaration, variant);
        if (! compared.empty()) {
            auto        fields = enum_fields_definition(declaration, variant);
            std::string selected;
            for (std::size_t i = 0; i < fields.size(); ++i) {
                auto options = enum_owner_options(
                    variant.fields[i].attributes, compared.front(), Target::Field, context);
                if (! options) return std::unexpected(options.error());
                if (! options->skip) selected += ',' + fields[i].definition;
            }
            for (auto trait : compared) {
                auto definition = std::format("::rstd::derive::ComparisonRecord<{},{}{}>",
                                              payload,
                                              comparison_trait(trait, payload),
                                              selected);
                result += comparison_output(
                    trait, payload, definition, enum_template(declaration), false);
            }
        }
        if (debug) {
            auto config =
                enum_owner_options(variant.attributes, Trait::Debug, Target::Record, context);
            if (! config) return std::unexpected(config.error());
            auto                     fields = enum_fields_definition(declaration, variant);
            std::string              definition;
            bool                     customized = config->tuple || config->rename.has_value();
            std::vector<std::string> selected;
            for (std::size_t i = 0; i < variant.fields.size(); ++i) {
                auto options = enum_owner_options(
                    variant.fields[i].attributes, Trait::Debug, Target::Field, context);
                if (! options) return std::unexpected(options.error());
                customized = customized || options->skip || options->rename.has_value();
                if (options->skip) continue;
                if (options->rename)
                    selected.push_back(std::format(
                        "::rstd::derive::Field<{},[](const {}& rstd_enum_value)->decltype(auto)"
                        "{{using rstd_enum_field={};return "
                        "rstd_enum_field::get(rstd_enum_value);}}>",
                        quote(*options->rename),
                        payload,
                        fields[i].definition));
                else
                    selected.push_back(fields[i].definition);
            }
            if (! customized)
                definition = "::rstd::derive::DebugPayload<" + payload + '>';
            else {
                definition =
                    std::format("::rstd::derive::{}<{},{}",
                                variant.shape == EnumShape::Tuple || config->tuple ? "DebugTuple"
                                                                                   : "DebugRecord",
                                payload,
                                quote(config->rename.value_or(variant.name)));
                for (const auto& field : selected) definition += ',' + field;
                definition += '>';
            }
            result += enum_adl(declaration, payload, "rstd_debug_definition", definition);
        }
        if (clone)
            result += enum_adl(declaration,
                               payload,
                               "rstd_clone_definition",
                               "::rstd::derive::ClonePayload<" + payload + '>');
        if (error || display) {
            auto config = enum_owner_options(
                variant.attributes, error ? Trait::Error : Trait::Display, Target::Record, context);
            if (! config) return std::unexpected(config.error());
            auto fields = enum_fields_definition(declaration, variant);
            if (error) {
                std::optional<std::size_t> source;
                bool                       from = false;
                for (std::size_t i = 0; i < variant.fields.size(); ++i) {
                    auto options = enum_owner_options(
                        variant.fields[i].attributes, Trait::Error, Target::Field, context);
                    if (! options) return std::unexpected(options.error());
                    if (options->source || options->from || variant.fields[i].name == "source") {
                        if (source)
                            return enum_fail(variant.fields[i].span,
                                             "multiple source fields are not supported");
                        if (config->transparent && options->source)
                            return enum_fail(variant.fields[i].span,
                                             "transparent cannot contain an explicit source field");
                        source = i;
                        from   = options->from;
                    }
                }
                auto description = error_record_description(
                    payload, *config, fields, source, from, variant.shape == EnumShape::Tuple);
                if (! description) return enum_fail(variant.span, description.error());
                result += enum_adl(
                    declaration, payload, "rstd_error_definition", description->definition);
                result += enum_adl(declaration,
                                   payload,
                                   "rstd_display_definition",
                                   description->display_definition);
            } else {
                if (! config->format)
                    return enum_fail(variant.span, "payload requires display format");
                auto format =
                    map_format(*config->format, fields, variant.shape == EnumShape::Tuple);
                if (! format) return enum_fail(variant.span, format.error());
                auto definition = std::format(
                    "::rstd::derive::DisplayRecord<{},{}", payload, quote(format->text));
                for (auto index : format->fields) definition += ',' + fields[index].definition;
                result +=
                    enum_adl(declaration, payload, "rstd_display_definition", definition + '>');
            }
        }
    }
    const auto type = enum_type(declaration);
    for (auto trait : compared) {
        auto definition = std::format(
            "::rstd::derive::ComparisonVariants<{},{}>", type, comparison_trait(trait, type));
        result += comparison_output(trait, type, definition, enum_template(declaration), true);
    }
    if (debug)
        result += enum_adl(declaration,
                           type,
                           "rstd_debug_definition",
                           "::rstd::derive::DebugVariants<" + type + debug_names + '>');
    if (clone)
        result += enum_adl(declaration,
                           type,
                           "rstd_clone_definition",
                           "::rstd::derive::CloneVariants<" + type + '>');
    if (error || display) {
        const auto definition = std::format(
            "::rstd::derive::{}<{}{}>", error ? "ErrorVariants" : "DisplayVariants", type, units);
        result += enum_adl(declaration, type, "rstd_display_definition", definition);
        if (error) result += enum_adl(declaration, type, "rstd_error_definition", definition);
    }
    return result;
}
auto enum_declaration(pmacro::FunctionInput input, pmacro::Context& context) -> Output {
    auto declaration = parse_enum(input);
    if (! declaration) return failure(context, input.invocation_span, declaration.error());
    for (const auto& trait : declaration->derives)
        if (trait.starts_with("rstd::") && trait != "rstd::Debug" && trait != "rstd::Clone" &&
            trait != "rstd::Error" && trait != "rstd::Display" && ! comparison(trait))
            return failure(context,
                           input.invocation_span,
                           Error { enum_source(declaration->span),
                                   "rstd::Enum: unsupported derive '" + trait + "'" });
    auto attrs = enum_validate_attributes(*declaration, declaration->attributes, "type");
    if (! attrs) return failure(context, input.invocation_span, attrs.error());
    if (! declaration->parameters.empty() && ! enum_foreign(*declaration).empty())
        return failure(
            context,
            input.invocation_span,
            Error { enum_source(declaration->span),
                    "rstd::Enum: external derives on template enums are not supported yet" });
    auto helpers = enum_helpers(declaration->attributes);
    if (! helpers) return failure(context, input.invocation_span, helpers.error());
    EnumOutput output;
    auto       source = std::format("{}class {};", enum_template(*declaration), declaration->name);
    for (const auto& variant : declaration->variants) {
        auto generated = enum_emit_payload(*declaration, variant, *helpers, output);
        if (! generated) return failure(context, input.invocation_span, generated.error());
        source += *generated;
    }
    auto body = enum_emit_class(*declaration, *helpers, output);
    if (! body) return failure(context, input.invocation_span, body.error());
    source += *body;
    auto derives = enum_emit_derives(*declaration, context);
    if (! derives) return failure(context, input.invocation_span, derives.error());
    source += *derives;
    if (input.after_item_export == pmacro::AfterItemExport::Required)
        source = "export {" + source + '}';
    auto scaffold = context.parse(source, declaration->span);
    if (! scaffold) return std::unexpected(scaffold.error());
    return context.splice(*scaffold, output.splices);
}
auto enum_check(pmacro::DeriveInput input, pmacro::Context& context) -> Output {
    auto snapshot = context.declaration();
    if (! snapshot)
        return failure(
            context, input.item_span, Error { {}, "rstd::Enum: declaration is unavailable" });
    const auto& data = (*snapshot)->data;
    if (! std::holds_alternative<pmacro::RecordInfo>(data) ||
        std::get<pmacro::RecordInfo>(data).has_bases)
        return failure(context,
                       input.item_span,
                       Error { (*snapshot)->source, "rstd::Enum: inheritance is not supported" });
    for (const auto& field : std::get<pmacro::RecordInfo>(data).fields)
        if (! field.name || *field.name != "rstd_enum_choice_")
            return failure(
                context,
                input.item_span,
                Error { field.source, "rstd::Enum: extra instance fields are not supported" });
    auto output = context.stream();
    if (! output) return std::unexpected(pmacro::Error::Failure);
    return *output;
}
} // namespace rstd::macro
