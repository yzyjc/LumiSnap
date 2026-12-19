#include "stitch.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <utility>

namespace {
constexpr size_t maxPixels = 48u * 1024 * 1024;
constexpr int maxHeight = 30000;

bool valid(const Frame& f) {
    return f.width > 0 && f.height > 0 && f.height <= maxHeight &&
           size_t(f.width) <= maxPixels / f.height && f.pixels.size() == size_t(f.width) * f.height;
}

int distance(uint32_t a, uint32_t b) {
    const int r = std::abs(int((a >> 16) & 255) - int((b >> 16) & 255));
    const int g = std::abs(int((a >> 8) & 255) - int((b >> 8) & 255));
    const int bdiff = std::abs(int(a & 255) - int(b & 255));
    return std::max(r, std::max(g, bdiff));
}

// A pair of neighboring colors across a local edge. A run of white background
// can match many scroll distances; the edge of a character is more selective.
struct Probe {
    int y, index, neighbor;
    uint32_t a, b;
};
using Probes = std::vector<Probe>;

void addProbes(const Frame& f, int y, const int* changed, int n, Probes& out) {
    const int w = f.width;
    const auto* data = f.pixels.data();
    // Spread probes across each changed line so a single animation, cursor
    // or high-contrast line cannot dominate the entire match.
    const int groups = std::min(10, n);
    for (int k = 0; k < groups; ++k) {
        int best = 6;
        Probe sample{};
        for (int j = k * n / groups; j < (k + 1) * n / groups; ++j) {
            const int i = y * w + changed[j];
            for (int offset : {1, -1, w, -w}) {
                const int strength = distance(data[i], data[i + offset]);
                if (strength > best) {
                    best = strength;
                    sample = {y, i, offset, data[i], data[i + offset]};
                }
            }
        }
        if (sample.neighbor) out.push_back(sample);
    }
}

Probes reduce(const Probes& input, size_t limit) {
    if (input.size() <= limit) return input;
    Probes subset;
    subset.reserve(limit);
    for (size_t i = 0; i < limit; ++i)
        subset.push_back(input[(2*i + 1) * input.size() / (2*limit)]);
    return subset;
}

struct Match {
    int shift = 0;
    float error = 1;
    int top = maxHeight, bottom = -1;
};

struct Pair {
    const Frame& before;
    const Frame& after;
    int first = maxHeight, last = -1;
    Probes older, newer;

    // Compare only features that changed at the same physical position.
    // This excludes fixed toolbars, footers and side panes before alignment.
    bool scan() {
        const int w = before.width, h = before.height;
        if (w < 4 || h < 8) return false;
        const int margin = std::clamp(w / 24, 1, 20);
        const int span = w - 2 * margin;
        constexpr int samples = 192;
        const int cols = std::min(samples, span);
        std::array<int, samples> xs{}, changed{};
        for (int k = 0; k < cols; ++k)
            xs[k] = margin + int(int64_t(2*k+1)*span / (2*cols));
        int left = w, right = -1, activeRows = 0;
        for (int y = 1; y < h-1; ++y) {
            int n = 0;
            for (int k = 0; k < cols; ++k) {
                const int i = y*w + xs[k];
                if (distance(before.pixels[i], after.pixels[i]) > 6)
                    changed[n++] = xs[k];
            }
            if (n == 0) continue;
            ++activeRows;
            left = std::min(left, changed[0]);
            right = std::max(right, changed[n-1]);
            first = std::min(first, y);
            last = y;
            addProbes(before, y, changed.data(), n, older);
            addProbes(after, y, changed.data(), n, newer);
        }
        if (last < first) return false;
        // A cursor moving vertically on an otherwise blank page can look
        // exactly like a tiny patch of scrolling content.
        return h < 72 || w < 72 || activeRows > 52 || right-left > 26;
    }

