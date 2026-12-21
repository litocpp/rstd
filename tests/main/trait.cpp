#include <rstd/test/gtest.hpp>
#include <sstream>
#include <string>
#include <any>

import rstd;

// Example traits for testing
struct CloneTrait {
    template<typename T, typename = void>
    struct Api {
        using Trait = CloneTrait;
        T clone() const { return rstd::trait_call<0>(this); }
    };

    template<typename T>
    using Funcs = rstd::TraitFuncs<&T::clone>;
};

struct DisplayTrait {
    template<typename T, typename = void>

    struct Api {
        using Trait = DisplayTrait;
        void display(std::ostream& os) const { return rstd::trait_call<0>(this, os); }
    };

    template<typename T>
    using Funcs = rstd::TraitFuncs<&T::display>;
};

struct AddableTrait {
    template<typename T, typename = void>
    struct Api {
        using Trait = AddableTrait;
        T add(const T& other) const { return rstd::trait_call<0>(this, other); }
    };

    template<typename T>
    using Funcs = rstd::TraitFuncs<&T::add>;
};

struct MultiplyableTrait {
    template<typename T, typename = void>
    struct Api {
        using Trait = MultiplyableTrait;
        T multiply(int factor) const { return rstd::trait_call<0>(this, factor); }
    };

    template<typename T>
    using Funcs = rstd::TraitFuncs<&T::multiply>;
};

struct StringConverterTrait {
    template<typename T, typename = void>
    struct Api {
        using Trait = StringConverterTrait;
        std::string to_string() const { return rstd::trait_call<0>(this); }
        std::string to_hex() const { return rstd::trait_call<1>(this); }
        std::string to_binary() const { return rstd::trait_call<2>(this); }
    };

    template<typename T>
    using Funcs = rstd::TraitFuncs<&T::to_string, &T::to_hex, &T::to_binary>;
};

struct EmptyNonDirectTrait {
    template<typename Self, typename = void>
    struct Api {
        using Trait = EmptyNonDirectTrait;
    };

    template<typename>
    using Funcs = rstd::TraitFuncs<>;
};

static_assert(! rstd::Impled<int, EmptyNonDirectTrait>);

struct MutableReferenceTrait {
    template<typename T, typename = void>
    struct Api {
        using Trait = MutableReferenceTrait;
        auto value() -> int& { return rstd::trait_call<0>(this); }
    };

    template<typename T>
    using Funcs = rstd::TraitFuncs<&T::value>;
};

struct MutableReferenceValue {
    int value;
};

template<>
struct rstd::Impl<MutableReferenceTrait, MutableReferenceValue>
    : rstd::ImplBase<MutableReferenceValue> {
    auto value() -> int& { return this->self().value; }
};

static_assert(rstd::Impled<MutableReferenceValue, MutableReferenceTrait>);

struct ConstexprReceiverTrait {
    template<typename T, typename = void>
    struct Api {
        using Trait = ConstexprReceiverTrait;
        constexpr auto read() const -> int { return rstd::trait_call<0>(this); }
        constexpr auto write(int value) -> void { return rstd::trait_call<1>(this, value); }
    };

    template<typename T>
    using Funcs = rstd::TraitFuncs<&T::read, &T::write>;
};

struct ConstexprReceiver : ConstexprReceiverTrait::Api<ConstexprReceiver> {
    int value;

    explicit constexpr ConstexprReceiver(int input): value(input) {}
};

template<>
struct rstd::Impl<ConstexprReceiverTrait, ConstexprReceiver> : rstd::ImplBase<ConstexprReceiver> {
    constexpr auto read() const -> int { return this->self().value; }
    constexpr auto write(int value) -> void { this->self().value = value; }
};

consteval auto constexpr_mutable_receiver() -> bool {
    ConstexprReceiver value { 7 };
    auto              impl   = rstd::as<ConstexprReceiverTrait>(value);
    auto              copied = impl;
    copied.write(11);
    const auto& readonly   = value;
    const auto  const_impl = rstd::as<ConstexprReceiverTrait>(readonly);
    return impl.read() == 11 && const_impl.read() == 11 && readonly.read() == 11;
}

consteval auto constexpr_const_receiver() -> bool {
    const ConstexprReceiver value { 19 };
    const auto              impl = rstd::as<ConstexprReceiverTrait>(value);
    return impl.read() == 19 && value.read() == 19;
}

