#pragma once
#include "stitch.h"
#include <windows.h>
#include <atomic>
#include <mutex>
#include <memory>
#include <string>
#include <thread>

// The capture thread owns the graphics resources and the evolving image.
// Only small progress updates cross the thread boundary until finish().
class ScrollSession {
public:
    struct Progress {
        int count=0, height=0;
        std::wstring warning;
        std::shared_ptr<const Frame> preview;
    };
    static std::shared_ptr<const Frame> thumbnail(const Frame& image,bool across=false);
    ~ScrollSession();
    bool start(HWND owner, HWND target, RECT screen, Frame prefix,bool across);
    Progress progress() const;
    int count() const { return progress().count; }
    Frame finish();
    void cancel();

private:
    enum Command { Run, Finish, Cancel };
    std::atomic<Command> command{Cancel};
    std::thread worker;
    mutable std::mutex mutex;
    Progress current;
    Stitch stitch;
    bool horizontal=false;
    void run(HWND owner, HWND target, RECT screen, Frame prefix);
    void publish(HWND owner, const std::wstring& warning);
};
