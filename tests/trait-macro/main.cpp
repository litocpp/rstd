import rstd.core;
import rstd.tests.trait_macro;

using namespace trait_macro;

struct Local {
    int            n;
    constexpr auto read() const noexcept -> int { return n; }
    auto           value() -> int& { return n; }
    void           add(int amount, int factor) { n += amount * factor; }
    auto           subtract(int amount) -> int { return n -= amount; }
};

struct External {
    int n;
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

static_assert(rstd::Impled<Local, Read, Counter>);
static_assert(rstd::Impled<Local, Inspect>);
static_assert(! rstd::Impled<External, Inspect>);
static_assert(rstd::mtp::same_as<From<int>::Input, int>);
static_assert(rstd::Impled<External, Read, Counter, From<int>>);
static_assert(From<int>::Api<External>::from(7).n == 7);

template<class T>
auto check(T& value) -> bool {
    auto counter     = rstd::dyn<Counter>::from_ref(value);
    counter->value() = 5;
    counter->add(3);
    if (counter->subtract(2) != 6) return false;
    const auto& immutable = value;
    auto        reader    = rstd::dyn<Read>::from_ref(immutable);
    return reader->read() == 6 && rstd::as<Read>(immutable).read() == 6;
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

static_assert(! rstd::Impled<NoRead, Counter>);
static_assert(! rstd::Impled<WrongRead, Read>);
static_assert(rstd::Impled<ByteWriter, ByteSink>);
static_assert(rstd::Impled<IntSource, Source>);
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
    return check(local) && check(external) && check_arguments() ? 0 : 1;
}
