export module rstd.macro:trait;

import std;
import pmacro;
import :derive;

namespace rstd::macro::traits
{
using pmacro::Delimiter;
using pmacro::TokenKind;
using pmacro::TokenStream;
using pmacro::TokenTree;

auto fail(pmacro::Span span, std::string message) -> std::unexpected<Error> {
    pmacro::SourceInfo source;
    source.diagnostic = span;
    return std::unexpected(Error { source, "rstd::Trait: " + std::move(message) });
}

auto group(TokenTree token, Delimiter delimiter) -> bool {
    return token.kind() == TokenKind::Group && token.delimiter() == delimiter;
}

auto reserved(std::string_view name) -> bool {
    return name == "Trait" || name == "Api" || name == "Funcs" || name == "Self" ||
           name == "use_trait_view" || name.starts_with("rstd_trait_");
}

auto trait_flag(TokenStream tokens, std::size_t begin) -> bool {
    return begin + 5 <= tokens.size() && tokens[begin].spelling() == "static" &&
           tokens[begin + 1].spelling() == "constexpr" && tokens[begin + 2].spelling() == "bool" &&
           (tokens[begin + 3].spelling() == "direct" ||
            tokens[begin + 3].spelling() == "allow_const_member_impl") &&
           (tokens[begin + 4].spelling() == "=" || group(tokens[begin + 4], Delimiter::Brace));
}

auto mentions(TokenStream tokens, std::string_view name) -> bool {
    for (auto token : tokens) {
        if (token.kind() == TokenKind::Ident && token.spelling() == name) return true;
        if (token.kind() == TokenKind::Group && mentions(token.children(), name)) return true;
    }
    return false;
}

struct Associated {
    std::string name;
    TokenStream fallback;
    TokenStream alias;
};

struct Method {
    TokenStream              signature;
    TokenStream              body;
    std::size_t              args;
    TokenStream              result;
    bool                     is_static {};
    bool                     is_const {};
    bool                     lvalue {};
    std::vector<TokenStream> parameters;

    auto name() const -> std::string_view { return signature[args - 1].spelling(); }
};

auto method(TokenStream tokens, TokenStream body) -> Checked<Method> {
    auto   span = tokens[0].span();
    Method m { .signature = tokens, .body = body };
    for (; m.args < tokens.size(); ++m.args) {
        auto t    = tokens[m.args];
        auto text = t.spelling();
        if (text == "virtual" || text == "template" || text == "consteval" || text == "operator" ||
            text == "=" || text == ":")
            return fail(t.span(), "expected an ordinary member or static method");
        if (m.args && group(t, Delimiter::Parenthesis) &&
            tokens[m.args - 1].kind() == TokenKind::Ident &&
            tokens[m.args - 1].spelling() != "decltype")
            break;
    }
    if (m.args < 2 || m.args == tokens.size())
        return fail(span, "expected a method signature, not a data member");
    if (reserved(m.name())) return fail(span, std::format("reserved method name '{}'", m.name()));
    for (std::size_t i = m.args + 1; i < tokens.size(); ++i) {
        auto text = tokens[i].spelling();
        if (text == "->") break;
        if (text == "=" || text == "," || text == "volatile" || text == "&&" || text == "requires")
            return fail(tokens[i].span(), "expected one ordinary method declaration");
    }
    return m;
}

// Hosts before pmacro 0.12 only expose token groups for attribute input.
auto token_signature(Method& m) -> Checked<void> {
    std::size_t first = 0;
    for (; first < m.args - 1; ++first) {
        auto word = m.signature[first].spelling();
        if (word == "static")
            m.is_static = true;
        else if (word != "constexpr" && word != "inline")
            break;
    }
    auto result = m.signature.slice(first, m.args - 1);
    for (auto i = m.args + 1; i < m.signature.size(); ++i) {
        auto word = m.signature[i].spelling();
        if (word == "const") m.is_const = true;
        if (word == "&") m.lvalue = true;
        if (word == "->") {
            result = m.signature.slice(i + 1, m.signature.size());
            break;
        }
    }
    if (! result) return fail(m.signature[0].span(), "cannot retain return type");
    m.result    = *result;
    auto tokens = m.signature[m.args].children();
    if (tokens.size() == 1 && tokens[0].spelling() == "void") return {};
    for (std::size_t begin = 0; begin < tokens.size();) {
        std::size_t end   = begin;
        int         angle = 0;
        for (; end < tokens.size(); ++end) {
            auto text = tokens[end].spelling();
            if (! angle && text == ",") break;
            if (text == "<") ++angle;
            if (text == ">") --angle;
            if (text == ">>") angle -= 2;
            if (angle < 0) break;
        }
        if (angle) return fail(tokens[begin].span(), "unbalanced template arguments");
        auto arg = tokens.slice(begin, end);
        if (! arg || ! arg->size() || end + 1 == tokens.size())
            return fail(tokens[begin].span(), "expected a parameter declaration");
        m.parameters.push_back(*arg);
        begin = end + 1;
    }
    return {};
}

struct Declaration {
    std::vector<Associated>  types;
    std::vector<TokenStream> requirements;
    std::vector<TokenStream> flags;
    std::vector<Method>      methods;

