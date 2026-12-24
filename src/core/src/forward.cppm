export module rstd.core:forward;
import :num.types;

namespace rstd::iter
{
export template<typename T>
struct SliceIter;
export template<typename T>
struct SliceIterMut;

export template<num::Integer T>
struct Range;
export template<num::Integer T>
struct RangeFrom;
export template<num::Integer T>
struct RangeTo;
export template<num::Integer T>
struct RangeToInclusive;
export template<num::Integer T>
struct RangeInclusive;
export struct RangeFull;
} // namespace rstd::iter

export namespace rstd::slice_
{
template<typename T, bool Exact, bool Mutable = false>
class SliceChunks;
template<typename T>
using Chunks = SliceChunks<T, false>;
template<typename T>
using ChunksMut = SliceChunks<T, false, true>;
template<typename T>
using ChunksExact = SliceChunks<T, true>;
template<typename T>
using ChunksExactMut = SliceChunks<T, true, true>;
template<typename T>
class Windows;
template<typename T, typename P, bool Mutable = false>
class ChunkBy;
template<typename T, typename P>
using ChunkByMut = ChunkBy<T, P, true>;
} // namespace rstd::slice_

namespace rstd
{
// Return statements copy-initialize, so an explicit move constructor may be skipped.
template<typename T>
inline constexpr bool noex_return_v = requires {
    { mtp::declval<void (*)(T) noexcept>()(mtp::declval<T>()) } noexcept;
};
} // namespace rstd

namespace rstd::result
{
export struct UnknownOk;
export struct UnknownErr;

export template<typename T, typename E>
class Result;

export template<typename T, typename TErr = UnknownErr>
constexpr auto Ok(T&& val) noexcept(mtp::noex_init_v<T, T>) -> Result<T, TErr>;

export template<typename TErr, typename T = UnknownOk>
constexpr auto Err(TErr&& val) noexcept(mtp::noex_init_v<TErr, TErr>) -> Result<T, TErr>;
} // namespace rstd::result

namespace rstd::option
{
export template<typename T>
class Option;
}
