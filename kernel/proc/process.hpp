/**
 * @file process.hpp
 * @author Oguzhan KAYNAK
 * @brief User programs: loading a static ELF64 file into an address space of
 * its own and running it in ring 3; a process holds the resources and any
 * number of threads; the int 0x80 system calls (the console, files, time,
 * threads); ending a thread, and a program on exit, when its main thread
 * ends or on a fault.
 */

#pragma once

#include <stdint.h>

#include <abi/abi.hpp>
#include <arch/x86_64/cpu/cpu.hpp>
#include <lib/intrusive_list.hpp>
#include <sync/semaphore.hpp>

namespace Kernel::Drivers {
class CharacterSource;
}

namespace Kernel::Fs {
class Vfs;
}

namespace Kernel::Memory {
class AddressSpace;
class PhysicalMemoryManager;
}

namespace Kernel::Threading {
class Scheduler;
class Thread;
}

namespace Kernel::Process {

/// A file the program opened: where it is and how far it has read or written
struct OpenFile {
    static constexpr uint32_t maxPath = 128;

    bool used;
    bool readable;
    bool writable;
    bool append;
    uint64_t offset;
    char path[maxPath];
};

struct Process;
class Runtime;

/**
 * @brief A thread of a program: the kernel thread that runs it (its
 * registers, its kernel stack) and what the process knows of it. The record
 * stays after the thread has ended, with its exit code, until someone waits
 * for it (waitThread) or the process is freed.
 */
struct UserThread {
    Utils::ListNode link; ///< on its process's threads
    Process* process;
    Threading::Thread* thread; ///< runs the ring 3 code; ended: its exit code is in there
    uint32_t number; ///< the lower half of its id: 0 the main thread, then 1, 2, ...
    uint32_t stackSlot; ///< 0: the main stack below stackTop; k: k stack and guard page pairs below it
    uint64_t entry; ///< rip at the start
    uint64_t stackPointer; ///< rsp at the start
    uint64_t arguments[2]; ///< rdi and rsi at the start
    bool waitedFor; ///< a thread is in waitThread for it
};

/**
 * @brief A program: the resources its threads share (the address space, the
 * open files, the heap) and the threads. It does not run itself; the
 * scheduler only ever sees the threads.
 */
struct Process {
    /// File descriptors 0 (keyboard), 1 and 2 (screen) are the console; files get 3 and up
    static constexpr uint32_t maxOpenFiles = 8;
    static constexpr int64_t firstFileDescriptor = 3;

    Abi::ProcessId pid;
    char name[16]; ///< the file name, also its threads' name in "tasks"
    Runtime* runtime; ///< the runtime that started it
    Memory::AddressSpace* space;
    uint64_t entry;
    uint64_t stackPointer; ///< rsp at the start: it points at argc
    uint64_t heapBase; ///< the heap: mapped at the start, behind the data (see Runtime::spawn)
    uint64_t heapSize;

    /// Every thread not yet waited for: running, waiting or ended
    Utils::IntrusiveList<UserThread, &UserThread::link> threads;
    UserThread* mainThread;
    uint32_t threadCount; ///< threads that have not ended
    uint32_t nextThreadNumber; ///< never reused while the process lives
    uint32_t stackPages; ///< 2 MB user stack pages mapped: one per thread record
    uint32_t openFileCount;

    /// exitProcess, the end of the main thread or a fault: each thread ends
    /// when it next returns to ring 3 (or starts), exitCode is set
    bool dying;
    bool exited; ///< the last thread has ended
    int64_t exitCode;
    Sync::Semaphore done { 0, 1 }; ///< given when the last thread ends: Runtime::wait takes it
    OpenFile files[maxOpenFiles]; ///< files[i] is file descriptor firstFileDescriptor + i
};

class Runtime {
public:
    /// Programs at the same time, not counting process 0 (the kernel)
    static constexpr uint32_t maxProcesses = 64;

    /// Limits of what spawn copies onto a program's stack: argv[] and its strings
    static constexpr int maxArguments = 16;
    static constexpr uint64_t maxArgumentBytes = 1024;

    /// Top of every program's stack: one 2 MB page just below userEnd
    static constexpr uint64_t stackTop = 0x00007FFFFFFFFFF0ULL;

    /// The main thread's stack page; thread k's is k * stackSlotSize below it.
    /// Below each stack page is an unmapped 2 MB guard: a stack grows down, so
    /// one that runs over faults there instead of writing into the next stack
    static constexpr uint64_t mainStackPage = stackTop & ~(0x200000ULL - 1);
    static constexpr uint64_t stackSlotSize = 2 * 0x200000ULL;

