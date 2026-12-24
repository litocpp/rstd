#include <rstd/test/gtest.hpp>

#include <type_traits>

import rstd;

using rstd::boxed::Box;

static_assert(rstd::Impled<Box<int>, rstd::ops::Deref>);
static_assert(rstd::Impled<Box<int>, rstd::ops::DerefMut>);
static_assert(sizeof(Box<int>) == sizeof(int*));
static_assert(
    rstd::mtp::same_as<decltype(rstd::mtp::declval<Box<rstd::u8[]>&>().get()), rstd::byte*>);
static_assert(
    rstd::mtp::same_as<decltype(rstd::mtp::declval<Box<rstd::u8[]> const&>().as_ptr().as_raw_ptr()),
                       rstd::byte const*>);
static_assert(rstd::mtp::same_as<decltype(rstd::mtp::declval<Box<rstd::u8[]>&>().begin()),
                                 rstd::mut_ptr<rstd::u8>>);

namespace
{

struct ThrowingCapture {
    ThrowingCapture() = default;
    ThrowingCapture(ThrowingCapture&&) noexcept(false);
    void operator()() {}
};
using CallbackBox = rstd::boxed::Box<rstd::dyn<rstd::FnMut<void()>>>;
static_assert(noexcept(CallbackBox::make([] {
              })) == ! rstd::panic_::can_unwind);
static_assert(! noexcept(CallbackBox::make(rstd::mtp::declval<ThrowingCapture>())));

struct Counter {
    static inline int alive = 0;

    int v = 0;

    Counter(): v(0) { ++alive; }
    explicit Counter(int x): v(x) { ++alive; }

    Counter(const Counter& o): v(o.v) { ++alive; }
    Counter(Counter&& o) noexcept: v(o.v) { ++alive; }

    Counter& operator=(const Counter&)     = default;
    Counter& operator=(Counter&&) noexcept = default;

    ~Counter() { --alive; }
};

struct CallbackDropProbe {
    int* drops;

    explicit CallbackDropProbe(int& drops): drops(&drops) {}
    CallbackDropProbe(const CallbackDropProbe&)            = delete;
    CallbackDropProbe& operator=(const CallbackDropProbe&) = delete;

    CallbackDropProbe(CallbackDropProbe&& other) noexcept: drops(other.drops) {
        other.drops = nullptr;
    }

    ~CallbackDropProbe() {
        [[unsafe]] {
            if (drops != nullptr) ++*drops;
        }
    }

