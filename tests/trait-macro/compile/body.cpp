import rstd.core;

struct [[pmacro::attr("rstd::Trait")]] Create {
    static constexpr auto make(int n) noexcept -> Self;
    static constexpr auto zero() noexcept -> Self { return make(0); }
};

struct Number {
    int                   n;
    static constexpr auto make(int n) noexcept -> Number { return { n }; }
};

struct Offset {
    int                   n;
    static constexpr auto zero() noexcept -> Offset { return { 99 }; }
};

template<>
struct rstd::Impl<Create, Offset> {
    static constexpr auto make(int n) noexcept -> Offset { return { n + 1 }; }
};

struct Wrong {
    static auto make(int) -> Wrong;
};

static_assert(! rstd::Impled<Wrong, Create>);
static_assert(rstd::trait_api_t<Create, Number>::zero().n == 0);
static_assert(rstd::trait_api_t<Create, Offset>::zero().n == 1);
