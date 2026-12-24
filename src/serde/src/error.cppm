export module rstd.serde:error;
export import rstd.alloc;

using namespace rstd::prelude;
using ::alloc::boxed::Box;
using ::alloc::string::String;
using ::alloc::vec::Vec;
using ::alloc::sync::Arc;

export namespace rstd::serde
{

enum class ValueKind : rstd::uint8_t
{
    Null,
    Unit,
    Boolean,
    SignedInteger,
    UnsignedInteger,
    Float,
    String,
    Bytes,
    Sequence,
    Map,
    Enum,
    Extension,
};

auto value_kind_name(ValueKind kind) noexcept -> ref<str>;

enum class PathSegmentKind : rstd::uint8_t
{
    Field,
    Index,
    MapKey,
    Variant,
};

class PathSegment {
    PathSegmentKind kind_;
    Option<String>  name_;
    usize           index_ {};

    PathSegment(PathSegmentKind kind, Option<String> name, usize index) noexcept;

public:
    static auto field(ref<str> name) noexcept(! rstd::panic_::can_unwind) -> PathSegment;
    static auto index(usize value) noexcept(! rstd::panic_::can_unwind) -> PathSegment;
    static auto map_key(ref<str> name) noexcept(! rstd::panic_::can_unwind) -> PathSegment;
    static auto variant(ref<str> name) noexcept(! rstd::panic_::can_unwind) -> PathSegment;

    constexpr auto kind() const noexcept -> PathSegmentKind { return kind_; }
    constexpr auto index() const noexcept -> usize { return index_; }
    auto           name() const noexcept [[clang::lifetimebound]] -> Option<ref<str>> {
        if (name_.is_none()) return None();
        return Some(name_->as_str());
    }
    auto clone() const noexcept(! rstd::panic_::can_unwind) -> PathSegment;
};

class DataPath {
    Option<Arc<Vec<PathSegment>>> segments_;

    auto with_segment(PathSegment segment) const noexcept(! rstd::panic_::can_unwind) -> DataPath;

public:
    DataPath() noexcept;
    explicit DataPath(Vec<PathSegment> segments) noexcept(! rstd::panic_::can_unwind);

    auto segments() const noexcept [[clang::lifetimebound]] -> slice<PathSegment> {
        return segments_.is_some() ? (*segments_)->as_slice() : slice<PathSegment> {};
    }
    auto clone() const noexcept(! rstd::panic_::can_unwind) -> DataPath;
    auto with_field(ref<str> name) const noexcept(! rstd::panic_::can_unwind) -> DataPath;
    auto with_index(usize index) const noexcept(! rstd::panic_::can_unwind) -> DataPath;
    auto with_map_key(ref<str> name) const noexcept(! rstd::panic_::can_unwind) -> DataPath;
    auto with_variant(ref<str> name) const noexcept(! rstd::panic_::can_unwind) -> DataPath;
};

// Ancestors and names must outlive synchronous child calls. Snapshot before escape.
class PathTrace {
    DataPath         root_;
    const PathTrace* parent_ {};
    PathSegmentKind  kind_ { PathSegmentKind::Index };
    Option<ref<str>> name_;
    usize            index_ {};

    PathTrace(const PathTrace& parent,
              PathSegmentKind  kind,
              Option<ref<str>> name,
              usize            index) noexcept
        : parent_(rstd::addressof(parent)), kind_(kind), name_(name), index_(index) {}

public:
    PathTrace() = default;
    PathTrace(DataPath root) noexcept: root_(rstd::move(root)) {}

    auto clone() const noexcept(! rstd::panic_::can_unwind) -> PathTrace {
        auto trace    = PathTrace(root_.clone());
        trace.parent_ = parent_;
        trace.kind_   = kind_;
        trace.name_   = name_;
        trace.index_  = index_;
        return trace;
    }
    auto with_field(ref<str> name [[clang::lifetimebound]]) const& noexcept [[clang::lifetimebound]]
    -> PathTrace {
        return PathTrace(*this, PathSegmentKind::Field, Some(name), usize());
    }
    auto with_index(usize index) const& noexcept [[clang::lifetimebound]] -> PathTrace {
        return PathTrace(*this, PathSegmentKind::Index, None(), index);
    }
    auto with_map_key(ref<str> name [[clang::lifetimebound]]) const& noexcept
        [[clang::lifetimebound]] -> PathTrace {
        return PathTrace(*this, PathSegmentKind::MapKey, Some(name), usize());
    }
    auto with_variant(ref<str> name [[clang::lifetimebound]]) const& noexcept
        [[clang::lifetimebound]] -> PathTrace {
        return PathTrace(*this, PathSegmentKind::Variant, Some(name), usize());
    }
    auto with_field(ref<str>) const&& -> PathTrace   = delete;
    auto with_index(usize) const&& -> PathTrace      = delete;
    auto with_map_key(ref<str>) const&& -> PathTrace = delete;
    auto with_variant(ref<str>) const&& -> PathTrace = delete;

