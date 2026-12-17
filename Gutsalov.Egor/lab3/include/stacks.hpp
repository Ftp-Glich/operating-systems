#pragma once

#include <cstddef>
#include <optional>
#include <pthread.h>

namespace lab3 {

// Destroy either stack only after all threads have stopped using it.
class MutexStack {
public:
    MutexStack() = default;
    ~MutexStack();
    MutexStack(const MutexStack&) = delete;
    MutexStack& operator=(const MutexStack&) = delete;

    void push(int value);
    std::optional<int> pop() noexcept;
    bool empty() const noexcept;

private:
    struct Node {
        int value;
        Node* next = nullptr;
    };

    mutable pthread_mutex_t mutex_ = PTHREAD_MUTEX_INITIALIZER;
    Node* head_ = nullptr;
};

class LockFreeStack {
public:
    LockFreeStack() = default;
    ~LockFreeStack();
    LockFreeStack(const LockFreeStack&) = delete;
    LockFreeStack& operator=(const LockFreeStack&) = delete;

    void push(int value);
    std::optional<int> pop() noexcept;
    bool empty() const noexcept;

private:
    struct Node {
        int value;
        Node* next = nullptr;
        Node* retired_next = nullptr;
    };

    void enter() const noexcept;
    void leave() const noexcept;
    void retire(Node* first, Node* last) const noexcept;
    static void delete_retired(Node* first) noexcept;

    static_assert(__atomic_always_lock_free(sizeof(Node*), nullptr));
    static_assert(__atomic_always_lock_free(sizeof(std::size_t), nullptr));
    Node* head_ = nullptr;
    mutable Node* retired_ = nullptr;
    mutable std::size_t active_ = 0;
};

}  // namespace lab3
