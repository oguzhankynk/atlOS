/**
 * @file intrusive_list.hpp
 * @author Oguzhan KAYNAK
 * @brief A doubly linked list whose links live inside the items (Linux's
 * list_head). Putting an item on a list or taking it off allocates nothing
 * and can not fail, so the scheduler and the wait queues have no limit but
 * memory: the memory was taken once, when the item (a TCB) was made.
 *
 * An item has one ListNode per list it can be on at the same time; a TCB has
 * one for its scheduler and one for the wait queue it waits on.
 *
 * @code
 * struct Task { Utils::ListNode link; int id; };
 * Utils::IntrusiveList<Task, &Task::link> list;
 * list.pushBack(task);
 * for (Task* t = list.first(); t; t = list.next(*t)) ...
 * @endcode
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

namespace Kernel::Utils {

/// The links of an item on one list. Not linked: both are nullptr.
struct ListNode {
    ListNode* prev {};
    ListNode* next {};

    bool isLinked() const { return next != nullptr; }
};

template <typename T, ListNode T::*Link>
class IntrusiveList {
public:
    // The list is a ring through m_head, a node that belongs to no item: an
    // empty list is m_head pointing at itself, so insert and remove need no
    // special case for the ends
    IntrusiveList()
    {
        m_head.prev = &m_head;
        m_head.next = &m_head;
    }

    IntrusiveList(const IntrusiveList&) = delete;
    IntrusiveList& operator=(const IntrusiveList&) = delete;

    bool isEmpty() const { return m_head.next == &m_head; }
    uint32_t count() const { return m_count; }

    /// The first item, nullptr if the list is empty.
    T* first() const { return itemOf(m_head.next); }

    /// The item after item, nullptr after the last one.
    T* next(const T& item) const { return itemOf((item.*Link).next); }

    /// The item after item; after the last one, the first (round robin).
    T* nextAround(const T& item) const
    {
        T* after = next(item);
        return after ? after : first();
    }

    void pushBack(T& item)
    {
        ListNode& node = item.*Link;
        node.prev = m_head.prev;
        node.next = &m_head;
        m_head.prev->next = &node;
        m_head.prev = &node;
        m_count++;
    }

    /// Take item off the list; it must be on this list.
    void remove(T& item)
    {
        ListNode& node = item.*Link;
        node.prev->next = node.next;
        node.next->prev = node.prev;
        node.prev = nullptr;
        node.next = nullptr;
        m_count--;
    }

    /// Take the first item off the list; nullptr if it is empty.
    T* popFront()
    {
        T* item = first();
        if (item)
            remove(*item);
        return item;
    }

    bool contains(const T& item) const
    {
        for (T* each = first(); each; each = next(*each)) {
            if (each == &item)
                return true;
        }
        return false;
    }

private:
    // From a node back to the item it is inside: the node is at a fixed
    // offset in T (Linux: container_of)
    T* itemOf(const ListNode* node) const
    {
        if (node == &m_head)
            return nullptr;
        size_t offset = reinterpret_cast<size_t>(&(static_cast<T*>(nullptr)->*Link));
        return reinterpret_cast<T*>(reinterpret_cast<uintptr_t>(node) - offset);
    }

    ListNode m_head;
    uint32_t m_count {};
};

} // namespace Kernel::Utils
