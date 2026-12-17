#pragma once

#include <exception>
#include <pthread.h>

namespace lab3 {

inline void check_pthread(int result) noexcept {
    if (result != 0) {
        std::terminate();
    }
}

class MutexGuard {
public:
    explicit MutexGuard(pthread_mutex_t& mutex) noexcept : mutex_(mutex) {
        check_pthread(pthread_mutex_lock(&mutex_));
    }
    ~MutexGuard() { check_pthread(pthread_mutex_unlock(&mutex_)); }
    MutexGuard(const MutexGuard&) = delete;
    MutexGuard& operator=(const MutexGuard&) = delete;

private:
    pthread_mutex_t& mutex_;
};

}  // namespace lab3
