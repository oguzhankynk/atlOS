/**
 * @file abi.hpp
 * @author Oguzhan KAYNAK
 * @brief The contract between the kernel and user programs: the system call
 * numbers, their errors, the open flags and the auxiliary vector's types.
 * Both sides include this one header, so they can not drift apart.
 */

#pragma once

#include <stdint.h>

namespace Abi {

/// A process id: 0 is the kernel, programs get the lowest free one from 1 up
using ProcessId = uint32_t;

/**
 * @brief A thread id: the process id in the upper 32 bits, the thread's
 * number in its process in the lower 32 (0: the main thread, then 1, 2, ...,
 * never reused while the process lives). Bit 63 stays 0, so a thread id is
 * never mistaken for a negative error.
 */
using ThreadId = uint64_t;

constexpr ThreadId makeThreadId(ProcessId pid, uint32_t number)
{
    return (static_cast<ThreadId>(pid) << 32) | number;
}

constexpr ProcessId processOf(ThreadId tid)
{
    return static_cast<ProcessId>(tid >> 32);
}

constexpr uint32_t numberOf(ThreadId tid)
{
    return static_cast<uint32_t>(tid);
}

/// The system call numbers (rax); arguments in rdi, rsi, rdx; the result in rax
enum SystemCall : uint64_t {
    SysExitProcess = 0, ///< exitProcess(code): end the program, every thread of it
    SysWrite = 1, ///< write(fd, buffer, size): the screen (1, 2) or a file
    SysRead = 2, ///< read(fd, buffer, size): the keyboard (0) or a file; 0 at the end of a file
    SysOpen = 3, ///< open(path, flags): a file descriptor (3 and up)
    SysClose = 4, ///< close(fd)
    SysYield = 5, ///< yield(): let the other threads run
    SysSleep = 6, ///< sleep(ms)
    SysCurrentProcess = 7, ///< currentProcess(): the program's process id
    SysUptime = 8, ///< uptime(): milliseconds since boot
    SysStartThread = 9, ///< startThread(trampoline, entry, arg): a thread id; it starts at trampoline(entry, arg)
    SysExitThread = 10, ///< exitThread(code): end the calling thread (the main thread: the process)
    SysWaitThread = 11, ///< waitThread(tid): its exit code, once it has ended
    SysCurrentThread = 12, ///< currentThread(): the calling thread's id
};

/// open flags (the Linux values): one of the three access modes, then any of the others
enum OpenFlags : uint64_t {
    OpenReadOnly = 0, ///< O_RDONLY
    OpenWriteOnly = 1, ///< O_WRONLY
    OpenReadWrite = 2, ///< O_RDWR
    OpenAccessMode = 3, ///< the bits of the access mode
    OpenCreate = 0x40, ///< O_CREAT: create the file if there is none
    OpenTruncate = 0x200, ///< O_TRUNC: start the file empty
    OpenAppend = 0x400, ///< O_APPEND: every write goes to the end
};

/// Negative results of a system call (the Linux numbers)
enum Error : int64_t {
    ErrorNoEntry = -2, ///< ENOENT: no such file
    ErrorNoProcess = -3, ///< ESRCH: no such thread (in this process)
    ErrorIo = -5, ///< EIO: the file system refused (disk full, device error)
    ErrorBadFile = -9, ///< EBADF: not an open file descriptor, or not open for this
    ErrorNoMemory = -12, ///< ENOMEM: no memory for a new thread's stacks
    ErrorFault = -14, ///< EFAULT: a pointer the program may not use
    ErrorIsDirectory = -21, ///< EISDIR
    ErrorInvalid = -22, ///< EINVAL
    ErrorTooManyFiles = -24, ///< EMFILE: every file descriptor is in use
    ErrorDeadlock = -35, ///< EDEADLK: a thread waiting for itself
    ErrorNameTooLong = -36, ///< ENAMETOOLONG
    ErrorNoSystemCall = -38, ///< ENOSYS
};

/**
 * @brief The auxiliary vector's entry types: what the kernel tells a program
 * at its start, in (type, value) pairs above envp on the start stack. 6 is
 * the System V number; the heap's are atlOS's own, far above the ones Linux
 * uses.
 */
enum AuxiliaryType : uint64_t {
    AuxNull = 0, ///< AT_NULL: the end of the list
    AuxPageSize = 6, ///< AT_PAGESZ: bytes per page (2 MB)
    AuxHeapBase = 0x1000, ///< where the program's heap starts
    AuxHeapSize = 0x1001, ///< its size in bytes, 0: no heap
};

} // namespace Abi
