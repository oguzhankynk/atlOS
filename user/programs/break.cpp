/* A breakpoint in ring 3: the kernel shows the registers, the program goes on. */
#include "atlos.hpp"

using namespace User;

int main()
{
    print("before the breakpoint\n");
    breakpoint();
    print("after the breakpoint\n");
    return 0;
}
