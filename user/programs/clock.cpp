/*
 * The clock system calls: uptime (milliseconds since boot), sleep and yield.
 * Exits with 0 if the sleep took as long as asked.
 */
#include "atlos.hpp"

using namespace User;

int main()
{
    unsigned long start = uptime();
    print("up ");
    printNumber(start);
    print(" ms, sleeping 200 ms\n");

    Threading::sleep(200); // the other threads run meanwhile, the CPU halts if none can
    Threading::yield();
    unsigned long slept = uptime() - start;

    print("woke up after ");
    printNumber(slept);
    print(" ms\n");
    return slept >= 200 ? 0 : 1;
}
