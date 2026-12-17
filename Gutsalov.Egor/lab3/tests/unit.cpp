#include "stacks.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <iostream>
#include <limits>
#include <sched.h>
#include <stdexcept>
#include <string_view>
#include <system_error>

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template <typename Stack>
void sequential() {
    Stack stack;
    check(stack.empty(), "new stack is empty");
    check(!stack.pop(), "pop on an empty stack");
    stack.push(0);
    stack.push(std::numeric_limits<int>::min());
    stack.push(std::numeric_limits<int>::max());
    stack.push(0);
    check(!stack.empty(), "push makes stack nonempty");
    check(stack.pop() == 0, "last duplicate is on top");
    check(stack.pop() == std::numeric_limits<int>::max(), "maximum int is preserved");
    check(stack.pop() == std::numeric_limits<int>::min(), "minimum int is preserved");
    check(stack.pop() == 0, "first duplicate is at the bottom");
    check(stack.empty() && !stack.pop(), "stack is empty after all pops");

    for (int value = 0; value < 1000; ++value) {
        stack.push(value);
        check(stack.pop() == value, "stack can be reused after becoming empty");
    }
    for (int value = 0; value < 10000; ++value) {
        stack.push(value);
    }
    for (int value = 9999; value >= 5000; --value) {
        check(stack.pop() == value, "deep stack preserves LIFO order");
    }
    // The remaining nodes are destroyed at scope exit.
}

constexpr int thread_count = 4;
constexpr int operations = 10000;

template <typename Stack>
struct Worker {
    Stack* stack = nullptr;
    const bool* start = nullptr;
    int index = 0;
    std::array<int, operations> received{};

    template <bool pop_after_push>
    static void* run(void* argument) {
        auto& self = *static_cast<Worker*>(argument);
        while (!__atomic_load_n(self.start, __ATOMIC_ACQUIRE)) {
            sched_yield();
        }
        for (int i = 0; i < operations; ++i) {
            self.stack->push(self.index * operations + i);
            if constexpr (pop_after_push) {
                (void)self.stack->empty();
                self.received[i] = self.stack->pop().value_or(-1);
            }
        }
        return nullptr;
    }
};

template <bool pop_after_push, typename Stack>
void run_workers(Stack& stack, std::array<Worker<Stack>, thread_count>& workers) {
    bool start = false;
    std::array<pthread_t, thread_count> threads{};
    int created = 0;
    int error = 0;
    for (; created < thread_count; ++created) {
        auto& worker = workers[created];
        worker.stack = &stack;
        worker.start = &start;
        worker.index = created;
        error = pthread_create(&threads[created], nullptr,
                               Worker<Stack>::template run<pop_after_push>, &worker);
        if (error != 0) {
            break;
        }
    }
    __atomic_store_n(&start, true, __ATOMIC_RELEASE);
    for (int index = 0; index < created; ++index) {
        if (pthread_join(threads[index], nullptr) != 0) {
            std::terminate();
        }
    }
    if (error != 0) {
        throw std::system_error(error, std::generic_category(), "pthread_create");
    }
}

template <typename Stack>
void concurrent_reuse() {
    Stack stack;
    std::array<Worker<Stack>, thread_count> workers{};
    run_workers<true>(stack, workers);

    std::array<int, thread_count * operations> seen{};
    for (const auto& worker : workers) {
        for (const auto value : worker.received) {
            check(value >= 0 && value < thread_count * operations, "pop lost or corrupted a value");
            ++seen[value];
        }
    }
    check(std::all_of(seen.begin(), seen.end(), [](int count) { return count == 1; }),
          "every concurrent push must be popped exactly once");
    check(stack.empty() && !stack.pop(), "concurrent reuse leaves the stack empty");
}

template <typename Stack>
void concurrent_push_order() {
    Stack stack;
    std::array<Worker<Stack>, thread_count> workers{};
    run_workers<false>(stack, workers);

    std::array<int, thread_count> next_expected{};
    next_expected.fill(operations - 1);
    for (int i = 0; i < thread_count * operations; ++i) {
        const auto value = stack.pop().value_or(-1);
        check(value >= 0 && value < thread_count * operations, "concurrent push lost a value");
        auto& next = next_expected[value / operations];
        check(value % operations == next, "concurrent push violated a producer's LIFO order");
        --next;
    }
    check(stack.empty() && !stack.pop(), "no extra values after draining concurrent pushes");
}

}  // namespace

int main(int argc, char** argv) {
    try {
        check(argc == 2, "expected stack type");
        const std::string_view stack = argv[1];
        if (stack == "mutex") {
            sequential<lab3::MutexStack>();
            concurrent_reuse<lab3::MutexStack>();
            concurrent_push_order<lab3::MutexStack>();
        } else {
            check(stack == "lock-free", "unknown stack type");
            sequential<lab3::LockFreeStack>();
            concurrent_reuse<lab3::LockFreeStack>();
            concurrent_push_order<lab3::LockFreeStack>();
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
