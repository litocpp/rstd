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
           name.starts_with("rstd_trait_");
}

auto trait_flag(TokenStream tokens, std::size_t begin) -> bool {
    return begin + 5 <= tokens.size() && tokens[begin].spelling() == "static" &&
           tokens[begin + 1].spelling() == "constexpr" && tokens[begin + 2].spelling() == "bool" &&
           (tokens[begin + 3].spelling() == "direct" ||
            tokens[begin + 3].spelling() == "allow_const_member_impl") &&
           (tokens[begin + 4].spelling() == "=" || group(tokens[begin + 4], Delimiter::Brace));
}

struct Parameters {
    std::string declarations;
    std::string arguments;
};

struct Expansion {
    std::vector<pmacro::TokenSplice>   splices;
    std::set<std::string>              names;
    std::set<std::string, std::less<>> api_types { "Self" };
    std::string                        members;
    std::string                        api;
    std::string                        funcs;
    bool                               has_parameters {};

    auto insert(TokenStream tokens) -> std::string {
        auto name = std::format("rstd_trait_splice_{}", splices.size());
        splices.push_back({ name, tokens });
        return name;
    }

    auto depends_on_self(TokenStream tokens) const -> bool {
        for (auto token : tokens) {
            if (token.kind() == TokenKind::Ident && api_types.contains(token.spelling()))
                return true;
            if (token.kind() == TokenKind::Group && depends_on_self(token.children())) return true;
        }
        return false;
    }

    auto parameters(TokenTree args) -> Checked<Parameters> {
        auto       tokens = args.children();
        Parameters result;
        if (tokens.size() == 1 && tokens[0].spelling() == "void") return result;
        std::size_t index = 0;
        for (std::size_t begin = 0; begin < tokens.size();) {
            std::size_t                end = begin;
            std::optional<std::size_t> initializer;
            int                        angle = 0;
            for (; end < tokens.size(); ++end) {
                auto token = tokens[end];
                auto text  = token.spelling();
                if (angle == 0 && text == ",") break;
                if (angle == 0 && text == "=" && ! initializer) initializer = end;
                if (text == "<") ++angle;
                if (text == ">") --angle;
                if (text == ">>") angle -= 2;
                if (angle < 0) return fail(token.span(), "unbalanced template arguments");
                if (! initializer && angle == 0 && text == "auto")
                    return fail(token.span(), "expected an explicit parameter type");
                if (angle == 0 && text == "...")
                    return fail(token.span(), "variadic methods are not supported");
            }
            if (angle != 0) return fail(tokens[begin].span(), "unbalanced template arguments");
            if (begin == initializer.value_or(end) || end + 1 == tokens.size())
                return fail(tokens[begin].span(), "expected a parameter declaration");
            auto arg = tokens.slice(begin, initializer.value_or(end));
            if (! arg) return fail(args.span(), "cannot retain parameter declaration");
            if (index) {
                result.declarations += ',';
                result.arguments += ',';
            }
            auto name = std::format("rstd_trait_arg_{}", index++);
            // A function type accepts both named and unnamed C++ parameter declarators.
            result.declarations += std::format("rstd_trait_param<void({})> {}", insert(*arg), name);
            if (initializer) {
                auto value = tokens.slice(*initializer, end);
                if (! value) return fail(args.span(), "cannot retain default argument");
                result.declarations += " " + insert(*value);
            }
            result.arguments += std::format("::rstd::forward<decltype({0})>({0})", name);
            has_parameters = true;
            begin          = end + 1;
        }
        return result;
    }

