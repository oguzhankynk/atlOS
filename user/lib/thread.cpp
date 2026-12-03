// Threads of a user program: User::Threading::Thread on the thread system
// calls, and the trampoline every new thread starts in.

#include "atlos.hpp"

namespace User::Threading {

/**
 * @brief Where the kernel starts a new thread: entry and arg arrive in rdi
 * and rsi, the return address on the stack is 0. What entry returns is the
 * thread's exit code, so a thread may simply return (Windows starts every
 * thread in RtlUserThreadStart, glibc in start_thread, for the same reason).
 */
[[noreturn]] static void threadTrampoline(EntryPoint entry, void* arg)
{
    exitThread(entry(arg));
}

Thread::Thread(EntryPoint entry, void* arg)
{
    int64_t result = systemCall(Abi::SysStartThread, reinterpret_cast<uint64_t>(&threadTrampoline),
        reinterpret_cast<uint64_t>(entry), reinterpret_cast<uint64_t>(arg));
    if (result < 0) {
        // Not started: there is nothing to wait for, wait() gives the error
        m_waited = true;
        m_exitCode = result;
        return;
    }
    m_id = static_cast<Abi::ThreadId>(result);
}

Thread::~Thread()
{
    wait();
}

int64_t Thread::wait()
{
    // The kernel frees the thread's record when the wait returns: a second
    // one would find nothing, so the code is kept here
    if (!m_waited) {
        m_exitCode = systemCall(Abi::SysWaitThread, m_id);
        m_waited = true;
    }
    return m_exitCode;
}

} // namespace User::Threading
