#include <rstd/test/gtest.hpp>

#include <atomic>
#include <cstdlib>
#include <thread>
#include <type_traits>
#include <vector>

import rstd;

using rstd::sync::Arc;
using rstd::sync::ArcRaw;
using rstd::sync::Weak;

struct ArcDynTrait {
    template<typename Self, typename = void>
    struct Api {
        using Trait = ArcDynTrait;

        auto value() const noexcept -> int { return rstd::trait_call<0>(this); }
    };

    template<typename T>
    using Funcs = rstd::TraitFuncs<&T::value>;
};

struct alignas(64) ArcDynPayload {
    int* drops;
    int  stored;

    ArcDynPayload(int& drops, int value): drops(&drops), stored(value) {}
    ArcDynPayload(const ArcDynPayload&)            = delete;
    ArcDynPayload& operator=(const ArcDynPayload&) = delete;

    ArcDynPayload(ArcDynPayload&& other) noexcept: drops(other.drops), stored(other.stored) {
        other.drops = nullptr;
    }

    ArcDynPayload& operator=(ArcDynPayload&& other) noexcept {
        drops       = other.drops;
        stored      = other.stored;
        other.drops = nullptr;
        return *this;
    }

    ~ArcDynPayload() {
        [[unsafe]] {
            if (drops != nullptr) ++*drops;
        }
    }

    auto value() const noexcept -> int { return stored; }
};

struct ArcDynNoTrait {};

struct ArcDynEmptyPayload {
    auto value() const noexcept -> int { return 7; }
};

using ArcDyn     = Arc<rstd::dyn<ArcDynTrait>>;
using ArcDynWeak = Weak<rstd::dyn<ArcDynTrait>>;
using ArcDynRaw  = ArcRaw<rstd::dyn<ArcDynTrait>>;
using ArcDynPtr  = rstd::mut_ptr<rstd::dyn<ArcDynTrait>>;

template<typename T>
concept CanTryUnwrap = requires(T value) { value.try_unwrap(); };

template<typename T, typename U>
concept CanMakeArc = requires(U&& value) { T::make(rstd::forward<U>(value)); };

template<typename T>
concept HasOpaqueRaw = requires(T raw, rstd::voidp pointer) {
    raw.into_raw();
    T::from_raw(pointer);
};

static_assert(sizeof(Arc<int>) == sizeof(rstd::mut_ptr<int>));
static_assert(sizeof(Weak<int>) == sizeof(rstd::mut_ptr<int>));
static_assert(sizeof(ArcDyn) == sizeof(ArcDynPtr));
static_assert(noexcept(rstd::declval<ArcDynPtr>().metadata()->drop(nullptr)));
static_assert(sizeof(ArcDynWeak) == sizeof(ArcDynPtr));
static_assert(sizeof(ArcDynRaw) == sizeof(ArcDynPtr));
static_assert(noexcept(Arc<int>::try_make(1)) == ! rstd::panic_::can_unwind);
static_assert(noexcept(ArcDyn::try_make(ArcDynEmptyPayload {})) == ! rstd::panic_::can_unwind);
static_assert(! noexcept(Arc<ArcDynPayload>::try_make(rstd::declval<int&>(), 1)));
static_assert(CanMakeArc<ArcDyn, ArcDynPayload>);
static_assert(! CanMakeArc<ArcDyn, ArcDynNoTrait>);
static_assert(! CanTryUnwrap<ArcDyn>);
static_assert(! HasOpaqueRaw<ArcDynRaw>);
static_assert(std::is_same_v<decltype(rstd::declval<ArcDyn&>().as_ptr()), ArcDynPtr>);

static_assert(rstd::Impled<Arc<int>, rstd::ops::Deref>);
static_assert(! rstd::Impled<Arc<int>, rstd::ops::DerefMut>);
static_assert(! rstd::Impled<Weak<int>, rstd::ops::Deref>);

template<typename T>
concept CanGetMut = requires(T&& value) { rstd::forward<T>(value).get_mut(); };

static_assert(CanGetMut<Arc<int>&>);
static_assert(! CanGetMut<const Arc<int>&>);
static_assert(! CanGetMut<Arc<int>>);

