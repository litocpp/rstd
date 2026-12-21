import rstd.core;

struct [[pmacro::attr("rstd::Trait")]] Overloaded {
    constexpr void put(int);
    constexpr void put(float);
};

struct Both {
    int            sum {};
    constexpr void put(int n) { sum += n; }
    constexpr void put(float) { sum += 10; }
};

struct OnlyInt {
    void put(int);
};

static_assert(! rstd::Impled<OnlyInt, Overloaded>);
static_assert([] {
    Both both;
    auto view = rstd::trait_view<Overloaded>(both);
    view.put(3);
    view.put(1.0f);
    return both.sum == 13;
}());

struct [[pmacro::attr("rstd::Trait")]] Accumulate {
    constexpr void put(int n);
    constexpr void put(float) { put(10); }
};

struct IntSink {
    int            sum {};
    constexpr void put(int n) { sum += n; }
};

static_assert([] {
    IntSink sink;
    rstd::as<Accumulate>(sink).put(1.0f);
    return sink.sum == 10;
}());
