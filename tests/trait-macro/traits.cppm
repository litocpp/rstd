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

struct [[pmacro::attr("rstd::Trait")]] Numbers {
    typename Item;
    typename Value = rstd::Option<Item>;
    requires rstd::mtp::same_as<Item, int>;

    auto next() -> rstd::Option<Item>;
    auto first_or(Item fallback) -> Item { return next().unwrap_or(fallback); }
};

struct [[pmacro::attr("rstd::Trait")]] Cursor {
    typename Item;
    typename Error;
    typename Index = int;
    requires sizeof(typename Error::Code) == sizeof(int);

    auto get(Index index) const -> rstd::Result<Item, Error>;
    auto next() -> rstd::Result<Item, Error>;
};

template<typename T>
struct [[pmacro::attr("rstd::Trait")]] Compare {
    constexpr auto eq(const T& other) const noexcept -> bool;
    constexpr auto ne(const T& other) const noexcept -> bool { return ! eq(other); }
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
