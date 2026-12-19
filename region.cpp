#include "region.h"
#include <dwmapi.h>
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <new>
#include <utility>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "dwmapi.lib")

namespace {
struct Scan {
    HWND exclude{};
    std::vector<RECT> windows, monitors;
};

BOOL append(std::vector<RECT>& items, RECT bounds) {
    // Never propagate an allocation exception through an enumeration callback.
    try { items.push_back(bounds); }
    catch (const std::bad_alloc&) { return FALSE; }
    return TRUE;
}

BOOL CALLBACK collectMonitor(HMONITOR, HDC, LPRECT bounds, LPARAM data) {
    return append(reinterpret_cast<Scan*>(data)->monitors, *bounds);
}

BOOL CALLBACK collectWindow(HWND w, LPARAM data) {
    auto& scan = *reinterpret_cast<Scan*>(data);
    if (w == scan.exclude || !IsWindowVisible(w) || IsIconic(w) ||
        w == GetShellWindow() || w == GetDesktopWindow()) return TRUE;
    if (scan.exclude && GetAncestor(w, GA_ROOTOWNER) == scan.exclude) return TRUE;

    wchar_t name[96]{};
    GetClassNameW(w, name, 96);
    const auto is = [&](const wchar_t* s) { return std::wcscmp(name, s) == 0; };
    if (is(L"Progman") || is(L"WorkerW") || is(L"SHELLDLL_DefView") ||
        is(L"tooltips_class32") || is(L"SysShadow")) return TRUE;
    const bool taskbar = is(L"Shell_TrayWnd") || is(L"Shell_SecondaryTrayWnd");

    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) &&
        cloaked) return TRUE;
    const LONG_PTR style = GetWindowLongPtrW(w, GWL_EXSTYLE);
    if (!taskbar && (style & WS_EX_TRANSPARENT)) return TRUE;
    if (style & WS_EX_LAYERED) {
        BYTE alpha = 255;
        DWORD flags = 0;
        if (GetLayeredWindowAttributes(w, nullptr, &alpha, &flags) &&
            (flags & LWA_ALPHA) && !alpha) return TRUE;
    }

    // Extended frame bounds omit invisible sizing borders on modern Windows.
    RECT bounds{};
    if (FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))) ||
        IsRectEmpty(&bounds)) {
        if (!GetWindowRect(w, &bounds)) return TRUE;
        if (IsZoomed(w)) {
            MONITORINFO monitor{sizeof(monitor)};
            if (GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &monitor))
                IntersectRect(&bounds, &bounds, &monitor.rcMonitor);
        }
    }
    const LONG width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
    if (width < 8 || height < 8) return TRUE;
    if (!taskbar && (style & WS_EX_TOOLWINDOW) &&
        (width < 32 || height < 24 || (width < 100 && height < 56))) return TRUE;
    return append(scan.windows, bounds);
}

void toFrame(std::vector<RECT>& items, RECT desktop) {
    auto out = items.begin();
    for (const auto& r : items) {
        RECT clipped{};
        if (IntersectRect(&clipped, &r, &desktop)) {
            OffsetRect(&clipped, -desktop.left, -desktop.top);
            *out++ = clipped;
        }
    }
    items.erase(out, items.end());
}
}

void RegionPicker::init(RECT desktop, HWND exclude) {
    Scan scan;
    scan.exclude = exclude;
    // Keep the captured desktop's stacking order. No live hit testing against
    // the subsequently displayed overlay, no window text or contents retained.
    EnumWindows(collectWindow, reinterpret_cast<LPARAM>(&scan));
    EnumDisplayMonitors(nullptr, nullptr, collectMonitor, reinterpret_cast<LPARAM>(&scan));
    init(desktop, std::move(scan.windows), std::move(scan.monitors));
}

void RegionPicker::init(RECT desktop, std::vector<RECT> windows, std::vector<RECT> monitors) {
    toFrame(windows, desktop);
    toFrame(monitors, desktop);
    targets = std::move(windows);
    displays = std::move(monitors);
    frame = {0, 0, desktop.right - desktop.left, desktop.bottom - desktop.top};
    reset();
}

void RegionPicker::reset() {
    action = HTNOWHERE;
    fixed = false;
    box = {};
}

void RegionPicker::selectAll() {
    reset();
    if (!IsRectEmpty(&frame)) { box = frame; fixed = true; }
}

RECT RegionPicker::targetAt(POINT p) const {
    if (!PtInRect(&frame, p)) return {};
    for (const auto& r : targets) if (PtInRect(&r, p)) return r;
    for (const auto& r : displays) if (PtInRect(&r, p)) return r;
    return frame;
}

void RegionPicker::hover(POINT p) {
    if (!fixed && !selecting()) box = targetAt(p);
}