namespace
{

struct DropCounter {
    static inline std::atomic<int> live { 0 };
    static inline std::atomic<int> drops { 0 };

    int value = 0;

    DropCounter(): value(0) { live.fetch_add(1, std::memory_order_relaxed); }
    explicit DropCounter(int v): value(v) { live.fetch_add(1, std::memory_order_relaxed); }

    DropCounter(const DropCounter&)            = delete;
    DropCounter& operator=(const DropCounter&) = delete;

    DropCounter(DropCounter&& other) noexcept: value(other.value) {
        other.value = 0xdeadbeef;
        live.fetch_add(1, std::memory_order_relaxed);
    }
    DropCounter& operator=(DropCounter&& other) noexcept {
        value       = other.value;
        other.value = 0xdeadbeef;
        return *this;
    }

    ~DropCounter() {
        drops.fetch_add(1, std::memory_order_relaxed);
        live.fetch_sub(1, std::memory_order_relaxed);
    }

    static void reset() {
        live.store(0, std::memory_order_relaxed);
        drops.store(0, std::memory_order_relaxed);
    }
};

struct Payload {
    int x;
    explicit Payload(int v): x(v) {}
};

struct ProtectedDefaultBase {
protected:
    ProtectedDefaultBase()  = default;
    ~ProtectedDefaultBase() = default;
};

struct AggregateWithProtectedBase : ProtectedDefaultBase {
    int value { 7 };
};

} // namespace

TEST(Arc, ConstructsAggregateWithProtectedBase) {
    auto value = Arc<AggregateWithProtectedBase>::make();
    EXPECT_EQ(value->value, 7);
}

TEST(ArcBasic, MakeAndDeref) {
    auto a = Arc<int>::make(42);
    ASSERT_TRUE(a);
    EXPECT_EQ(*a, 42);
    EXPECT_EQ(a.strong_count(), rstd::usize(1));
    EXPECT_EQ(a.weak_count(), rstd::usize());
}

TEST(ArcBasic, SharedDerefIsReadOnly) {
    auto arc    = Arc<Payload>::make(5);
    auto shared = arc.clone();

    EXPECT_EQ(arc.deref().as_raw_ptr(), arc.as_ptr());
    EXPECT_EQ(rstd::as<rstd::ops::Deref>(arc).deref().as_raw_ptr(), arc.as_ptr());
    EXPECT_EQ(&*arc, arc.as_ptr());
    static_assert(std::is_same_v<decltype(*arc), const Payload&>);
    EXPECT_TRUE(arc.get_mut().is_none());

    const auto& const_handle = arc;
    static_assert(! rstd::ops::ConstDerefMut<Arc<Payload>>);
    static_assert(std::is_same_v<decltype(*const_handle), const Payload&>);
    EXPECT_EQ(shared->x, 5);
}

TEST(ArcDyn, FnDispatchesThroughSharedHandle) {
    int  calls    = 0;
    auto callback = Arc<rstd::dyn<rstd::Fn<void(int)>>>::make([&calls](int value) {
        calls += value;
    });
    auto shared   = callback.clone();

    callback->operator()(2);
    shared->operator()(3);

    EXPECT_EQ(calls, 5);
}

TEST(ArcBasic, CopyIncrementsStrong) {
    auto a = Arc<int>::make(7);
    EXPECT_EQ(a.strong_count(), rstd::usize(1));

    auto b = a.clone();
    EXPECT_EQ(a.strong_count(), rstd::usize(2));
    EXPECT_EQ(b.strong_count(), rstd::usize(2));

    // Drop b
    b.reset();
    EXPECT_EQ(a.strong_count(), rstd::usize(1));
}

TEST(ArcBasic, MoveDoesNotChangeStrong) {
    auto a = Arc<int>::make(9);
    EXPECT_EQ(a.strong_count(), rstd::usize(1));

    auto* original_a = &a;
    auto  b          = std::move(a);
    [[unsafe]] { EXPECT_FALSE(*original_a); }
    EXPECT_TRUE(b);
    EXPECT_EQ(b.strong_count(), rstd::usize(1));
}

