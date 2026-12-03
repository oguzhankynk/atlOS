/**
 * @file wait_queue.hpp
 * @author Oguzhan KAYNAK
 * @brief Sync::WaitQueue: threads blocked until someone wakes them, first in
 * first out. The building block of Semaphore, Mutex and ConditionVariable.
 */

#pragma once

#include <stdint.h>

#include <sched/scheduler.hpp>

namespace Kernel::Sync {

class WaitQueue {
public:
    WaitQueue() = default;

    /// Panics if threads are still waiting: they would never wake up.
    ~WaitQueue();

    WaitQueue(const WaitQueue&) = delete;
    WaitQueue& operator=(const WaitQueue&) = delete;

    /**
     * @brief Block the running thread (Threading::currentTask()) on its
     * scheduler until wakeOne/wakeAll picks it.
     *
     * The caller checks its condition and calls wait() under one
     * InterruptGuard, so a wake up from an interrupt can not fall between
     * the check and the wait (a "lost wakeup"). Not for interrupt handlers.
     */
    void wait();

    /**
     * @brief Make the longest waiting thread runnable (on its own scheduler).
     * Safe in an interrupt handler. Does not switch threads; the woken one
     * runs at its scheduler's next yield.
     *
     * @return The woken thread, nullptr if nobody was waiting.
     */
    Threading::TCB* wakeOne();

    /// Wake every waiting thread. Safe in an interrupt handler.
    void wakeAll();

    bool isEmpty() const { return m_waiters.isEmpty(); }
    uint32_t waiterCount() const { return m_waiters.count(); }

private:
    // First in, first out: the first one waits longest. Linked through the
    // waiters' own TCBs, so a queue holds any number of threads
    Utils::IntrusiveList<Threading::TCB, &Threading::TCB::waitLink> m_waiters;
};

} // namespace Kernel::Sync