static_assert(constexpr_mutable_receiver());
static_assert(constexpr_const_receiver());
static_assert([] {
    ConstexprReceiver value { 4 };
    auto              view = rstd::trait_view<ConstexprReceiverTrait>(value);
    view.write(7);
    const auto& borrowed = value;
    return rstd::trait_view<ConstexprReceiverTrait>(borrowed).read() == 7;
}());

TEST(Trait, TypedReceiverPreservesMutableAndConstAccess) {
    ConstexprReceiver value { 7 };
    auto              impl = rstd::as<ConstexprReceiverTrait>(value);
    impl.write(11);
    EXPECT_EQ(value.value, 11);
    const auto& readonly   = value;
    const auto  const_impl = rstd::as<ConstexprReceiverTrait>(readonly);
    EXPECT_EQ(const_impl.read(), 11);
    EXPECT_EQ(readonly.read(), 11);
    const ConstexprReceiver constant { 19 };
    EXPECT_EQ(rstd::as<ConstexprReceiverTrait>(constant).read(), 19);
    EXPECT_EQ(constant.read(), 19);
}

// Base structure for fields
struct TestClassFields {
    int value;
    explicit TestClassFields(int v = 0): value(v) {}
};

struct TestClass : public TestClassFields {
    using TestClassFields::TestClassFields;

    TestClass clone() const { return TestClass(value); }

    void display(std::ostream& os) const { os << "TestClass(" << value << ")"; }

    TestClass add(const TestClass& other) const { return TestClass(value + other.value); }

    TestClass multiply(int factor) const { return TestClass(value * factor); }

    std::string to_string() const { return std::to_string(value); }

    std::string to_hex() const {
        std::stringstream ss;
        ss << "0x" << std::hex << value;
        return ss.str();
    }

    std::string to_binary() const {
        if (value == 0) return "0b0";
        std::string result = "0b";
        for (int i = sizeof(int) * 8 - 1; i >= 0; --i) {
            if (result.length() > 2 || (value & (1 << i))) {
                result += (value & (1 << i)) ? '1' : '0';
            }
        }
        return result;
    }
};

struct PlainInClassDisplay {
    int value;

    void display(std::ostream& os) const { os << "plain(" << value << ")"; }
};

struct OverriddenInClassDisplay {
    void display(std::ostream& os) const { os << "in-class"; }
};

template<>
struct rstd::Impl<DisplayTrait, OverriddenInClassDisplay>
    : rstd::ImplBase<OverriddenInClassDisplay> {
    void display(std::ostream& os) const { os << "external"; }
};

static_assert(rstd::Impled<PlainInClassDisplay, DisplayTrait>);
static_assert(rstd::Impled<OverriddenInClassDisplay, DisplayTrait>);

TEST(Trait, PlainInClassWithoutExternalImpl) {
    PlainInClassDisplay value { 42 };
    static_assert(std::is_same_v<decltype(rstd::as<DisplayTrait>(value)), PlainInClassDisplay&>);

    std::ostringstream direct;
    rstd::as<DisplayTrait>(value).display(direct);
    EXPECT_EQ(direct.str(), "plain(42)");

    std::ostringstream via_view;
    rstd::trait_view<DisplayTrait>(value).display(via_view);
    EXPECT_EQ(via_view.str(), "plain(42)");

    auto               dynamic = rstd::dyn<DisplayTrait>::from_ref(value);
    std::ostringstream via_dyn;
    dynamic->display(via_dyn);
    EXPECT_EQ(via_dyn.str(), "plain(42)");
}

TEST(Trait, ExternalImplOverridesPlainInClass) {
    OverriddenInClassDisplay value;

    std::ostringstream direct;
    value.display(direct);
    EXPECT_EQ(direct.str(), "in-class");

    std::ostringstream via_trait;
    rstd::as<DisplayTrait>(value).display(via_trait);
    EXPECT_EQ(via_trait.str(), "external");

    std::ostringstream via_view;
    rstd::trait_view<DisplayTrait>(value).display(via_view);
    EXPECT_EQ(via_view.str(), "external");

    auto               dynamic = rstd::dyn<DisplayTrait>::from_ref(value);
    std::ostringstream via_dyn;
    dynamic->display(via_dyn);
    EXPECT_EQ(via_dyn.str(), "external");
}

