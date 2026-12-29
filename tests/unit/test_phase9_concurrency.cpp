/**
 * @file test_phase9_concurrency.cpp
 * @brief Phase 9 tests for Clause 33 (<atomic>, <thread>, <stop_token>, <mutex>, <shared_mutex>, <condition_variable>,
 * <semaphore>, <latch>, <barrier>, <future>).
 * @verifies REQ-CPP23-33-01
 */

#include <atomic>
#include <barrier>
#include <condition_variable>
#include <future>
#include <latch>
#include <memory>
#include <mutex>
#include <semaphore>
#include <shared_mutex>
#include <stop_token>
#include <thread>
#include <version>

/** @brief Check [futures.state] abandonment and the lifetime of a borrowed result.
 * @verifies REQ-CPP23-33-01-L06
 */
static bool checkReferenceState()
{
    int target = 13;
    std::promise<int&> producer;
    auto shared = producer.get_future().share();
    producer.set_value(target);
    if (&shared.get() != &target) {
        return false;
    }
    std::future<int&> orphan;
    {
        std::promise<int&> temporary;
        orphan = temporary.get_future();
    }
    try {
        orphan.get();
    } catch (const std::future_error& e) {
        return e.code() == std::make_error_code(std::future_errc::broken_promise);
    }
    return false;
}

int main()
{
    // 1. <atomic> + coexistence with std::atomic<std::shared_ptr<T>> from <memory>.
    std::atomic<int> counter { 0 };
    counter.fetch_add(10, std::memory_order::acq_rel);
    int expected = 10;
    if (!counter.compare_exchange_strong(expected, 42)) {
        return 1;
    }
    std::atomic_flag fl {};
    if (fl.test_and_set() || !fl.test()) {
        return 2;
    }
    fl.clear();

    int refTarget = 5;
    std::atomic_ref<int> aref(refTarget);
    aref.fetch_add(7);
    if (refTarget != 12) {
        return 3;
    }

    std::atomic<std::shared_ptr<int>> spAtom(std::make_shared<int>(99));
    if (*spAtom.load() != 99) {
        return 4;
    }

    // 2. <thread>, <mutex>, <shared_mutex>, <once_flag>.
    std::mutex mtx;
    int sharedSum = 0;
    std::once_flag once;
    int onceCount = 0;
    auto worker   = [&]() {
        std::call_once(once, [&]() { ++onceCount; });
        for (int i = 0; i < 1000; ++i) {
            std::lock_guard<std::mutex> lk(mtx);
            ++sharedSum;
        }
    };
    std::thread t1(worker);
    std::thread t2(worker);
    t1.join();
    t2.join();
    if (sharedSum != 2000 || onceCount != 1) {
        return 5;
    }

    std::shared_mutex rw;
    {
        std::unique_lock<std::shared_mutex> w(rw);
        std::shared_lock<std::shared_mutex> r;
        (void)r;
    }
    {
        std::shared_lock<std::shared_mutex> r1(rw);
        std::shared_lock<std::shared_mutex> r2(rw);
    }

    // 3. <jthread> + <stop_token>.
    std::atomic<bool> sawStop { false };
    {
        std::jthread jt([&](std::stop_token st) {
            while (!st.stop_requested()) {
                std::this_thread::yield();
            }
            sawStop.store(true);
        });
        jt.request_stop();
    }
    if (!sawStop.load()) {
        return 6;
    }

    // 4. <condition_variable>.
    std::mutex cvMtx;
    std::condition_variable cv;
    bool ready = false;
    std::thread producer([&]() {
        {
            std::lock_guard<std::mutex> lk(cvMtx);
            ready = true;
        }
        cv.notify_one();
    });
    {
        std::unique_lock<std::mutex> lk(cvMtx);
        cv.wait(lk, [&]() { return ready; });
    }
    producer.join();

    // 5. <semaphore>, <latch>, <barrier>.
    std::binary_semaphore sem(0);
    std::thread semThread([&]() { sem.release(); });
    sem.acquire();
    semThread.join();

    std::latch lch(2);
    std::thread lchThread([&]() { lch.count_down(); });
    lch.arrive_and_wait();
    lchThread.join();

    std::atomic<int> phaseHits { 0 };
    std::barrier bar(2, [&]() noexcept { phaseHits.fetch_add(1); });
    std::thread barThread([&]() {
        bar.arrive_and_wait();
        bar.arrive_and_wait();
    });
    bar.arrive_and_wait();
    bar.arrive_and_wait();
    barThread.join();
    if (phaseHits.load() != 2) {
        return 7;
    }

    // 6. <future>: promise, future, shared_future, packaged_task, async.
    if (!checkReferenceState()) {
        return 13;
    }
    std::promise<int> pr;
    std::future<int> fut = pr.get_future();
    std::thread pThread([&]() { pr.set_value(1234); });
    if (fut.get() != 1234) {
        return 8;
    }
    pThread.join();

    std::packaged_task<int(int, int)> task([](int a, int b) { return a + b; });
    std::future<int> tf = task.get_future();
    task(19, 23);
    std::shared_future<int> sf = tf.share();
    if (sf.get() != 42 || sf.get() != 42) {
        return 9;
    }

    std::future<int> af = std::async(std::launch::async, [](int x) { return x * 3; }, 14);
    if (af.get() != 42) {
        return 10;
    }

    // 7. Wave 17B C-compatible atomic free functions.
    std::atomic_flag afg;
    std::atomic_flag_clear(&afg);
    if (std::atomic_flag_test(&afg)) {
        return 11;
    }
    std::atomic<int> ai(0b1101);
    const int prevAnd = std::atomic_fetch_and(&ai, 0b0111);
    if (prevAnd != 0b1101 || std::atomic_load(&ai) != 0b0101) {
        return 12;
    }
    return 0;
}
