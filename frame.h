#pragma once
#include <cstdint>
#include <vector>

// Top-down, tightly packed rows. Each pixel is an opaque 0xffRRGGBB.
struct Frame {
    int width = 0, height = 0;
    std::vector<uint32_t> pixels;
};