TEST(Trait, DisplayTrait) {
    TestClass          obj(42);
    std::ostringstream oss;
    obj.display(oss);
    EXPECT_EQ(oss.str(), "TestClass(42)");
}

TEST(Trait, DynamicDispatchTest) {
    TestClass          obj(42);
    auto               dyn = rstd::dyn<DisplayTrait>::from_ref(obj);
    std::ostringstream oss;
    dyn->display(oss);
    EXPECT_EQ(oss.str(), "TestClass(42)");
}

TEST(Trait, DynamicDispatchPreservesReferenceReturn) {
    MutableReferenceValue value { 42 };
    auto                  dynamic = rstd::dyn<MutableReferenceTrait>::from_ref(value);

    dynamic->value() = 73;

    EXPECT_EQ(value.value, 73);
}

TEST(Trait, ComplexTrait) {
    TestClass a(10);
    TestClass b(5);

    auto sum = a.add(b);
    EXPECT_EQ(sum.value, 15);

    auto product = sum.multiply(2);
    EXPECT_EQ(product.value, 30);
    std::ostringstream oss;
    product.display(oss);
    EXPECT_EQ(oss.str(), "TestClass(30)");
}

// Add new test at the end
TEST(Trait, StringConverterTrait) {
    TestClass obj(42);

    // Test direct trait usage
    EXPECT_EQ(obj.to_string(), "42");
    EXPECT_EQ(obj.to_hex(), "0x2a");
    EXPECT_EQ(obj.to_binary(), "0b101010");

    // Test dynamic dispatch
    auto converter = rstd::dyn<StringConverterTrait>::from_ref(obj);
    EXPECT_EQ(converter->to_string(), "42");
    EXPECT_EQ(converter->to_hex(), "0x2a");
    EXPECT_EQ(converter->to_binary(), "0b101010");
}

TEST(Trait, StringConverterDynTest) {
    TestClass obj(255);

    // Test dynamic dispatch through pointer
    auto dyn1 = rstd::dyn<StringConverterTrait>::from_ptr(&obj);
    EXPECT_EQ(dyn1->to_string(), "255");
    EXPECT_EQ(dyn1->to_hex(), "0xff");
    EXPECT_EQ(dyn1->to_binary(), "0b11111111");

    // Test dynamic dispatch through reference
    auto dyn2 = rstd::dyn<StringConverterTrait>::from_ref(obj);
    EXPECT_EQ(dyn2->to_string(), "255");
    EXPECT_EQ(dyn2->to_hex(), "0xff");

    // Test moving Dyn object
    auto dyn3 = std::move(dyn1);
    EXPECT_EQ(dyn3->to_binary(), "0b11111111");

    // Test const reference
    const TestClass& const_ref = obj;
    auto             dyn4      = rstd::dyn<StringConverterTrait>::from_ref(const_ref);
    EXPECT_EQ(dyn4->to_string(), "255");
}

TEST(Trait, ConstDynTest) {
    const TestClass obj(42);

    // Test const dynamic dispatch
    auto               dyn = rstd::dyn<DisplayTrait>::from_ref(obj);
    std::ostringstream oss;
    dyn->display(oss);
    EXPECT_EQ(oss.str(), "TestClass(42)");

    // Test const dynamic dispatch with multiple traits
    auto str_dyn = rstd::dyn<StringConverterTrait>::from_ref(obj);
    EXPECT_EQ(str_dyn->to_string(), "42");
    EXPECT_EQ(str_dyn->to_hex(), "0x2a");
    EXPECT_EQ(str_dyn->to_binary(), "0b101010");

    // Test const pointer with dynamic dispatch
    const TestClass* ptr     = &obj;
    auto             ptr_dyn = rstd::dyn<StringConverterTrait>::from_ptr(ptr);
    EXPECT_EQ(ptr_dyn->to_string(), "42");

    // Verify that the type system prevents modification
    static_assert(std::is_same_v<decltype(dyn), rstd::ref<rstd::dyn<DisplayTrait>>>,
                  "Should be const Dyn type");
    static_assert(std::is_same_v<decltype(str_dyn), rstd::ref<rstd::dyn<StringConverterTrait>>>,
                  "Should be const Dyn type");
}

struct InClass {
    int            a;
    constexpr auto clone() const -> InClass { return { a }; }
};

