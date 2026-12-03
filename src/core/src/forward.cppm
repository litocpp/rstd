export module rstd.core:forward;
import :num.types;

namespace rstd::iter
{
export template<num::Integer T>
struct Range;
}

namespace rstd::result
{
export struct UnknownOk;
export struct UnknownErr;

export template<typename T, typename E>
class Result;

export template<typename T, typename TErr = UnknownErr>
constexpr auto Ok(T&& val) -> Result<T, TErr>;

export template<typename TErr, typename T = UnknownOk>
constexpr auto Err(TErr&& val) -> Result<T, TErr>;
} // namespace rstd::result

namespace rstd::option
{
export template<typename T>
class Option;
}
