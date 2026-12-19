#pragma once
#include "frame.h"
#include <windows.h>
#include <memory>
#include <string>

// Returns an opaque 8-bit sRGB desktop. A warning is nonfatal.
std::shared_ptr<Frame> captureScreen(std::wstring& error, std::wstring& warning);

// A one-monitor capture session. Open, read, close and destroy on the same thread.
class RegionCapture {
public:
    RegionCapture();
    ~RegionCapture();
    RegionCapture(const RegionCapture&)=delete;
    RegionCapture& operator=(const RegionCapture&)=delete;
    bool open(RECT screenBounds, std::wstring& error);
    // False with no error means no new desktop frame. The prior result is retained.
    bool read(Frame& result, std::wstring& error);
    void close();
private:
    struct State;
    std::unique_ptr<State> state;
};
