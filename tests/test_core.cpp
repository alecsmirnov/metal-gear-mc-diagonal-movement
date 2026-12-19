// Host unit tests for the pure decision logic (no game, no Windows APIs).
// Build & run:  g++ -std=c++23 -I../src test_core.cpp -o test_core && test_core
#include "metal_gear_mc_diagonal_movement_core.h"

#include <cstdio>
#include <cstdlib>

using namespace mg1d;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

struct DiagCase {
    uint32_t bits;
    int angle;
    int32_t vx, vy;  // table values (cos/sin)
};

// Fixed values from the game's 22.5-degree tables for the four diagonal angles.
static const DiagCase kCases[] = {
    {0x5000u, 2, 46340, 46340},     // up + right
    {0x3000u, 6, -46341, 46340},    // up + left
    {0xA000u, 10, -46341, -46341},  // down + left
    {0xC000u, 14, 46340, -46341},   // down + right
};

static DecisionInput MakeInput(const DiagCase& c) {
    DecisionInput in;
    in.vx = c.vx;
    in.vy = c.vy;
    in.walkSpeed = 0x40000;  // 4.0 px/tick
    in.slideVx = c.vx > 0 ? 65536 : -65536;
    in.slideVy = c.vy > 0 ? 65536 : -65536;
    in.slideSpeed = in.walkSpeed;
    in.wallSlide = true;
    in.facingAxis = 0;
    return in;
}

static int HorizontalSlotFor(int32_t vx) { return vx > 0 ? 1 : 3; }
static int VerticalSlotFor(int32_t vy) { return vy > 0 ? 0 : 2; }

static void TestTables() {
    CHECK(kDirMask == 0xF000u);
    CHECK(sizeof(kDiagonals) / sizeof(kDiagonals[0]) == 4);
    CHECK(kDiagonals[0].bits == 0x5000u && kDiagonals[0].angle == 2);
    CHECK(kDiagonals[1].bits == 0x3000u && kDiagonals[1].angle == 6);
    CHECK(kDiagonals[2].bits == 0xA000u && kDiagonals[2].angle == 10);
    CHECK(kDiagonals[3].bits == 0xC000u && kDiagonals[3].angle == 14);
}

static void TestFixedPoint() {
    CHECK(MulFixed(65536, 262144) == 262144);          // 1.0 * 4.0 = 4.0
    CHECK(MulFixed(46340, 262144) == 185360);          // 0.7071 * 4.0 = 2.828 px
    CHECK(MulFixed(-46341, 262144) == -185364);
    CHECK(ProjectedSlideSpeed(0x40000) == 185360);
    CHECK(MulFixed(65536, 0) == 0);
}

static void TestDiagonalFree() {
    for (const auto& c : kCases) {
        for (int facing = 0; facing <= 1; ++facing) {
            DecisionInput in = MakeInput(c);
            in.hitDiag = false;
            in.facingAxis = facing;
            const Decision d = Decide(in);
            CHECK(d.kind == MoveKind::Diagonal);
            CHECK(d.dirX == c.vx && d.dirY == c.vy);
            CHECK(d.speed == in.walkSpeed);
            CHECK(d.animSlot == (facing == 1 ? VerticalSlotFor(c.vy) : HorizontalSlotFor(c.vx)));
        }
    }
}

static void TestBlockedNoWallSlideStops() {
    for (const auto& c : kCases) {
        for (int facing = 0; facing <= 1; ++facing) {
            DecisionInput in = MakeInput(c);
            in.hitDiag = true;
            in.hitXOnly = false;  // even if an axis were free, WallSlide=0 must stop
            in.hitYOnly = false;
            in.wallSlide = false;
            in.facingAxis = facing;
            const Decision d = Decide(in);
            CHECK(d.kind == MoveKind::Stop);
            CHECK(d.speed == 0);
            CHECK(d.dirX == c.vx && d.dirY == c.vy);
            CHECK(d.animSlot == (facing == 1 ? VerticalSlotFor(c.vy) : HorizontalSlotFor(c.vx)));
        }
    }
}