TEST(ArcWeak, DowngradeAndUpgrade) {
    auto a = Arc<int>::make(100);

    auto w = a.downgrade();
    EXPECT_EQ(a.strong_count(), rstd::usize(1));
    EXPECT_EQ(a.weak_count(), rstd::usize(1)); // excludes implicit weak

    auto a2 = w.upgrade();
    ASSERT_TRUE(a2);
    EXPECT_EQ(*a2, 100);
    EXPECT_EQ(a.strong_count(), rstd::usize(2));
    EXPECT_EQ(a.weak_count(), rstd::usize(1));

    a2.reset();
    EXPECT_EQ(a.strong_count(), rstd::usize(1));

    // Drop last strong -> value destroyed; weak upgrade fails
    a.reset();
    EXPECT_TRUE(w.expired());
    auto a3 = w.upgrade();
    EXPECT_FALSE(a3);
}

TEST(ArcWeak, WeakCountSemantics) {
    auto a = Arc<int>::make(1);
    EXPECT_EQ(a.weak_count(), rstd::usize());

    auto w1 = a.downgrade();
    EXPECT_EQ(a.weak_count(), rstd::usize(1));

    auto w2 = w1.clone();
    EXPECT_EQ(a.weak_count(), rstd::usize(2));

    w1.reset();
    EXPECT_EQ(a.weak_count(), rstd::usize(1));

    // if strong becomes 0, weak_count() returns raw weak count (including what remains)
    a.reset();
    EXPECT_EQ(w2.weak_count(), rstd::usize(1));
}

TEST(ArcDrop, DropDestroysPayloadOnce) {
    DropCounter::reset();
    {
        auto a = Arc<DropCounter>::make(DropCounter { 123 });
        EXPECT_EQ(DropCounter::live.load(), 1);
        EXPECT_EQ(DropCounter::drops.load(), 1); // NOTE: temporary moved then destroyed once
        // Explanation: DropCounter{123} creates temporary => live+1, then moved into ArcInner =>
        // live+1, then temporary destroyed => drops+1, live-1. So live==1, drops==1 inside scope.

        auto b = a.clone();
        EXPECT_EQ(a.strong_count(), rstd::usize(2));
        EXPECT_EQ(DropCounter::live.load(), 1);

        b.reset();
        EXPECT_EQ(a.strong_count(), rstd::usize(1));
        EXPECT_EQ(DropCounter::live.load(), 1);
    }
    // Arc dropped => inner payload destroyed exactly once more
    EXPECT_EQ(DropCounter::live.load(), 0);
    // Total drops should be 2: temporary + payload in Arc
    EXPECT_EQ(DropCounter::drops.load(), 2);
}

TEST(ArcUnwrap, TryUnwrapSuccess) {
    auto a = Arc<Payload>::make(Payload { 5 });

    EXPECT_EQ(a.strong_count(), rstd::usize(1));
    auto* original_a = &a;
    auto  res        = a.try_unwrap();
    EXPECT_EQ(res.is_ok(), true);
    [[unsafe]] { EXPECT_FALSE(*original_a); } // consumed
}

TEST(ArcUnwrap, TryUnwrapEndsStoredValueLifetime) {
    DropCounter::reset();
    {
        auto arc = Arc<DropCounter>::make(DropCounter { 19 });
        EXPECT_EQ(DropCounter::live.load(), 1);

        auto* original_arc = &arc;
        auto  result       = arc.try_unwrap();
        ASSERT_TRUE(result.is_ok());
        [[unsafe]] { EXPECT_FALSE(*original_arc); }
        EXPECT_EQ(DropCounter::live.load(), 1);
    }
    EXPECT_EQ(DropCounter::live.load(), 0);
}

TEST(ArcUnwrap, TryUnwrapFailsWhenNotUnique) {
    auto a = Arc<Payload>::make(Payload { 11 });
    auto b = a.clone();

    EXPECT_EQ(a.strong_count(), rstd::usize(2));
    auto res = a.try_unwrap();
    EXPECT_FALSE(res);
    EXPECT_TRUE(b);
    EXPECT_EQ(b.strong_count(), rstd::usize(2));

    // cleanup
    b.reset();
}

