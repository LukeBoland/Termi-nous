#include "PacedWriter.h"

#include <algorithm>
#include <chrono>

namespace tn {

void PacedWriter::Start(Sink sink, int charDelayMs, int lineDelayMs) {
    Stop();
    sink_ = std::move(sink);
    charDelayMs_ = std::max(0, charDelayMs);
    lineDelayMs_ = std::max(0, lineDelayMs);
    stopping_ = false;
    running_ = true;
    thread_ = std::thread([this] { Run(); });
}

void PacedWriter::Write(const std::string& data) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_ || !running_) return;
        queue_ += data;
    }
    wake_.notify_all();
}

size_t PacedWriter::pending() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.size();
}

void PacedWriter::Run() {
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
        wake_.wait(lock, [&] { return stopping_ || !queue_.empty(); });
        if (stopping_) break;
        std::string batch;
        if (charDelayMs_ == 0 && lineDelayMs_ == 0) {
            batch.swap(queue_);
        } else {
            batch = queue_.substr(0, 1);
            queue_.erase(0, 1);
        }
        lock.unlock();
        const bool sent = sink_(batch.data(), batch.size());
        lock.lock();
        if (!sent) break;
        int pause = charDelayMs_;
        if (batch.size() == 1 && (batch[0] == '\r' || batch[0] == '\n')) pause += lineDelayMs_;
        if (pause > 0 && wake_.wait_for(lock, std::chrono::milliseconds(pause), [&] { return stopping_; })) break;
    }
    running_ = false;
}

void PacedWriter::Stop(const std::function<void(std::thread&)>& cancel) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        queue_.clear();
    }
    wake_.notify_all();
    if (!thread_.joinable()) return;
    while (cancel && running_) {
        cancel(thread_);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    thread_.join();
}

}  // namespace tn
