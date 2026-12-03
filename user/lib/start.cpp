// What runs between _start (crt0.S) and main: read the start stack, set up
// the heap the kernel mapped, run the global constructors and main, end the
// process with what main returns.

#include "atlos.hpp"
#include "heap_glue.hpp"

int main(int argc, char** argv);

// The global constructors the compiler collected (user.ld)
extern "C" void (*__init_array_start[])();
extern "C" void (*__init_array_end[])();

namespace User {

// The (type, value) pairs of the auxiliary vector, see common/abi/abi.hpp
static uint64_t auxiliaryValue(const uint64_t* auxv, uint64_t type)
{
    for (; auxv[0] != Abi::AuxNull; auxv += 2) {
        if (auxv[0] == type)
            return auxv[1];
    }
    return 0;
}

static void callConstructors()
{
    for (auto constructor = __init_array_start; constructor < __init_array_end; ++constructor)
        (*constructor)();
}

} // namespace User

extern "C" [[noreturn]] void atlos_start(uint64_t* stack)
{
    // argc, argv[0 .. argc - 1], NULL, envp[...], NULL, auxv
    int argc = static_cast<int>(stack[0]);
    char** argv = reinterpret_cast<char**>(stack + 1);
    char** envp = argv + argc + 1;
    while (*envp)
        envp++;
    const uint64_t* auxv = reinterpret_cast<const uint64_t*>(envp + 1);

    // The heap first: a global constructor may already use new
    User::initializeHeap(User::auxiliaryValue(auxv, Abi::AuxHeapBase), User::auxiliaryValue(auxv, Abi::AuxHeapSize),
        User::auxiliaryValue(auxv, Abi::AuxPageSize));
    User::callConstructors();
    User::Process::exitProcess(main(argc, argv));
}

// A pure virtual function was called (a bug): the compiler points vtables
// of abstract classes here
extern "C" void __cxa_pure_virtual()
{
    User::print("pure virtual function called\n");
    User::Process::exitProcess(134);
}

// Global destructors would be registered here (-fno-use-cxa-atexit). They
// never run: the process ends with exitProcess, and the kernel frees all of
// its memory anyway
extern "C" int atexit(void (*)())
{
    return 0;
}
