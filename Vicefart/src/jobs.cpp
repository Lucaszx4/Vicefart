#include "jobs.h"
#include <deque>
#include <mutex>
#include "main.h"

namespace vf::jobs {

namespace {
struct Job {
    std::string label;
    std::function<void()> fn;
};

std::mutex g_mtx;
std::deque<Job> g_queue;
bool g_stop = false;
bool g_busy = false;
std::string g_current;
}  // namespace

bool post(const std::string& label, std::function<void()> fn) {
    if (!fn) return false;
    std::lock_guard<std::mutex> lk(g_mtx);
    if (g_queue.size() >= 32) return false;
    g_queue.push_back({label, std::move(fn)});
    return true;
}

bool busy() {
    std::lock_guard<std::mutex> lk(g_mtx);
    return g_busy || !g_queue.empty();
}

std::string currentLabel() {
    std::lock_guard<std::mutex> lk(g_mtx);
    return g_current;
}

void stop() {
    std::lock_guard<std::mutex> lk(g_mtx);
    g_stop = true;
    g_queue.clear();
}

void workerLoop() {
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        g_stop = false;
    }
    for (;;) {
        Job job;
        bool hasJob = false;
        {
            std::lock_guard<std::mutex> lk(g_mtx);
            if (g_stop) break;
            if (!g_queue.empty()) {
                job = std::move(g_queue.front());
                g_queue.pop_front();
                g_busy = true;
                g_current = job.label;
                hasJob = true;
            } else {
                g_busy = false;
                g_current.clear();
            }
        }
        if (hasJob && job.fn) {
            job.fn();
            std::lock_guard<std::mutex> lk(g_mtx);
            g_busy = false;
            g_current.clear();
        }
        WAIT(0);
    }
}

}  // namespace vf::jobs
