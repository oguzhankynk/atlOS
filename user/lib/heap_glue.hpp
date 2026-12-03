// The heap of a user program: set up by atlos_start from the auxiliary vector.
#pragma once

#include <stdint.h>

namespace User {

/// The region the kernel mapped (base and size from the auxv, in pages of pageSize).
void initializeHeap(uint64_t base, uint64_t size, uint64_t pageSize);

} // namespace User
