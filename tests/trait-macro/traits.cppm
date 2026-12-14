export module rstd.tests.trait_macro;

import rstd.core;

export namespace trait_macro
{
struct [[pmacro::attr("rstd::Trait")]] Read {
    constexpr auto read() const noexcept -> int;
};

struct [[pmacro::attr("rstd::Trait", Read)]] Counter {
    auto value() -> int&;
    void add(int amount, int factor = 1);
    auto subtract(int) -> int;
};

template<typename T>
struct [[pmacro::attr("rstd::Trait")]] From {
    using Input = T;
    static constexpr auto from(Input) noexcept -> Self;
};

struct [[pmacro::attr("rstd::Trait")]] ByteSink {
    auto write(rstd::ref<rstd::u8[]> data) -> rstd::usize;
};

struct [[pmacro::attr("rstd::Trait")]] Duplicate {
    constexpr auto duplicate() const -> Self;
    constexpr void copy_from(const Self& source);
};
} // namespace trait_macro

export struct [[pmacro::attr("rstd::Trait")]] Source {
    using Item = typename Self::Item;
    auto next() -> rstd::Option<Item>;
};

export template<typename T>
struct [[pmacro::attr("rstd::Trait")]] Sink {
    void put(T);
    void swap_with(T&);
    auto apply(int (*)(int), int) const -> int;
    auto unwrap(rstd::Result<T, rstd::Option<int>>&&) -> T;
};

export struct [[pmacro::attr("rstd::Trait")]] Marker {};

export struct [[pmacro::attr("rstd::Trait")]] Inspect {
    static constexpr bool direct { true };
    static constexpr bool allow_const_member_impl = true;
    auto                  read() noexcept -> int;
};
