/*
 * The heap: where the kernel put it, a linked list of numbers on it, and the
 * largest block that fits. "run -heap 8 /disk0/BIN/MALLOC.ELF" gives it
 * 8 MB instead of 2. MALLOC.ELF [n]: n numbers in the list (default 1000).
 * Exits with 0, or 1 if the list did not fit.
 */
#include "atlos.hpp"

using namespace User;

struct Node {
    Node* next;
    uint64_t value;
};

static uint64_t parse(const char* text)
{
    uint64_t value = 0;
    while (*text >= '0' && *text <= '9')
        value = value * 10 + static_cast<uint64_t>(*text++ - '0');
    return value;
}

static void printInUse(const char* when)
{
    uint64_t base, size, inUse;
    heapInfo(&base, &size, &inUse);
    print(when);
    printNumber(inUse);
    print(" bytes in use\n");
}

int main(int argc, char** argv)
{
    uint64_t base, size, inUse;
    heapInfo(&base, &size, &inUse);
    print("heap: ");
    printNumber(size / 1024);
    print(" KB at ");
    printHex(base);
    print("\n");

    // A list that grows one node at a time: nothing here knows its length in advance
    uint64_t count = argc > 1 ? parse(argv[1]) : 1000;
    Node* head = nullptr;
    uint64_t made = 0;
    for (uint64_t i = 1; i <= count; i++) {
        auto* node = static_cast<Node*>(malloc(sizeof(Node)));
        if (!node)
            break;
        node->value = i;
        node->next = head;
        head = node;
        made++;
    }

    uint64_t sum = 0;
    for (Node* node = head; node; node = node->next)
        sum += node->value;
    print("list of ");
    printNumber(made);
    print(" numbers, sum ");
    printNumber(sum);
    print("\n");
    printInUse("with the list: ");

    while (head) {
        Node* next = head->next;
        free(head);
        head = next;
    }
    printInUse("after free: ");

    // The largest block: every block and run of pages has a header, so a
    // heap of n MB never fits a block of n MB
    uint64_t largest = 0;
    for (uint64_t mb = size >> 20; mb > 0; mb--) {
        void* block = malloc(mb << 20);
        if (block) {
            largest = mb;
            free(block);
            break;
        }
    }
    print("largest block: ");
    printNumber(largest);
    print(" MB\n");

    return made == count ? 0 : 1;
}
