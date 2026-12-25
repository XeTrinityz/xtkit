#include "xt/features/game.h"

#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

#include "xt/core/guard.h"

namespace xt::game
{
    namespace
    {
        std::mutex lock;
        std::vector<std::function<void()>> waiting;
        std::atomic<std::thread::id> gameThread{};
    }

    void Post(std::function<void()> job)
    {
        std::scoped_lock guard(lock);
        waiting.push_back(std::move(job));
    }

    void Pump()
    {
        gameThread = std::this_thread::get_id();
        std::vector<std::function<void()>> jobs;
        {
            std::scoped_lock guard(lock);
            jobs.swap(waiting);
        }
        for (auto& job : jobs)
            guard::Run("game job", job);
    }

    bool OnGameThread()
    {
        return gameThread.load() == std::this_thread::get_id();
    }
}