TEST(ArcRaw, IntoRawFromRawRoundtrip) {
    auto  a          = Arc<int>::make(77);
    auto* original_a = &a;
    auto  p          = a.into_raw();
    [[unsafe]] { EXPECT_FALSE(*original_a); } // ownership leaked
    ASSERT_NE((p.as_ptr()), nullptr);
    [[unsafe]] {
        EXPECT_EQ(*(p.as_ptr()), 77);

        auto b = Arc<int>::from_raw(p);
        EXPECT_TRUE(b);
        EXPECT_EQ(*b, 77);
        EXPECT_EQ(b.strong_count(), rstd::usize(1));
    }
}

TEST(ArcThread, CloneDropAcrossThreads) {
    // Basic stress: many threads clone and drop.
    auto          a        = Arc<int>::make(123);
    constexpr int kThreads = 8;
    constexpr int kIters   = 5000;

    std::vector<std::thread> ts;
    ts.reserve(kThreads);

    for (int t = 0; t < kThreads; ++t) {
        ts.emplace_back([a = a.clone()]() mutable {
            // Each thread holds one Arc by value (copied into lambda)
            for (int i = 0; i < kIters; ++i) {
                auto b = a.clone();
                // Touch data (read-only)
                if (*b != 123) std::abort();
            }
            // b dropped each loop
        });
    }
    for (auto& th : ts) th.join();

    // Only the original `a` remains (plus the copies captured in threads are gone)
    EXPECT_EQ(a.strong_count(), rstd::usize(1));
    EXPECT_EQ(*a, 123);
}

TEST(ArcGetMut, UniqueAccessAndMutation) {
    auto a = Arc<int>::make(10);

    auto m = a.get_mut();
    ASSERT_TRUE(m.is_some());
    *m.unwrap() = 42;
    EXPECT_EQ(*a, 42);

    auto w = a.downgrade();
    EXPECT_FALSE(a.get_mut().is_some());

    w.reset();
    auto m2 = a.get_mut();
    ASSERT_TRUE(m2.is_some());
    *m2.unwrap() = 99;
    EXPECT_EQ(*a, 99);
}

TEST(ArcUnique, IsUniqueTracksStrongAndWeak) {
    auto a = Arc<int>::make(1);
    EXPECT_TRUE(Arc<int>::is_unique(a));

    auto w = a.downgrade();
    EXPECT_FALSE(Arc<int>::is_unique(a));

    w.reset();
    EXPECT_TRUE(Arc<int>::is_unique(a));

    auto b = a.clone();
    EXPECT_FALSE(Arc<int>::is_unique(a));
    EXPECT_FALSE(Arc<int>::is_unique(b));
    b.reset();
    EXPECT_TRUE(Arc<int>::is_unique(a));
}

TEST(ArcUnique, ConcurrentWeakUpgradeKeepsAnOwner) {
    auto              a = Arc<int>::make(1);
    std::atomic<bool> started { false };
    std::atomic<bool> done { false };
    std::thread       worker([weak = a.downgrade(), &started, &done]() mutable {
        started.store(true, std::memory_order_release);
        while (! done.load(std::memory_order_acquire)) {
            auto owner = weak.upgrade();
            weak.reset();
            weak = owner.downgrade();
        }
    });
    while (! started.load(std::memory_order_acquire)) std::this_thread::yield();
    bool observed_unique = false;
    for (int i = 0; i < 100000; ++i) {
        if (a.get_mut().is_some()) {
            observed_unique = true;
            break;
        }
    }
    done.store(true, std::memory_order_release);
    worker.join();
    EXPECT_FALSE(observed_unique);
    EXPECT_TRUE(a.get_mut().is_some());
}

static_assert(rstd::Impled<Arc<int>, rstd::cmp::Eq>);
static_assert(! rstd::Impled<Arc<rstd::f64>, rstd::cmp::Eq>);

TEST(ArcPtrEq, ValueEqualityPreservesNaNAndEmptyOwners) {
    auto nan    = Arc<rstd::f64>::make(rstd::f64::NAN_);
    auto shared = nan.clone();
    EXPECT_TRUE(Arc<rstd::f64>::ptr_eq(nan, shared));
    EXPECT_TRUE(nan != shared);
    nan.reset();
    EXPECT_TRUE(nan != shared);
    shared.reset();
    EXPECT_TRUE(nan == shared);
}

