/*
 * How a program with several threads ends. THREXIT.ELF main: main returns
 * while two threads still run (one yields in a loop, one sleeps): the
 * process ends with main's code, 3. THREXIT.ELF worker: a worker calls
 * exitProcess(5) while main waits for it: everything ends with 5.
 */
#include "atlos.hpp"

using namespace User;

// Never ends by itself: it gives the CPU away and goes round again
static int64_t spinner(void*)
{
    for (;;)
        Threading::yield();
}

static int64_t sleeper(void*)
{
    Threading::sleep(60000);
    print("threxit: the sleeper woke up\n"); // never: the process ends first
    return 0;
}

static int64_t ender(void*)
{
    Threading::yield();
    print("threxit: a worker ends the process\n");
    Process::exitProcess(5);
}

int main(int argc, char** argv)
{
    if (argc > 1 && argv[1][0] == 'w') {
        Threading::Thread worker(ender);
        worker.wait(); // ends here: the process dies while main waits
        print("threxit: not reached\n");
        return 0;
    }

    // new, not a local: their destructors would wait for them
    new Threading::Thread(spinner);
    new Threading::Thread(sleeper);
    Threading::yield();
    print("threxit: main returns, two threads still running\n");
    return 3;
}