    auto snapshot() const noexcept(! rstd::panic_::can_unwind) -> DataPath;
};

enum class ErrorKind : rstd::uint8_t
{
    TypeMismatch,
    MissingField,
    UnknownField,
    UnknownVariant,
    DuplicateField,
    InvalidValue,
    Invariant,
    Unsupported,
    UnexpectedEnd,
};

class Error {
    ErrorKind                      kind_;
    DataPath                       path_;
    Option<ValueKind>              expected_;
    Option<ValueKind>              actual_;
    Option<String>                 message_;
    Option<Box<dyn<error::Error>>> source_;

    Error(ErrorKind                      kind,
          DataPath                       path,
          Option<ValueKind>              expected,
          Option<ValueKind>              actual,
          Option<String>                 message,
          Option<Box<dyn<error::Error>>> source) noexcept;

public:
    static auto type_mismatch(DataPath  path,
                              ValueKind expected,
                              ValueKind actual) noexcept(! rstd::panic_::can_unwind) -> Error;
    static auto missing_field(DataPath path, ref<str> field) noexcept(! rstd::panic_::can_unwind)
        -> Error;
    static auto unknown_field(DataPath path, ref<str> field) noexcept(! rstd::panic_::can_unwind)
        -> Error;
    static auto unknown_variant(DataPath path,
                                ref<str> variant) noexcept(! rstd::panic_::can_unwind) -> Error;
    static auto duplicate_field(DataPath path, ref<str> field) noexcept(! rstd::panic_::can_unwind)
        -> Error;
    static auto invalid_value(DataPath path, ref<str> message) noexcept(! rstd::panic_::can_unwind)
        -> Error;
    template<typename Source>
        requires Impled<mtp::rm_cvf<Source>, error::Error>
    static auto invalid_value_with_source(DataPath path, ref<str> message, Source source) -> Error {
        return Error(ErrorKind::InvalidValue,
                     rstd::move(path),
                     None(),
                     None(),
                     Some(String::make(message)),
                     Some(Box<dyn<error::Error>>::make(rstd::move(source))));
    }
    static auto invariant(DataPath path, ref<str> message) noexcept(! rstd::panic_::can_unwind)
        -> Error;
    static auto unsupported(DataPath path, ref<str> message) noexcept(! rstd::panic_::can_unwind)
        -> Error;
    static auto unexpected_end(DataPath path) noexcept(! rstd::panic_::can_unwind) -> Error;

    constexpr auto kind() const noexcept -> ErrorKind { return kind_; }
    auto path() const noexcept [[clang::lifetimebound]] -> const DataPath& { return path_; }
    constexpr auto expected() const noexcept -> Option<ValueKind> { return expected_; }
    constexpr auto actual() const noexcept -> Option<ValueKind> { return actual_; }
    auto           message() const noexcept [[clang::lifetimebound]] -> Option<ref<str>> {
        if (message_.is_none()) return None();
        return Some(message_->as_str());
    }
    auto source() const noexcept [[clang::lifetimebound]] -> Option<error::ErrorRef> {
        if (source_.is_none()) return None();
        return Some(source_->as_ref());
    }
};

} // namespace rstd::serde

namespace rstd
{

template<>
struct Impl<fmt::Display, serde::Error> : ImplBase<serde::Error> {
    auto fmt(fmt::Formatter& formatter) const -> bool;
};

template<>
struct Impl<fmt::Debug, serde::Error> : ImplBase<serde::Error> {
    auto fmt(fmt::Formatter& formatter) const -> bool;
};

template<>
struct Impl<error::Error, serde::Error> : ImplBase<serde::Error> {
    auto source() const noexcept -> Option<error::ErrorRef> { return this->self().source(); }
};

} // namespace rstd