    auto method(TokenStream tokens) -> Checked<void> {
        auto        span         = tokens[0].span();
        bool        is_static    = false;
        bool        needs_return = false;
        std::size_t args         = 0;
        for (; args < tokens.size(); ++args) {
            auto t = tokens[args];
            if (t.spelling() == "static") is_static = true;
            if (t.spelling() == "auto") needs_return = true;
            if (t.spelling() == "virtual" || t.spelling() == "template" ||
                t.spelling() == "consteval" || t.spelling() == "operator" || t.spelling() == "=" ||
                t.spelling() == ":")
                return fail(t.span(), "expected an ordinary member or static method");
            if (args && group(t, Delimiter::Parenthesis) &&
                tokens[args - 1].kind() == TokenKind::Ident &&
                tokens[args - 1].spelling() != "decltype")
                break;
        }
        if (args < 2 || args == tokens.size())
            return fail(span, "expected a method signature, not a data member");
        auto name = std::string(tokens[args - 1].spelling());
        if (reserved(name)) return fail(span, "reserved method name '" + name + "'");
        auto index = names.size();
        if (! names.insert(name).second)
            return fail(span, "overloaded method '" + name + "' is not supported");
        for (std::size_t i = args + 1; i < tokens.size(); ++i) {
            auto text = tokens[i].spelling();
            if (text == "->") {
                needs_return = false;
                break;
            }
            if (text == "=" || text == "," || text == "volatile" || text == "&&" ||
                text == "requires")
                return fail(tokens[i].span(), "expected one ordinary method declaration");
        }
        if (needs_return) return fail(span, "auto requires an explicit trailing return type");
        auto prefix = tokens.slice(0, args);
        auto suffix = tokens.slice(args + 1, tokens.size());
        if (! prefix || ! suffix) return fail(span, "cannot retain method signature");
        auto params = parameters(tokens[args]);
        if (! params) return std::unexpected(params.error());
        auto call = is_static ? std::format("::rstd::trait_static_call<{}, Api>", index)
                              : std::format("::rstd::trait_call<{}>", index);
        if (! is_static) params->arguments.insert(0, params->arguments.empty() ? "this" : "this,");
        api += std::format("{}({}) {} {{ return {}({}); }}",
                           insert(*prefix),
                           params->declarations,
                           suffix->size() ? insert(*suffix) : "",
                           call,
                           params->arguments);
        if (index) funcs += ',';
        funcs += "&rstd_trait_impl::" + name;
        return {};
    }

    auto parse(TokenStream tokens) -> Checked<void> {
        for (std::size_t begin = 0; begin < tokens.size();) {
            auto        first = tokens[begin];
            bool        flag  = trait_flag(tokens, begin);
            std::size_t end   = begin;
            for (; end < tokens.size() && tokens[end].spelling() != ";"; ++end) {
                if (group(tokens[end], Delimiter::Brace) && ! flag)
                    return fail(tokens[end].span(),
                                "declare methods without bodies and define them in Impl");
            }
            if (end == tokens.size()) return fail(first.span(), "expected ';' after declaration");
            if (begin == end) {
                ++begin;
                continue;
            }
            auto item = tokens.slice(begin, end);
            if (! item) return fail(first.span(), "cannot retain declaration");
            if (first.spelling() == "using") {
                if (item->size() < 4 || (*item)[2].spelling() != "=" ||
                    reserved((*item)[1].spelling()))
                    return fail(first.span(), "expected a non-reserved type alias");
                if (depends_on_self(*item)) {
                    api_types.emplace((*item)[1].spelling());
                    api += insert(*item) + ";";
                } else {
                    members += insert(*item) + ";";
                }
            } else if (flag) {
                members += insert(*item) + ";";
            } else {
                auto added = method(*item);
                if (! added) return added;
            }
            begin = end + 1;
        }
        return {};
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
    auto name = std::string(tokens[1].spelling());
    if (reserved(name)) return reject("reserved trait name '" + name + "'");

    Expansion output;
    if (input.arguments.size())
        output.members =
            "using SuperTraits = ::rstd::TraitList<" + output.insert(input.arguments) + ">;";
    auto parsed = output.parse(tokens[2].children());
    if (! parsed) return failure(context, input.item_span, parsed.error());

    constexpr auto param  = "template<class rstd_trait_sig> using rstd_trait_param = typename "
                            "::rstd::mtp::func_traits<rstd_trait_sig>::template argument<0>;";
    auto           source = std::format(
        "struct {0} {{ using Trait = {0}; {1}"
        "template<class Self, class = void> struct Api {{ using Trait = {0}; {2} {3} }};"
        "template<class rstd_trait_impl> using Funcs = ::rstd::TraitFuncs<{4}>; }};",
        name,
        output.members,
        output.has_parameters ? param : "",
        output.api,
        output.funcs);
    auto scaffold = context.parse(source, input.item_span);
    if (! scaffold) return std::unexpected(scaffold.error());
    return context.splice(*scaffold, output.splices);
}
} // namespace rstd::macro::traits
