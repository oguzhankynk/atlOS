// malloc, free, new and delete: the kernel's heap code (common/heap/) on the
// region the kernel mapped for this program.

#include "atlos.hpp"
#include "heap_glue.hpp"

#include <heap/fixed_region_pages.hpp>
#include <heap/heap.hpp>

// Placement new: there is no <new> without a C++ library
inline void* operator new(size_t, void* where) noexcept
{
    return where;
}

namespace User {

// The two objects are built in place by initializeHeap, not as globals: they
// must exist before the global constructors run, which may already use new
alignas(Common::FixedRegionPages) static unsigned char s_pagesStorage[sizeof(Common::FixedRegionPages)];
alignas(Common::Heap) static unsigned char s_heapStorage[sizeof(Common::Heap)];
static Common::Heap* s_heap;
static uint64_t s_heapBase;
static uint64_t s_heapSize;

void initializeHeap(uint64_t base, uint64_t size, uint64_t pageSize)
{
    s_heapBase = base;
    s_heapSize = size;
    if (!base || !size || !pageSize)
        return; // no heap: malloc returns nullptr
    auto* pages = new (s_pagesStorage) Common::FixedRegionPages(reinterpret_cast<void*>(base), size, pageSize);
    s_heap = new (s_heapStorage) Common::Heap(*pages);
}

void heapInfo(uint64_t* base, uint64_t* size, uint64_t* inUse)
{
    *base = s_heapBase;
    *size = s_heapSize;
    *inUse = s_heap ? s_heap->statistics().inUse : 0;
}

// The program ends, as it would on Linux (abort, 128 + SIGABRT)
[[noreturn]] static void abort(const char* why)
{
    print(why);
    Process::exitProcess(134);
}

} // namespace User

extern "C" void* malloc(unsigned long size)
{
    return User::s_heap ? User::s_heap->allocate(size) : nullptr;
}

extern "C" void* calloc(unsigned long count, unsigned long size)
{
    return User::s_heap ? User::s_heap->allocateZeroed(count, size) : nullptr;
}

extern "C" void* realloc(void* block, unsigned long size)
{
    return User::s_heap ? User::s_heap->reallocate(block, size) : nullptr;
}

// A pointer malloc did not hand out, or a second free
extern "C" void free(void* block)
{
    if (!block)
        return;
    if (!User::s_heap || !User::s_heap->deallocate(block))
        User::abort("free: not a block from malloc (or freed twice)\n");
}

// new may not return nullptr (there are no exceptions to throw): a full
// heap ends the program, like an uncaught std::bad_alloc would
void* operator new(size_t size)
{
    void* block = malloc(size);
    if (!block)
        User::abort("new: the heap is full\n");
    return block;
}

void* operator new[](size_t size)
{
    return operator new(size);
}

void operator delete(void* block) noexcept
{
    free(block);
}

void operator delete(void* block, size_t) noexcept
{
    free(block);
}

void operator delete[](void* block) noexcept
{
    free(block);
}

void operator delete[](void* block, size_t) noexcept
{
    free(block);
}
