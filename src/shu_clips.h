#pragma once

#include "shu_pose.h"
#include <cmath>

namespace shu {

enum class ClipId : int {
    Idle = 0,
    Walk,
    Run,
    SkidBrake,   // Leaning back + planting 4 yellow paws when reversing at high speed!
    BrakeSettle, // Soft skid-squash rebound when stopping from walk/run
    Drowsy,      // Heavy blinking, gentle sleepy head nods before lying down
    LieDown,     // Cute wiggle-settle + gradual tuck & flatten into sleep
    Sleep,       // Cozy loaf breathing + Zzz
    WakeUp,      // Arched morning stretch + perk-up hop when woken from sleep
    HappyHop,    // Ref #9 exact joyful nose-up bounce
    ClickBounce, // Left/Right click playful pounce & tap
    DragPush,    // Dragging/sliding belly-lean push
    ScrollRoll,  // Mouse wheel bouncy tumble-nod
    LongStretch, // Ref #10 Panel 2 iconic vertical Long Bean stretch
    Shock,       // Ref #11 startled squash + O O eyes + burst
    Nod,         // Ref #10 Panel 1 cute "嗯。" nod
};

namespace clips {

inline ShuPose evalIdle(float t, float eyeOpen) {
    ShuPose p = ShuPose::rest();
    float breath = std::sin(t * 2.2f);
    p.squashY = 1.0f + 0.032f * breath;
    p.stretchXZ = 1.0f - 0.018f * breath;
    p.tailWag = 0.14f * std::sin(t * 1.8f);
    p.tailLift = 0.04f * std::sin(t * 2.2f - 0.5f);
    p.hornWiggle = 0.025f * std::sin(t * 1.4f);
    p.expr = FaceExpr::Default;
    p.eyeOpen = eyeOpen;
    p.fxPhase = t;
    return p;
}

// Transition: Idle -> Drowsy (slow heavy eyelids + sleepy nodding bob!)
inline ShuPose evalDrowsy(float u, float t) {
    // u in [0, 1] over ~2.4s
    ShuPose p = ShuPose::rest();
    float breath = std::sin(t * 1.8f);
    // Two gentle sleepy head nods ("dozing off" then catching itself!)
    float nod1 = std::sin(smoothstep(0.10f, 0.50f, u) * PI);
    float nod2 = std::sin(smoothstep(0.55f, 0.95f, u) * PI);
    float droop = nod1 * 0.11f + nod2 * 0.15f;

    p.pitch = -droop;
    p.roll = 0.045f * std::sin(u * TAU);
    p.squashY = lerpf(1.0f, 0.94f, u) - droop * 0.35f + 0.025f * breath;
    p.stretchXZ = lerpf(1.0f, 1.04f, u) + droop * 0.20f;
    p.tailWag = lerpf(0.12f, 0.04f, u) * std::sin(t * 1.3f);
    p.tailLift = lerpf(0.02f, -0.05f, u);
    p.expr = FaceExpr::Default;
    // Heavy eyelids gradually drooping from 0.75 -> 0.12 with soft sleepy bobbing
    p.eyeOpen = clampf(lerpf(0.72f, 0.12f, u) - nod1 * 0.35f - nod2 * 0.35f, 0.05f, 0.85f);
    p.fxPhase = t;
    return p;
}

// Transition: Drowsy -> LieDown (cute nestling wiggle, paws tuck under, body melts down!)
inline ShuPose evalLieDown(float u, float t) {
    // u in [0, 1] over ~1.15s
    ShuPose p = ShuPose::rest();
    float s = smoothstep(0.0f, 1.0f, u);
    // Cute little nestling wiggle in the first half before melting flat
    float wiggle = std::sin(u * PI * 3.0f) * (1.0f - smoothstep(0.45f, 0.90f, u));
    float settleDip = std::sin(u * PI) * 0.05f;

    p.roll = 0.11f * wiggle;
    p.pitch = lerpf(-0.08f, -0.04f, s) - 0.06f * std::sin(u * PI);
    p.squashY = lerpf(0.95f, 0.87f, s) - settleDip;
    p.stretchXZ = lerpf(1.03f, 1.08f, s) + settleDip * 0.7f;

    // Gradually tuck all 4 yellow paws snugly underneath
    p.footFL = lerp3({0, 0, 0}, {-0.03f, 0.025f, -0.025f}, s);
    p.footFR = lerp3({0, 0, 0}, { 0.03f, 0.025f, -0.025f}, s);
    p.footBL = lerp3({0, 0, 0}, {-0.02f, 0.025f,  0.025f}, s);
    p.footBR = lerp3({0, 0, 0}, { 0.02f, 0.025f,  0.025f}, s);

    p.tailWag = 0.10f * wiggle;
    p.tailLift = lerpf(-0.03f, -0.08f, s);
    p.expr = (u > 0.72f) ? FaceExpr::Sleep : FaceExpr::Default;
    p.eyeOpen = lerpf(0.20f, 0.0f, smoothstep(0.0f, 0.65f, u));
    p.fxZzz = smoothstep(0.75f, 1.0f, u) * 0.6f;
    p.fxPhase = t;
    return p;
}

// Transition: Sleep -> WakeUp (cute morning stretch + bouncy perk-up!)
inline ShuPose evalWakeUp(float u, float t) {
    // u in [0, 1] over ~0.70s
    ShuPose p = ShuPose::rest();
    // Phase 1 (0..0.48): stretch forward/up, Phase 2 (0.48..1.0): little wake-up hop & settle!
    float stretch = std::sin(smoothstep(0.0f, 0.52f, u) * PI);
    float hop = std::sin(smoothstep(0.45f, 0.92f, u) * PI);

    p.bounceY = 0.14f * hop;
    p.pitch = 0.16f * stretch + 0.08f * hop;
    p.squashY = lerpf(0.87f, 1.0f, smoothstep(0.0f, 0.5f, u)) + 0.10f * stretch + 0.06f * hop;
    p.stretchXZ = lerpf(1.08f, 1.0f, smoothstep(0.0f, 0.5f, u)) - 0.05f * stretch;
    p.footFL = {0.0f, 0.04f * hop, 0.08f * stretch};
    p.footFR = {0.0f, 0.04f * hop, 0.08f * stretch};
    p.tailLift = 0.22f * stretch + 0.10f * hop;
    p.tailWag = 0.25f * std::sin(u * TAU);
    p.hornWiggle = 0.08f * hop;

    if (u < 0.35f) {
        p.expr = FaceExpr::Sleep;
        p.eyeOpen = 0.0f;
    } else if (u < 0.65f) {
        p.expr = FaceExpr::Happy; // Cute squinted morning stretch face!
        p.eyeOpen = 0.5f;
    } else {
        p.expr = FaceExpr::Default;
        p.eyeOpen = smoothstep(0.62f, 0.88f, u);
    }
    p.fxSpark = hop * 0.7f;
    p.fxPhase = t;
    return p;
}

// Mid-chase high-speed reversal skid: leans back, plants stubby yellow paws, braces against inertia!
inline ShuPose evalSkidBrake(float intensity01, float t) {
    ShuPose p = ShuPose::rest();
    float k = clampf(intensity01, 0.25f, 1.0f);
    p.pitch = 0.20f * k; // Lean back cleanly against momentum (no head-shaking roll jitter!)
    p.roll = 0.0f;
    p.squashY = lerpf(1.0f, 0.85f, k);
    p.stretchXZ = lerpf(1.0f, 1.12f, k);
    // Dig all 4 yellow paws forward to brake
    p.footFL = { 0.04f * k, 0.0f, 0.13f * k};
    p.footFR = {-0.04f * k, 0.0f, 0.13f * k};
    p.footBL = { 0.03f * k, 0.0f, 0.07f * k};
    p.footBR = {-0.03f * k, 0.0f, 0.07f * k};
    p.tailLift = 0.22f * k;
    p.tailWag = std::sin(t * 14.0f) * 0.12f * k;
    p.expr = FaceExpr::Pounce;
    p.eyeOpen = 1.0f;
    p.fxPhase = t;
    return p;
}

// Transition: Walk/Run -> Idle (soft momentum skid-squash & elastic rebound!)
inline ShuPose evalBrakeSettle(float u, float strength, float t) {
    // u in [0, 1] over ~0.38s
    ShuPose p = ShuPose::rest();
    float damp = std::exp(-u * 4.2f);
    float osc = std::sin(u * PI * 2.5f) * damp * strength;
    float lean = std::sin(u * PI) * damp * strength;

    p.pitch = -0.14f * lean + 0.05f * osc;
    p.squashY = 1.0f - 0.11f * lean + 0.06f * osc;
    p.stretchXZ = 1.0f + 0.08f * lean - 0.04f * osc;
    p.footFL = {0.0f, 0.0f, 0.07f * lean};
    p.footFR = {0.0f, 0.0f, 0.07f * lean};
    p.tailLift = 0.18f * lean;
    p.tailWag = 0.22f * osc;
    p.expr = FaceExpr::Default;
    p.eyeOpen = 1.0f;
    p.fxPhase = t;
    return p;
}

// Waddling quad-trot (Ref #8)
// Gait cadence as a function of normalized speed. Phase must be integrated over time
// (phase += dt * walkFreq(speed01)), never computed as t * walkFreq(speed01): the latter
// gives d(phase)/dt = freq + t * dfreq/dt, which explodes as uptime t grows and turns
// acceleration/deceleration into gait jitter.
inline float walkFreq(float speed01) {
    return lerpf(5.8f, 10.5f, speed01);
}

inline ShuPose evalWalkPhase(float phase, float t, float speed01, float amp = 1.0f) {
    ShuPose p = ShuPose::rest();
    float a = clampf(amp, 0.0f, 1.0f);
    float s = std::sin(phase);
    float c = std::cos(phase);

    p.roll = 0.13f * s * a;
    p.bounceY = std::fabs(s) * lerpf(0.050f, 0.092f, speed01) * a;
    p.pitch = (0.04f + 0.045f * std::fabs(c)) * a;
    p.squashY = 1.0f + 0.055f * (std::fabs(s) - 0.5f) * a;
    p.stretchXZ = 1.0f - 0.028f * (std::fabs(s) - 0.5f) * a;

    float stepZ = 0.11f * a;
    float stepY = 0.065f * a;
    float aLift = std::max(0.0f, s);
    float bLift = std::max(0.0f, -s);
    p.footFL = {0.0f, aLift * stepY,  c * stepZ};
    p.footBR = {0.0f, aLift * stepY,  c * stepZ};
    p.footFR = {0.0f, bLift * stepY, -c * stepZ};
    p.footBL = {0.0f, bLift * stepY, -c * stepZ};

    p.tailWag = -0.32f * std::sin(phase - 0.65f) * lerpf(0.35f, 1.0f, a);
    p.tailLift = (0.08f + 0.06f * std::fabs(s)) * a;
    p.hornWiggle = 0.045f * s * a;
    p.expr = FaceExpr::Default;
    p.eyeOpen = 1.0f;
    p.fxPhase = t;
    return p;
}

// Convenience wrapper for fixed-speed callers (preview sheet): constant freq -> no drift.
inline ShuPose evalWalk(float t, float speed01) {
    return evalWalkPhase(t * walkFreq(speed01), t, speed01, 1.0f);
}

// Airborne zoomie / pastel rainbow dash (Ref #10 Panel 4)
inline ShuPose evalRun(float t) {
    ShuPose p = ShuPose::rest();
    float ph = t * 14.5f;
    float hop = std::fabs(std::sin(ph * 0.5f));
    p.bounceY = 0.12f + 0.14f * hop;
    p.pitch = -0.10f + 0.12f * std::sin(ph * 0.5f);
    p.roll = 0.09f * std::sin(ph * 0.5f);
    p.squashY = 0.93f + 0.08f * hop;
    p.stretchXZ = 1.08f - 0.04f * hop;

    float f1 = std::sin(ph), f2 = std::cos(ph);
    p.footFL = {0.03f, 0.05f + 0.05f * f1,  0.09f * f2};
    p.footFR = {-0.03f, 0.05f - 0.05f * f1, -0.09f * f2};
    p.footBL = {0.02f, 0.06f - 0.05f * f1, -0.11f + 0.06f * f2};
    p.footBR = {-0.02f, 0.06f + 0.05f * f1, -0.11f - 0.06f * f2};

    p.tailWag = 0.25f * std::sin(ph * 0.5f - 0.5f);
    p.tailLift = -0.06f + 0.08f * hop;
    p.expr = FaceExpr::Happy;
    p.eyeOpen = 1.0f;
    p.fxRainbow = 1.0f;
    p.fxPhase = t;
    return p;
}

// Iconic Shu Bean Joyful Hop (Ref #9 142810.png exact signature pose!)
inline ShuPose evalHappyHop(float t) {
    ShuPose p = ShuPose::rest();
    float ph = t * 6.8f;
    float arc = std::fabs(std::sin(ph));
    p.bounceY = 0.05f + 0.22f * arc;
    p.pitch = 0.26f + 0.10f * arc;
    p.roll = 0.07f * std::sin(ph * 0.5f);
    p.squashY = lerpf(0.88f, 1.09f, arc);
    p.stretchXZ = lerpf(1.07f, 0.95f, arc);

    float kick = std::sin(ph * 2.0f);
    p.footFL = { 0.01f, 0.05f * arc,  0.06f + 0.03f * kick};
    p.footFR = {-0.01f, 0.05f * arc,  0.06f - 0.03f * kick};
    p.footBL = { 0.01f, 0.05f * arc, -0.02f - 0.02f * kick};
    p.footBR = {-0.01f, 0.05f * arc, -0.02f + 0.02f * kick};

    p.tailWag = 0.36f * std::sin(ph);
    p.tailLift = 0.16f + 0.10f * arc;
    p.hornWiggle = 0.07f * arc;
    p.expr = FaceExpr::Happy;
    p.eyeOpen = 1.0f;
    p.blush = 0.45f;
    p.fxHearts = 1.0f;
    p.fxPhase = t;
    return p;
}

inline ShuPose evalClickBounce(float u, float t) {
    ShuPose p = ShuPose::rest();
    float peak = std::sin(clampf(u, 0.0f, 1.0f) * PI);
    float squish = std::sin(clampf(u, 0.0f, 1.0f) * TAU);
    p.bounceY = 0.24f * peak;
    p.pitch = -0.18f * peak + 0.14f * std::max(0.0f, squish);
    p.squashY = 1.0f + 0.16f * peak - 0.14f * std::max(0.0f, -squish);
    p.stretchXZ = 1.0f - 0.08f * peak + 0.10f * std::max(0.0f, -squish);

    p.footFL = { 0.04f * peak, 0.12f * peak, 0.18f * peak};
    p.footFR = {-0.04f * peak, 0.12f * peak, 0.18f * peak};
    p.footBL = { 0.02f * peak, 0.04f * peak, -0.06f * peak};
    p.footBR = {-0.02f * peak, 0.04f * peak, -0.06f * peak};

    p.tailLift = 0.28f * peak;
    p.tailWag = 0.30f * std::sin(u * TAU);
    p.expr = FaceExpr::Pounce;
    p.eyeOpen = 1.0f;
    p.fxSpark = peak;
    p.fxPhase = t;
    return p;
}

inline ShuPose evalDragPush(float t) {
    ShuPose p = ShuPose::rest();
    float w = std::sin(t * 11.0f);
    p.pitch = -0.16f;
    p.roll = 0.06f * w;
    p.squashY = 0.90f + 0.03f * std::fabs(w);
    p.stretchXZ = 1.08f;
    p.footFL = { 0.02f, 0.06f, 0.15f + 0.03f * w};
    p.footFR = {-0.02f, 0.06f, 0.15f - 0.03f * w};
    p.footBL = { 0.02f, 0.01f, -0.08f - 0.03f * w};
    p.footBR = {-0.02f, 0.01f, -0.08f + 0.03f * w};
    p.tailLift = 0.30f;
    p.tailWag = 0.22f * w;
    p.expr = FaceExpr::Pounce;
    p.eyeOpen = 1.0f;
    p.fxPhase = t;
    return p;
}

inline ShuPose evalScrollRoll(float u, float dir, float t) {
    ShuPose p = ShuPose::rest();
    float s = std::sin(clampf(u, 0.0f, 1.0f) * PI);
    p.bounceY = 0.16f * s;
    p.pitch = dir * 0.42f * std::sin(u * TAU);
    p.squashY = 1.0f - 0.14f * s;
    p.stretchXZ = 1.0f + 0.10f * s;
    p.tailLift = 0.25f * s;
    p.expr = FaceExpr::Pounce;
    p.eyeOpen = 1.0f;
    p.fxPhase = t;
    return p;
}

inline ShuPose evalLongStretch(float u, float t) {
    ShuPose p = ShuPose::rest();
    // Cute crouch anticipation (0..0.10) -> smooth stretch up (0.10..0.28) -> hold -> bouncy settle!
    float antic = std::sin(smoothstep(0.0f, 0.12f, u) * PI);
    float rise  = smoothstep(0.08f, 0.28f, u);
    float fall  = 1.0f - smoothstep(0.74f, 0.94f, u);
    float land  = std::sin(smoothstep(0.88f, 1.0f, u) * PI);
    float amt   = rise * fall;
    float sway  = std::sin(t * 4.5f) * 0.06f * amt;

    p.longBean = amt;
    p.roll = sway;
    p.squashY = 1.0f - 0.12f * antic - 0.09f * land + 0.04f * std::sin(t * 6.0f) * amt;
    p.stretchXZ = 1.0f + 0.08f * antic + 0.06f * land;
    p.tailWag = 0.12f * std::sin(t * 3.0f);
    p.expr = FaceExpr::Default;
    p.eyeOpen = 1.0f;
    p.fxSpark = smoothstep(0.14f, 0.28f, u) * (1.0f - smoothstep(0.28f, 0.50f, u));
    p.fxPhase = t;
    return p;
}

inline ShuPose evalShock(float u, float t) {
    ShuPose p = ShuPose::rest();
    float decay = 1.0f - smoothstep(0.70f, 1.0f, u);
    float shiver = std::sin(t * 42.0f) * 0.055f * decay;

    p.squashY = lerpf(1.0f, 0.78f, decay);
    p.stretchXZ = lerpf(1.0f, 1.18f, decay);
    p.roll = shiver;
    p.pitch = -0.06f * decay;
    p.footFL = { 0.09f * decay, 0.0f,  0.07f * decay};
    p.footFR = {-0.09f * decay, 0.0f,  0.07f * decay};
    p.footBL = { 0.08f * decay, 0.0f, -0.06f * decay};
    p.footBR = {-0.08f * decay, 0.0f, -0.06f * decay};
    p.tailLift = 0.25f * decay;
    p.tailWag = shiver * 4.0f;
    p.expr = FaceExpr::Shock;
    p.eyeOpen = 1.0f;
    p.fxShock = decay;
    p.fxPhase = t;
    return p;
}

inline ShuPose evalSleep(float t) {
    ShuPose p = ShuPose::rest();
    float breath = std::sin(t * 1.45f);
    p.squashY = 0.87f + 0.038f * breath;
    p.stretchXZ = 1.08f - 0.022f * breath;
    p.pitch = -0.04f;
    p.footFL = {-0.03f, 0.025f, -0.025f};
    p.footFR = { 0.03f, 0.025f, -0.025f};
    p.footBL = {-0.02f, 0.025f,  0.025f};
    p.footBR = { 0.02f, 0.025f,  0.025f};
    p.tailWag = 0.06f * std::sin(t * 0.9f);
    p.tailLift = -0.08f;
    p.expr = FaceExpr::Sleep;
    p.eyeOpen = 0.0f;
    p.fxZzz = 1.0f;
    p.fxPhase = t;
    return p;
}

inline ShuPose evalNod(float u, float t) {
    ShuPose p = ShuPose::rest();
    float nod = std::sin(clampf(u, 0.0f, 1.0f) * PI);
    p.pitch = -0.18f * nod + 0.06f * (1.0f - nod);
    p.squashY = 1.0f - 0.11f * nod;
    p.stretchXZ = 1.0f + 0.06f * nod;
    p.footFL = {-0.03f, 0.04f * nod, 0.03f};
    p.footFR = { 0.03f, 0.04f * nod, 0.03f};
    p.tailLift = 0.12f * nod;
    p.expr = FaceExpr::Default;
    p.eyeOpen = 1.0f - 0.35f * nod;
    p.fxPhase = t;
    return p;
}

} // namespace clips
} // namespace shu
