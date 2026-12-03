/**
 * @file thread.hpp
 * @author Oguzhan KAYNAK ()
 * @brief
 *
 * Copyright © 2024 Oguzhan KAYNAK
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the “Software”), to deal in the Software
 * without  restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
 * persons to whom the Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
 * PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
 * OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */

#pragma once

#include <abi/abi.hpp>
#include <lib/intrusive_list.hpp>
#include <stdint.h>

namespace Kernel::Memory {
class AddressSpace;
}

namespace Kernel::Threading {
enum class ThreadState {
    Running,
    Ready,
    Blocked, // Waits for Scheduler::unblock
    Sleeping, // Waits until TCB::wakeTick
    Terminated
};

struct Registers {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;

    uint64_t rip; // Instruction Pointer
    uint64_t cs; // Code Segment
    uint64_t rflags;
    uint64_t rsp; // Stack Pointer
    uint64_t ss; // Stack Segment

    uint64_t cr3;
} __attribute__((packed));

class Scheduler;
class Thread;

struct TCB {
    Registers regs; // Must stay first, switchTask takes &regs
    ThreadState state;
    uint64_t wakeTick; // Scheduler::ticks() value to leave Sleeping at

    // CPU time: the ticks that arrived while this task ran, and how often it
    // was switched to (the shell's "sched" and "top")
    uint64_t cpuTicks;
    uint64_t runs;

    // For task listings (the shell's "tasks")
    const char* name;
    uintptr_t stackBase; // 0: not a Thread's stack (the boot flow)
    uint64_t stackSize;

    // The thread's id (Abi::ThreadId): pid 0 and a number for a kernel
    // thread; a program's threads get theirs from Process::Runtime
    Abi::ThreadId id;

    void* owner; // the process (Process::Process) of a program's thread, nullptr: process 0, the kernel
    Thread* thread; // the Thread this is the TCB of, nullptr for a scheduler's boot flow

    Scheduler* scheduler; // the scheduler that runs this task (set when it is queued)

    // On the scheduler's list of tasks while queued
    Utils::ListNode schedulerLink;
    // On a WaitQueue while waiting there (a task waits on at most one)
    Utils::ListNode waitLink;
};

class ThreadImpl;

/**
 * @brief A thread's code: it gets the arg it was started with, and what it
 * returns is its exit code (as if it called exitThread). It reaches its
 * scheduler through Threading::yield(), Threading::sleep(), ... (the running
 * task's scheduler).
 */
using EntryPoint = int64_t (*)(void* arg);

class Thread {
public:
    /**
     * @param scheduler Runs the thread; must outlive it.
     * @param addressSpace Where the thread's 2 MB stack page is allocated; must
     *                     outlive the thread.
     * @param arg Handed to entry.
     * @param addToScheduler Queue the thread right away.
     */
    Thread(Scheduler& scheduler, Memory::AddressSpace& addressSpace, EntryPoint entry, void* arg = nullptr,
        bool addToScheduler = true);

    /**
     * @brief A thread on the caller's scheduler (Threading::currentScheduler())
     * with its stack in the kernel address space (Memory::kernelAddressSpace()).
     */
    explicit Thread(EntryPoint entry, void* arg = nullptr, bool addToScheduler = true);

    Thread(const Thread&) = delete;

    /**
     * @brief Waits for the thread to end if it is still on its scheduler
     * (std::jthread does the same), then frees its stack. A thread that was
     * never queued, or was taken off with Scheduler::removeTask, is freed at once.
     */
    ~Thread();

    Thread& operator=(const Thread&) = delete;

    /**
     * @brief Sleep until the thread has ended (its entry returned or it called
     * exitThread), then its exit code. Right away if it already has. A thread
     * can not wait for itself (panic).
     */
    int64_t wait();

    /// Its entry has returned or it called exitThread; it will not run again.
    bool hasEnded() const;

    Abi::ThreadId id() const;

    TCB& getTCB();

    const char* getName() const;

    /// End the thread with code. Only the thread itself calls it, through exitThread.
    [[noreturn]] void finish(int64_t code);

private:
    ThreadImpl* m_impl {};
};

} // namespace Kernel::Threading