    auto parse(TokenStream tokens) -> Checked<void> {
        std::set<std::string_view> names;
        for (std::size_t begin = 0; begin < tokens.size();) {
            auto first   = tokens[begin];
            auto keyword = first.spelling();
            bool flag    = trait_flag(tokens, begin);
            bool declaration =
                flag || keyword == "requires" || keyword == "typename" || keyword == "using";
            std::size_t end = begin;
            while (end < tokens.size() && tokens[end].spelling() != ";" &&
                   (declaration || ! group(tokens[end], Delimiter::Brace)))
                ++end;
            if (end == tokens.size()) return fail(first.span(), "expected ';' after declaration");
            if (begin == end) {
                if (tokens[end].spelling() != ";")
                    return fail(first.span(), "expected a declaration");
                ++begin;
                continue;
            }
            auto item = tokens.slice(begin, end);
            if (! item) return fail(first.span(), "cannot retain declaration");
            bool body = group(tokens[end], Delimiter::Brace);
            if (keyword == "using" || keyword == "typename") {
                if (body || item->size() < 2 || (*item)[1].kind() != TokenKind::Ident ||
                    reserved((*item)[1].spelling()) || ! names.insert((*item)[1].spelling()).second)
                    return fail(first.span(), "expected a unique non-reserved type name");
                auto name = std::string((*item)[1].spelling());
                if (item->size() == 2 && keyword == "typename") {
                    types.push_back({ name, {}, {} });
                } else if (item->size() < 4 || (*item)[2].spelling() != "=") {
                    return fail(first.span(), "expected a type after '='");
                } else {
                    auto type = item->slice(3, item->size());
                    if (! type) return fail(first.span(), "cannot retain type");
                    types.push_back({ name, *type, keyword == "using" ? *item : TokenStream {} });
                }
            } else if (keyword == "requires") {
                if (body || item->size() == 1) return fail(first.span(), "expected a requirement");
                auto expr = item->slice(1, item->size());
                if (! expr) return fail(first.span(), "cannot retain requirement");
                requirements.push_back(*expr);
            } else if (flag) {
                flags.push_back(*item);
            } else {
                auto definition = tokens.slice(end, end + (body ? 1 : 0));
                if (! definition) return fail(first.span(), "cannot retain method body");
                auto parsed = method(*item, *definition);
                if (! parsed) return std::unexpected(parsed.error());
                methods.push_back(*parsed);
            }
            begin = end + 1;
        }
        return {};
    }

    template<class Context>
    auto signatures(Context& context) -> Checked<void> {
        if (methods.empty()) return {};
        if constexpr (requires { context.parse_methods(TokenStream {}); }) {
            auto members = context.stream();
            auto semi    = context.parse(";");
            auto span    = methods.front().signature[0].span();
            if (! members || ! semi) return fail(span, "cannot form method declarations");
            std::vector<std::string_view> scope { "Self" };
            for (const auto& type : types) {
                if (! type.alias.size())
                    scope.push_back(type.name);
                else if (! members->append(type.alias) || ! members->append(*semi))
                    return fail(span, "cannot retain type alias");
            }
            for (const auto& m : methods)
                if (! members->append(m.signature) || ! members->append(*semi))
                    return fail(span, "cannot retain method declaration");
            auto parsed = context.parse_methods(*members, scope);
            if (! parsed || parsed->size() != methods.size())
                return fail(span, "cannot parse method declarations");
            for (std::size_t i = 0; i < methods.size(); ++i) {
                const auto& info = (*parsed)[i];
                auto&       m    = methods[i];
                if (info.name != m.name() || info.function.template_ || info.function.variadic)
                    return fail(m.signature[0].span(), "expected an ordinary method");
                m.is_static = info.function.static_;
                m.is_const  = info.const_;
                m.lvalue    = info.ref_qualifier == pmacro::RefQualifier::LValue;
                auto result = context.tokens(info.function.return_type.source);
                if (! result) return fail(m.signature[0].span(), "cannot retain return type");
                m.result = *result;
                for (const auto& param : info.function.parameters) {
                    auto tokens = context.tokens(param.source);
                    if (! tokens) return fail(m.signature[0].span(), "cannot retain parameter");
                    m.parameters.push_back(*tokens);
                }
            }
        } else {
            for (auto& m : methods)
                if (auto result = token_signature(m); ! result) return result;
        }
        for (const auto& m : methods) {
            if (! m.result.size() || m.result[0].spelling() == "auto")
                return fail(m.signature[0].span(),
                            "auto requires an explicit trailing return type");
        }
        return {};
    }
};

struct Parameters {
    std::string types;
    std::string declarations;
    std::string arguments;
    std::string probes;
};

struct Expansion {
    std::vector<pmacro::TokenSplice> splices;
    std::string                      members;
    std::string                      api;
    std::string                      helpers;
    std::string                      slots;

