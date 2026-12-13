#include <stdlib.h>
#if defined(_WIN32)
#include <windows.h>
#elif defined(__linux__) || __is_target_os(macos)
#include <pthread.h>
#endif

namespace
{
struct Worker {
    bool (*run)();
    bool passed {};
    int  destroyed {};

    void invoke() {
        struct ThreadGuard {
            int& count;
            ~ThreadGuard() { ++count; }
        };
        thread_local ThreadGuard guard { destroyed };
        [[unsafe]] { passed = run(); }
    }
};

#if defined(_WIN32)
DWORD WINAPI run_worker(void* raw) {
    [[unsafe]] { static_cast<Worker*>(raw)->invoke(); }
    return 0;
}
#endif
} // namespace

int test_thread(bool (*run)()) {
    Worker worker { run };
#if defined(_WIN32)
    auto thread = CreateThread(nullptr, 0, run_worker, &worker, 0, nullptr);
    if (! thread) return 12;
    if (WaitForSingleObject(thread, INFINITE) != WAIT_OBJECT_0) abort();
    if (! CloseHandle(thread)) return 12;
#elif defined(__linux__) || __is_target_os(macos)
    pthread_t thread;
    auto      start = [](void* raw) -> void* {
        [[unsafe]] { static_cast<Worker*>(raw)->invoke(); }
        return nullptr;
    };
    if (pthread_create(&thread, nullptr, start, &worker)) return 12;
    if (pthread_join(thread, nullptr)) abort();
#else
    [[unsafe]] { return run() ? 0 : 12; }
#endif
    return worker.passed && worker.destroyed == 1 ? 0 : 12;
}
