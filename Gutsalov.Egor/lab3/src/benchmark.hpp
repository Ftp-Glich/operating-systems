#pragma once

#include <cstddef>
#include <iosfwd>

namespace lab3 {

enum class Scenario { all, writers, readers, mixed };

struct Options {
    std::size_t items;
    std::size_t writers;
    std::size_t readers;
    std::size_t max_threads;
    std::size_t repeats;
    Scenario scenario;
};

bool run_benchmark(const Options& options, std::ostream& out);

}  // namespace lab3