TEST(ArcPtrEq, ClonesShareAllocation) {
    auto a = Arc<int>::make(5);
    auto b = a.clone();
    auto c = Arc<int>::make(5);

    EXPECT_TRUE(Arc<int>::ptr_eq(a, b));
    EXPECT_FALSE(Arc<int>::ptr_eq(a, c));

    EXPECT_TRUE(a == b);
    EXPECT_TRUE(a == c);
    EXPECT_TRUE(a != Arc<int>::make(6));
}

TEST(WeakBasic, EmptyWeakIsExpired) {
    auto w = Weak<int>::make();
    EXPECT_TRUE(w.expired());
    EXPECT_EQ(w.strong_count(), rstd::usize());
    EXPECT_EQ(w.weak_count(), rstd::usize());

    auto a = w.upgrade();
    EXPECT_FALSE(a);
}

TEST(ArcDyn, DispatchCloneWeakAndRawRoundtrip) {
    int  drops = 0;
    auto arc   = ArcDyn::make(ArcDynPayload { drops, 41 });

    EXPECT_EQ(arc->value(), 41);
    [[unsafe]] { EXPECT_EQ(reinterpret_cast<rstd::uintptr_t>(arc.as_ptr().as_raw_ptr()) % 64, 0u); }

    auto clone  = arc.clone();
    auto weak   = arc.downgrade();
    auto shared = weak.upgrade();
    ASSERT_TRUE(shared);
    EXPECT_EQ(shared->value(), 41);
    EXPECT_EQ(arc.strong_count(), rstd::usize(3));

    clone.reset();
    shared.reset();

    auto* original_arc = &arc;
    auto  raw          = arc.into_raw();
    auto  pointer      = raw.into_ptr();
    auto  metadata     = pointer.metadata();
    [[unsafe]] {
        auto restored = ArcDyn::from_raw(ArcDynRaw::from_ptr(pointer));

        [[unsafe]] { EXPECT_FALSE(*original_arc); }
        EXPECT_EQ(restored->value(), 41);
        EXPECT_EQ(restored.as_ptr().metadata(), metadata);
        EXPECT_EQ(weak.as_ptr().metadata(), metadata);

        restored.reset();
        EXPECT_EQ(drops, 1);
        EXPECT_TRUE(weak.expired());

        weak.reset();
        EXPECT_EQ(drops, 1);
    }
}

TEST(ArcDyn, EmptyWeakHasNullFatPointer) {
    auto weak = ArcDynWeak::make();

    EXPECT_TRUE(weak.expired());
    EXPECT_EQ(weak.as_ptr(), nullptr);
    EXPECT_EQ(weak.as_ptr().metadata(), nullptr);
    EXPECT_FALSE(weak.upgrade());
}

TEST(ArcDyn, EmptyConcreteUsesDynamicLayout) {
    auto arc = ArcDyn::make(ArcDynEmptyPayload {});

    EXPECT_EQ(arc->value(), 7);
    EXPECT_EQ(rstd::alloc::Layout::for_value(arc.as_ptr().as_ptr()).size(),
              rstd::usize(sizeof(ArcDynEmptyPayload)));
}

TEST(ArcRaw, RetainReleaseAndAllocatorOwnerKeepSeparateLifetimes) {
    using rstd::usize;
    using rstd::u64;
    auto tracker = rstd::alloc::SharedTrackingAllocator<>::make();
    int  drops   = 0;
    auto owner   = Arc<ArcDynPayload>::make_in(tracker.clone(), drops, 17);
    auto pointer = owner.into_raw().into_ptr();
    [[unsafe]] {
        auto allocator = Arc<ArcDynPayload>::allocator_owner_from_raw(pointer);
        EXPECT_EQ(Arc<ArcDynPayload>::strong_count_from_raw(pointer), usize(1));
        Arc<ArcDynPayload>::increment_strong_count(pointer);
        EXPECT_EQ(Arc<ArcDynPayload>::strong_count_from_raw(pointer), usize(2));
        Arc<ArcDynPayload>::decrement_strong_count(pointer);
        EXPECT_EQ(drops, 0);
        auto adopted = Arc<ArcDynPayload>::from_raw(ArcRaw<ArcDynPayload>::from_ptr(pointer));
        EXPECT_EQ(adopted.strong_count(), usize(1));
        adopted.reset();
        EXPECT_EQ(drops, 1);
        EXPECT_GT(tracker.snapshot().live_bytes, u64());
        allocator = {};
        EXPECT_EQ(drops, 1);
        EXPECT_EQ(tracker.snapshot().live_bytes, u64());
    }
}

