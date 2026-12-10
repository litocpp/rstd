export module rstd:forward;
import rstd.alloc;

namespace rstd_alloc = alloc;

namespace rstd
{

// we can't use export namespace xxx = mmm;
// as it's required `export import rstd.alloc;`

// TODO: gcc bug
// we can't use export using namespace xxx;

export namespace alloc
{
using rstd_alloc::allocator_ref;
using rstd_alloc::ArenaAllocator;
using rstd_alloc::ArenaStats;
using rstd_alloc::BumpArena;
using rstd_alloc::Global;
using rstd_alloc::sync::SharedAllocator;
using rstd_alloc::sync::ArcAllocator;
using rstd_alloc::GLOBAL;
using rstd_alloc::RecyclingArena;
using rstd_alloc::RecyclingArenaAllocator;
using rstd_alloc::RecyclingArenaStats;
} // namespace alloc

/// Smart pointer types for heap allocation.
export namespace boxed
{
/// A pointer type for heap allocation, analogous to Rust's `Box<T>`.
using rstd_alloc::boxed::Box;
} // namespace boxed

/// Reference-counted pointer types.
export namespace rc
{
using rstd_alloc::rc::allocate_make_rc;
using rstd_alloc::rc::make_rc;
using rstd_alloc::rc::make_rc_in;
using rstd_alloc::rc::try_make_rc_in;
using rstd_alloc::rc::make_rc_as_in;
using rstd_alloc::rc::try_make_rc_as_in;
using rstd_alloc::rc::RcRaw;
using rstd_alloc::rc::StoragePolicy;
using rstd_alloc::rc::Weak;
/// A single-threaded reference-counting pointer.
using rstd_alloc::rc::Rc;
} // namespace rc

/// Owning UTF-8 strings.
export namespace string
{
/// A growable UTF-8 encoded string.
using rstd_alloc::string::String;
using rstd_alloc::string::SmallString;
using rstd_alloc::string::SmallStr;
/// A trait for converting a value to a String.
using rstd_alloc::string::ToString;
} // namespace string

export namespace prelude
{
using rstd_alloc::boxed::Box;
using rstd_alloc::string::String;
using rstd_alloc::string::ToString;
using rstd_alloc::vec::Vec;
} // namespace prelude

/// A contiguous growable array type.
export namespace vec
{
/// A contiguous growable array type, analogous to Rust's `Vec<T>`.
using rstd_alloc::vec::Vec;
using rstd_alloc::vec::SmallVec;
using rstd_alloc::vec::SpareCapacity;
using rstd_alloc::vec::SpareSlot;
} // namespace vec

/// Ordered collection types.
export namespace collections
{
/// An ordered map backed by a B-tree.
using rstd_alloc::collections::BTreeMap;
/// An ordered set backed by a B-tree.
using rstd_alloc::collections::BTreeSet;
/// A hash map using open addressing.
using rstd_alloc::collections::HashMap;
using rstd_alloc::collections::HashTable;
/// A hash set using open addressing.
using rstd_alloc::collections::HashSet;
using rstd_alloc::collections::LruMap;
} // namespace collections

// export namespace borrow = rstd_alloc::borrow;
// export namespace rstd_alloc::fmt;
// export namespace rstd_alloc::format;
// export namespace rstd_alloc::slice;
// export namespace str_   = rstd_alloc::str_;
} // namespace rstd
