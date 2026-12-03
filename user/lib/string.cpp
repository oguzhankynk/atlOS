/*
 * The four functions a C++ compiler may call on its own, even in a
 * freestanding program: to copy or clear a large struct, or for a loop it
 * recognizes (the heap's byte loops). Built with
 * -fno-tree-loop-distribute-patterns, so these loops are not turned into
 * calls to themselves.
 */

extern "C" {

void* memcpy(void* to, const void* from, unsigned long count)
{
    auto* d = static_cast<unsigned char*>(to);
    const auto* s = static_cast<const unsigned char*>(from);
    for (unsigned long i = 0; i < count; i++)
        d[i] = s[i];
    return to;
}

void* memmove(void* to, const void* from, unsigned long count)
{
    auto* d = static_cast<unsigned char*>(to);
    const auto* s = static_cast<const unsigned char*>(from);
    if (d < s) {
        for (unsigned long i = 0; i < count; i++)
            d[i] = s[i];
    } else {
        for (unsigned long i = count; i > 0; i--)
            d[i - 1] = s[i - 1];
    }
    return to;
}

void* memset(void* to, int value, unsigned long count)
{
    auto* d = static_cast<unsigned char*>(to);
    for (unsigned long i = 0; i < count; i++)
        d[i] = static_cast<unsigned char>(value);
    return to;
}

int memcmp(const void* a, const void* b, unsigned long count)
{
    const auto* x = static_cast<const unsigned char*>(a);
    const auto* y = static_cast<const unsigned char*>(b);
    for (unsigned long i = 0; i < count; i++) {
        if (x[i] != y[i])
            return x[i] < y[i] ? -1 : 1;
    }
    return 0;
}

} // extern "C"