TEST(ArcRaw, DynamicRetainReleasePreservesMetadata) {
    int  drops   = 0;
    auto owner   = ArcDyn::make(ArcDynPayload(drops, 29));
    auto pointer = owner.into_raw().into_ptr();
    [[unsafe]] {
        ArcDyn::increment_strong_count(pointer);
        auto adopted = ArcDyn::from_raw(ArcDynRaw::from_ptr(pointer));
        EXPECT_EQ(adopted->value(), 29);
        EXPECT_EQ(ArcDyn::strong_count_from_raw(pointer), rstd::usize(2));
        adopted.reset();
        EXPECT_EQ(drops, 0);
        ArcDyn::decrement_strong_count(pointer);
        EXPECT_EQ(drops, 1);
    }
}

namespace
{

struct SliceCloneCounts {
    int clones {};
    int drops {};
    int throw_on_clone {};
};

struct alignas(64) SliceCloneValue : rstd::clone::Clone::Members<SliceCloneValue> {
    SliceCloneCounts& counts;
    int               value;
    bool              cloned {};

    SliceCloneValue(SliceCloneCounts& counts, int value, bool cloned = false)
        : counts(counts), value(value), cloned(cloned) {}
    SliceCloneValue(const SliceCloneValue&) = delete;
    SliceCloneValue(SliceCloneValue&&)      = delete;
    ~SliceCloneValue() {
        if (cloned) ++counts.drops;
    }

    auto clone() const -> SliceCloneValue {
        ++counts.clones;
#if defined(__cpp_exceptions)
        if (counts.clones == counts.throw_on_clone) throw value;
#endif
        return { counts, value, true };
    }

    void clone_from(const SliceCloneValue& source) { value = source.value; }
};

} // namespace

TEST(ArcCloneFromRef, ClonesAlignedSliceAndRetainsItsAllocator) {
    using rstd::slice;
    using rstd::u64;
    using rstd::usize;
    auto             tracker = rstd::alloc::SharedTrackingAllocator<>::make();
    SliceCloneCounts counts;
    SliceCloneValue  source[] { { counts, 7 }, { counts, 13 } };
    auto             arc = Arc<SliceCloneValue[]>::clone_from_ref_in(
        tracker.clone(), slice<SliceCloneValue>::from_array(source));
    EXPECT_EQ(arc.deref().len(), usize(2));
    EXPECT_EQ(arc.deref()[usize()].value, 7);
    EXPECT_EQ(arc.deref()[usize(1)].value, 13);
    [[unsafe]] {
        EXPECT_EQ(reinterpret_cast<rstd::uintptr_t>(arc.as_ptr().as_raw_ptr()) %
                      alignof(SliceCloneValue),
                  0);
    }
    EXPECT_EQ(counts.clones, 2);
    EXPECT_EQ(tracker.snapshot().allocations, u64(1));

    auto weak      = arc.downgrade();
    auto allocator = arc.allocator_owner();
    arc.reset();
    EXPECT_FALSE(weak.upgrade());
    EXPECT_EQ(counts.drops, 2);
    EXPECT_EQ(tracker.snapshot().deallocations, u64());
    weak.reset();
    EXPECT_EQ(tracker.snapshot().deallocations, u64());
    std::thread([allocator = rstd::move(allocator)]() mutable {
        allocator = {};
    }).join();
    EXPECT_EQ(tracker.snapshot().deallocations, u64(1));
    EXPECT_EQ(tracker.snapshot().live_bytes, u64());
}

TEST(ArcCloneFromRef, CopiesAnEmptyByteSlice) {
    using rstd::u64;
    auto tracker = rstd::alloc::SharedTrackingAllocator<>::make();
    auto empty   = Arc<rstd::u8[]>::clone_from_ref_in(tracker.clone(), rstd::slice<rstd::u8> {});
    EXPECT_EQ(empty.strong_count(), rstd::usize(1));
    EXPECT_TRUE(empty.deref().is_empty());
    EXPECT_EQ(tracker.snapshot().allocations, u64(1));
    empty.reset();
    EXPECT_EQ(tracker.snapshot().deallocations, u64(1));
}

