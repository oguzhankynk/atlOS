/**
 * @file wait_queue.cpp
 * @author Oguzhan KAYNAK
 * @brief Sync::WaitQueue: threads blocked until someone wakes them.
 */

#include <sync/wait_queue.hpp>

#include <core/panic.hpp>
#include <sched/scheduler.hpp>
#include <sched/thread.hpp>
#include <sync/interrupt_guard.hpp>

namespace Kernel::Sync {

WaitQueue::~WaitQueue()
{
    if (!m_waiters.isEmpty())
        kernelPanic("WaitQueue: destroyed with waiting threads");
}

void WaitQueue::wait()
{
    InterruptGuard guard;

    Threading::TCB& self = Threading::currentTask();
    m_waiters.pushBack(self);

    // Interrupts stay off until another thread runs: its saved RFLAGS
    // decide then. They are off again when this thread continues here.
    self.scheduler->block();
}

Threading::TCB* WaitQueue::wakeOne()
{
    InterruptGuard guard;

    Threading::TCB* tcb = m_waiters.popFront();
    if (!tcb)
        return nullptr;

    tcb->scheduler->unblock(*tcb);
    return tcb;
}

void WaitQueue::wakeAll()
{
    InterruptGuard guard;

    while (wakeOne()) {
    }
}

} // namespace Kernel::Sync