    auto insert(TokenStream tokens) -> std::string {
        if (! tokens.size()) return {};
        auto name = std::format("rstd_trait_splice_{}", splices.size());
        splices.push_back({ name, tokens });
        return name;
    }

    auto parameters(const Method& m) -> Checked<Parameters> {
        Parameters  result;
        std::size_t index = 0;
        for (auto arg : m.parameters) {
            std::size_t end = 0;
            for (; end < arg.size() && arg[end].spelling() != "="; ++end) {
                if (arg[end].spelling() == "auto")
                    return fail(arg[end].span(), "expected an explicit parameter type");
                if (arg[end].spelling() == "...")
                    return fail(arg[end].span(), "variadic methods are not supported");
            }
            if (index) {
                result.types += ',';
                result.declarations += ',';
                result.arguments += ',';
                result.probes += ',';
            }
            auto declaration = arg.slice(0, end);
            auto initializer = arg.slice(end, arg.size());
            if (! declaration || ! end || ! initializer)
                return fail(m.signature[m.args].span(), "cannot retain parameter declaration");
            auto name = std::format("rstd_trait_arg_{}", index++);
            auto type = "rstd_trait_param<void(" + insert(*declaration) + ")>";
            result.types += type;
            result.declarations += type + " " + name + " " + insert(*initializer);
            result.arguments += std::format("::rstd::forward<decltype({0})>({0})", name);
            result.probes += "::rstd::mtp::declval<" + type + ">()";
        }
        return result;
    }

    auto emit_method(const Declaration& decl, std::size_t index, const Parameters& params)
        -> Checked<void> {
        const auto& m    = decl.methods[index];
        auto        name = m.name();
        auto        id   = std::to_string(index);
        auto        head = m.signature.slice(0, m.args - 1);
        auto        tail = m.signature.slice(m.args + 1, m.signature.size());
        if (! head || ! tail) return fail(m.signature[0].span(), "cannot retain method signature");
        auto prefix     = insert(*head);
        auto suffix     = insert(*tail);
        auto qualifiers = std::string(m.is_const ? " const" : "") + (m.lvalue ? " &" : "");
        auto call       = m.is_static ? std::format("::rstd::trait_static_call<{}, Api>(", index)
                                      : std::format("::rstd::trait_call<{}>(this{}",
                                                    index,
                                                    params.arguments.empty() ? "" : ",");
        api += std::format("{} {}({}) {}", prefix, name, params.declarations, suffix);
        if (! m.is_const && ! m.is_static)
            api += " requires (!::rstd::mtp::readonly_trait_view<rstd_trait_delegate>)";
        api += " { if constexpr (::rstd::mtp::checking_trait_api<rstd_trait_delegate>) "
               "::rstd::unreachable(); else ";
        if (m.body.size()) {
            auto args = m.signature.slice(m.args, m.args + 1);
            if (! args) return fail(m.signature[0].span(), "cannot retain parameter list");
            helpers += std::format("{} rstd_trait_default_{} {} {} {} ",
                                   prefix,
                                   id,
                                   insert(*args),
                                   suffix,
                                   insert(m.body));
            api += std::format("if constexpr (::rstd::trait_uses_default<{0},Api>()) "
                               "return rstd_trait_default_{0}({1}); else ",
                               id,
                               params.arguments);
        }
        api += "return " + call + params.arguments + "); }";

        // Deduce noexcept from the actual overload, preserving strict signature checks.
        auto match   = "rstd_trait_match_" + id;
        auto pointer = m.is_static ? "*f" : "rstd_trait_class::*f";
        helpers += std::format("template<{}bool rstd_trait_ne> static consteval auto {}("
                               "{} ({})({}) {} noexcept(rstd_trait_ne)) {{ return f; }}",
                               m.is_static ? "" : "class rstd_trait_class,",
                               match,
                               insert(m.result),
                               pointer,
                               params.types,
                               qualifiers);
        auto ref = std::format("&rstd_trait_owner::{}", name);
        helpers += std::format(
            "template<class rstd_trait_owner> static consteval auto rstd_trait_slot_{0}() {{"
            "if constexpr (requires {{ {{ {1}({2}) }} -> ::rstd::mtp::trait_override; }}) "
            "return {1}({2}); ",
            id,
            match,
            ref);
        // An implementation can override just one of several provided overloads.
        if (! m.body.size() || std::ranges::count(decl.methods, name, &Method::name) == 1)
            helpers += std::format("else if constexpr (requires {{ {{ {0} }} -> "
                                   "::rstd::mtp::trait_override; }}) return {0}; ",
                                   ref);
        helpers +=
            m.body.size() ? "else return ::rstd::TraitDefault{}; }" : "else return nullptr; }";
        if (index) slots += ',';
        slots += std::format("::rstd::mtp::trait_signature_t<Trait,rstd_trait_impl>"
                             "::template rstd_trait_slot_{}<rstd_trait_impl>()",
                             id);
        return {};
    }

