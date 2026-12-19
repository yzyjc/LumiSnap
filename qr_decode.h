#pragma once
#include "frame.h"
#include <windows.h>
#include <string>
#include <vector>

namespace qr {
struct Code {
    std::wstring text;
    POINT corners[4]{};
};

// crop is a half-open rectangle in the original image. Each result lists
// four corners in winding order in that same coordinate system.
// The live worker spreads additional filters over consecutive frames.
std::vector<Code> decode(const Frame& image, RECT crop, bool preview,int phase=-1);
}
