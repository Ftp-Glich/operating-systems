#include "benchmark.hpp"

#include <algorithm>
#include <charconv>
#include <iostream>
#include <limits>
#include <optional>
#include <sched.h>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unistd.h>

namespace {

constexpr std::string_view usage = R"(Usage: lab3 [options]
  --scenario all|writers|readers|mixed   Scenarios to run (default: all)
  --writers N                          Writer count and mixed upper limit
  --readers N                          Reader count and mixed upper limit
  --max-threads N                      Combined thread limit (default: up to 4 CPUs)
  --items N                            Total writes and reads per run (default: 10000)
  --writes N, --reads N                Individual totals, which must agree
  --repeats N                          Runs averaged per configuration (default: 3)
  -h, --help                           Show this help
)";

std::size_t available_cpus() {
    cpu_set_t cpus;
    CPU_ZERO(&cpus);
    if (sched_getaffinity(0, sizeof(cpus), &cpus) == 0 && CPU_COUNT(&cpus) > 0) {
        return static_cast<std::size_t>(CPU_COUNT(&cpus));
    }
    return static_cast<std::size_t>(std::max(1L, sysconf(_SC_NPROCESSORS_ONLN)));
}

std::size_t number(std::string_view option, std::string_view value) {
    std::size_t result = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
    if (error != std::errc{} || end != value.data() + value.size()) {
        throw std::invalid_argument(std::string(option) + " expects a nonnegative integer");
    }
    return result;
}

lab3::Scenario scenario_from(std::string_view value) {
    if (value == "all") {
        return lab3::Scenario::all;
    }
    if (value == "writers") {
        return lab3::Scenario::writers;
    }
    if (value == "readers") {
        return lab3::Scenario::readers;
    }
    if (value == "mixed") {
        return lab3::Scenario::mixed;
    }
    throw std::invalid_argument("unknown scenario: " + std::string(value));
}

std::optional<lab3::Options> parse_options(int argc, char** argv) {
    const auto cpus = available_cpus();
    auto max_threads = std::min<std::size_t>(4, cpus);
    std::size_t repeats = 3;
    std::optional<std::size_t> writers, readers, writes, reads;
    auto scenario = lab3::Scenario::all;

    for (int i = 1; i < argc; ++i) {
        const std::string_view option = argv[i];
        if (option == "-h" || option == "--help") {
            return std::nullopt;
        }
        if (++i == argc) {
            throw std::invalid_argument("missing value for " + std::string(option));
        }
        const std::string_view value = argv[i];
        if (option == "--writers") {
            writers = number(option, value);
        } else if (option == "--readers") {
            readers = number(option, value);
        } else if (option == "--max-threads") {
            max_threads = number(option, value);
        } else if (option == "--items") {
            writes = reads = number(option, value);
        } else if (option == "--writes") {
            writes = number(option, value);
        } else if (option == "--reads") {
            reads = number(option, value);
        } else if (option == "--repeats") {
            repeats = number(option, value);
        } else if (option == "--scenario") {
            scenario = scenario_from(value);
        } else {
            throw std::invalid_argument("unknown option: " + std::string(option));
        }
    }

    if (max_threads == 0 || max_threads > cpus) {
        throw std::invalid_argument("--max-threads must be between 1 and " + std::to_string(cpus));
    }
    const auto default_workers = std::max<std::size_t>(1, max_threads - 1);
    const auto writer_count = writers.value_or(default_workers);
    const auto reader_count = readers.value_or(default_workers);
    if (writer_count == 0 || writer_count > max_threads ||
        reader_count == 0 || reader_count > max_threads) {
        throw std::invalid_argument("--writers and --readers must be between 1 and --max-threads");
    }
    if (scenario == lab3::Scenario::mixed && max_threads < 2) {
        throw std::invalid_argument("the mixed scenario requires at least two threads");
    }
    if (repeats == 0) {
        throw std::invalid_argument("--repeats must be at least 1");
    }
    const auto items = writes.value_or(reads.value_or(10000));
    if (reads.value_or(items) != items) {
        throw std::invalid_argument("--writes and --reads must match to consume every item");
    }
    if (items > static_cast<std::size_t>(std::numeric_limits<int>::max()) + 1) {
        throw std::invalid_argument("item count exceeds the range of nonnegative int values");
    }
    return {lab3::Options{items, writer_count, reader_count, max_threads, repeats, scenario}};
}

}  // namespace

int main(int argc, char** argv) {
    try {
        const auto options = parse_options(argc, argv);
        if (!options) {
            std::cout << usage;
            return 0;
        }
        return lab3::run_benchmark(*options, std::cout) ? 0 : 1;
    } catch (const std::invalid_argument& error) {
        std::cerr << "lab3: " << error.what() << '\n' << usage;
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "lab3: " << error.what() << '\n';
        return 1;
    }
}