struct InClassDef : rstd::DefaultInClass<InClassDef, rstd::clone::Clone> {
    int a;
    constexpr InClassDef()                                     = default;
    InClassDef(const InClassDef&)                              = delete;
    constexpr InClassDef(InClassDef&&)                         = default;
    auto           operator=(const InClassDef&) -> InClassDef& = delete;
    constexpr auto operator=(InClassDef&&) -> InClassDef&      = default;

    constexpr auto clone() const -> InClassDef {
        InClassDef o {};
        o.a = a;
        return o;
    }
};

template<>
struct rstd::Impl<rstd::clone::Clone, InClass> : rstd::DefaultInImpl<rstd::clone::Clone, InClass> {
    constexpr auto clone() const -> InClass { return this->self().clone(); }
};

struct CloneOnly {
    int a;
    CloneOnly()                                    = default;
    CloneOnly(const CloneOnly&)                    = delete;
    CloneOnly(CloneOnly&&)                         = default;
    auto operator=(const CloneOnly&) -> CloneOnly& = delete;
    auto operator=(CloneOnly&&) -> CloneOnly&      = default;

    auto clone() const -> CloneOnly {
        CloneOnly o {};
        o.a = a;
        return o;
    }
};

static_assert(rstd::Impled<InClassDef, rstd::clone::Clone>);
static_assert(rstd::Impled<CloneOnly, rstd::clone::Clone>);

struct MissingClone : rstd::clone::Clone::Members<MissingClone> {
    MissingClone(const MissingClone&) = delete;
};
static_assert(! rstd::Impled<MissingClone, rstd::clone::Clone>);

struct NonAssignableClone {
    NonAssignableClone(const NonAssignableClone&)                    = delete;
    auto operator=(const NonAssignableClone&) -> NonAssignableClone& = delete;
    auto clone() const -> NonAssignableClone;
};
static_assert(! rstd::Impled<NonAssignableClone, rstd::clone::Clone>);

struct BadNe {
    auto eq(const int&) const noexcept -> bool;
    auto ne(const int&) const -> bool;
};
static_assert(! rstd::Impled<BadNe, rstd::cmp::PartialEq<int>>);

struct PlainEq {
    int            value;
    constexpr auto eq(const int& rhs) const noexcept -> bool { return value == rhs; }
};
struct CustomNe {
    int* calls;
    auto eq(const int&) const noexcept -> bool { return true; }
    auto ne(const int&) const noexcept -> bool {
        ++*calls;
        return false;
    }
};

TEST(Trait, DefaultWithoutBase) {
    CloneOnly value, source;
    source.a = 42;
    rstd::as<rstd::clone::Clone>(value).clone_from(source);
    EXPECT_EQ(value.a, 42);
    using Compare = rstd::cmp::PartialEq<int>;
    PlainEq plain { 5 };
    EXPECT_TRUE(rstd::as<Compare>(plain).ne(4));
    EXPECT_FALSE(rstd::dyn<Compare>::from_ref(plain)->ne(5));

    int      calls = 0;
    CustomNe custom { &calls };
    EXPECT_FALSE(rstd::as<Compare>(custom).ne(1));
    EXPECT_FALSE(rstd::dyn<Compare>::from_ref(custom)->ne(2));
    EXPECT_EQ(calls, 2);
}

constexpr auto constexpr_default_clone_from() -> bool {
    int       value  = 1;
    const int source = 7;
    rstd::as<rstd::clone::Clone>(value).clone_from(source);
    if (value != 7 || rstd::as<rstd::clone::Clone>(source).clone() != 7) return false;

    InClass       external { 2 };
    const InClass external_source { 11 };
    rstd::as<rstd::clone::Clone>(external).clone_from(external_source);
    if (external.a != 11) return false;

    InClassDef local {};
    InClassDef local_source {};
    local_source.a = 19;
    rstd::as<rstd::clone::Clone>(local).clone_from(local_source);
    const auto& readonly = local;
    static_assert(
        rstd::mtp::same_as<decltype(rstd::as_impl<rstd::clone::Clone>(local)), InClassDef&>);
    static_assert(rstd::mtp::same_as<decltype(rstd::as_impl<rstd::clone::Clone>(readonly)),
                                     const InClassDef&>);
    return readonly.a == 19 && rstd::as<rstd::clone::Clone>(readonly).clone().a == 19;
}

static_assert(rstd::Impled<int, rstd::clone::Clone>);
static_assert(constexpr_default_clone_from());

