#include "stacks.hpp"

#include "pthread_support.hpp"

namespace lab3 {

MutexStack::~MutexStack() {
    while (head_ != nullptr) {
        Node* node = head_;
        head_ = node->next;
        delete node;
    }
    check_pthread(pthread_mutex_destroy(&mutex_));
}

void MutexStack::push(int value) {
    auto* node = new Node{value};
    const MutexGuard lock(mutex_);
    node->next = head_;
    head_ = node;
}

std::optional<int> MutexStack::pop() noexcept {
    Node* node;
    {
        const MutexGuard lock(mutex_);
        node = head_;
        if (node == nullptr) {
            return std::nullopt;
        }
        head_ = node->next;
    }
    const int value = node->value;
    delete node;
    return value;
}

bool MutexStack::empty() const noexcept {
    const MutexGuard lock(mutex_);
    return head_ == nullptr;
}

LockFreeStack::~LockFreeStack() {
    while (head_ != nullptr) {
        Node* node = head_;
        head_ = node->next;
        delete node;
    }
    delete_retired(retired_);
}

void LockFreeStack::push(int value) {
    auto* node = new Node{value};
    enter();
    node->next = __atomic_load_n(&head_, __ATOMIC_SEQ_CST);
    while (!__atomic_compare_exchange_n(&head_, &node->next, node, false,
                                         __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
    }
    leave();
}

std::optional<int> LockFreeStack::pop() noexcept {
    enter();
    Node* node = __atomic_load_n(&head_, __ATOMIC_SEQ_CST);
    std::optional<int> value;
    while (node != nullptr) {
        if (__atomic_compare_exchange_n(&head_, &node, node->next, false,
                                        __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
            value = node->value;
            retire(node, node);
            break;
        }
    }
    leave();
    return value;
}

bool LockFreeStack::empty() const noexcept {
    enter();
    const bool result = __atomic_load_n(&head_, __ATOMIC_SEQ_CST) == nullptr;
    leave();
    return result;
}

void LockFreeStack::enter() const noexcept {
    __atomic_add_fetch(&active_, std::size_t{1}, __ATOMIC_SEQ_CST);
}

void LockFreeStack::leave() const noexcept {
    if (__atomic_load_n(&active_, __ATOMIC_SEQ_CST) == 1 &&
        __atomic_load_n(&retired_, __ATOMIC_SEQ_CST) != nullptr) {
        Node* first = __atomic_exchange_n(&retired_, nullptr, __ATOMIC_SEQ_CST);
        std::size_t expected = 1;
        // A successful 1 -> 0 transition proves no other operation can hold
        // these nodes. New operations cannot reach the detached list.
        if (__atomic_compare_exchange_n(&active_, &expected, std::size_t{0}, false,
                                        __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
            delete_retired(first);
            return;
        }
        Node* last = first;
        while (last->retired_next != nullptr) {
            last = last->retired_next;
        }
        retire(first, last);
    }
    __atomic_sub_fetch(&active_, std::size_t{1}, __ATOMIC_SEQ_CST);
}

void LockFreeStack::retire(Node* first, Node* last) const noexcept {
    // Keep the original next link readable for pop attempts already in flight.
    last->retired_next = __atomic_load_n(&retired_, __ATOMIC_SEQ_CST);
    while (!__atomic_compare_exchange_n(&retired_, &last->retired_next, first, false,
                                         __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
    }
}

void LockFreeStack::delete_retired(Node* first) noexcept {
    while (first != nullptr) {
        Node* next = first->retired_next;
        delete first;
        first = next;
    }
}

}  // namespace lab3
