import rstd.core;
import rstd.tests.trait_macro;

using namespace trait_macro;

struct Local {
    int            n;
    constexpr auto read() const noexcept -> int { return n; }
    auto           value() -> int& { return n; }
    void           add(int amount, int factor) { n += amount * factor; }
    auto           subtract(int amount) -> int { return n -= amount; }
    constexpr auto eq(const int& other) const noexcept -> bool { return n == other; }
};

struct Inherited : rstd::DefaultInClass<Inherited, Compare<int>> {
    constexpr auto eq(const int& other) const noexcept -> bool { return other == 7; }
};
struct MissingRequired : rstd::DefaultInClass<MissingRequired, Compare<int>> {};

static_assert(rstd::Impled<Inherited, Compare<int>>);
static_assert(! rstd::Impled<MissingRequired, Compare<int>>);
static_assert(Inherited {}.ne(3) && ! Inherited {}.ne(7));

struct External {
    int         n;
    mutable int overrides {};
};
template<>
struct rstd::Impl<Read, External> : rstd::ImplBase<External> {
    constexpr auto read() const noexcept -> int { return this->self().n; }
};
template<>
struct rstd::Impl<Counter, External> : rstd::ImplBase<External> {
    auto value() -> int& { return this->self().n; }
    void add(int amount, int factor) { this->self().n += amount * factor; }
    auto subtract(int amount) -> int { return this->self().n -= amount; }
};
template<>
struct rstd::Impl<From<int>, External> : rstd::ImplBase<External> {
    static constexpr auto from(int input) noexcept -> External { return { input }; }
};
template<>
struct rstd::Impl<Compare<int>, External> : rstd::ImplBase<External> {
    constexpr auto eq(const int& other) const noexcept -> bool { return this->self().n == other; }
    constexpr auto ne(const int& other) const noexcept -> bool {
        ++this->self().overrides;
        return ! eq(other);
    }
};

static_assert(rstd::Impled<Local, Read, Counter>);
static_assert(rstd::Impled<Local, Inspect>);
static_assert(! rstd::Impled<External, Inspect>);
static_assert(rstd::mtp::same_as<From<int>::Input, int>);
static_assert(rstd::Impled<External, Read, Counter, From<int>>);
static_assert(From<int>::Api<External>::from(7).n == 7);

template<class T>
concept ReadExposesValue = requires(T& x) { rstd::trait_view<Read>(x).value(); };

template<class T>
concept Writable = requires(T& x) { rstd::trait_view<Counter>(x).value() = 1; };

template<class T>
concept BorrowsTemporary = requires { rstd::trait_view<Read>(T {}); };

static_assert(! ReadExposesValue<Local> && ! BorrowsTemporary<Local>);
static_assert(Writable<Local> && ! Writable<const Local>);
static_assert(Writable<External> && ! Writable<const External>);
static_assert([] {
    const Local local { 3 };
    return rstd::trait_view<Read>(local).read() == 3 && rstd::as<Compare<int>>(local).ne(4);
}());

template<class T>
auto check(T& value) -> bool {
    rstd::trait_view<Counter>(value).value() = 5;
    auto counter                             = rstd::dyn<Counter>::from_ref(value);
    if (counter->value() != 5) return false;
    counter->add(3);
    if (counter->subtract(2) != 6) return false;
    const auto& immutable  = value;
    auto        reader     = rstd::dyn<Read>::from_ref(immutable);
    auto        comparison = rstd::dyn<Compare<int>>::from_ref(immutable);
    return reader->read() == 6 && rstd::as<Read>(immutable).read() == 6 &&
           rstd::trait_view<Compare<int>>(immutable).ne(7) && ! comparison->ne(6);
}

struct NoRead {
    auto value() -> int&;
    void add(int, int);
    auto subtract(int) -> int;
};

struct WrongRead {
    auto read() const -> int;
};

struct ByteWriter {
    auto write(rstd::ref<rstd::u8[]>) -> rstd::usize;
};

struct IntSource {
    using Item = int;
    auto next() -> rstd::Option<int>;
};

struct Empty {
    auto next() -> rstd::Option<int> { return rstd::None(); }
};
struct StaleAlias : Empty {
    using Item = float;
    bool called {};
    auto first_or(int fallback) -> int {
        called = true;
        return fallback;
    }
};
struct WrongItem {
    auto next() -> rstd::Option<float>;
};
struct WrongShape {
    auto next() -> int;
};
template<>
struct rstd::Impl<Numbers, Local> : rstd::ImplBase<Local> {
    using Item = int;
    auto next() -> rstd::Option<int> { return rstd::Some(this->self().n); }
};
template<>
struct rstd::Impl<Numbers, IntSource> : rstd::ImplBase<IntSource> {
    using Item = float;
    auto next() -> rstd::Option<int>;
};

