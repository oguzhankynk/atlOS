/**
 * @file atlos.hpp
 * @brief What an atlOS user program can call: the system calls and a few
 * helpers. A system call is "int $0x80" with the number in rax, arguments in
 * rdi, rsi, rdx, the result in rax (negative: an error). The numbers come
 * from common/abi/abi.hpp, the kernel's own header.
 *
 * The file and console calls keep their standard C names (read, write, open,
 * close, malloc, free, strlen); what is atlOS's own is in namespace User,
 * with the same names the kernel uses (User::Threading::yield ~
 * Kernel::Threading::yield).
 */
#pragma once

#include <abi/abi.hpp>
#include <stddef.h>
#include <stdint.h>

/* The errors, returned negated: write(...) == -EBADF */
enum {
    ENOENT = -Abi::ErrorNoEntry,
    ESRCH = -Abi::ErrorNoProcess,
    EIO = -Abi::ErrorIo,
    EBADF = -Abi::ErrorBadFile,
    ENOMEM = -Abi::ErrorNoMemory,
    EFAULT = -Abi::ErrorFault,
    EISDIR = -Abi::ErrorIsDirectory,
    EINVAL = -Abi::ErrorInvalid,
    EMFILE = -Abi::ErrorTooManyFiles,
    EDEADLK = -Abi::ErrorDeadlock,
    ENAMETOOLONG = -Abi::ErrorNameTooLong,
    ENOSYS = -Abi::ErrorNoSystemCall,
};

/* open flags: one access mode, then any of the others (the Linux values) */
enum {
    O_RDONLY = Abi::OpenReadOnly,
    O_WRONLY = Abi::OpenWriteOnly,
    O_RDWR = Abi::OpenReadWrite,
    O_CREAT = Abi::OpenCreate,
    O_TRUNC = Abi::OpenTruncate,
    O_APPEND = Abi::OpenAppend,
};

/* The console's file descriptors; open hands out 3 and up */
enum {
    STDIN = 0, /* the keyboard (and the serial terminal) */
    STDOUT = 1, /* the screen (and the serial terminal) */
    STDERR = 2, /* the same screen */
};

namespace User {

/// The system call number with up to three arguments; the kernel's result.
inline int64_t systemCall(uint64_t number, uint64_t a = 0, uint64_t b = 0, uint64_t c = 0)
{
    int64_t result;
    __asm__ volatile("int $0x80"
                     : "=a"(result)
                     : "a"(number), "D"(a), "S"(b), "d"(c)
                     : "memory");
    return result;
}

} // namespace User

/* fd 1 or 2: the screen; a file: at its position, or at its end with O_APPEND */
inline long write(int fd, const void* buffer, unsigned long size)
{
    return User::systemCall(Abi::SysWrite, fd, reinterpret_cast<uint64_t>(buffer), size);
}

/*
 * fd 0: waits for a key, then returns the keys typed so far (at least 1).
 * Raw: nothing is echoed, Enter is '\n', Backspace is 0x7f or 0x08, and
 * Ctrl+C ends the program (exit code 130). A file: 0 at its end.
 */
inline long read(int fd, void* buffer, unsigned long size)
{
    return User::systemCall(Abi::SysRead, fd, reinterpret_cast<uint64_t>(buffer), size);
}

/* path from the root ("/disk0/NOTE.TXT"): a file descriptor, or -ENOENT, ... */
inline long open(const char* path, int flags)
{
    return User::systemCall(Abi::SysOpen, reinterpret_cast<uint64_t>(path), flags);
}

inline long close(int fd)
{
    return User::systemCall(Abi::SysClose, fd);
}

inline unsigned long strlen(const char* s)
{
    unsigned long n = 0;
    while (s[n])
        n++;
    return n;
}

/*
 * The heap (user/lib/malloc.cpp): the region the kernel mapped for the
 * program, divided up by the same free list the kernel uses for kmalloc.
 * Blocks are 16 byte aligned; malloc returns nullptr when the heap is full,
 * new ends the program instead. free of a pointer malloc did not return
 * ends the program (exit code 134).
 */
