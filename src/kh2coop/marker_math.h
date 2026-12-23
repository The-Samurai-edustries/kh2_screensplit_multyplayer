// E-Dustries: where on the screen edge the off-screen marker goes (pure math, no game access).
#pragma once
#include <math.h>

namespace marker {

// HUD space: 512 x 416 at 4:3, centre (256, 208); at 16:9 the screen reaches 341 units to each side of the centre.
constexpr float kCentreX = 256.0f, kCentreY = 208.0f;
constexpr float kHalfW = 341.0f, kHalfH = 208.0f;
constexpr float kGsCentre = 2048.0f;     // the matrix projects around the PS2 GS centre
constexpr float kInset = 34.0f;          // the marker's centre stays this far inside the screen
constexpr float kBottom = 132.0f;        // lowest place, below the centre: just above the MP / Drive bars
constexpr float kHysteresis = 16.0f;     // once shown, the target has to come this far back in

struct Edge {
    bool off;       // the target is outside the screen
    float x, y;     // marker position in HUD units (only when off)
};

// m: world -> GS matrix (row vectors, 4x4), p: world position, shown: the marker is on screen now.
inline Edge Place(const float* m, const float* p, bool shown) {
    float c[4];
    for (int i = 0; i < 4; i++) c[i] = p[0] * m[i] + p[1] * m[4 + i] + p[2] * m[8 + i] + m[12 + i];
    float w = c[3];
    // offset from the screen centre, still multiplied by w. Behind the camera (w < 0) these keep their real side:
    // only the division by a negative w would mirror them.
    float dx = c[0] - kGsCentre * w, dy = c[1] - kGsCentre * w;
    float pull = shown ? kHysteresis : 0.0f;
    if (w > 0.0f && fabsf(dx) <= (kHalfW - pull) * w && fabsf(dy) <= (kHalfH - pull) * w) return {false, 0, 0};

    // follow the direction from the centre until the inset rectangle
    float hw = kHalfW - kInset, hh = dy > 0.0f ? kBottom : kHalfH - kInset;
    float r = fmaxf(fabsf(dx) / hw, fabsf(dy) / hh);
    if (!(r > 1e-6f)) return {true, kCentreX, kCentreY + kBottom};   // straight behind: bottom middle
    return {true, kCentreX + dx / r, kCentreY + dy / r};
}

}  // namespace marker
