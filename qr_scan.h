#pragma once
#include "qr_decode.h"
#include <memory>

namespace qr {
// UI-thread interface. Messages carry no pointers. reset() invalidates even
// results of a decode already in flight, without waiting for that decode.
class Scanner {
public:
    Scanner();
    ~Scanner();
    Scanner(const Scanner&) = delete;
    Scanner& operator=(const Scanner&) = delete;
    void submit(HWND window, UINT message, std::shared_ptr<const Frame> frame, RECT crop, bool preview);
    void reset();
    // Preview results include briefly missed symbols and stationary matches.
    // Still image results are always from the submitted crop alone.
    // False = no new result. True and empty = scanned, no code visible.
    bool take(std::vector<Code>& codes);
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

// Display only. Keep the original Code::text for explicit copying.
std::wstring type(const std::wstring& value);
std::wstring summary(const std::wstring& value);
}
