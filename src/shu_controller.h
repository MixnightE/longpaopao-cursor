#pragma once

#include "shu_clips.h"
#include <cmath>

namespace shu {

enum class SpeedMode : int {
    Normal = 0, // Classic gentle chase speed
    Turbo  = 1, // Time-based turbo boost acceleration across screen
};

struct InputState {
    float cursorX = 0.0f;
    float cursorY = 0.0f;
    bool leftDown = false;
    bool leftClicked = false;
    bool rightClicked = false;
    bool middleClicked = false;
    float scrollDelta = 0.0f;
};

class ShuController {
public:
    float posX = 400.0f;
    float posY = 400.0f;
    float velX = 0.0f;
    float velY = 0.0f;
    float facingYaw = 0.42f;

    ClipId activeClip = ClipId::Idle;
    ShuPose currentPose = ShuPose::rest();

    void reset(float x, float y) {
        posX = x - 56.0f;
        posY = y + 24.0f;
        velX = velY = 0.0f;
        lastCurX_ = x;
        lastCurY_ = y;
        idleTimer_ = 0.0f;
        chaseTime_ = 0.0f;
        sleepStage_ = SleepStage::Awake;
        currentPose = ShuPose::rest();
        currentPose.yaw = facingYaw;
    }

    void triggerDemo(ClipId clip, float duration = 2.6f) {
        if (clip == ClipId::Sleep) {
            // Trigger full natural Drowsy -> LieDown -> Sleep sequence!
            demoTimer_ = 0.0f;
            idleTimer_ = 6.8f;
            sleepStage_ = SleepStage::Drowsy;
            stageTimer_ = 0.0f;
            return;
        }
        wakeIfSleeping();
        demoClip_ = clip;
        demoTimer_ = duration;
        demoDuration_ = duration;
        idleTimer_ = 0.0f;
    }

    // Never drops to choppy 15 FPS! Keeps silky 60/120 FPS active & 30 FPS sleeping.
    int recommendedFps(int maxCapFps = 60) const {
        if (sleepStage_ == SleepStage::Sleeping && demoTimer_ <= 0.0f) {
            return std::min(30, maxCapFps);
        }
        return maxCapFps;
    }

