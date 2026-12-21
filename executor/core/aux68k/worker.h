#pragma once
#include "runtime.h"
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace aux68k
{
// One UNIX thread for the Terminal and automation sessions. Lend a
// whole session, including its files and children. Only the borrower
// touches it, and no lock is held while executing guest or Toolbox code.
class Worker
{
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<Runtime *> ready;
    Runtime *active = nullptr;
    bool stopping = false;
    std::thread thread;

    void loop();

  public:
    Worker();
    ~Worker();
    void submit(Runtime &);
    bool owns(Runtime &);
    // Remove from rotation and wait for at most the current CPU turn.
    void take(Runtime &);
};
}
