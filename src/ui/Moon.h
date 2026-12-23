#pragma once
#include "ui/Graphics.h"

namespace luna::ui {

enum class Light { Brand, Ready, Recording, Paused, Saving, Saved, Problem };

gp::Color lightColor(Light light);

// Sound, a small wave, takes the place of the dot when only sound is recorded.
enum class Mark { Dot, Sound, Pause, Busy, Tick, Alert };

// The flat, coloured sign at the start of the floating status.
struct Orb {
    Light light = Light::Ready;
    Mark mark = Mark::Dot;
    float grow = 0;        // 0..1, reacts to sound
    float turn = 0;        // 0..1, position of the busy ring
    float shown = 1;       // opacity
    bool onLight = false;  // a light surface needs a deeper colour
};
void drawOrb(gp::Graphics& g, gp::RectF box, const Orb& orb);

}  // namespace luna::ui