POINT RegionPicker::focusPixel(POINT cursor) const {
    // A window preview or a whole-box move follows the pointer. For a drag,
    // sample the final included pixel, even when the pointer starts off-center
    // on a handle or travels beyond the desktop.
    const RECT& bounds = selecting() && revealed() && action != HTCAPTION ? box : frame;
    if (IsRectEmpty(&bounds)) return {};
    if (action == HTLEFT || action == HTTOPLEFT || action == HTBOTTOMLEFT)
        cursor.x = bounds.left;
    if (action == HTRIGHT || action == HTTOPRIGHT || action == HTBOTTOMRIGHT)
        cursor.x = bounds.right - 1;
    if (action == HTTOP || action == HTTOPLEFT || action == HTTOPRIGHT)
        cursor.y = bounds.top;
    if (action == HTBOTTOM || action == HTBOTTOMLEFT || action == HTBOTTOMRIGHT)
        cursor.y = bounds.bottom - 1;
    return {std::clamp(cursor.x, bounds.left, bounds.right - 1),
            std::clamp(cursor.y, bounds.top, bounds.bottom - 1)};
}

int RegionPicker::grip(POINT p, float dpi) const {
    if (!fixed) return HTNOWHERE;
    const LONG l = box.left, t = box.top, r = box.right, b = box.bottom;
    const LONG cx = (l + r) / 2, cy = (t + b) / 2;
    const LONG radius = std::max(3L, std::lround(7 * dpi));
    const LONG border = std::max(2L, std::lround(5 * dpi));
    if (p.x < l - radius || p.x > r + radius ||
        p.y < t - radius || p.y > b + radius) return HTNOWHERE;

    // Pick the nearest handle when touch areas overlap on a small selection.
    struct Handle { LONG x, y; int code; };
    const Handle handles[] = {
        {l,t,HTTOPLEFT}, {r,t,HTTOPRIGHT}, {l,b,HTBOTTOMLEFT}, {r,b,HTBOTTOMRIGHT},
        {cx,t,HTTOP}, {cx,b,HTBOTTOM}, {l,cy,HTLEFT}, {r,cy,HTRIGHT}
    };
    LONG best = 2 * radius * radius + 1;
    int result = HTNOWHERE;
    for (auto h : handles) {
        const LONG dx = p.x - h.x, dy = p.y - h.y;
        if (std::abs(dx) > radius || std::abs(dy) > radius) continue;
        const LONG dist = dx * dx + dy * dy;
        if (dist < best) { best = dist; result = h.code; }
    }
    if (result != HTNOWHERE) return result;
    if (std::abs(p.x - l) <= border || std::abs(p.x - r) <= border ||
        std::abs(p.y - t) <= border || std::abs(p.y - b) <= border) return HTCAPTION;
    return HTNOWHERE;
}

void RegionPicker::begin(POINT p, float dpi) {
    if (selecting() || IsRectEmpty(&frame)) return;
    const int handle = grip(p, dpi);
    if (!handle && (!PtInRect(&frame, p) || (fixed && PtInRect(&box, p)))) return;
    if (!fixed) hover(p);
    origin = p;
    previous = box;
    wasFixed = fixed;
    action = handle ? handle : HTCLIENT;
    if (!handle) {
        fixed = false;
        box = targetAt(p);
        threshold = std::max(2L, std::lround(3 * dpi));
        dragged = false;
    }
}

void RegionPicker::move(POINT p) {
    if (!selecting()) return;
    const LONG dx = p.x - origin.x, dy = p.y - origin.y;
    if (action == HTCLIENT) {
        // A little pen jitter must not turn a window click into a tiny crop.
        if (!dragged && std::max(std::abs(dx), std::abs(dy)) < threshold) return;
        dragged = true;
        p.x = std::clamp(p.x, 0L, frame.right);
        p.y = std::clamp(p.y, 0L, frame.bottom);
        box = {std::min(origin.x, p.x), std::min(origin.y, p.y),
               std::max(origin.x, p.x), std::max(origin.y, p.y)};
        if (box.left == box.right) ++box.right;
        if (box.top == box.bottom) ++box.bottom;
        return;
    }
    // Recompute from the grab point, preserving offset and avoiding drift when
    // the pointer passes a screen boundary and then returns.
    box = previous;
    if (action == HTCAPTION) {
        OffsetRect(&box, std::clamp(dx, -box.left, frame.right - box.right),
                         std::clamp(dy, -box.top, frame.bottom - box.bottom));
        return;
    }
    if (action == HTLEFT || action == HTTOPLEFT || action == HTBOTTOMLEFT)
        box.left = std::clamp(box.left + dx, 0L, box.right - 1);
    if (action == HTRIGHT || action == HTTOPRIGHT || action == HTBOTTOMRIGHT)
        box.right = std::clamp(box.right + dx, box.left + 1, frame.right);
    if (action == HTTOP || action == HTTOPLEFT || action == HTTOPRIGHT)
        box.top = std::clamp(box.top + dy, 0L, box.bottom - 1);
    if (action == HTBOTTOM || action == HTBOTTOMLEFT || action == HTBOTTOMRIGHT)
        box.bottom = std::clamp(box.bottom + dy, box.top + 1, frame.bottom);
}

bool RegionPicker::end(POINT p) {
    if (!selecting()) return false;
    move(p);
    action = HTNOWHERE;
    fixed = !IsRectEmpty(&box);
    return fixed;
}

bool RegionPicker::cancel() {
    if (!selecting()) return false;
    box = previous;
    fixed = wasFixed;
    action = HTNOWHERE;
    return true;
}
