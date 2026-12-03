/*
 * Threads of one program: they share its memory (a counter, the heap), each
 * gets its argument and gives back an exit code, and each has its own stack.
 * Also what waitThread refuses. Exits with 0 if everything went as expected.
 */
#include "atlos.hpp"

using namespace User;

static int s_wrong;

static void expect(bool ok, const char* what)
{
    if (!ok) {
        print("threads: wrong: ");
        print(what);
        print("\n");
        s_wrong++;
    }
}

// A global object: its constructor runs before main (the C++ runtime in start.cpp)
struct Greeting {
    Greeting() { text = "ready"; }
    const char* text;
};
static Greeting s_greeting;

// Shared by every thread: the same address space
static int s_counter;

// arg: how many rounds; gives the CPU away after each, so the threads interleave
static int64_t counter(void* arg)
{
    int64_t rounds = reinterpret_cast<int64_t>(arg);
    for (int64_t i = 0; i < rounds; i++) {
        s_counter++;
        Threading::yield();
    }
    return rounds * 10;
}

// The id of the thread that runs it, and where its stack is
static Abi::ThreadId s_ids[2];
static uint64_t s_stacks[2];

static int64_t whoAmI(void* arg)
{
    int64_t index = reinterpret_cast<int64_t>(arg);
    int local = 0;
    s_ids[index] = Threading::currentThread();
    s_stacks[index] = reinterpret_cast<uint64_t>(&local);
    return 0;
}

// Ends in the middle with exitThread
static int64_t exitsEarly(void*)
{
    Threading::exitThread(7);
}

// The heap from a thread: malloc never gives up the CPU, so with a
// cooperative scheduler it needs no lock
static int64_t allocates(void*)
{
    int64_t sum = 0;
    for (int i = 0; i < 100; i++) {
        int* number = new int(i);
        sum += *number;
        delete number;
    }
    return sum;
}

int main()
{
    expect(s_greeting.text != nullptr, "the global constructor ran");

    // Three threads and main take turns on one counter
    {
        Threading::Thread a(counter, reinterpret_cast<void*>(3));
        Threading::Thread b(counter, reinterpret_cast<void*>(5));
        expect(a.id() != 0 && b.id() != 0, "the threads started");
        expect(a.wait() == 30, "a's exit code");
        expect(b.wait() == 50, "b's exit code");
        expect(a.wait() == 30, "waiting twice gives the same code");
    }
    expect(s_counter == 8, "the shared counter");
    print("threads: counter ");
    printNumber(s_counter);
    print("\n");

    // Ids: the process id above, the thread's number below; stacks apart
    Abi::ProcessId pid = Process::currentProcess();
    {
        Threading::Thread first(whoAmI, reinterpret_cast<void*>(0));
        Threading::Thread second(whoAmI, reinterpret_cast<void*>(1));
        first.wait();
        second.wait();
        expect(s_ids[0] == first.id() && s_ids[1] == second.id(), "currentThread");
        expect(Abi::processOf(first.id()) == pid, "the pid in a thread id");
        expect(Abi::numberOf(second.id()) == Abi::numberOf(first.id()) + 1, "thread numbers count up");
        expect(Threading::currentThread() == Abi::makeThreadId(pid, 0), "the main thread is number 0");
        uint64_t apart = s_stacks[0] > s_stacks[1] ? s_stacks[0] - s_stacks[1] : s_stacks[1] - s_stacks[0];
        expect(apart >= 2 * 1024 * 1024, "each thread has its own stack");
        print("threads: thread ids ");
        printHex(first.id());
        print(" ");
        printHex(second.id());
        print("\n");
    }

    // exitThread, the heap, and the destructor that waits
    Threading::Thread early(exitsEarly);
    expect(early.wait() == 7, "exitThread's code");
    int64_t sum;
    {
        Threading::Thread heap(allocates);
        sum = heap.wait();
    }
    expect(sum == 4950, "new and delete in a thread");

    // What waitThread refuses
    expect(systemCall(Abi::SysWaitThread, Threading::currentThread()) == -EDEADLK, "waiting for itself");
    expect(systemCall(Abi::SysWaitThread, Abi::makeThreadId(pid, 999)) == -ESRCH, "an unknown thread");
    expect(systemCall(Abi::SysWaitThread, Abi::makeThreadId(0, 1)) == -ESRCH, "a thread of another process");
    expect(systemCall(Abi::SysStartThread, 0x1000, 0, 0) == -EFAULT, "starting at a kernel address");

    print(s_wrong ? "threads: something went wrong\n" : "threads: all as expected\n");
    return s_wrong;
}