    Match score(int shift, const Probes& fromOld, const Probes& fromNew) const {
        Match match;
        match.shift = shift;
        int total = 0, loss = 0;
        // Look in both directions so a blank area replacing text can't score
        // as a positive match. Only pixels in the potential overlap count.
        const auto test = [&](const Probes& points, const Frame& target, int dy, bool forward) {
            int used = 0;
            const int indexDelta = dy * target.width;
            for (const auto& p : points) {
                const int row = p.y + dy;
                if (row < first) continue;
                if (row > last) break;
                const auto* q = target.pixels.data() + p.index + indexDelta;
                const int difference = std::max(distance(p.a, *q), distance(p.b, q[p.neighbor]));
                // Tolerate small HDR rounding differences, saturate outliers.
                loss += std::clamp(difference - 5, 0, 32);
                if (difference <= 8) {
                    const int y = forward ? row : p.y;
                    match.top = std::min(match.top, y);
                    match.bottom = std::max(match.bottom, y);
                }
                ++used;
            }
            total += used;
            return used >= std::max(3, int(points.size()/32));
        };
        if (!test(fromOld, after, -shift, true) ||
            !test(fromNew, before, shift, false) || match.bottom - match.top < 2) return match;
        match.error = float(loss) / (32 * total);
        return match;
    }

    Match align() const {
        if (older.size() < 3 || newer.size() < 3) return {};
        const auto a = reduce(older, 224), b = reduce(newer, 224);
        const int limit = std::min(before.height * 4 / 5, last - first - 2);
        std::vector<Match> candidates;
        // Also search upward motion. An equally good reverse alignment is
        // evidence for a periodic pattern, not a reliable downward scroll.
        for (int dy = -limit; dy <= limit; ++dy) {
            if (!dy) continue;
            const auto m = score(dy, a, b);
            if (m.error < .45f) candidates.push_back(m);
        }
        if (candidates.empty()) return {};
        const auto better = [](const Match& x, const Match& y) { return x.error < y.error; };
        const size_t n = std::min<size_t>(16, candidates.size());
        std::partial_sort(candidates.begin(), candidates.begin()+n, candidates.end(), better);
        candidates.resize(n);
        const auto fullA = reduce(older, 4096), fullB = reduce(newer, 4096);
        for (auto& m : candidates) m = score(m.shift, fullA, fullB);
        std::sort(candidates.begin(), candidates.end(), better);
        const auto& best = candidates.front();
        if (best.shift <= 0 || best.error > .18f) return {};
        if (n > 1 && candidates[1].error <= best.error * 1.15f + .0001f) return {};
        return best;
    }
};
}

void transposeFrame(const Frame& src,Frame& dst,int leadingRows) {
    dst.width=src.height;
    dst.height=src.width+leadingRows;
    dst.pixels.resize(size_t(dst.width)*dst.height);
    for(int i=0;i<src.width;i+=32)for(int y=0;y<src.height;++y) {
        const auto row=src.pixels.data()+size_t(y)*src.width;
        for(int x=i;x<std::min(i+32,src.width);++x)
            dst.pixels[size_t(x+leadingRows)*src.height+y]=row[x];
    }
}

void Stitch::start(Frame first) {
    reset();
    if (!valid(first)) return;
    joined = std::move(first);
    accepted = 1;
}

StitchResult Stitch::append(const Frame& next) {
    const Frame& before = accepted == 1 ? joined : last;
    if (!accepted || !valid(next) || before.width != next.width || before.height != next.height)
        return StitchResult::Unmatched;
    if (before.pixels == next.pixels) return StitchResult::Same;
    if (next.width < 4 || next.height < 8) return StitchResult::Unmatched;
    Pair comparison{before, next, maxHeight, -1, {}, {}};
    if (!comparison.scan()) return StitchResult::Same;
    const auto match = comparison.align();
    if (!match.shift) return StitchResult::Unmatched;
    const int height = joined.height + match.shift;
    const size_t pixels = size_t(height) * joined.width;
    if (height > maxHeight || pixels > maxPixels) return StitchResult::Limit;

    // Splice inside the mutually matched scrolling area. This leaves the first
    // header intact and replaces the previous footer with the latest one.
    const int seam = (match.top + match.bottom) / 2;
    const size_t from = size_t(seam) * next.width;
    const size_t dest = pixels - (next.pixels.size() - from);
    // Reserve before mutating the output. Subsequent samples reuse this one
    // viewport-sized buffer, including when the joined image grows.
    last.pixels.reserve(next.pixels.size());
    joined.pixels.resize(pixels);
    std::copy(next.pixels.begin() + from, next.pixels.end(), joined.pixels.begin() + dest);
    joined.height = height;
    last = next;
    ++accepted;
    return StitchResult::Added;
}

Frame Stitch::take() {
    Frame out = std::move(joined);
    reset();
    return out;
}

void Stitch::reset() {
    joined = {};
    last = {};
    accepted = 0;
}
