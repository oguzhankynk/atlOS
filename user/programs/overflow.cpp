/*
 * A thread runs off its stack: endless recursion reaches the unmapped guard
 * page above the thread's stack page. The page fault ends the whole program
 * (128 + 14); the kernel names the thread whose stack overflowed.
 */
#include "atlos.hpp"

using namespace User;

// Far more than fits in 2 MB; volatile, so the compiler can not see the end coming
static volatile int64_t s_limit = 1000000;

// Each call keeps 1 KB on the stack; volatile so the compiler keeps it
static int64_t recurse(int64_t depth)
{
    if (depth > s_limit)
        return 0;
    volatile char frame[1024];
    frame[0] = static_cast<char>(depth);
    return recurse(depth + 1) + frame[0];
}

static int64_t deep(void*)
{
    return recurse(0);
}

int main()
{
    print("overflow: a thread recurses without end\n");
    Threading::Thread thread(deep);
    thread.wait();
    print("overflow: not reached\n");
    return 0;
}
