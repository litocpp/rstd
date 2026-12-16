export module rstd.macro;

import std;
import pmacro;
import :derive;
import :enum_;
import :serde;
import :trait;

using rstd::macro::Output;
using rstd::macro::Trait;
using rstd::macro::derive;

[[pmacro::define("rstd")]]
auto PartialEq(pmacro::DeriveInput input, pmacro::Context& context) noexcept -> Output {
    return derive(input, context, Trait::PartialEq);
}

[[pmacro::define("rstd")]]
auto Eq(pmacro::DeriveInput input, pmacro::Context& context) noexcept -> Output {
    return derive(input, context, Trait::Eq);
}

[[pmacro::define("rstd")]]
auto PartialOrd(pmacro::DeriveInput input, pmacro::Context& context) noexcept -> Output {
    return derive(input, context, Trait::PartialOrd);
}

[[pmacro::define("rstd")]]
auto Ord(pmacro::DeriveInput input, pmacro::Context& context) noexcept -> Output {
    return derive(input, context, Trait::Ord);
}

[[pmacro::define("rstd")]]
auto Hash(pmacro::DeriveInput input, pmacro::Context& context) noexcept -> Output {
    return derive(input, context, Trait::Hash);
}

[[pmacro::define("rstd")]]
auto Clone(pmacro::DeriveInput input, pmacro::Context& context) noexcept -> Output {
    return derive(input, context, Trait::Clone);
}

[[pmacro::define("rstd")]]
auto Debug(pmacro::DeriveInput input, pmacro::Context& context) noexcept -> Output {
    return derive(input, context, Trait::Debug);
}

[[pmacro::define("rstd")]]
auto Display(pmacro::DeriveInput input, pmacro::Context& context) noexcept -> Output {
    return derive(input, context, Trait::Display);
}

[[pmacro::define("rstd")]]
auto Error(pmacro::DeriveInput input, pmacro::Context& context) noexcept -> Output {
    return derive(input, context, Trait::Error);
}

[[pmacro::define("rstd")]]
auto FromStr(pmacro::DeriveInput input, pmacro::Context& context) noexcept -> Output {
    return derive(input, context, Trait::FromStr);
}

[[pmacro::define("rstd")]]
auto EnumIter(pmacro::DeriveInput input, pmacro::Context& context) noexcept -> Output {
    return derive(input, context, Trait::EnumIter);
}

[[pmacro::define("rstd")]]
auto TryFrom(pmacro::DeriveInput input, pmacro::Context& context) noexcept -> Output {
    return derive(input, context, Trait::TryFrom);
}

[[pmacro::define("rstd")]]
auto Enum(pmacro::FunctionInput input, pmacro::Context& context) noexcept -> Output {
    return rstd::macro::enum_declaration(input, context);
}

[[pmacro::define("rstd")]]
auto EnumCheck(pmacro::DeriveInput input, pmacro::Context& context) noexcept -> Output {
    return rstd::macro::enum_check(input, context);
}

namespace rstd::macro::traits
{
[[pmacro::define("rstd")]]
auto Trait(pmacro::AttributeInput input, pmacro::Context& context) noexcept -> Output {
    return declaration(input, context);
}
} // namespace rstd::macro::traits

namespace rstd::macro::serde
{
[[pmacro::define("serde")]]
auto derive(pmacro::DeriveInput input, pmacro::Context& context) noexcept -> Output {
    return expand(input, context);
}
} // namespace rstd::macro::serde