TEST(ReferenceCloneFromRef, ClonesSizedValuesAndLeavesSourceUntouchedOnAllocationFailure) {
    using rstd::rc::Rc;
    using rstd::u64;
    using rstd::usize;
    SliceCloneCounts counts;
    SliceCloneValue  source[] { { counts, 9 } };
    auto             allocation_budget = rstd::alloc::BudgetAllocator<>::try_make(usize()).unwrap();
    auto             view              = rstd::slice<SliceCloneValue>::from_array(source);
    EXPECT_TRUE(
        Arc<SliceCloneValue>::try_clone_from_ref_in(allocation_budget.clone(), source[0]).is_err());
    EXPECT_TRUE(
        Rc<SliceCloneValue>::try_clone_from_ref_in(allocation_budget.clone(), source[0]).is_err());
    EXPECT_TRUE(
        Arc<SliceCloneValue[]>::try_clone_from_ref_in(allocation_budget.clone(), view).is_err());
    EXPECT_TRUE(
        Rc<SliceCloneValue[]>::try_clone_from_ref_in(allocation_budget.clone(), view).is_err());
    EXPECT_EQ(counts.clones, 0);
    EXPECT_EQ(allocation_budget.statistics().live_bytes, usize());

    auto tracker = rstd::alloc::SharedTrackingAllocator<>::make();
    auto arc     = Arc<SliceCloneValue>::clone_from_ref_in(tracker.clone(), source[0]);
    auto rc      = Rc<SliceCloneValue>::clone_from_ref_in(tracker.clone(), source[0]);
    EXPECT_EQ(arc->value, 9);
    EXPECT_EQ(rc->value, 9);
    EXPECT_EQ(counts.clones, 2);
    EXPECT_EQ(tracker.snapshot().allocations, u64(2));
    const auto byte     = rstd::u8(42);
    auto       arc_byte = Arc<rstd::u8>::clone_from_ref_in(tracker.clone(), byte);
    auto       rc_byte  = Rc<rstd::u8>::clone_from_ref_in(tracker.clone(), byte);
    EXPECT_EQ(*arc_byte.deref(), byte);
    EXPECT_EQ(*rc_byte.deref(), byte);
    arc_byte.reset();
    rc_byte.reset();
    arc.reset();
    rc.reset();
    EXPECT_EQ(counts.drops, 2);
    EXPECT_EQ(tracker.snapshot().live_bytes, u64());
}

#if defined(__cpp_exceptions)
TEST(ReferenceCloneFromRef, DropsInitializedElementsWhenCloningThrows) {
    using rstd::rc::Rc;
    using rstd::u64;
    auto             tracker = rstd::alloc::SharedTrackingAllocator<>::make();
    SliceCloneCounts counts;
    SliceCloneValue  source[] { { counts, 1 }, { counts, 2 }, { counts, 3 } };
    auto             view = rstd::slice<SliceCloneValue>::from_array(source);
    counts.throw_on_clone = 2;
    try {
        auto result = Arc<SliceCloneValue[]>::try_clone_from_ref_in(tracker.clone(), view);
        EXPECT_TRUE(result.is_err());
    } catch (int value) {
        EXPECT_EQ(value, 2);
    }
    EXPECT_EQ(counts.clones, 2);
    EXPECT_EQ(counts.drops, 1);
    EXPECT_EQ(tracker.snapshot().deallocations, u64(1));

    counts.throw_on_clone = 4;
    try {
        auto result = Rc<SliceCloneValue[]>::try_clone_from_ref_in(tracker.clone(), view);
        EXPECT_TRUE(result.is_err());
    } catch (int value) {
        EXPECT_EQ(value, 2);
    }
    EXPECT_EQ(counts.clones, 4);
    EXPECT_EQ(counts.drops, 2);
    EXPECT_EQ(tracker.snapshot().deallocations, u64(2));
    EXPECT_EQ(tracker.snapshot().live_bytes, u64());
}
#endif
