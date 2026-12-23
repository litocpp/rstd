#include <memory>
#include <rstd/test/gtest.hpp>
#include <atomic>
import rstd;

using namespace rstd;
using namespace rstd::prelude;

namespace
{

struct Pending {
    using Output = void;

    auto poll(mut_ref<Pending>, task::Context&) -> task::Poll<void> {
        return task::Poll<void>::Pending();
    }
};

struct DropFlag {
    std::shared_ptr<std::atomic<bool>> dropped;

    ~DropFlag() { dropped->store(true, std::memory_order_release); }
};

auto pending_task(std::shared_ptr<std::atomic<bool>> started,
                  std::shared_ptr<std::atomic<bool>> dropped) -> async::coro<void> {
    auto flag = DropFlag { dropped };
    started->store(true, std::memory_order_release);
    co_await Pending {};
}

auto ready_value() -> async::coro<int> {
    co_return 17;
}

struct RetainWaker {
    using Output = void;
    Option<task::Waker>* retained;

    auto poll(mut_ref<RetainWaker> self, task::Context& cx) -> task::Poll<void> {
        [[unsafe]] { self->retained->insert(cx.waker().clone()); }
        return task::Poll<void>::Pending();
    }
};

auto retained_task(std::shared_ptr<Option<task::Waker>> retained,
                   std::shared_ptr<std::atomic<bool>>   dropped) -> async::coro<void> {
    auto flag = DropFlag { dropped };
    co_await RetainWaker { retained.get() };
}

TEST(RstdAsyncAbortOnDrop, AbortReleasesFrameBeforeJoinWithRetainedWaker) {
    auto runtime  = async::RuntimeBuilder::current_thread().build().unwrap();
    auto retained = std::make_shared<Option<task::Waker>>();
    auto dropped  = std::make_shared<std::atomic<bool>>(false);
    auto handle   = runtime.spawn(retained_task(retained, dropped));
    for (int i = 0; i < 10 && retained->is_none(); ++i) runtime.block_on(async::yield_now());
    ASSERT_TRUE(retained->is_some());
    handle.abort();
    auto joined = runtime.block_on(rstd::move(handle));
    ASSERT_TRUE(joined.is_err());
    EXPECT_TRUE(joined.unwrap_err().is_aborted());
    EXPECT_TRUE(dropped->load(std::memory_order_acquire));
    (*retained)->wake_by_ref();
    runtime.block_on(async::yield_now());
}

auto wait_for(std::atomic<bool>& value) -> bool {
    for (int i = 0; i < 1000; ++i) {
        if (value.load(std::memory_order_acquire)) return true;
        thread::sleep(time::Duration::from_millis(u64(1)));
    }
    return false;
}

TEST(RstdAsyncAbortOnDrop, AwaitsCompletedTask) {
    auto runtime = async::RuntimeBuilder::current_thread().build().unwrap();
    auto handle  = async::AbortOnDropHandle { runtime.spawn(ready_value()) };
    auto result  = runtime.block_on(rstd::move(handle));

    ASSERT_TRUE(result.is_ok());
    EXPECT_EQ(rstd::move(result).unwrap(), 17);
}

TEST(RstdAsyncAbortOnDrop, DropAbortsPendingTaskAfterMoves) {
    auto runtime = async::RuntimeBuilder::multi_thread().worker_threads(usize(1)).build().unwrap();
    auto started = std::make_shared<std::atomic<bool>>(false);
    auto dropped = std::make_shared<std::atomic<bool>>(false);

    {
        auto first = async::AbortOnDropHandle { runtime.spawn(pending_task(started, dropped)) };
        ASSERT_TRUE(wait_for(*started));
        auto second = rstd::move(first);
        auto third  = rstd::move(second);
        EXPECT_FALSE(third.is_finished());
    }

    EXPECT_TRUE(wait_for(*dropped));
}

TEST(RstdAsyncAbortOnDrop, MoveAssignmentAbortsPreviousTask) {
    auto runtime = async::RuntimeBuilder::multi_thread().worker_threads(usize(1)).build().unwrap();
    auto first_started = std::make_shared<std::atomic<bool>>(false);
    auto first_dropped = std::make_shared<std::atomic<bool>>(false);
    auto next_started  = std::make_shared<std::atomic<bool>>(false);
    auto next_dropped  = std::make_shared<std::atomic<bool>>(false);

    {
        auto first =
            async::AbortOnDropHandle { runtime.spawn(pending_task(first_started, first_dropped)) };
        auto next =
            async::AbortOnDropHandle { runtime.spawn(pending_task(next_started, next_dropped)) };

        ASSERT_TRUE(wait_for(*first_started));
        ASSERT_TRUE(wait_for(*next_started));
        first = rstd::move(next);

        EXPECT_TRUE(wait_for(*first_dropped));
        EXPECT_FALSE(first.is_finished());
    }

    EXPECT_TRUE(wait_for(*next_dropped));
}

TEST(RstdAsyncAbortOnDrop, DetachKeepsTaskRunning) {
    auto runtime = async::RuntimeBuilder::multi_thread().worker_threads(usize(1)).build().unwrap();
    auto started = std::make_shared<std::atomic<bool>>(false);
    auto dropped = std::make_shared<std::atomic<bool>>(false);
    auto guarded = async::AbortOnDropHandle { runtime.spawn(pending_task(started, dropped)) };

    ASSERT_TRUE(wait_for(*started));
    auto detached = rstd::move(guarded).detach();

    EXPECT_FALSE(detached.is_finished());
    EXPECT_FALSE(dropped->load(std::memory_order_acquire));
    detached.abort();
    EXPECT_TRUE(wait_for(*dropped));
}

} // namespace