    void update(float dt, const InputState& in, float dpiScale, SpeedMode speedMode = SpeedMode::Turbo) {
        dt = clampf(dt, 0.001f, 0.05f);
        time_ += dt;

        float cdx = in.cursorX - lastCurX_;
        float cdy = in.cursorY - lastCurY_;
        float cDist = std::hypot(cdx, cdy);
        float cSpeed = cDist / dt / std::max(dpiScale, 0.5f);
        lastCurX_ = in.cursorX;
        lastCurY_ = in.cursorY;

        // Shake vs gentle petting detection
        if (std::fabs(cdx) > 4.0f * dpiScale) {
            float sign = cdx > 0.0f ? 1.0f : -1.0f;
            if (lastSignX_ != 0.0f && sign != lastSignX_) {
                if (cSpeed > 1500.0f) {
                    shakeEnergy_ += 1.0f;
                } else if (cSpeed > 180.0f && cSpeed < 950.0f &&
                           std::hypot(in.cursorX - posX, in.cursorY - posY) < 130.0f * dpiScale) {
                    petEnergy_ += 0.65f;
                }
            }
            lastSignX_ = sign;
        }
        shakeEnergy_ = std::max(0.0f, shakeEnergy_ - dt * 2.4f);
        petEnergy_   = std::max(0.0f, petEnergy_   - dt * 1.1f);

        // Input event triggers
        if (in.leftClicked || in.rightClicked) {
            wakeIfSleeping();
            clickTimer_ = 0.50f;
            clickDuration_ = 0.50f;
            idleTimer_ = 0.0f;
        }
        if (in.middleClicked) {
            triggerDemo(ClipId::LongStretch, 2.9f);
        }
        if (std::fabs(in.scrollDelta) > 0.01f) {
            wakeIfSleeping();
            scrollTimer_ = 0.46f;
            scrollDuration_ = 0.46f;
            scrollDir_ = (in.scrollDelta > 0.0f) ? 1.0f : -1.0f;
            idleTimer_ = 0.0f;
        }
        if (shakeEnergy_ >= 4.2f && shockTimer_ <= 0.0f) {
            wakeIfSleeping();
            shockTimer_ = 1.45f;
            shockDuration_ = 1.45f;
            shakeEnergy_ = 0.0f;
            idleTimer_ = 0.0f;
        }
        if (petEnergy_ >= 3.2f && happyTimer_ <= 0.0f) {
            wakeIfSleeping();
            happyTimer_ = 2.0f;
            petEnergy_ = 0.0f;
            idleTimer_ = 0.0f;
        }

        // Cursor chasing kinematics
        float stopRadius = 56.0f * dpiScale;
        float toX = in.cursorX - posX;
        float toY = in.cursorY - posY;
        float dist = std::hypot(toX, toY);

        bool moving = false;
        bool zooming = false;
        if (dist > stopRadius * 1.12f) {
            wakeIfSleeping();
            idleTimer_ = 0.0f;
            float nx = toX / dist;
            float ny = toY / dist;
            float targetDist = dist - stopRadius * 0.85f;

            float desiredSpeed = 0.0f;
            float accelRate = 10.0f;
            if (speedMode == SpeedMode::Turbo) {
                // Time-based Turbo Boost: starts gentle, smoothly ramps up after 0.18s to cross whole screen fast!
                chaseTime_ = std::min(chaseTime_ + dt, 2.2f);
                float turbo01 = smoothstep(0.18f, 1.25f, chaseTime_);
                float turboCap = lerpf(420.0f, 2200.0f, turbo01 * turbo01) * dpiScale;
                // Smooth braking curve as we approach cursor (prevents overshoot even at 2200 px/s!)
                float brakeCurve = targetDist * lerpf(4.8f, 8.2f, turbo01);
                desiredSpeed = std::min(turboCap, brakeCurve);
                accelRate = lerpf(11.0f, 18.0f, turbo01);
            } else {
                chaseTime_ = 0.0f;
                float maxSpeed = (dist > 280.0f * dpiScale ? 740.0f : 360.0f) * dpiScale;
                desiredSpeed = std::min(maxSpeed, targetDist * 4.4f);
            }

            float tvx = nx * desiredSpeed;
            float tvy = ny * desiredSpeed;
            float accel = 1.0f - std::exp(-dt * accelRate);
            velX = lerpf(velX, tvx, accel);
            velY = lerpf(velY, tvy, accel);
            posX += velX * dt;
            posY += velY * dt;

            float spd = std::hypot(velX, velY) / std::max(dpiScale, 0.5f);
            moving = (spd > 28.0f);
            zooming = (speedMode == SpeedMode::Turbo) ? (spd > 470.0f || chaseTime_ > 0.42f) : (spd > 430.0f);
            if (spd > peakMoveSpeed_) peakMoveSpeed_ = spd;

            if (spd > 15.0f) {
                float targetYaw = std::atan2(velX, velY);
                facingYaw = lerpAngle(facingYaw, targetYaw, 1.0f - std::exp(-dt * 12.0f));
            }
        } else {
            chaseTime_ = std::max(0.0f, chaseTime_ - dt * 4.5f);
            // Detect Walk/Run -> Stop transition to play cute BrakeSettle rebound!
            if (wasMoving_ && peakMoveSpeed_ > 110.0f) {
                brakeTimer_ = 0.38f;
                brakeDuration_ = 0.38f;
                brakeStrength_ = clampf(peakMoveSpeed_ / 420.0f, 0.4f, 1.25f);
            }
            peakMoveSpeed_ = 0.0f;

            float damp = std::exp(-dt * 12.0f);
            velX *= damp;
            velY *= damp;
            posX += velX * dt;
            posY += velY * dt;

            if (cDist > 4.0f * dpiScale) {
                if (sleepStage_ != SleepStage::Awake) wakeIfSleeping();
                idleTimer_ = 0.0f;
            } else if (demoTimer_ <= 0.0f && wakeTimer_ <= 0.0f) {
                idleTimer_ += dt;
            }

            if (sleepStage_ == SleepStage::Awake && dist > 14.0f * dpiScale && demoTimer_ <= 0.0f) {
                float lookYaw = std::atan2(toX, toY + 35.0f * dpiScale);
                facingYaw = lerpAngle(facingYaw, lookYaw, 1.0f - std::exp(-dt * 3.5f));
            }

            // Multi-stage natural sleep progression: Awake (0..6.5s) -> Drowsy (2.4s) -> LieDown (1.15s) -> Sleeping!
            if (sleepStage_ == SleepStage::Awake && idleTimer_ > 6.5f) {
                sleepStage_ = SleepStage::Drowsy;
                stageTimer_ = 0.0f;
            } else if (sleepStage_ == SleepStage::Drowsy) {
                stageTimer_ += dt;
                if (stageTimer_ >= 2.4f) {
                    sleepStage_ = SleepStage::LyingDown;
                    stageTimer_ = 0.0f;
                }
            } else if (sleepStage_ == SleepStage::LyingDown) {
                stageTimer_ += dt;
                if (stageTimer_ >= 1.15f) {
                    sleepStage_ = SleepStage::Sleeping;
                    stageTimer_ = 0.0f;
                }
            }
        }
        wasMoving_ = moving;

        // Smooth natural blinking (sinusoidal close-open curve, never hard instant pop!)
        blinkCooldown_ -= dt;
        if (blinkCooldown_ <= 0.0f) {
            blinkTimer_ = 0.18f;
            blinkCooldown_ = 2.8f + std::fmod(time_ * 1.73f, 2.8f);
        }
        float blinkOpen = 1.0f;
        if (blinkTimer_ > 0.0f) {
            blinkTimer_ = std::max(0.0f, blinkTimer_ - dt);
            float bu = 1.0f - (blinkTimer_ / 0.18f);
            blinkOpen = 1.0f - std::sin(bu * PI);
        }

        // Tick timers
        if (demoTimer_   > 0.0f) demoTimer_   = std::max(0.0f, demoTimer_   - dt);
        if (shockTimer_  > 0.0f) shockTimer_  = std::max(0.0f, shockTimer_  - dt);
        if (clickTimer_  > 0.0f) clickTimer_  = std::max(0.0f, clickTimer_  - dt);
        if (scrollTimer_ > 0.0f) scrollTimer_ = std::max(0.0f, scrollTimer_ - dt);
        if (happyTimer_  > 0.0f) happyTimer_  = std::max(0.0f, happyTimer_  - dt);
        if (wakeTimer_   > 0.0f) wakeTimer_   = std::max(0.0f, wakeTimer_   - dt);
        if (brakeTimer_  > 0.0f) brakeTimer_  = std::max(0.0f, brakeTimer_  - dt);

        // Evaluate target pose & context-aware transition rate!
        ShuPose target = ShuPose::rest();
        float blendRate = 9.0f; // Organic smooth default

        if (demoTimer_ > 0.0f) {
            activeClip = demoClip_;
            float u = 1.0f - (demoTimer_ / std::max(demoDuration_, 0.01f));
            blendRate = 10.0f;
            switch (demoClip_) {
                case ClipId::HappyHop:    target = clips::evalHappyHop(time_); break;
                case ClipId::LongStretch: target = clips::evalLongStretch(u, time_); blendRate = 8.5f; break;
                case ClipId::Shock:       target = clips::evalShock(u, time_); blendRate = 18.0f; break;
                case ClipId::Nod:         target = clips::evalNod(u, time_); break;
                case ClipId::Run:         target = clips::evalRun(time_); break;
                default:                  target = clips::evalClickBounce(u, time_); break;
            }
        } else if (shockTimer_ > 0.0f) {
            activeClip = ClipId::Shock;
            blendRate = 20.0f;
            target = clips::evalShock(1.0f - shockTimer_ / shockDuration_, time_);
        } else if (clickTimer_ > 0.0f) {
            activeClip = ClipId::ClickBounce;
            blendRate = 18.0f;
            target = clips::evalClickBounce(1.0f - clickTimer_ / clickDuration_, time_);
        } else if (scrollTimer_ > 0.0f) {
            activeClip = ClipId::ScrollRoll;
            blendRate = 16.0f;
            target = clips::evalScrollRoll(1.0f - scrollTimer_ / scrollDuration_, scrollDir_, time_);
        } else if (in.leftDown && (moving || cDist > 1.5f)) {
            activeClip = ClipId::DragPush;
            blendRate = 12.0f;
            target = clips::evalDragPush(time_);
        } else if (happyTimer_ > 0.0f) {
            activeClip = ClipId::HappyHop;
            blendRate = 11.0f;
            target = clips::evalHappyHop(time_);
        } else if (wakeTimer_ > 0.0f && !moving) {
            activeClip = ClipId::WakeUp;
            blendRate = 10.0f;
            target = clips::evalWakeUp(1.0f - wakeTimer_ / wakeDuration_, time_);
        } else if (zooming) {
            activeClip = ClipId::Run;
            blendRate = 12.0f;
            target = clips::evalRun(time_);
        } else if (moving) {
            activeClip = ClipId::Walk;
            blendRate = 11.0f;
            float spd01 = clampf((std::hypot(velX, velY) / std::max(dpiScale, 0.5f)) / 360.0f, 0.0f, 1.0f);
            target = clips::evalWalk(time_, spd01);
        } else if (brakeTimer_ > 0.0f) {
            activeClip = ClipId::BrakeSettle;
            blendRate = 14.0f;
            target = clips::evalBrakeSettle(1.0f - brakeTimer_ / brakeDuration_, brakeStrength_, time_);
        } else if (sleepStage_ == SleepStage::Drowsy) {
            activeClip = ClipId::Drowsy;
            blendRate = 6.5f;
            target = clips::evalDrowsy(clampf(stageTimer_ / 2.4f, 0.0f, 1.0f), time_);
        } else if (sleepStage_ == SleepStage::LyingDown) {
            activeClip = ClipId::LieDown;
            blendRate = 7.0f;
            target = clips::evalLieDown(clampf(stageTimer_ / 1.15f, 0.0f, 1.0f), time_);
        } else if (sleepStage_ == SleepStage::Sleeping) {
            activeClip = ClipId::Sleep;
            blendRate = 6.0f;
            target = clips::evalSleep(time_);
        } else {
            activeClip = ClipId::Idle;
            blendRate = 7.5f;
            target = clips::evalIdle(time_, blinkOpen);
        }

        target.yaw = facingYaw;
        float blend = 1.0f - std::exp(-dt * blendRate);
        currentPose = ShuPose::lerp(currentPose, target, blend);
        currentPose.expr = target.expr;
        // Fade Zzz quickly when awake so it never lingers over awake expressions!
        if (target.fxZzz < 0.01f && currentPose.fxZzz > 0.0f) {
            currentPose.fxZzz = std::max(0.0f, currentPose.fxZzz - dt * 5.0f);
        }
    }

private:
    enum class SleepStage { Awake, Drowsy, LyingDown, Sleeping };

