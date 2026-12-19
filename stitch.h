#pragma once
#include "frame.h"

enum class StitchResult { Added, Same, Unmatched, Limit };

// Convert horizontal motion to vertical motion and back. A leading strip
// can be retained when the controls occupy the left edge of a full screen.
void transposeFrame(const Frame& src,Frame& dst,int leadingRows=0);

// Images are equal-sized, top-down opaque frames from a fixed viewport.
// Only accepted downward motion advances the reference image.
class Stitch {
public:
    void start(Frame first);
    StitchResult append(const Frame& next);
    const Frame& image() const { return joined; }
    int count() const { return accepted; }
    Frame take();
    void reset();

private:
    Frame joined, last;
    int accepted = 0;
};