    void operator()() {}
};

TEST(BoxTest, MakeAndAccess) {
    {
        auto b = Box<int>::make(42);
        ASSERT_NE(b.get(), nullptr);
        [[unsafe]] { EXPECT_EQ(*b.get(), 42); }
    }

    // Counter 版本：确保构造/析构生命周期正确
    EXPECT_EQ(Counter::alive, 0);
    {
        auto b = Box<Counter>::make(Counter { 7 });
        EXPECT_EQ(b->v, 7);
        EXPECT_EQ(Counter::alive, 1);
    }
    EXPECT_EQ(Counter::alive, 0);
}

TEST(BoxTest, DerefUsesBorrowProjection) {
    auto box = Box<Counter>::make(4);

    EXPECT_EQ(box.deref().as_raw_ptr(), box.get());
    EXPECT_EQ(rstd::as<rstd::ops::Deref>(box).deref().as_raw_ptr(), box.get());
    EXPECT_EQ(&*box, box.get());

    static_assert(std::is_same_v<decltype(*box), Counter&>);
    const auto& const_box = box;
    static_assert(std::is_same_v<decltype(*const_box), const Counter&>);

    box->v = 8;
    EXPECT_EQ(const_box->v, 8);
}

TEST(BoxTest, DynArrowKeepsDelegateAliveForFullExpression) {
    int  calls    = 0;
    auto callback = Box<rstd::dyn<rstd::FnMut<void()>>>::make([&calls] {
        ++calls;
    });

    callback->operator()();
    EXPECT_EQ(calls, 1);
}

TEST(BoxTest, DynFnMutPreservesReferenceArguments) {
    int  value    = 41;
    auto callback = Box<rstd::dyn<rstd::FnMut<void(int&)>>>::make([](int& current) {
        ++current;
    });

    callback->operator()(value);
    EXPECT_EQ(value, 42);
}

TEST(BoxTest, DynFnMutWithByteSliceDestructs) {
    rstd::usize seen {};
    {
        auto callback = Box<rstd::dyn<rstd::FnMut<void(rstd::slice<rstd::byte>)>>>::make(
            [&seen](rstd::slice<rstd::byte> bytes) {
                seen = bytes.len();
            });
        auto value = rstd::byte {};
        [[unsafe]] {
            callback->operator()(rstd::slice<rstd::byte>::from_raw_parts(&value, rstd::usize(1)));
        }
    }
    EXPECT_EQ(seen, rstd::usize(1));
}

TEST(BoxTest, U8SliceUsesByteStorageAndLogicalElementAccess) {
    auto values = rstd::vec::Vec<rstd::u8>::with_capacity(rstd::usize(3));
    values.push(rstd::u8(2));
    values.push(rstd::u8(3));
    values.push(rstd::u8(5));

    auto boxed = values.into_boxed_slice();
    [[unsafe]] {
        EXPECT_EQ(boxed.get()[1], rstd::byte { 3 });
        EXPECT_EQ(boxed.as_ptr()[rstd::usize(2)], rstd::u8(5));

        boxed.as_mut_ptr()[rstd::usize()] = rstd::u8(7);
        EXPECT_EQ(boxed.get()[0], rstd::byte { 7 });
    }
    EXPECT_EQ(boxed.as_ref()[rstd::usize()], rstd::u8(7));

    [[unsafe]] {
        for (auto value : boxed) value = rstd::u8(value.get().to_primitive() + 1);
        EXPECT_EQ(boxed.get()[0], rstd::byte { 8 });
        EXPECT_EQ(boxed.get()[2], rstd::byte { 6 });
    }
}

TEST(BoxTest, SliceIntoIteratorPreservesOwnedAndBorrowedItems) {
    auto values = rstd::vec::Vec<rstd::u8>::make();
    values.push(rstd::u8(2));
    values.push(rstd::u8(3));
    values.push(rstd::u8(5));
    auto boxed = values.into_boxed_slice();

    [[unsafe]] {
        auto borrowed = rstd::iter::into_iter(
            rstd::ref<Box<rstd::u8[]>>::from_raw_parts(rstd::addressof(boxed)));
        static_assert(rstd::mtp::same_as<typename decltype(borrowed)::Item, rstd::ref<rstd::u8>>);
        EXPECT_EQ(**borrowed.next(), rstd::u8(2));

        auto mutable_borrow = rstd::iter::into_iter(
            rstd::mut_ref<Box<rstd::u8[]>>::from_raw_parts(rstd::addressof(boxed)));
        **mutable_borrow.next() = rstd::u8(7);

        auto owned = rstd::iter::into_iter(rstd::move(boxed));
        static_assert(rstd::mtp::same_as<typename decltype(owned)::Item, rstd::u8>);
        EXPECT_EQ(owned.next(), rstd::Some(rstd::u8(7)));
        EXPECT_EQ(owned.next_back(), rstd::Some(rstd::u8(5)));
        EXPECT_EQ(owned.next(), rstd::Some(rstd::u8(3)));
        EXPECT_TRUE(owned.next().is_none());
    }
}

TEST(BoxTest, DynDropUsesConcreteDropAndLayout) {
    int drops = 0;
    {
        auto callback = Box<rstd::dyn<rstd::FnMut<void()>>>::make(CallbackDropProbe { drops });

        auto layout = rstd::alloc::Layout::for_value(callback.as_ptr());
        EXPECT_EQ(layout.size(), rstd::usize(sizeof(CallbackDropProbe)));
        EXPECT_EQ(layout.align(), rstd::usize(alignof(CallbackDropProbe)));

        EXPECT_EQ(drops, 0);
    }
    EXPECT_EQ(drops, 1);
}

TEST(BoxTest, MoveCtorTransfersOwnership) {
    EXPECT_EQ(Counter::alive, 0);
    {
        auto  b1 = Box<Counter>::make(Counter { 1 });
        auto* p1 = b1.get();
        ASSERT_NE(p1, nullptr);
        EXPECT_EQ(Counter::alive, 1);

        auto b2 = rstd::move(b1);
        EXPECT_EQ(b2.get(), p1);
        EXPECT_EQ(Counter::alive, 1);
    }
    EXPECT_EQ(Counter::alive, 0);
}

TEST(BoxTest, MoveAssignDropsOldAndTakesNew) {
    EXPECT_EQ(Counter::alive, 0);
    {
        auto b1 = Box<Counter>::make(Counter { 11 });
        auto b2 = Box<Counter>::make(Counter { 22 });
        EXPECT_EQ(Counter::alive, 2);

        auto* p1 = b1.get();
        ASSERT_NE(p1, nullptr);

        b2 = rstd::move(b1); // should delete old b2 target first
        EXPECT_EQ(Counter::alive, 1);

        EXPECT_EQ(b2.get(), p1);
        EXPECT_EQ(b2->v, 11);
    }
    EXPECT_EQ(Counter::alive, 0);
}

TEST(BoxTest, MoveAssignRestoresMovedFromBox) {
    EXPECT_EQ(Counter::alive, 0);
    {
        auto b = Box<Counter>::make(Counter { 5 });
        auto c = rstd::move(b);
        EXPECT_EQ(Counter::alive, 1);

        b = Box<Counter>::make(Counter { 7 });
        EXPECT_EQ(Counter::alive, 2);
        EXPECT_EQ(b->v, 7);
        EXPECT_EQ(c->v, 5);
    }
    EXPECT_EQ(Counter::alive, 0);
}

TEST(BoxDeathTest, UseAfterMovePanics) {
    auto b = Box<Counter>::make(Counter { 5 });
    // These death tests deliberately inspect the C++ object after ownership transfer.
    auto* original_b = &b;
    auto  c          = rstd::move(b);

    [[unsafe]] {
        EXPECT_DEATH(static_cast<void>(original_b->get()), "Box used after move");
        EXPECT_DEATH(static_cast<void>(original_b->as_ptr()), "Box used after move");
        EXPECT_DEATH(static_cast<void>(original_b->as_mut_ptr()), "Box used after move");
        EXPECT_DEATH(static_cast<void>(original_b->as_ref()), "Box used after move");
        EXPECT_DEATH(static_cast<void>(original_b->deref_mut()), "Box used after move");
        EXPECT_DEATH(static_cast<void>(**original_b), "Box used after move");
        EXPECT_DEATH(static_cast<void>(original_b->operator->()), "Box used after move");
        EXPECT_DEATH(static_cast<void>(original_b->clone()), "Box used after move");
        EXPECT_DEATH(static_cast<void>(Box<Counter>(rstd::move(*original_b))),
                     "Box used after move");
        EXPECT_DEATH(static_cast<void>(rstd::move(*original_b).into_raw()), "Box used after move");
    }

    [[unsafe]] {
        const auto& const_b = *original_b;
        EXPECT_DEATH(static_cast<void>(const_b.as_ref()), "Box used after move");
    }
    EXPECT_EQ(c->v, 5);
}

TEST(BoxDeathTest, CloneFromMovedBoxPanics) {
    auto  source          = Box<int>::make(1);
    auto* original_source = &source;
    auto  moved_source    = rstd::move(source);
    auto  target          = Box<int>::make(2);

    [[unsafe]] { EXPECT_DEATH(target.clone_from(*original_source), "Box used after move"); }

    auto* original_target = &target;
    auto  moved_target    = rstd::move(target);
    [[unsafe]] { EXPECT_DEATH(original_target->clone_from(moved_source), "Box used after move"); }
    EXPECT_EQ(*moved_source, 1);
    EXPECT_EQ(*moved_target, 2);
}

TEST(BoxDeathTest, DynAndArrayUseAfterMovePanics) {
    using Callback          = rstd::dyn<rstd::FnMut<void()>>;
    auto  callback          = Box<Callback>::make([] {
    });
    auto* original_callback = &callback;
    auto  moved_callback    = rstd::move(callback);
    [[unsafe]] { EXPECT_DEATH((*original_callback)->operator()(), "Box used after move"); }

    auto values = rstd::vec::Vec<int>::make();
    values.push(1);
    values.push(2);
    auto  array          = values.into_boxed_slice();
    auto* original_array = &array;
    auto  moved_array    = rstd::move(array);
    [[unsafe]] { EXPECT_DEATH(static_cast<void>(original_array->clone()), "Box used after move"); }

    moved_callback->operator()();
    EXPECT_EQ(moved_array.as_ref().len(), rstd::usize(2));
}

TEST(BoxDeathTest, FromNullPanics) {
    [[unsafe]] {
        EXPECT_DEATH(
            static_cast<void>(Box<int>::from_raw(rstd::mut_ptr<int>::from_raw_parts(nullptr))),
            "Box cannot be constructed from null");
    }
}

TEST(BoxTest, FromRawTakesOwnership) {
    EXPECT_EQ(Counter::alive, 0);
    {
        [[unsafe]] {
            auto* raw = new Counter(99);
            EXPECT_EQ(Counter::alive, 1);

            {
                auto b = Box<Counter>::from_raw(rstd::mut_ptr<Counter>::from_raw_parts(raw));
                EXPECT_EQ(b->v, 99);
            } // should delete raw here

            EXPECT_EQ(Counter::alive, 0);
        }
    }
}

TEST(BoxTest, IntoRawReleasesOwnership) {
    EXPECT_EQ(Counter::alive, 0);
    Counter* raw = nullptr;

    {
        auto b = Box<Counter>::make(Counter { 123 });
        EXPECT_EQ(Counter::alive, 1);

        raw = rstd::move(b).into_raw(); // ownership released to caller
        ASSERT_NE(raw, nullptr);
        [[unsafe]] { EXPECT_EQ(raw->v, 123); }
        // b is moved-from; its destructor should NOT delete raw
    }

    EXPECT_EQ(Counter::alive, 1);
    [[unsafe]] { delete raw; } // caller responsibility after into_raw
    EXPECT_EQ(Counter::alive, 0);
}

} // namespace