static_assert(rstd::mtp::same_as<rstd::trait_api_t<Numbers, Empty>::Item, int>);
static_assert(rstd::mtp::same_as<rstd::trait_api_t<Numbers, Empty>::Value, rstd::Option<int>>);
static_assert(rstd::Impled<StaleAlias, Numbers>);
static_assert(! rstd::Impled<WrongItem, Numbers>);
static_assert(! rstd::Impled<WrongShape, Numbers>);
static_assert(! rstd::Impled<IntSource, Numbers>);
static_assert(! rstd::Impled<Empty, Source>);

struct Failure {
    using Code = int;
};
template<class E>
struct Rows {
    using Index = unsigned;
    auto get(unsigned index) const -> rstd::Result<int, E>;
    auto next() -> rstd::Result<int, E>;
};
static_assert(rstd::Impled<Rows<Failure>, Cursor>);
static_assert(rstd::mtp::same_as<rstd::trait_api_t<Cursor, Rows<Failure>>::Error, Failure>);
static_assert(! rstd::Impled<Rows<int>, Cursor>);

auto check_numbers() -> bool {
    Empty      empty;
    StaleAlias custom;
    Local      local { 17 };
    return rstd::as<Numbers>(empty).first_or(9) == 9 &&
           rstd::trait_view<Numbers>(custom).first_or(9) == 9 && custom.called &&
           rstd::trait_view<Numbers>(local).first_or(9) == 17;
}

static_assert(! rstd::Impled<NoRead, Counter>);
static_assert(! rstd::Impled<WrongRead, Read>);
static_assert(rstd::Impled<ByteWriter, ByteSink>);
static_assert(rstd::Impled<IntSource, Source>);
static_assert(rstd::mtp::same_as<rstd::trait_api_t<Source, IntSource>::Item, int>);
static_assert(! rstd::Impled<int, Marker>);
template<>
struct rstd::Impl<Marker, External> {};
static_assert(rstd::Impled<External, Marker>);

struct Copyable : Duplicate::Api<Copyable> {
    int n;
    constexpr explicit Copyable(int value): n(value) {}
};

template<>
struct rstd::Impl<Duplicate, Copyable> : rstd::ImplBase<Copyable> {
    constexpr auto duplicate() const -> Copyable { return Copyable(this->self().n); }
    constexpr void copy_from(const Copyable& source) { this->self().n = source.n; }
};

static_assert(rstd::Impled<Copyable, Duplicate>);
static_assert([] {
    Copyable       value(1);
    const Copyable source(23);
    value.copy_from(source);
    return value.duplicate().n == 23;
}());

struct MoveOnly {
    int value;
    explicit MoveOnly(int n): value(n) {}
    MoveOnly(MoveOnly&&)      = default;
    MoveOnly(const MoveOnly&) = delete;
};

struct Consumer {
    int  value {};
    void put(MoveOnly input) { value = input.value; }
    void swap_with(MoveOnly& other) {
        int previous = value;
        value        = other.value;
        other.value  = previous;
    }
    auto apply(int (*fn)(int), int n) const -> int {
        [[unsafe]] { return fn(n); }
    }
    auto unwrap(rstd::Result<MoveOnly, rstd::Option<int>>&& result) -> MoveOnly {
        return result.unwrap();
    }
};
static_assert(rstd::Impled<Consumer, Sink<MoveOnly>>);

auto check_arguments() -> bool {
    Consumer consumer;
    auto     sink = rstd::dyn<Sink<MoveOnly>>::from_ref(consumer);
    sink->put(MoveOnly(4));
    MoveOnly other(9);
    sink->swap_with(other);
    if (other.value != 4 || consumer.value != 9) return false;
    if (sink->apply(
            [](int n) {
                return n * n;
            },
            7) != 49)
        return false;
    rstd::Result<MoveOnly, rstd::Option<int>> result = rstd::Ok(MoveOnly(11));
    return sink->unwrap(rstd::move(result)).value == 11;
}

int main() {
    Local    local {};
    External external {};
    if (! check(local) || ! check(external) || external.overrides != 2) return 1;
    return check_numbers() && check_arguments() ? 0 : 1;
}
