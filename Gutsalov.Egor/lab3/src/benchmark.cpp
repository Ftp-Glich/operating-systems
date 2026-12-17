#include "benchmark.hpp"

#include "pthread_support.hpp"
#include "stacks.hpp"

#include <algorithm>
#include <chrono>
#include <exception>
#include <iomanip>
#include <optional>
#include <ostream>
#include <sched.h>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace lab3 {
namespace {

using Clock = std::chrono::steady_clock;
using Milliseconds = std::chrono::duration<double, std::milli>;

class StartGate {
public:
    explicit StartGate(std::size_t expected) : expected_(expected) {}
    ~StartGate() {
        check_pthread(pthread_cond_destroy(&condition_));
        check_pthread(pthread_mutex_destroy(&mutex_));
    }

    bool arrive_and_wait() noexcept {
        const MutexGuard lock(mutex_);
        if (++ready_ == expected_) {
            check_pthread(pthread_cond_broadcast(&condition_));
        }
        while (!open_) {
            check_pthread(pthread_cond_wait(&condition_, &mutex_));
        }
        return !cancelled_;
    }

    Clock::time_point start() noexcept {
        const MutexGuard lock(mutex_);
        while (ready_ != expected_) {
            check_pthread(pthread_cond_wait(&condition_, &mutex_));
        }
        const auto started = Clock::now();
        open();
        return started;
    }

    void cancel() noexcept {
        const MutexGuard lock(mutex_);
        cancelled_ = true;
        open();
    }

private:
    void open() noexcept {
        open_ = true;
        check_pthread(pthread_cond_broadcast(&condition_));
    }

    pthread_mutex_t mutex_ = PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t condition_ = PTHREAD_COND_INITIALIZER;
    const std::size_t expected_;
    std::size_t ready_ = 0;
    bool open_ = false;
    bool cancelled_ = false;
};

struct Range {
    std::size_t begin;
    std::size_t end;
};

Range partition(std::size_t total, std::size_t index, std::size_t workers) {
    const auto base = total / workers;
    const auto extra = total % workers;
    const auto begin = index * base + std::min(index, extra);
    return {begin, begin + base + (index < extra)};
}

struct Configuration {
    std::string_view name;
    std::size_t writers;
    std::size_t readers;
};

template <typename Stack>
struct Workload {
    Workload(std::size_t items, const Configuration& config)
        : seen(items, 0), writers_left(config.writers), gate(config.writers + config.readers) {}

    bool record(int value) noexcept {
        const auto index = static_cast<std::size_t>(value);
        if (index >= seen.size()) {
            return false;
        }
        __atomic_add_fetch(&seen[index], 1U, __ATOMIC_RELAXED);
        return true;
    }

    Stack stack;
    std::vector<unsigned int> seen;
    std::size_t writers_left;
    StartGate gate;
};

template <typename Stack>
struct Worker {
    Workload<Stack>& work;
    Range range;
    bool writer;
    Milliseconds elapsed{};
    bool valid = true;
    std::exception_ptr error{};

    void write() {
        for (auto index = range.begin; index < range.end; ++index) {
            work.stack.push(static_cast<int>(index));
        }
    }

    void read() noexcept {
        std::optional<Clock::time_point> waiting_since;
        for (auto index = range.begin; index < range.end;) {
            auto value = work.stack.pop();
            if (!value && __atomic_load_n(&work.writers_left, __ATOMIC_ACQUIRE) == 0) {
                // The preceding pop can race with a writer's last push.
                value = work.stack.pop();
                if (!value) {
                    valid = false;
                    return;
                }
            }
            if (value) {
                valid = work.record(*value) && valid;
                waiting_since.reset();
                ++index;
                continue;
            }

            const auto now = Clock::now();
            if (!waiting_since || now - *waiting_since >= std::chrono::seconds(1)) {
                if (waiting_since) {
                    // POSIX spelling of pthread_yield on Linux.
                    sched_yield();
                }
                waiting_since = now;
            }
        }
    }

    static void* run(void* argument) noexcept {
        auto& self = *static_cast<Worker*>(argument);
        if (!self.work.gate.arrive_and_wait()) {
            return nullptr;
        }
        const auto started = Clock::now();
        if (self.writer) {
            try {
                self.write();
            } catch (...) {
                self.error = std::current_exception();
            }
            __atomic_sub_fetch(&self.work.writers_left, std::size_t{1}, __ATOMIC_RELEASE);
        } else {
            self.read();
        }
        self.elapsed = Clock::now() - started;
        return nullptr;
    }
};

struct Measurement {
    explicit Measurement(std::size_t workers) : worker_times(workers) {}

