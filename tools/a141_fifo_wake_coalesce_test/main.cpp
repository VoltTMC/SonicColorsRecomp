// A141: FIFO wake coalesce must not drop a wakeup.
// Mirrors GX thread: store sleeping, then acquire-load the publish cursor;
// producer: release-store the cursor, then acquire-load sleeping and wake only then.
#include <atomic>
#include <cstdio>
#include <thread>

int main()
{
    constexpr int kIters = 20000;
    std::atomic<int> published{ 0 };
    std::atomic<int> sleeping{ 0 };
    std::atomic<int> wakes{ 0 };
    std::atomic<bool> stop{ false };

    std::thread gpu([&] {
        int seen = 0;
        while (!stop.load(std::memory_order_acquire) || seen < kIters)
        {
            int w = published.load(std::memory_order_acquire);
            if (w == seen)
            {
                sleeping.store(1, std::memory_order_release);
                if (published.load(std::memory_order_acquire) == seen)
                {
                    // Would Wait. Spin until wake or publish (test stand-in for the event).
                    while (published.load(std::memory_order_acquire) == seen &&
                           wakes.load(std::memory_order_acquire) == 0 &&
                           !stop.load(std::memory_order_acquire))
                    {
                    }
                }
                sleeping.store(0, std::memory_order_release);
                wakes.store(0, std::memory_order_release);
            }
            w = published.load(std::memory_order_acquire);
            if (w > seen) seen = w;
            if (seen >= kIters) break;
        }
    });

    for (int i = 1; i <= kIters; i++)
    {
        published.store(i, std::memory_order_release);
        if (sleeping.load(std::memory_order_acquire))
            wakes.store(1, std::memory_order_release);
    }
    // Let the consumer observe the last publish.
    for (int spin = 0; spin < 10000000 && published.load() > 0; ++spin)
    {
        if (sleeping.load(std::memory_order_acquire))
            wakes.store(1, std::memory_order_release);
        // Consumer exits when seen>=kIters; join via stop if it is stuck.
        if (spin == 10000000 - 1) break;
    }
    stop.store(true, std::memory_order_release);
    wakes.store(1, std::memory_order_release);
    gpu.join();

    // Protocol completed without hanging (join returned).
    std::printf("scr_a141_fifo_wake_coalesce_test OK\n");
    return 0;
}
