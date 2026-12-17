#include "benchmark.hpp"
#include "pthread_support.hpp"
#include "stacks.hpp"

#include <cerrno>
#include <chrono>
#include <iostream>
#include <new>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>

extern "C" int __real_pthread_cond_wait(pthread_cond_t*, pthread_mutex_t*);

namespace {

std::string_view scenario;
int creation_attempts = 0;
int joins = 0;

pthread_mutex_t event_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t event_changed = PTHREAD_COND_INITIALIZER;
bool yielded = false;
bool empty_pop = false;
bool writer_finished = false;
bool worker_at_gate = false;
std::optional<std::chrono::steady_clock::time_point> first_empty_pop;
bool yielded_after_one_second = false;

struct ThreadStart {
    void* (*run)(void*);
    void* argument;
};

ThreadStart writer_start{};

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void signal(bool& event) noexcept {
    const lab3::MutexGuard lock(event_mutex);
    event = true;
    lab3::check_pthread(pthread_cond_broadcast(&event_changed));
}

void wait_for(const bool& event) noexcept {
    const lab3::MutexGuard lock(event_mutex);
    while (!event) {
        lab3::check_pthread(__real_pthread_cond_wait(&event_changed, &event_mutex));
    }
}

void* run_writer(void* argument) noexcept {
    const auto& start = *static_cast<const ThreadStart*>(argument);
    auto* result = start.run(start.argument);
    signal(writer_finished);
    return result;
}

}  // namespace

extern "C" int __real_pthread_create(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*);
extern "C" int __real_pthread_join(pthread_t, void**);
extern "C" int __real_sched_yield();

// GCC and Clang use these ELF symbols for MutexStack::push(int) and MutexStack::pop().
void real_push(lab3::MutexStack*, int) asm("__real__ZN4lab310MutexStack4pushEi");
void wrapped_push(lab3::MutexStack*, int) asm("__wrap__ZN4lab310MutexStack4pushEi");
std::optional<int> real_pop(lab3::MutexStack*) noexcept asm("__real__ZN4lab310MutexStack3popEv");
std::optional<int> wrapped_pop(lab3::MutexStack*) noexcept asm("__wrap__ZN4lab310MutexStack3popEv");

extern "C" int __wrap_pthread_create(pthread_t* thread, const pthread_attr_t* attrs,
                                     void* (*run)(void*), void* arg) {
    ++creation_attempts;
    if (scenario == "create-first" && creation_attempts == 1) {
        return EAGAIN;
    }
    if (scenario == "create-partial" && creation_attempts == 2) {
        wait_for(worker_at_gate);
        return EAGAIN;
    }
    if (scenario == "last-push" && creation_attempts == 1) {
        writer_start = {run, arg};
        return __real_pthread_create(thread, attrs, run_writer, &writer_start);
    }
    return __real_pthread_create(thread, attrs, run, arg);
}

extern "C" int __wrap_pthread_join(pthread_t thread, void** result) {
    const int error = __real_pthread_join(thread, result);
    if (error == 0) {
        ++joins;
    }
    return error;
}

extern "C" int __wrap_pthread_cond_wait(pthread_cond_t* condition, pthread_mutex_t* mutex) {
    if (scenario == "create-partial") {
        signal(worker_at_gate);
    }
    return __real_pthread_cond_wait(condition, mutex);
}

extern "C" int __wrap_sched_yield() {
    if (scenario == "starvation" && !yielded) {
        yielded_after_one_second = first_empty_pop &&
            std::chrono::steady_clock::now() - *first_empty_pop >= std::chrono::seconds(1);
        signal(yielded);
    }
    return __real_sched_yield();
}

void wrapped_push(lab3::MutexStack* stack, int value) {
    if (scenario == "starvation") {
        wait_for(yielded);
    } else if (scenario == "last-push") {
        wait_for(empty_pop);
    }
    if (value == 1) {
        if (scenario == "writer-error") {
            throw std::bad_alloc();
        }
        if (scenario == "lost-item") {
            return;
        }
        if (scenario == "duplicate-item") {
            value = 0;
        } else if (scenario == "invalid-item") {
            value = -1;
        }
    }
    real_push(stack, value);
}

std::optional<int> wrapped_pop(lab3::MutexStack* stack) noexcept {
    const auto value = real_pop(stack);
    if (scenario == "starvation" && !value && !first_empty_pop) {
        first_empty_pop = std::chrono::steady_clock::now();
    }
    if (scenario == "last-push" && !value && !empty_pop) {
        // Return the empty result only after the writer publishes and exits.
        signal(empty_pop);
        wait_for(writer_finished);
    }
    return value;
}

int main(int argc, char** argv) {
    try {
        check(argc == 2, "expected edge case name");
        scenario = argv[1];
        const bool wait_case = scenario == "starvation" || scenario == "last-push";
        const lab3::Options options{wait_case ? 1U : 2U, 1, 1, 2, 1, lab3::Scenario::mixed};
        std::ostringstream output;
        if (scenario == "create-first" || scenario == "create-partial") {
            try {
                lab3::run_benchmark(options, output);
            } catch (const std::system_error& error) {
                const int expected_joins = scenario == "create-partial" ? 1 : 0;
                check(error.code().value() == EAGAIN, "pthread_create error was changed");
                check(joins == expected_joins, "benchmark did not join all started workers");
                check(creation_attempts == expected_joins + 1, "creation continued after failure");
                check(expected_joins == 0 || worker_at_gate,
                      "the first worker never reached the start gate");
                return 0;
            }
            throw std::runtime_error("pthread_create failure was not reported");
        }
        if (scenario == "writer-error") {
            try {
                lab3::run_benchmark(options, output);
            } catch (const std::bad_alloc&) {
                check(joins == 2, "writer exception escaped before both workers were joined");
                return 0;
            }
            throw std::runtime_error("writer exception was not propagated");
        }

        const bool passed = lab3::run_benchmark(options, output);
        if (wait_case) {
            check(passed, "benchmark rejected valid data after waiting");
            if (scenario == "last-push") {
                check(empty_pop && writer_finished, "the last-push interleaving did not occur");
            } else {
                check(yielded_after_one_second, "reader yielded before one second without data");
            }
        } else {
            check(scenario == "lost-item" || scenario == "duplicate-item" || scenario == "invalid-item",
                  "unknown edge case");
            check(!passed, "benchmark accepted corrupted data");
            check(output.str().find("mutex=FAIL lock-free=PASS") != std::string::npos,
                  "benchmark reported the wrong stack result");
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