    auto deductions(const Associated&              type,
                    const Declaration&             decl,
                    const std::vector<Parameters>& params,
                    std::string&                   resolve) -> void {
        const auto& name = type.name;
        resolve += std::format("if constexpr (!::rstd::mtp::same_as<Self,rstd_trait_owner> && "
                               "requires {{ typename rstd_trait_owner::{0}; }}) "
                               "return ::rstd::mtp::type_c<typename rstd_trait_owner::{0}>; else ",
                               name);
        for (std::size_t i = 0; i < decl.methods.size(); ++i) {
            const auto& m = decl.methods[i];
            if (! mentions(m.result, name)) continue;
            std::string variables;
            bool        dependent_args = false;
            for (const auto& other : decl.types) {
                if (other.alias.size()) continue;
                if (mentions(m.signature[m.args].children(), other.name)) dependent_args = true;
                if (! mentions(m.result, other.name)) continue;
                if (! variables.empty()) variables += ',';
                variables += "class " + other.name;
            }
            if (dependent_args) continue;
            auto probe = std::format("rstd_trait_deduce_{}_{}", name, i);
            members += std::format("template<{}> static auto {}(::rstd::mtp::type_tag<{}>) -> "
                                   "::rstd::mtp::type_tag<{}>;",
                                   variables,
                                   probe,
                                   insert(m.result),
                                   name);
            auto receiver  = m.is_static  ? "rstd_trait_owner::"
                             : m.is_const ? "::rstd::mtp::declval<const rstd_trait_owner&>()."
                                          : "::rstd::mtp::declval<rstd_trait_owner&>().";
            auto deduction = std::format("{}(::rstd::mtp::type_c<decltype({}{}({}))>)",
                                         probe,
                                         receiver,
                                         m.name(),
                                         params[i].probes);
            resolve += std::format(
                "if constexpr (requires {{ {0}; }}) return decltype({0}){{}}; else ", deduction);
        }
        resolve += std::format("if constexpr (::rstd::mtp::same_as<Self,rstd_trait_owner> && "
                               "requires {{ typename Self::{0}; }}) return "
                               "::rstd::mtp::type_c<typename Self::{0}>; else ",
                               name);
    }