    std::vector<Milliseconds> worker_times;
    Milliseconds elapsed{};
    bool valid = true;
};

template <typename Stack>
void measure(const Configuration& config, std::size_t items, Measurement& result) {
    Workload<Stack> work(items, config);
    if (config.writers == 0) {
        for (std::size_t index = 0; index < items; ++index) {
            work.stack.push(static_cast<int>(index));
        }
    }

    std::vector<Worker<Stack>> workers;
    workers.reserve(config.writers + config.readers);
    for (std::size_t index = 0; index < config.writers; ++index) {
        workers.push_back({work, partition(items, index, config.writers), true});
    }
    for (std::size_t index = 0; index < config.readers; ++index) {
        workers.push_back({work, partition(items, index, config.readers), false});
    }

    std::vector<pthread_t> threads(workers.size());
    std::size_t created = 0;
    int error = 0;
    for (; created < threads.size(); ++created) {
        error = pthread_create(&threads[created], nullptr, Worker<Stack>::run, &workers[created]);
        if (error != 0) {
            work.gate.cancel();
            break;
        }
    }
    const auto started = error == 0 ? work.gate.start() : Clock::now();
    for (std::size_t index = 0; index < created; ++index) {
        check_pthread(pthread_join(threads[index], nullptr));
    }
    result.elapsed += Clock::now() - started;
    if (error != 0) {
        throw std::system_error(error, std::generic_category(), "pthread_create");
    }

    for (std::size_t index = 0; index < workers.size(); ++index) {
        const auto& worker = workers[index];
        if (worker.error) {
            std::rethrow_exception(worker.error);
        }
        result.worker_times[index] += worker.elapsed;
        result.valid = result.valid && worker.valid;
    }
    if (config.readers == 0) {
        while (const auto value = work.stack.pop()) {
            result.valid = work.record(*value) && result.valid;
        }
    }
    const bool seen_once = std::all_of(work.seen.begin(), work.seen.end(),
                                       [](unsigned int count) { return count == 1; });
    result.valid = work.stack.empty() && seen_once && result.valid;
}

struct Comparison {
    explicit Comparison(Configuration config)
        : config(config), mutex(config.writers + config.readers),
          lock_free(config.writers + config.readers) {}

    Configuration config;
    Measurement mutex;
    Measurement lock_free;
};

void print_row(std::ostream& out, const Configuration& config, std::string_view worker,
               Milliseconds mutex, Milliseconds lock_free, std::size_t repeats) {
    out << std::left << std::setw(11) << config.name << std::right
        << std::setw(8) << config.writers << std::setw(8) << config.readers
        << "  " << std::left << std::setw(18) << worker << std::right
        << std::setw(15) << mutex.count() / repeats
        << std::setw(15) << lock_free.count() / repeats << '\n';
}

}  // namespace

bool run_benchmark(const Options& options, std::ostream& out) {
    std::vector<Comparison> comparisons;
    if (options.scenario == Scenario::all || options.scenario == Scenario::writers) {
        comparisons.emplace_back(Configuration{"writers", options.writers, 0});
    }
    if (options.scenario == Scenario::all || options.scenario == Scenario::readers) {
        comparisons.emplace_back(Configuration{"readers", 0, options.readers});
    }
    if (options.scenario == Scenario::all || options.scenario == Scenario::mixed) {
        for (std::size_t writers = 1; writers <= options.writers; ++writers) {
            const auto limit = std::min(options.readers, options.max_threads - writers);
            for (std::size_t readers = 1; readers <= limit; ++readers) {
                comparisons.emplace_back(Configuration{"mixed", writers, readers});
            }
        }
    }

    out << "items=" << options.items << " repeats=" << options.repeats
        << " max_threads=" << options.max_threads << '\n';
    bool valid = true;
    for (auto& comparison : comparisons) {
        const auto& config = comparison.config;
        for (std::size_t repeat = 0; repeat < options.repeats; ++repeat) {
            measure<MutexStack>(config, options.items, comparison.mutex);
            measure<LockFreeStack>(config, options.items, comparison.lock_free);
        }
        out << "RESULT " << config.name << " writers=" << config.writers
            << " readers=" << config.readers
            << " mutex=" << (comparison.mutex.valid ? "PASS" : "FAIL")
            << " lock-free=" << (comparison.lock_free.valid ? "PASS" : "FAIL") << '\n';
        valid = valid && comparison.mutex.valid && comparison.lock_free.valid;
    }

    out << "\nMean elapsed time (ms)\n"
        << "scenario    writers readers  worker                   mutex      lock-free\n"
        << std::fixed << std::setprecision(3);
    for (const auto& [config, mutex, lock_free] : comparisons) {
        print_row(out, config, "all", mutex.elapsed, lock_free.elapsed, options.repeats);
        for (std::size_t index = 0; index < config.writers + config.readers; ++index) {
            const std::string worker = index < config.writers
                ? "writer-" + std::to_string(index + 1)
                : "reader-" + std::to_string(index - config.writers + 1);
            print_row(out, config, worker, mutex.worker_times[index],
                      lock_free.worker_times[index], options.repeats);
        }
    }
    return valid;
}

}  // namespace lab3
