import rstd;

using namespace rstd;
using mtp::declval;

struct ThrowingMove {
    ThrowingMove(ThrowingMove&&) noexcept(false);
};

struct ExplicitMove {
    explicit ExplicitMove(ExplicitMove&&) noexcept;
    ExplicitMove(const ExplicitMove&) noexcept(false);
};

using Plain    = Result<int, int>;
using Mixed    = Result<int, ThrowingMove>;
using Borrowed = Result<ThrowingMove&, int>;

static_assert(noexcept(declval<Mixed&>().ok()));
static_assert(! noexcept(declval<Mixed&>().err()));
static_assert(noexcept(declval<Borrowed&>().ok()));
static_assert(! noexcept(declval<Result<ThrowingMove, int>&>().ok()));
static_assert(noexcept(Ok(1)) && noexcept(Err(1)));
static_assert(noexcept(None<int>()) && noexcept(Some(1)));
static_assert(! noexcept(Some(declval<ThrowingMove>())));
static_assert(noexcept(declval<Option<int>&>().insert(1)));
static_assert(! noexcept(declval<Option<ThrowingMove>&>().insert(declval<ThrowingMove>())));
static_assert(noexcept(declval<Option<ThrowingMove&>&>().insert(declval<ThrowingMove&>())));
static_assert(! noexcept(declval<Option<ExplicitMove>&>().unwrap_unchecked()));
static_assert(noexcept(declval<Plain&>().unwrap(declval<source_location>())) ==
              ! panic_::can_unwind);
static_assert(noexcept(declval<Mixed&>().unwrap_unchecked()));
static_assert(! noexcept(declval<Mixed&>().unwrap_err_unchecked()));
static_assert(! noexcept(declval<Result<ExplicitMove, int>&>().unwrap_unchecked()));
static_assert(noexcept(try_::take_residual(declval<Plain&>())));
static_assert(! noexcept(try_::take_residual(declval<Mixed&>())));
static_assert(noexcept(try_::finish(try_::take_output(declval<Plain&>()))));
static_assert(noexcept(try_::finish(try_::take_output(declval<Borrowed&>()))));
static_assert(! noexcept(try_::take_output(declval<Result<ThrowingMove, int>&>())));

struct Source {
    int code;
};
struct Target {
    int code;
};
struct Fallible {};
struct Checked {};
template<>
struct rstd::Impl<convert::From<Source>, Target> {
    static auto from(Source source) noexcept -> Target { return { source.code }; }
};
template<>
struct rstd::Impl<convert::From<Source>, Fallible> {
    static auto from(Source) -> Fallible;
};
template<>
struct rstd::Impl<convert::TryFrom<Source>, Checked> {
    using Error = int;
    static auto try_from(Source) noexcept -> Result<Checked, int> { return Ok(Checked {}); }
};

static_assert(noexcept(convert::From<Source>::Api<Target>::from(Source {})));
static_assert(noexcept(rstd::into<Target>(Source {})));
static_assert(noexcept(rstd::into<Target>(declval<const Source&>())));
static_assert(! noexcept(rstd::into<Fallible>(Source {})));
static_assert(noexcept(rstd::try_from<Checked>(Source {})));
static_assert(noexcept(rstd::try_into<Checked>(Source {})));
static_assert(noexcept(rstd::try_from<Target>(Source {})));
static_assert(! noexcept(rstd::try_from<Fallible>(Source {})));
static_assert(noexcept(static_cast<Result<int, Target>>(declval<try_::ResultResidual<Source>>())));
static_assert(
    ! noexcept(static_cast<Result<int, Fallible>>(declval<try_::ResultResidual<Source>>())));
static_assert(noexcept(try_::resolve_fallback(
    [](Source) noexcept {
        return 1;
    },
    Source {})));
static_assert(! noexcept(try_::resolve_fallback(
    [](Source) {
        return 1;
    },
    Source {})));
static_assert(noexcept(try_::resolve_fallback(
    []() noexcept {
        return 1;
    },
    Source {})));
static_assert(noexcept(try_::resolve_fallback(2, Source {})));
static_assert(noexcept(try_::take_failure(declval<Plain&>())));
static_assert(! noexcept(try_::take_failure(declval<Mixed&>())));
static_assert(noexcept(try_::into_residual(declval<Mixed&&>())));
static_assert(! noexcept(try_::into_residual(declval<ThrowingMove&&>())));

int main() {
}
