#include "ui/Moon.h"

namespace luna::ui {
namespace {

struct Shades {
    uint32_t bright, deep;
};

Shades shadesOf(Light light) {
    switch (light) {
        case Light::Recording:
            return {0xFF6B6B, 0xD13438};
        case Light::Paused:
            return {0xFFD27F, 0xF0A43C};
        case Light::Saving:
            return {0x9CCBFF, 0x5A93F2};
        case Light::Saved:
            return {0x8CE5B0, 0x3DB878};
        case Light::Problem:
            return {0xFFB47A, 0xF27A35};
        default:
            return {0xC5C5C5, 0x5D5D5D};
    }
}

}  // namespace

gp::Color lightColor(Light light) { return rgb(shadesOf(light).deep); }

void drawOrb(gp::Graphics& g, gp::RectF box, const Orb& orb) {
    const float s = box.Width;
    const float cx = box.X + s / 2;
    const float cy = box.Y + s / 2;
    const Shades shades = shadesOf(orb.light);
    const gp::Color color = rgb(orb.onLight ? shades.deep : shades.bright, orb.shown);
    const gp::SolidBrush ink(color);
    gp::Pen pen(color, 0.09f * s);
    pen.SetLineCap(gp::LineCapRound, gp::LineCapRound, gp::DashCapFlat);
    pen.SetLineJoin(gp::LineJoinRound);
    switch (orb.mark) {
        case Mark::Dot: {
            const float halo = (0.22f + 0.2f * orb.grow) * s;
            const gp::SolidBrush soft(fade(color, 0.25f));
            if (orb.grow > 0) g.FillEllipse(&soft, cx - halo, cy - halo, 2 * halo, 2 * halo);
            const float d = 0.22f * s;
            g.FillEllipse(&ink, cx - d, cy - d, 2 * d, 2 * d);
            break;
        }
        case Mark::Sound: {
            const float w = 0.1f * s;
            const float heights[] = {0.2f, 0.42f, 0.2f};
            for (int i = 0; i < 3; ++i) {
                const float h = (heights[i] + (i == 1 ? 0.15f : 0.25f) * orb.grow) * s;
                fillRound(g, {cx + (i - 1) * 0.19f * s - w / 2, cy - h / 2, w, h}, w / 2, color);
            }
            break;
        }
        case Mark::Pause: {
            const float w = 0.13f * s, h = 0.46f * s;
            fillRound(g, {cx - 0.075f * s - w, cy - h / 2, w, h}, 0.04f * s, color);
            fillRound(g, {cx + 0.075f * s, cy - h / 2, w, h}, 0.04f * s, color);
            break;
        }
        case Mark::Busy: {
            const float r = 0.26f * s;
            g.DrawArc(&pen, cx - r, cy - r, 2 * r, 2 * r, 360 * orb.turn, 250);
            break;
        }
        case Mark::Tick: {
            const gp::PointF points[] = {{cx - 0.24f * s, cy + 0.02f * s}, {cx - 0.07f * s, cy + 0.19f * s}, {cx + 0.27f * s, cy - 0.17f * s}};
            g.DrawLines(&pen, points, 3);
            break;
        }
        case Mark::Alert:
            fillRound(g, {cx - 0.06f * s, cy - 0.3f * s, 0.12f * s, 0.36f * s}, 0.05f * s, color);
            g.FillEllipse(&ink, cx - 0.075f * s, cy + 0.14f * s, 0.15f * s, 0.15f * s);
            break;
    }
}

}  // namespace luna::ui