    /// A program's heap: whole 2 MB pages, mapped before it starts; this many by default
    static constexpr uint64_t defaultHeapSize = 2ULL * 1024 * 1024;
    static constexpr uint64_t maxHeapSize = 64ULL * 1024 * 1024;

    /// Programs run on the caller's scheduler (Threading::currentScheduler()) when spawned
    /// and read the keyboard (file descriptor 0) from input.
    Runtime(Memory::PhysicalMemoryManager& pmm, Memory::AddressSpace& kernelSpace, Fs::Vfs& vfs,
        Drivers::CharacterSource& input);

    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    /**
     * @brief Load the ELF file at path into a new address space and start its
     * main thread (it runs at the caller's next yield). The pid is the lowest free one. argv[0] .. argv[argc - 1]
     * become the program's main(argc, argv); argv[0] is the program by convention.
     * @param heapSize Bytes of heap, rounded up to 2 MB pages (0 .. maxHeapSize):
     *                 mapped behind the program's data, told to it in the auxv.
     * @return The pid, or -1 (the reason is printed).
     */
    int spawn(const char* path, int argc, const char* const* argv, uint64_t heapSize = defaultHeapSize);

    /// spawn with argv = { path }.
    int spawn(const char* path) { return spawn(path, 1, &path); }

    /// Free what exited programs used (address space, threads). Not from a program's thread.
    void reap();

    /**
     * @brief Sleep until the program pid has exited, then free it.
     * @return Its exit code, or -1 if there is no such program.
     */
    int64_t wait(uint32_t pid);

    /// The program of the running thread, nullptr on a kernel thread (process 0).
    Process* current();

    /// Process 0: the kernel. Its threads are the kernel threads (TCB::owner nullptr); it never ends.
    const Process& kernelProcess() const { return m_kernelProcess; }

    const Process* find(Abi::ProcessId pid) const;
    uint32_t count() const { return m_count; }
    const Process& at(uint32_t index) const { return *m_processes[index]; }

    /// Handle int 0x80: the call's number and arguments are in frame, the result goes to frame.rax.
    void systemCall(InterruptFrame& frame);

    /**
     * @brief End the running program with code (exitProcess, Ctrl+C, a fault
     * in ring 3): the process is dying, its other threads end when they next
     * return to ring 3, this one ends now. Does not return.
     */
    [[noreturn]] void exitProcess(int64_t code);

    /// The thread whose stack guard page holds address, nullptr if none: a fault there is a stack overflow.
    const UserThread* stackOverflowAt(const Process& process, uint64_t address) const;

private:
    static int64_t threadEntry(void* userThread);
    UserThread* createThread(Process& process, uint32_t stackSlot, uint64_t entry, uint64_t stackPointer,
        uint64_t argument0, uint64_t argument1);
    void freeThread(Process& process, UserThread& thread);
    UserThread* currentThread(Process& process);
    [[noreturn]] void endCurrentThread(Process& process, int64_t code);
    void startDying(Process& process, int64_t code);
    Abi::ProcessId freePid() const;
    int64_t startThread(Process& process, uint64_t trampoline, uint64_t entry, uint64_t arg);
    int64_t waitThread(Process& process, Abi::ThreadId tid);
    bool load(const char* path, Process& process, uint64_t heapSize);
    bool pushArguments(Process& process, int argc, const char* const* argv);
    int64_t write(Process& process, uint64_t fd, uint64_t buffer, uint64_t size);
    int64_t read(Process& process, uint64_t fd, uint64_t buffer, uint64_t size);
    int64_t readConsole(char* buffer, uint64_t size);
    int64_t open(Process& process, uint64_t path, uint64_t flags);
    int64_t close(Process& process, uint64_t fd);
    static OpenFile* openFile(Process& process, uint64_t fd);

    Memory::PhysicalMemoryManager& m_pmm;
    Memory::AddressSpace& m_kernelSpace;
    Fs::Vfs& m_vfs;
    Drivers::CharacterSource& m_input;

    Process m_kernelProcess {};
    Process* m_processes[maxProcesses] {};
    uint32_t m_count {};
};

/**
 * @brief Bind the runtime the interrupt handlers use for int 0x80 and for
 * faults in ring 3: they are reached from assembly stubs that can not be
 * handed an object. A boundary global, like Handlers::setInterruptController.
 */
void setRuntime(Runtime* runtime);

/// The bound runtime, nullptr if there is none.
Runtime* runtime();

} // namespace Kernel::Process