extern "C" {
void* malloc(unsigned long size);
void* calloc(unsigned long count, unsigned long size);
void* realloc(void* block, unsigned long size);
void free(void* block);
}

namespace User {

/// Milliseconds since boot
inline uint64_t uptime()
{
    return static_cast<uint64_t>(systemCall(Abi::SysUptime));
}

/// Stop for a moment: the kernel prints the registers, then the program goes on
inline void breakpoint()
{
    __asm__ volatile("int3" ::
                         : "memory");
}

inline long print(const char* s)
{
    return write(STDOUT, s, strlen(s));
}

/// A number in hex, 16 digits: an address
inline void printHex(uint64_t value)
{
    char text[18] = "0x";
    for (int i = 0; i < 16; i++)
        text[2 + i] = "0123456789abcdef"[(value >> (60 - 4 * i)) & 0xf];
    write(STDOUT, text, sizeof(text));
}

/// A number in decimal (there is no printf)
inline void printNumber(uint64_t value)
{
    char text[24];
    int length = sizeof(text);
    do {
        text[--length] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value);
    write(STDOUT, text + length, sizeof(text) - length);
}

/// Where the heap is, how large, and how many bytes malloc has handed out
void heapInfo(uint64_t* base, uint64_t* size, uint64_t* inUse);

namespace Threading {

    /**
     * @brief A thread's code: it gets the arg it was started with, and what it
     * returns is its exit code (as if it called exitThread). The same as the
     * kernel's Threading::EntryPoint.
     */
    using EntryPoint = int64_t (*)(void* arg);

    /**
     * @brief A thread of this program (user/lib/thread.cpp). The same API as the
     * kernel's Threading::Thread: it starts at once, wait() gives its exit code,
     * and the destructor waits for it if nobody has.
     *
     * Its stack is a 2 MB page of the program's own address space, with an
     * unmapped guard page above it. If the kernel can not start it (no memory),
     * id() is 0 and wait() returns the error (-ENOMEM).
     */
    class Thread {
    public:
        explicit Thread(EntryPoint entry, void* arg = nullptr);

        Thread(const Thread&) = delete;
        Thread& operator=(const Thread&) = delete;

        /// Waits for the thread if nobody has (std::jthread does the same).
        ~Thread();

        /// Sleep until the thread has ended, then its exit code. Again: the same code at once.
        int64_t wait();

        /// Its id (Abi::ThreadId: the pid above, its number below); 0 if it did not start.
        Abi::ThreadId id() const { return m_id; }

    private:
        Abi::ThreadId m_id {};
        bool m_waited {};
        int64_t m_exitCode {};
    };

    /// The calling thread's id
    inline Abi::ThreadId currentThread()
    {
        return static_cast<Abi::ThreadId>(systemCall(Abi::SysCurrentThread));
    }

    /// End the calling thread with code; the main thread ends the program with it
    [[noreturn]] inline void exitThread(int64_t code)
    {
        systemCall(Abi::SysExitThread, code);
        for (;;) {
        }
    }

    /// Give the CPU to the other threads for a moment
    inline void yield()
    {
        systemCall(Abi::SysYield);
    }

    /// At least ms milliseconds; the other threads run meanwhile
    inline void sleep(uint64_t ms)
    {
        systemCall(Abi::SysSleep, ms);
    }

} // namespace Threading

namespace Process {

    /// End the program, every thread of it; code is what the shell shows
    [[noreturn]] inline void exitProcess(int64_t code)
    {
        systemCall(Abi::SysExitProcess, code);
        for (;;) {
        }
    }

    /// The program's process id
    inline Abi::ProcessId currentProcess()
    {
        return static_cast<Abi::ProcessId>(systemCall(Abi::SysCurrentProcess));
    }

} // namespace Process

} // namespace User
