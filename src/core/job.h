// Progress reporting shared by every conversion job.
#pragma once

#include <atomic>
#include <functional>
#include <string>

enum class LogLevel
{
    Info,
    Good,
    Warning,
    Error
};

// Both callbacks are invoked from a worker thread; the UI marshals them back itself.
struct JobSink
{
    std::function<void(LogLevel, const std::wstring&)> log;
    std::function<void(int done, int total)> progress;
    std::atomic<bool>* cancel = nullptr;

    bool cancelled() const { return cancel && cancel->load(); }
    void say(LogLevel level, const std::wstring& text) const { if (log) log(level, text); }
    void step(int done, int total) const { if (progress) progress(done, total); }
};