    auto emit_types(const Declaration& decl, const std::vector<Parameters>& params) -> std::string {
        std::vector<std::string_view> bound { "Self" };
        for (const auto& t : decl.types) {
            if (! t.alias.size() || std::ranges::any_of(bound, [&](auto name) {
                    return mentions(t.fallback, name);
                }))
                bound.push_back(t.name);
            else
                members += insert(t.alias) + ";";
        }
        if (bound.size() == 1 && decl.requirements.empty()) return {};
        members += "struct rstd_trait_unresolved {}; template<class Self> struct rstd_trait_types {"
                   "using rstd_trait_owner = ::rstd::mtp::trait_owner_t<Trait,Self>;";
        std::string valid = "true";
        for (const auto& t : decl.types) {
            if (std::ranges::find(bound, t.name) == bound.end()) continue;
            std::string resolve;
            if (! t.alias.size()) deductions(t, decl, params, resolve);
            if (t.fallback.size()) {
                auto value = insert(t.fallback);
                resolve +=
                    std::format("if constexpr (requires {{ typename ::rstd::mtp::type_tag<{0}>; }})"
                                "return ::rstd::mtp::type_c<{0}>; else ",
                                value);
            }
            members += std::format("static consteval auto rstd_trait_resolve_{0}() {{ {1}"
                                   "return ::rstd::mtp::type_c<rstd_trait_unresolved>; }}"
                                   "using {0} = typename decltype(rstd_trait_resolve_{0}())::type;",
                                   t.name,
                                   resolve);
            valid += " && !::rstd::mtp::same_as<" + t.name + ",rstd_trait_unresolved>";
            api += std::format("using {0} = typename rstd_trait_types<Self>::{0};", t.name);
        }
        members += "static consteval bool valid() {";
        for (auto requirement : decl.requirements) {
            auto expr = insert(requirement);
            members +=
                std::format("if constexpr (!requires {{ ({0}); }}) return false; else ", expr);
            valid += " && (" + expr + ")";
        }
        members += "return " + valid + "; } };";
        return " requires (rstd_trait_types<Self>::valid()) ";
    }

    auto emit(const Declaration& decl, std::string_view name) -> Checked<std::string> {
        std::vector<Parameters> params;
        bool                    defaults   = false;
        bool                    has_params = false;
        for (const auto& m : decl.methods) {
            auto p = parameters(m);
            if (! p) return std::unexpected(p.error());
            params.push_back(std::move(*p));
            defaults |= m.body.size() != 0;
            has_params |= ! m.parameters.empty();
        }
        for (auto flag : decl.flags) members += insert(flag) + ";";
        if (defaults) members += "static constexpr bool use_trait_view = true;";
        if (has_params)
            members += "template<class rstd_trait_sig> using rstd_trait_param = typename "
                       "::rstd::mtp::func_traits<rstd_trait_sig>::template argument<0>;";
        auto constraint = emit_types(decl, params);
        for (std::size_t i = 0; i < decl.methods.size(); ++i)
            if (auto result = emit_method(decl, i, params[i]); ! result)
                return std::unexpected(result.error());
        std::string member_base;
        if (defaults && name != "Members" &&
            std::ranges::find(decl.types, "Members", &Associated::name) == decl.types.end())
            member_base =
                "template<class Self> using Members = Api<Self, ::rstd::mtp::member_delegate>;";
        return std::format(
            "struct {0} {{ using Trait = {0}; {1}"
            "template<class Self, class rstd_trait_delegate = void> {2} struct Api {{ using Trait "
            "= {0};"
            "{3} private: friend {0}; {4} }};{6}"
            "template<class rstd_trait_impl> using Funcs = ::rstd::TraitFuncs<{5}>; }};",
            name,
            members,
            constraint,
            api,
            helpers,
            slots,
            member_base);
    }
};

export auto declaration(pmacro::AttributeInput input, pmacro::Context& context) -> Output {
    auto tokens = input.item;
    auto reject = [&](std::string message) {
        return failure(context, input.item_span, Error { {}, "rstd::Trait: " + message });
    };
    if (tokens.size() < 3 || tokens[0].spelling() != "struct" ||
        tokens[1].kind() != TokenKind::Ident)
        return reject("expected a named struct");
    if (! group(tokens[2], Delimiter::Brace) ||
        ! (tokens.size() == 3 || (tokens.size() == 4 && tokens[3].spelling() == ";")))
        return reject("expected a struct without bases, pass supertraits as attribute arguments");
    auto name = tokens[1].spelling();
    if (reserved(name)) return reject("reserved trait name '" + std::string(name) + "'");

    Declaration decl;
    if (auto result = decl.parse(tokens[2].children()); ! result)
        return failure(context, input.item_span, result.error());
    if (auto result = decl.signatures(context); ! result)
        return failure(context, input.item_span, result.error());
    Expansion output;
    if (input.arguments.size())
        output.members =
            "using SuperTraits = ::rstd::TraitList<" + output.insert(input.arguments) + ">;";
    auto source = output.emit(decl, name);
    if (! source) return failure(context, input.item_span, source.error());
    auto scaffold = context.parse(*source, input.item_span);
    if (! scaffold) return std::unexpected(scaffold.error());
    return context.splice(*scaffold, output.splices);
}
} // namespace rstd::macro::traits
