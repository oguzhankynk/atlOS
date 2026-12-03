/*
 * Prints its arguments and where they are: the kernel put the strings and
 * argv[] at the top of the stack. Exits with argc.
 */
#include "atlos.hpp"

using namespace User;

int main(int argc, char** argv)
{
    print("argc = ");
    printNumber(argc);
    print("\n");

    for (int i = 0; i < argc; i++) {
        print("argv[");
        printNumber(i);
        print("] = \"");
        print(argv[i]);
        print("\" at ");
        printHex(reinterpret_cast<uint64_t>(argv[i]));
        print("\n");
    }

    // The list ends with a NULL, as in every Unix
    print(argv[argc] == nullptr ? "argv[argc] = NULL\n" : "argv[argc] is not NULL\n");
    return argc;
}
