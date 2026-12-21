#include "worker.h"
#include <algorithm>
#include <cassert>

namespace aux68k
{
Worker::Worker() : thread([this] { loop(); }) {}

Worker::~Worker()
{
    {
        std::lock_guard lock(mutex);
        stopping = true;
    }
    changed.notify_all();
    thread.join();
}

void Worker::submit(Runtime &r)
{
    if (!r.runnable()) return;
    std::lock_guard lock(mutex);
    assert(std::find(ready.begin(), ready.end(), &r) == ready.end());
    ready.push_back(&r);
    changed.notify_all();
}

bool Worker::owns(Runtime &r)
{
    std::lock_guard lock(mutex);
    return active == &r || std::find(ready.begin(), ready.end(), &r) != ready.end();
}

void Worker::take(Runtime &r)
{
    std::unique_lock lock(mutex);
    std::erase(ready, &r);
    changed.wait(lock, [&] { return active != &r; });
}

void Worker::loop()
{
    std::unique_lock lock(mutex);
    for (;;)
    {
        changed.wait(lock, [&] { return stopping || !ready.empty(); });
        if (stopping) return;
        active = ready.front();
        lock.unlock();
        active->run(256);
        lock.lock();
        // take() may have withdrawn the session during run().
        if (!ready.empty() && ready.front() == active)
        {
            if (!active->runnable()) ready.pop_front();
            else if (ready.size() > 1)
                std::rotate(ready.begin(), ready.begin() + 1, ready.end());
        }
        active = nullptr;
        changed.notify_all();
    }
}
}