TEST(Trait, ConstexprDefaultCloneFrom) {
    EXPECT_TRUE(constexpr_default_clone_from());
}

TEST(Trait, InClass) {
    {
        InClass m { 100 };
        auto    mm = rstd::as<rstd::clone::Clone>(m);
        static_assert(! rstd::mtp::is_const<decltype(mm)>);
        auto n = mm.clone();
        (void)n;
        EXPECT_EQ(m.a, 100);
        InClass source { 7 };
        mm.clone_from(source);
        EXPECT_EQ(m.a, 7);
    }
    {
        InClassDef m, n;
        static_assert(std::is_same_v<decltype(rstd::as<rstd::clone::Clone>(m)), InClassDef&>);
        m.a = 100;
        n.a = 1000;
        rstd::as<rstd::clone::Clone>(m).clone_from(n);
        EXPECT_EQ(m.a, 1000);
        m.a = 888;
        n.clone_from(m);
        EXPECT_EQ(n.a, m.a);
    }
}

struct EqOnly : rstd::DefaultInClass<EqOnly, rstd::cmp::PartialEq<EqOnly>> {
    int a;
    explicit EqOnly(int v): a(v) {}
    auto eq(const EqOnly& other) const noexcept -> bool { return a == other.a; }
};

struct RequiredIter : rstd::DefaultInClass<RequiredIter, rstd::iter::Iterator> {
    using Item = int;

    int left;

    explicit RequiredIter(int v): left(v) {}

    auto next() -> rstd::Option<int> {
        if (left == 0) return rstd::None();
        return rstd::Some(left--);
    }
};

static_assert(rstd::Impled<EqOnly, rstd::cmp::PartialEq<EqOnly>>);
static_assert(rstd::Impled<RequiredIter, rstd::iter::Iterator>);

struct OverrideEq : rstd::DefaultInClass<OverrideEq, rstd::cmp::PartialEq<OverrideEq>> {
    int a;
    explicit OverrideEq(int v): a(v) {}
    auto eq(const OverrideEq& other) const noexcept -> bool { return a == other.a; }
};

template<>
struct rstd::Impl<rstd::cmp::PartialEq<OverrideEq>, OverrideEq>
    : rstd::DefaultInImpl<rstd::cmp::PartialEq<OverrideEq>, OverrideEq> {
    auto eq(const OverrideEq&) const noexcept -> bool { return false; }
};

static_assert(rstd::Impled<OverrideEq, rstd::cmp::PartialEq<OverrideEq>>);

TEST(Trait, RequiredWithDefault) {
    EqOnly a { 1 };
    EqOnly b { 2 };
    EXPECT_TRUE(a.eq(a));
    EXPECT_TRUE(a.ne(b));
    EXPECT_TRUE(rstd::as<rstd::cmp::PartialEq<EqOnly>>(a).eq(a));
    EXPECT_TRUE(rstd::as<rstd::cmp::PartialEq<EqOnly>>(a).ne(b));

    auto dyn_eq = rstd::dyn<rstd::cmp::PartialEq<EqOnly>>::from_ref(a);
    EXPECT_TRUE(dyn_eq->eq(a));
    EXPECT_TRUE(dyn_eq->ne(b));

    RequiredIter direct { 3 };
    EXPECT_EQ(rstd::move(direct).count(), rstd::usize(3));

    RequiredIter via_trait { 2 };
    EXPECT_EQ(rstd::as<rstd::iter::Iterator>(via_trait).count(), rstd::usize(2));
}

TEST(Trait, ExternalImplOverridesInClass) {
    OverrideEq a { 1 };
    EXPECT_TRUE(a.eq(a));
    EXPECT_FALSE(rstd::as<rstd::cmp::PartialEq<OverrideEq>>(a).eq(a));

    auto dyn_eq = rstd::dyn<rstd::cmp::PartialEq<OverrideEq>>::from_ref(a);
    EXPECT_FALSE(dyn_eq->eq(a));
    EXPECT_TRUE(dyn_eq->ne(a));
}

using rstd::boxed::Box;
TEST(Trait, Dyn) {
    using namespace rstd;
    auto b = Box<dyn<DisplayTrait>>::from_raw(dyn<DisplayTrait>::from_ptr(new TestClass { 42 }));
    std::ostringstream oss;
    b->display(oss);
    EXPECT_EQ(oss.str(), "TestClass(42)");
}