    void wakeIfSleeping() {
        if (sleepStage_ == SleepStage::Sleeping || sleepStage_ == SleepStage::LyingDown) {
            wakeTimer_ = 0.68f;
            wakeDuration_ = 0.68f;
        }
        sleepStage_ = SleepStage::Awake;
        stageTimer_ = 0.0f;
    }

    float time_ = 0.0f;
    float lastCurX_ = 0.0f, lastCurY_ = 0.0f;
    float lastSignX_ = 0.0f;
    float shakeEnergy_ = 0.0f;
    float petEnergy_ = 0.0f;
    float idleTimer_ = 0.0f;
    float chaseTime_ = 0.0f;

    SleepStage sleepStage_ = SleepStage::Awake;
    float stageTimer_ = 0.0f;
    bool  wasMoving_ = false;
    float peakMoveSpeed_ = 0.0f;

    float blinkCooldown_ = 2.6f;
    float blinkTimer_ = 0.0f;

    float clickTimer_ = 0.0f, clickDuration_ = 0.50f;
    float scrollTimer_ = 0.0f, scrollDuration_ = 0.46f;
    float scrollDir_ = 1.0f;
    float shockTimer_ = 0.0f, shockDuration_ = 1.45f;
    float happyTimer_ = 0.0f;
    float wakeTimer_  = 0.0f, wakeDuration_  = 0.68f;
    float brakeTimer_ = 0.0f, brakeDuration_ = 0.38f;
    float brakeStrength_ = 0.6f;

    ClipId demoClip_ = ClipId::Idle;
    float demoTimer_ = 0.0f, demoDuration_ = 1.0f;
};

} // namespace shu
