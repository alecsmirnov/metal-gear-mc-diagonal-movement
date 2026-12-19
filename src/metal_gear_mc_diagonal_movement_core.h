// metal_gear_mc_diagonal_movement_core.h — pure, platform-independent decision logic for the metal-gear-mc-diagonal-movement mod.
// Kept free of Windows/hook code so it can be unit-tested on the host (tests/test_core.cpp).
#pragma once

#include <cstdint>

namespace mg1d {

enum class MoveKind : int {
    Fallback = 0,  // let vanilla handle the tick
    Diagonal = 1,  // diagonal vector, walkSpeed
    XOnly = 2,     // slide along X
    YOnly = 3,     // slide along Y
    Stop = 4,      // blocked diagonal with wall sliding disabled: stand still this tick
};

enum class Facing : int {
    Horizontal = 0,
    Vertical = 1,
    LastAxis = 2,
};

// The four diagonal direction codes (WASD/engine direction bits) and the 22.5-degree table index.
struct DiagonalDef {
    uint32_t bits;
    int angle;
};

inline constexpr DiagonalDef kDiagonals[] = {
    {0x5000u, 2},   // up + right
    {0x3000u, 6},   // up + left
    {0xA000u, 10},  // down + left
    {0xC000u, 14},  // down + right
};

inline constexpr uint32_t kDirMask = 0xF000u;

// Animation table indices inside the per-state 4-entry table: 0=up, 1=right, 2=down, 3=left.
inline int HorizontalSlot(int32_t vx) { return vx > 0 ? 1 : 3; }
inline int VerticalSlot(int32_t vy) { return vy > 0 ? 0 : 2; }

inline int32_t MulFixed(int32_t a, int32_t b) {
    return static_cast<int32_t>((static_cast<int64_t>(a) * static_cast<int64_t>(b)) >> 16);
}

// Projected (0.7071) slide speed for the SlideSpeed=Projected option: walkSpeed * cos(45°).
inline int32_t ProjectedSlideSpeed(int32_t walkSpeed) { return MulFixed(walkSpeed, 46340); }

struct DecisionInput {
    int32_t vx = 0, vy = 0;          // diagonal direction (cos/sin table values, 16.16)
    int32_t walkSpeed = 0;           // 16.16 (4.0 px/tick = 0x40000)
    int32_t slideVx = 0, slideVy = 0; // unit axis direction used for slides (+-65536 on one axis)
    int32_t slideSpeed = 0;          // 16.16 speed used for slides
    bool hitDiag = false;            // cell probe for the full diagonal step
    bool hitXOnly = false;           // cell probe for the full slide step along X
    bool hitYOnly = false;           // cell probe for the full slide step along Y
    bool wallSlide = true;           // WallSlide option
    int facingAxis = 0;              // resolved facing preference: 0 = horizontal, 1 = vertical
};

struct Decision {
    MoveKind kind = MoveKind::Fallback;
    int32_t dirX = 0, dirY = 0;
    int32_t speed = 0;
    int animSlot = 0;  // 0=up, 1=right, 2=down, 3=left
};

inline Decision Decide(const DecisionInput& in) {
    Decision d;
    const int diagSlot = in.facingAxis == 1 ? VerticalSlot(in.vy) : HorizontalSlot(in.vx);

    if (!in.hitDiag) {
        d.kind = MoveKind::Diagonal;
        d.dirX = in.vx;
        d.dirY = in.vy;
        d.speed = in.walkSpeed;
        d.animSlot = diagSlot;
        return d;
    }

    if (!in.wallSlide) {
        // Blocked diagonal + sliding disabled: stop instead of letting vanilla pick one direction.
        d.kind = MoveKind::Stop;
        d.dirX = in.vx;
        d.dirY = in.vy;
        d.speed = 0;
        d.animSlot = diagSlot;
        return d;
    }

    if (!in.hitXOnly && in.hitYOnly) {
        d.kind = MoveKind::XOnly;
        d.dirX = in.slideVx;
        d.dirY = 0;
        d.speed = in.slideSpeed;
        d.animSlot = HorizontalSlot(in.vx);
        return d;
    }
    if (in.hitXOnly && !in.hitYOnly) {
        d.kind = MoveKind::YOnly;
        d.dirX = 0;
        d.dirY = in.slideVy;
        d.speed = in.slideSpeed;
        d.animSlot = VerticalSlot(in.vy);
        return d;
    }
    if (!in.hitXOnly && !in.hitYOnly) {
        // Diagonal blocked (corner) but both single-axis moves are free: prefer the facing axis.
        if (in.facingAxis == 1) {
            d.kind = MoveKind::YOnly;
            d.dirX = 0;
            d.dirY = in.slideVy;
            d.speed = in.slideSpeed;
            d.animSlot = VerticalSlot(in.vy);
        } else {
            d.kind = MoveKind::XOnly;
            d.dirX = in.slideVx;
            d.dirY = 0;
            d.speed = in.slideSpeed;
            d.animSlot = HorizontalSlot(in.vx);
        }
        return d;
    }

    d.kind = MoveKind::Fallback;  // both single-axis moves blocked too
    return d;
}

}  // namespace mg1d
