// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.

#include "worker.h"

#include <windows.h>
#include <roapi.h>

#include <algorithm>
#include <chrono>
#include <utility>

#include <cxxime/model_provider.h>

#include "module.h"
#include "window.h"

namespace cxxime::chat {
namespace {

using Clock = std::chrono::steady_clock;
constexpr auto kDeadline = std::chrono::milliseconds(800);
constexpr auto kLifetime = std::chrono::seconds(10);

} // namespace

struct Worker::Job {
    std::uint32_t session = 0;
    Target target;
    Clock::time_point started = Clock::now();
    std::weak_ptr<const Areas> consent;
    std::mutex
        result_mutex; // only for copying/clearing a short string, never held during inference
    std::string prefix;

    ~Job() { clear(); }

    void clear() {
        if (!prefix.empty()) SecureZeroMemory(prefix.data(), prefix.size());
        prefix.clear();
    }

    std::string read() {
        std::lock_guard<std::mutex> lock(result_mutex);
        if (!prefix.empty() && !valid(kLifetime)) clear();
        return prefix;
    }

    bool valid(Clock::duration limit) const {
        return !consent.expired() && Clock::now() - started < limit && target.current();
    }

    static bool cancelled(void* ticket) {
        const auto job = static_cast<std::weak_ptr<Job>*>(ticket)->lock();
        return !job || !job->valid(kDeadline);
    }

    // Don't hold a strong reference to the job or consent during capture or inference.
    static bool select(const std::weak_ptr<Job>& ticket, Target& target, Config::ChatArea& area) {
        const auto job = ticket.lock();
        if (!job || !job->valid(kDeadline)) return false;
        target = job->target;
        if (!identify_window(target.window, area)) return false;
        const auto allowed = job->consent.lock();
        if (!allowed) return false;
        const auto it =
            std::find_if(allowed->begin(), allowed->end(),
                         [&](const Config::ChatArea& rule) { return same_app(rule, area); });
        if (it == allowed->end()) return false;
        area = *it;
        return true;
    }
};

Worker::Worker(Ready ready)
    : ready_(std::move(ready)) {}
Worker::~Worker() { stop(); }

void Worker::configure(const Config& config) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_) return;
    if (chat_ocr_enabled(config)) {
        if (areas_ && *areas_ == config.chat_areas) return;
        areas_ = std::make_shared<const Areas>(config.chat_areas);
        if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
    } else {
        if (!areas_) return;
        areas_.reset();
    }
    pending_.reset();
    reconfigure_ = true;
    changed_.notify_one();
}

Worker::Source Worker::begin(std::uint32_t session, std::uint32_t peer_pid) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!areas_ || stopping_) return {};
    const Target target = Target::foreground(peer_pid);
    if (!target.window) return {};
    auto job = std::make_shared<Job>();
    job->session = session;
    job->target = target;
    job->consent = areas_;
    pending_ = job;
    changed_.notify_one();
    return [job = std::move(job)] { return job->read(); };
}

void Worker::stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        areas_.reset();
        pending_.reset();
    }
    changed_.notify_one();
    if (thread_.joinable()) thread_.join();
}

void Worker::run() {
    if (FAILED(RoInitialize(RO_INIT_MULTITHREADED))) return;
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::unique_ptr<Module> module;
    std::unique_ptr<Capture> capture;
    std::weak_ptr<Job> published;
    Clock::time_point expires;
    for (;;) {
        std::weak_ptr<Job> ticket;
        bool enabled = false;
        bool reconfigure = false;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            const auto changed = [&] { return stopping_ || reconfigure_ || !pending_.expired(); };
            if (published.expired()) {
                changed_.wait(lock, changed);
            } else {
                // Even a composition left open without another key loses its text on time.
                changed_.wait_until(lock, expires, changed);
                if (auto item = published.lock()) {
                    std::lock_guard<std::mutex> result_lock(item->result_mutex);
                    item->clear();
                }
                published.reset();
            }
            if (stopping_) break;
            enabled = bool(areas_);
            reconfigure = std::exchange(reconfigure_, false);
            ticket = std::move(pending_);
        }
        if (!enabled) {
            capture.reset();
            module.reset();
            continue;
        }
        // Warm both networks on opt-in. Failure means no capture, including while a driver
        // or optional module is missing. Switching off and back on retries the load.
        if (!module || (reconfigure && !module->reader())) {
            module = std::make_unique<Module>();
            module->open();
        }
        if (!module->reader()) continue;
        Target target;
        Config::ChatArea area;
        if (!Job::select(ticket, target, area)) continue;
        if (!capture) capture = std::make_unique<Capture>();
        std::string text = capture->read(*module->reader(), target, area, Job::cancelled, &ticket);
        if (text.empty()) continue;
        auto job = ticket.lock();
        if (!job || !job->valid(kDeadline)) continue;
        const auto session = job->session;
        {
            std::lock_guard<std::mutex> lock(job->result_mutex);
            job->prefix = std::move(text);
        }
        published = ticket;
        expires = job->started + kLifetime;
        job.reset();
        if (ready_) ready_(session, ticket);
    }
    capture.reset();
    module.reset();
    RoUninitialize();
}

} // namespace cxxime::chat
