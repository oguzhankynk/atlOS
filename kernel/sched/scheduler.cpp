#include <arch/x86_64/gdt/gdt.hpp>
#include <arch/x86_64/io/ioport.hpp>
#include <core/panic.hpp>
#include <drivers/tick_source.hpp>
#include <sched/scheduler.hpp>
#include <sched/thread.hpp>
#include <stdio.h>

extern "C" void switchTask(Kernel::Threading::Registers* from, Kernel::Threading::Registers* to);

namespace Kernel::Threading {

// The task the CPU runs now, see currentTask()
static TCB* s_currentTask {};

TCB& currentTask()
{
    if (!s_currentTask)
        kernelPanic("currentTask before the first Scheduler");
    return *s_currentTask;
}

Scheduler& currentScheduler()
{
    return *currentTask().scheduler;
}

void yield()
{
    currentScheduler().yield();
}

void sleep(uint64_t ms)
{
    currentScheduler().sleep(ms);
}

void exitThread(int64_t code)
{
    TCB& self = currentTask();
    if (!self.thread)
        kernelPanic("exitThread: a scheduler's boot flow can not exit");
    self.thread->finish(code);
}

Abi::ThreadId currentThread()
{
    return currentTask().id;
}

static bool isRunnable(const TCB* tcb)
{
    return tcb->state == ThreadState::Ready || tcb->state == ThreadState::Running;
}

Scheduler::Scheduler(Drivers::TickSource& ticks, Memory::AddressSpace& space)
{
    m_bootTcb.state = ThreadState::Running;
    m_bootTcb.name = "kernel"; // the flow that constructed the scheduler (kernelMain)
    m_bootTcb.scheduler = this;
    m_bootTcb.runs = 1;

    // The constructing flow now runs as this scheduler's task 0
    m_previousTask = s_currentTask;
    s_currentTask = &m_bootTcb;
    m_tasks.pushBack(m_bootTcb);
    m_current = &m_bootTcb;
    m_running = &m_bootTcb;

    // The second task: neither it nor the boot flow ever leaves the queue
    m_idleThread = new Thread(*this, space, idleLoop);
    m_idleThread->getTCB().name = "idle";

    if (!ticks.start(tickPeriodNs, onTick, this))
        kernelPanic("Scheduler: the tick source does not support a 1 ms period");
}

Scheduler::~Scheduler()
{
    // The idle thread never ends: taken off first, so deleting it does not wait for it
    removeTask(*m_idleThread);
    delete m_idleThread;
    if (s_currentTask == &m_bootTcb)
        s_currentTask = m_previousTask;
}

void Scheduler::onTick(void* scheduler)
{
    auto* self = static_cast<Scheduler*>(scheduler);

    // Sampling: the whole tick goes to whoever runs when it arrives. A task
    // that always yields just before a tick is never charged; on average it
    // evens out. The idle thread gets the ticks the CPU halted through
    self->m_running->cpuTicks++;
    self->m_ticks.fetchAdd(1);
}

// The idle thread. Interrupts are off from the check for runnable tasks
// (inside yield) to hlt: an interrupt that wakes a task in between would
// otherwise be missed until the next one. "sti; hlt" turns them on and halts
// in one step, sti takes effect after the next instruction.
int64_t Scheduler::idleLoop(void*)
{
    while (true) {
        IOPort::disableInterrupts();
        Threading::yield();
        asm volatile("sti; hlt");
    }
}

void Scheduler::wakeSleepers()
{
    uint64_t now = m_ticks.load();
    for (TCB* task = m_tasks.first(); task; task = m_tasks.next(*task)) {
        if (task->state == ThreadState::Sleeping && now >= task->wakeTick)
            task->state = ThreadState::Ready;
    }
}

void Scheduler::switchTo(TCB& next)
{
    TCB* from = m_current;
    TCB* to = &next;

    // An exited thread leaves the queue here. Its stack is still in use
    // until switchTask is done, the owner frees it later.
    if (from->state == ThreadState::Terminated)
        m_tasks.remove(*from);
    else if (from->state == ThreadState::Running)
        from->state = ThreadState::Ready;

    to->state = ThreadState::Running;
    to->runs++;
    m_switchCount++;
    m_current = to;
    m_running = to;
    s_currentTask = to;

    // Interrupts and system calls from ring 3 land on the thread's own kernel stack
    if (to->stackBase)
        GDT::setKernelStack(to->stackBase + to->stackSize);

    switchTask(&from->regs, &to->regs);
}

// Switch to the next runnable task after the current one, the idle thread
// left out. If the current task is the only runnable one, keep running it.
// If nothing can run, run the idle thread (it is always Ready). A task that
// waits with interrupts off (Sync::WaitQueue) gets them back off: switchTask
// saves and restores rflags.
void Scheduler::schedule()
{
    wakeSleepers();

    TCB& idle = m_idleThread->getTCB();
    for (TCB* task = m_tasks.nextAround(*m_current); task != m_current; task = m_tasks.nextAround(*task)) {
        if (task != &idle && isRunnable(task)) {
            switchTo(*task);
            return;
        }
    }

    // Keep running the current task; after a sleep it is only Ready
    if (isRunnable(m_current)) {
        m_current->state = ThreadState::Running;
        return;
    }

    switchTo(idle);
}

void Scheduler::addTask(Thread& thread)
{
    TCB& tcb = thread.getTCB();
    tcb.scheduler = this;
    m_tasks.pushBack(tcb);
}

void Scheduler::removeTask(Thread& thread)
{
    TCB& tcb = thread.getTCB();
    if (!tcb.schedulerLink.isLinked())
        return;
    if (&tcb == m_current)
        kernelPanic("Scheduler: a thread can not remove itself");
    m_tasks.remove(tcb);
}

void Scheduler::yield()
{
    schedule();
}

void Scheduler::sleep(uint64_t ms)
{
    if (ms == 0) {
        yield();
        return;
    }

    m_current->wakeTick = m_ticks.load() + ms;
    m_current->state = ThreadState::Sleeping;
    schedule();
}

void Scheduler::block()
{
    m_current->state = ThreadState::Blocked;
    schedule();
}

void Scheduler::unblock(TCB& tcb)
{
    if (tcb.state == ThreadState::Blocked)
        tcb.state = ThreadState::Ready;
}

void Scheduler::exit()
{
    if (m_current == &m_bootTcb)
        kernelPanic("Scheduler: the boot flow can not exit");

    m_current->state = ThreadState::Terminated;
    schedule();

    // A terminated thread is never picked again
    kernelPanic("Scheduler: exited thread was resumed");
}

TCB& Scheduler::current()
{
    return *m_current;
}

const TCB& Scheduler::idleTask() const
{
    return m_idleThread->getTCB();
}

} // namespace Kernel::Threading
