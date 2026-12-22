#include "ui/Moon.h"

namespace luna::ui {
namespace {

constexpr float kDegrees = 57.29578f;

struct Shades {
    uint32_t bright, deep;
};

Shades shadesOf(Light light) {
    switch (light) {
        case Light::Recording:
            return {0xFF8F8A, 0xEC5157};
        case Light::Paused:
            return {0xFFD27F, 0xF0A43C};
        case Light::Saving:
            return {0x9CCBFF, 0x5A93F2};
        case Light::Saved:
            return {0x8CE5B0, 0x3DB878};
        case Light::Problem:
            return {0xFFB47A, 0xF27A35};
        default:
            return {0xCBB6FF, 0x9470EE};
    }
}

// The disc (cx, cy, r) without a second disc of radius `cut`, whose centre lies
// `distance` away in the direction `axis` (degrees, clockwise from the right).
void addCrescent(gp::GraphicsPath& path, float cx, float cy, float r, float cut, float distance, float axis) {
    const float outer = std::acos(std::clamp((r * r + distance * distance - cut * cut) / (2 * r * distance), -1.f, 1.f)) * kDegrees;
    const float inner = std::acos(std::clamp((cut * cut + distance * distance - r * r) / (2 * cut * distance), -1.f, 1.f)) * kDegrees;
    const float x = cx + distance * std::cos(axis / kDegrees);
    const float y = cy + distance * std::sin(axis / kDegrees);
    path.AddArc(cx - r, cy - r, 2 * r, 2 * r, axis + outer, 360 - 2 * outer);
    path.AddArc(x - cut, y - cut, 2 * cut, 2 * cut, axis + 180 + inner, -2 * inner);
    path.CloseFigure();
}

}  // namespace

gp::Color lightColor(Light light) { return rgb(shadesOf(light).deep); }

void drawMoon(gp::Graphics& g, gp::RectF box, Light light) {
    const float s = box.Width;
    const Shades shades = shadesOf(light);
    gp::GraphicsPath moon;
    addCrescent(moon, box.X + 0.5f * s, box.Y + 0.5f * s, 0.455f * s, 0.385f * s, 0.255f * s, -42);
    const gp::LinearGradientBrush fill(gp::PointF(box.X, box.Y), gp::PointF(box.X + s, box.Y + s), rgb(shades.bright), rgb(shades.deep));
    g.FillPath(&fill, &moon);
    const gp::SolidBrush mark(rgb(shades.bright));
    const float x = box.X + 0.7f * s;
    const float y = box.Y + 0.32f * s;
    if (light == Light::Paused) {
        g.FillRectangle(&mark, x - 0.15f * s, y - 0.18f * s, 0.11f * s, 0.36f * s);
        g.FillRectangle(&mark, x + 0.04f * s, y - 0.18f * s, 0.11f * s, 0.36f * s);
    } else if (light == Light::Problem) {
        g.FillRectangle(&mark, x - 0.06f * s, y - 0.24f * s, 0.12f * s, 0.29f * s);
        g.FillRectangle(&mark, x - 0.06f * s, y + 0.11f * s, 0.12f * s, 0.12f * s);
    }
}

void drawOrb(gp::Graphics& g, gp::RectF box, const Orb& orb) {
    const float s = box.Width;
    const float cx = box.X + s / 2;
    const float cy = box.Y + s / 2;
    const float r = 0.44f * s;
    const Shades shades = shadesOf(orb.light);
    const float axis = 360 * orb.turn;  // the rim shines on the opposite side
    const auto see = [&](uint32_t hex, float alpha) { return rgb(hex, alpha * orb.shown); };

    const gp::SolidBrush disc(see(0x08090D, 1));
    g.FillEllipse(&disc, cx - r, cy - r, 2 * r, 2 * r);
    const gp::Pen edge(see(0xFFFFFF, 0.2f), (std::max)(0.75f, 0.02f * s));
    g.DrawEllipse(&edge, cx - r, cy - r, 2 * r, 2 * r);

    // Light spills over the edge, strongest in the middle of the rim.
    for (int i = 5; i >= 1; --i) {
        gp::Pen halo(see(orb.onLight ? shades.deep : shades.bright, (0.05f + 0.13f * orb.glow) * (1.15f - 0.15f * i)), 0.035f * s * i);
        halo.SetLineCap(gp::LineCapRound, gp::LineCapRound, gp::DashCapFlat);
        const float sweep = 70.f + 20.f * i;
        g.DrawArc(&halo, cx - r, cy - r, 2 * r, 2 * r, axis + 180 - sweep / 2, sweep);
    }
    gp::GraphicsPath rim;
    addCrescent(rim, cx, cy, r + 0.01f * s, r + 0.01f * s, (std::max)(0.06f * s, 1.6f), axis);
    const gp::SolidBrush shine(orb.onLight ? see(shades.deep, 1) : mix(see(shades.bright, 1), see(0xFFFFFF, 1), 0.45f));
    g.FillPath(&shine, &rim);

    const float grow = 1 + 0.25f * orb.grow;
    const gp::SolidBrush red(see(0xF26B6B, 1));
    const gp::SolidBrush ink(see(shades.bright, 1));
    switch (orb.mark) {
        case Mark::Dot: {
            const float d = 0.12f * s * grow;
            g.FillEllipse(&red, cx - d, cy - d, 2 * d, 2 * d);
            break;
        }
        case Mark::Sound: {
            const float w = 0.07f * s;
            const float heights[] = {0.13f, 0.27f, 0.13f};
            for (int i = 0; i < 3; ++i) {
                const float h = (heights[i] + (i == 1 ? 0.07f : 0.13f) * orb.grow) * s;
                fillRound(g, {cx + (i - 1) * 0.125f * s - w / 2, cy - h / 2, w, h}, w / 2, see(0xF26B6B, 1));
            }
            break;
        }
        case Mark::Stop: {
            const float d = 0.115f * s * grow;
            fillRound(g, {cx - d, cy - d, 2 * d, 2 * d}, 0.045f * s, see(0xF26B6B, 1));
            break;
        }
        case Mark::Pause: {
            const float w = 0.085f * s, h = 0.32f * s;
            g.FillRectangle(&ink, cx - 0.045f * s - w, cy - h / 2, w, h);
            g.FillRectangle(&ink, cx + 0.045f * s, cy - h / 2, w, h);
            break;
        }
        case Mark::Tick: {
            gp::Pen pen(see(shades.bright, 1), 0.085f * s);
            pen.SetLineCap(gp::LineCapRound, gp::LineCapRound, gp::DashCapFlat);
            pen.SetLineJoin(gp::LineJoinRound);
            const gp::PointF points[] = {{cx - 0.15f * s, cy + 0.01f * s}, {cx - 0.04f * s, cy + 0.12f * s}, {cx + 0.17f * s, cy - 0.11f * s}};
            g.DrawLines(&pen, points, 3);
            break;
        }
        case Mark::Alert:
            fillRound(g, {cx - 0.045f * s, cy - 0.19f * s, 0.09f * s, 0.23f * s}, 0.04f * s, see(shades.bright, 1));
            g.FillEllipse(&ink, cx - 0.055f * s, cy + 0.09f * s, 0.11f * s, 0.11f * s);
            break;
        case Mark::None:
            break;
    }
}

}  // namespace luna::ui