static void TestSlideSelection() {
    for (const auto& c : kCases) {
        // X blocked, Y free -> slide along Y (vertical anim)
        {
            DecisionInput in = MakeInput(c);
            in.hitDiag = true;
            in.hitXOnly = true;
            in.hitYOnly = false;
            const Decision d = Decide(in);
            CHECK(d.kind == MoveKind::YOnly);
            CHECK(d.dirX == 0 && d.dirY == in.slideVy);
            CHECK(d.speed == in.slideSpeed);
            CHECK(d.animSlot == VerticalSlotFor(c.vy));
        }
        // Y blocked, X free -> slide along X (horizontal anim)
        {
            DecisionInput in = MakeInput(c);
            in.hitDiag = true;
            in.hitXOnly = false;
            in.hitYOnly = true;
            const Decision d = Decide(in);
            CHECK(d.kind == MoveKind::XOnly);
            CHECK(d.dirX == in.slideVx && d.dirY == 0);
            CHECK(d.speed == in.slideSpeed);
            CHECK(d.animSlot == HorizontalSlotFor(c.vx));
        }
    }
}

static void TestCornerPrefersFacingAxis() {
    for (const auto& c : kCases) {
        // Diagonal blocked, both single-axis moves free -> preferred facing axis
        {
            DecisionInput in = MakeInput(c);
            in.hitDiag = true;
            in.hitXOnly = false;
            in.hitYOnly = false;
            in.facingAxis = 0;
            const Decision d = Decide(in);
            CHECK(d.kind == MoveKind::XOnly);
            CHECK(d.dirX == in.slideVx && d.dirY == 0);
            CHECK(d.animSlot == HorizontalSlotFor(c.vx));
        }
        {
            DecisionInput in = MakeInput(c);
            in.hitDiag = true;
            in.hitXOnly = false;
            in.hitYOnly = false;
            in.facingAxis = 1;
            const Decision d = Decide(in);
            CHECK(d.kind == MoveKind::YOnly);
            CHECK(d.dirX == 0 && d.dirY == in.slideVy);
            CHECK(d.animSlot == VerticalSlotFor(c.vy));
        }
    }
}

static void TestBothAxesBlockedFallsBack() {
    for (const auto& c : kCases) {
        DecisionInput in = MakeInput(c);
        in.hitDiag = true;
        in.hitXOnly = true;
        in.hitYOnly = true;
        const Decision d = Decide(in);
        CHECK(d.kind == MoveKind::Fallback);
        CHECK(d.speed == 0 && d.dirX == 0 && d.dirY == 0);
    }
}

static void TestProjectedSlideSpeed() {
    for (const auto& c : kCases) {
        DecisionInput in = MakeInput(c);
        in.hitDiag = true;
        in.hitXOnly = true;
        in.hitYOnly = false;
        in.slideSpeed = ProjectedSlideSpeed(in.walkSpeed);  // SlideSpeed=Projected
        const Decision d = Decide(in);
        CHECK(d.kind == MoveKind::YOnly);
        CHECK(d.speed == 185360);            // 2.828 px/tick in 16.16
        CHECK(d.dirY == (c.vy > 0 ? 65536 : -65536));
    }
}

static void TestAnimationSlots() {
    CHECK(HorizontalSlot(1) == 1 && HorizontalSlot(-1) == 3);
    CHECK(VerticalSlot(1) == 0 && VerticalSlot(-1) == 2);
    for (const auto& c : kCases) {
        CHECK(HorizontalSlotFor(c.vx) == HorizontalSlot(c.vx));
        CHECK(VerticalSlotFor(c.vy) == VerticalSlot(c.vy));
    }
}

int main() {
    TestTables();
    TestFixedPoint();
    TestDiagonalFree();
    TestBlockedNoWallSlideStops();
    TestSlideSelection();
    TestCornerPrefersFacingAxis();
    TestBothAxesBlockedFallsBack();
    TestProjectedSlideSpeed();
    TestAnimationSlots();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
