/**
 * @file fault.hpp
 * @author Oguzhan KAYNAK
 * @brief Decoding and reporting of CPU exceptions (vectors 0..31).
 *
 * The decode functions only take the error code the CPU pushed, so the self
 * tests can check them without causing a fault.
 */

#pragma once

#include <stdint.h>

#include <arch/x86_64/cpu/cpu.hpp>

namespace Kernel::Fault {

/// @brief Error code of a page fault (Intel SDM Vol. 3A, "Interrupt 14—Page-Fault Exception").
struct PageFaultError {
    bool present; ///< false: the page is not present, true: a protection violation on a present page
    bool write; ///< false: a read, true: a write
    bool user; ///< the access came from ring 3
    bool reservedBit; ///< a page table entry has a reserved bit set
    bool instructionFetch; ///< the access was an instruction fetch
};

PageFaultError decodePageFault(uint64_t errorCode);

/// @brief The descriptor table a selector error code points into.
enum class DescriptorTable {
    GDT,
    IDT,
    LDT,
};

/**
 * @brief Selector error code of #TS, #NP, #SS and #GP (Intel SDM Vol. 3A,
 * "Error Code"). An error code of 0 means the fault was not caused by a selector.
 */
struct SelectorError {
    bool external; ///< raised while delivering an external event (an interrupt)
    DescriptorTable table;
    uint16_t index; ///< descriptor index (for the IDT: the vector)
};

SelectorError decodeSelectorError(uint64_t errorCode);

/// @brief Name of an exception vector, nullptr for vectors 32..255.
const char* exceptionName(uint64_t vector);

/// @brief Whether the interrupted code ran in ring 3 (a user program).
inline bool isFromUserMode(const InterruptFrame& frame)
{
    return (frame.cs & 3) == 3;
}

/**
 * @brief Print what the CPU reported: vector, decoded error code, CR2 for a
 * page fault, registers.
 */
void printReport(const InterruptFrame& frame);

/**
 * @brief If the faulting instruction is in the exception table (code that
 * expects it may fault, such as readMsr), make the frame resume at its
 * recovery address and return true. The fault is then not an error.
 */
bool fixup(InterruptFrame& frame);

/// @brief Number of entries in the exception table.
uint32_t exceptionTableSize();

/// @brief printReport, then panic with a backtrace of the faulting code.
[[noreturn]] void reportException(const InterruptFrame& frame);

} // namespace Kernel::Fault
