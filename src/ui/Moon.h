#pragma once
#include "ui/Graphics.h"

namespace luna::ui {

enum class Light { Brand, Ready, Recording, Paused, Saving, Saved, Problem };

gp::Color lightColor(Light light);

// Luna's logo: a plain crescent. The tray icons are the same crescent in the
// colour of the state; Paused and Problem also carry a mark inside its curve, so
// that they differ by more than colour.
void drawMoon(gp::Graphics& g, gp::RectF box, Light light);

// Sound, a small wave, takes the place of the dot when only sound is recorded.
enum class Mark { None, Dot, Sound, Stop, Pause, Tick, Alert };

// The moon seen in an eclipse: a dark disc with one bright rim. It is the record
// button in the bar and the light of the floating status.
struct Orb {
    Light light = Light::Ready;
    Mark mark = Mark::Dot;
    float glow = 0.4f;   // 0..1, brightness of the halo
    float grow = 0;      // 0..1, the mark reacts to the pointer or to sound
    float turn = 0;      // 0..1, position of the bright rim on its way around
    float shown = 1;     // opacity
    bool onLight = false;  // a light surface needs a deeper rim
};
void drawOrb(gp::Graphics& g, gp::RectF box, const Orb& orb);

}  // namespace luna::ui
