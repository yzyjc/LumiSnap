#pragma once
#include <windows.h>
#include <memory>
#include <string>
#include "frame.h"

// UI-thread interface. A notification has no payload. Querying any property
// acknowledges it, and latest() retains a snapshot even after stop().
class Camera {
public:
    Camera();
    ~Camera();
    Camera(const Camera&) = delete;
    Camera& operator=(const Camera&) = delete;

    void start(HWND hwnd, UINT message, unsigned deviceIndex = 0, bool infrared = false);
    void stop();
    bool orient(unsigned displayDegrees,unsigned manualDegrees);
    std::shared_ptr<const Frame> latest();
    bool holding();
    void refreshInfrared();
    static void detectDevices(HWND hwnd,UINT message,WPARAM generation);
    bool hasInfrared();
#ifdef LUMI_TEST
    void testInfrared(bool available);
    void testFrame(std::shared_ptr<Frame> incoming, ULONGLONG now);
#endif
    std::wstring error();
    std::wstring name();
    unsigned count();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
