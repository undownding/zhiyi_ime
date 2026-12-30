// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.
#ifndef CXXIME_CHAT_OCR_WORKER_H_
#define CXXIME_CHAT_OCR_WORKER_H_

#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include <cxxime/config.h>

namespace cxxime::chat {

// One foreground window and at most one pending job. Neither a screenshot nor OCR text
// travels on a pipe. Dropping the returned callback invalidates even an in-flight read.
class Worker {
public:
    using Ready = std::function<void(std::uint32_t, const std::weak_ptr<void>&)>;
    using Source = std::function<std::string()>;
    explicit Worker(Ready ready);
    ~Worker();

    void configure(const Config& config);
    Source begin(std::uint32_t session, std::uint32_t peer_pid);
    void stop();

private:
    using Areas = std::vector<Config::ChatArea>;
    struct Job;
    void run();

    Ready ready_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::thread thread_;
    bool stopping_ = false;
    bool reconfigure_ = false;
    std::shared_ptr<const Areas> areas_;
    std::weak_ptr<Job> pending_;
};

} // namespace cxxime::chat
#endif
