#pragma once

// Where the image goes. Contains no game code, so it can be checked outside of Geometry Dash.

#include <algorithm>

namespace wall {

// The part of the level that can be seen past the end wall, in level units.
struct Gap {
    float left = 0.f;
    float width = 0.f;
    float bottom = 0.f;
    float height = 0.f;
};

struct Placement {
    float scale = 0.f;
    // The middle of the image's lower edge.
    float x = 0.f;
    float y = 0.f;
};

// The ground's surface is at y = 90. Starting slightly below hides the lower edge behind it.
inline constexpr float GROUND = 85.f;

// The black area past the wall. `width` and `height` are what the camera can see. It is far
// bigger than that, so it still covers everything when the camera is rotated.
inline Gap blackArea(float left, float bottom, float width, float height) {
    float const reach = std::max(width, height) * 2.f;
    return { left, reach, bottom + height / 2.f - reach, reach * 2.f };
}

// `size` is 1 for the normal size. The image never gets bigger than the gap, because then it
// would reach into the recording. `ground` is whether the ground can be seen there.
inline Placement placeImage(Gap const& gap, float width, float height, float size, bool centered, bool ground) {
    if (width <= 0.f || height <= 0.f || gap.width <= 0.f || gap.height <= 0.f) return {};
    float const normal = std::min(gap.height * 0.6f / height, gap.width * 0.9f / width);
    float const biggest = std::min(gap.height / height, gap.width / width);

    Placement place;
    place.scale = std::min(normal * size, biggest);
    place.x = gap.left + gap.width / 2.f;
    if (centered) place.y = gap.bottom + (gap.height - height * place.scale) / 2.f;
    else place.y = ground ? std::max(gap.bottom, GROUND) : gap.bottom;
    return place;
}

}
