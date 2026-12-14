#pragma once

#include <atomic>
#include <future>
#include <utility>

// Work started on another thread before the caller knows whether it will use
// the result, such as the aim search on a frame that is drawn on later. The
// work may only read what it shares with the caller.
template <class T>
class SpeculativeWork
{
public:
    SpeculativeWork() = default;
    SpeculativeWork(const SpeculativeWork&) = delete;
    SpeculativeWork& operator=(const SpeculativeWork&) = delete;
    ~SpeculativeWork() { cancel(); }

    // work(const std::atomic<bool>& stop) returns T and should return early
    // once stop is set.
    template <class Work>
    void start(Work work)
    {
        cancel();
        stop_ = false;
        result_ = std::async(std::launch::async, [this, work = std::move(work)] { return work(stop_); });
    }

    bool started() const { return result_.valid(); }

    // Asks the work to stop early, without waiting for it.
    void requestStop() { stop_ = true; }

    // Stops the work and waits until it has returned, so that nothing it
    // reads may be written before then.
    void cancel()
    {
        stop_ = true;
        if (result_.valid())
            result_.wait();
    }

    // Waits for the work and returns its result.
    T take() { return result_.get(); }

private:
    std::atomic<bool> stop_{false};
    std::future<T> result_;
};
