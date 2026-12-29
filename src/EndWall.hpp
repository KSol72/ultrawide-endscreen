#pragma once

// When the game decides how high the end wall is. Contains no game code, so it can be checked
// outside of Geometry Dash.

#include <algorithm>
#include <cmath>

namespace wall {

// Where the wall is when an attempt starts.
inline constexpr float START_Y = 225.f;

// What the camera can see, in level units.
struct View {
    float x = 0.f;
    float y = 0.f;
    float width = 0.f;
    float height = 0.f;
};

// The area that is needed to fill the screen when the camera is rotated.
inline View rotated(View view, float degrees) {
    if (degrees == 0.f) return view;
    float const angle = degrees * 0.0174533f;
    float const cos = std::abs(std::cos(angle));
    float const sin = std::abs(std::sin(angle));
    float const width = view.width * cos + view.height * sin;
    float const height = view.width * sin + view.height * cos;
    return { view.x - (width - view.width) / 2.f, view.y - (height - view.height) / 2.f, width, height };
}

// The game divides levels into sections of 100 units, and shows the wall as soon as its section
// is not further than one section away from the screen. `factor` is 0 for the vertical sections
// of most levels, which only have one.
inline bool isNear(float from, float length, float factor, int section) {
    int const first = static_cast<int>(std::max(0.f, std::floor(from * factor) - 1.f));
    int const last = static_cast<int>(std::max(0.f, std::ceil((from + length) * factor) + 1.f));
    return section >= first && section <= last;
}

}
