#pragma once
#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace planet {
// Each job owns a disjoint range. New links are assigned in canonical order after the join.
template<class Work>
void parallelFor(int count,unsigned workers,Work job) {
    if(!workers) workers=std::clamp(std::thread::hardware_concurrency(),1u,16u);
    std::atomic<int> next{0};
    std::exception_ptr failure;
    std::mutex failLock;
    auto run=[&] {
        try {
            for(int i=next++;i<count;i=next++) job(i);
        } catch(...) {
            std::lock_guard lock(failLock);
            failure=std::current_exception();
            next=count;
        }
    };
    {
        std::vector<std::jthread> pool;
        for(unsigned i=1;i<std::min(workers,unsigned(count));++i) pool.emplace_back(run);
        run();
    }
    if(failure) std::rethrow_exception(failure);
}
} // namespace planet
