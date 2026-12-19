// metal-gear-mc-diagonal-movement — diagonal movement for Metal Gear (MSX) in Metal Gear Solid Master Collection.
// Targets mg1.dll 2.0.2 (Steam, timestamp 0x68EC6F56). Loaded as an ASI plugin by Ultimate ASI Loader.
//
// How it works:
//   mg1.dll+0x8B6B is the walk-direction decision inside the player tick (function at 0x8330).
//   Vanilla code checks the held direction bits one by one and calls:
//     setAnim(player, anim)         (0x7660)
//     setDir(player, cos, sin)      (0x76B0) using the 16-direction cos/sin tables
//     player->speed = player->walkSpeed
//   then jumps to the integrate label 0x8D34 (0x77A0: x += dirX*speed; y -= dirY*speed).
//   The engine already has 22.5-degree cos/sin tables, so diagonals only need angle indices
//   2/6/10/14 (45 degrees, normalised speed) plus cell-map probes (0x61E0) for both axes.
//   Object-list collisions (0x3440, mode 2) are handled by the game itself after the move,
//   with a two-axis pushback safety net at 0x8D9B if a diagonal or slide still overlaps.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "safetyhook.hpp"
#include "metal_gear_mc_diagonal_movement_core.h"

namespace {

#ifndef MOD_VERSION
#define MOD_VERSION "0.5.0"
#endif
constexpr const char* kModVersion = MOD_VERSION;

// ---------------------------------------------------------------- config

struct Config {
    std::atomic<bool> enabled{true};
    std::atomic<int> facing{static_cast<int>(mg1d::Facing::Horizontal)};
    std::atomic<bool> wallSlide{true};
    std::atomic<bool> slideFullSpeed{true};
    std::atomic<bool> log{false};
    std::atomic<uint32_t> toggleKey{VK_F7};
    std::atomic<uint32_t> reloadKey{VK_F8};
} g_cfg;

std::atomic<bool> g_runtimeEnabled{true};  // flipped by the ToggleKey hotkey

// ---------------------------------------------------------------- game layout (mg1.dll 2.0.2)

struct Player {
    uint8_t pad00[0x10];
    int32_t x;          // 0x10 fixed 16.16
    int32_t y;          // 0x14 fixed 16.16
    int32_t dirX;       // 0x18 fixed 16.16
    int32_t dirY;       // 0x1C fixed 16.16
    int32_t speed;      // 0x20 fixed 16.16
    int32_t walkSpeed;  // 0x24 fixed 16.16
    int32_t sizeIdx;    // 0x28
    int32_t state;      // 0x2C
};
static_assert(offsetof(Player, x) == 0x10, "player layout");
static_assert(offsetof(Player, walkSpeed) == 0x24, "player layout");

using ComputeBoxFn = void(__fastcall*)(void* player, int32_t* box);
using CollideFn = uint32_t(__fastcall*)(int32_t* box, int32_t dx, int32_t dy, int32_t* out, uint32_t mode);
// 0x61E0: cell-map collision probe along one axis (0=up, 1=right, 2=down, 3=left).
// Pure query: returns non-zero when the cells ahead of the box are solid (mask bits in the cell byte).
using CellCollideFn = int32_t(__fastcall*)(int32_t axis, int32_t* box, int32_t* out, int32_t param4, uint32_t mask);
using SetDirFn = void(__fastcall*)(void* player, int32_t dx, int32_t dy);
using SetAnimFn = void(__fastcall*)(void* player, uint32_t anim);

struct Game {
    uintptr_t base = 0;
    size_t imageSize = 0;

    uint8_t* walkDecision = nullptr;   // 0x8B6B  (entry of our direction override)
    uint8_t* collisionSite = nullptr;  // 0x8D9B  (call site of vanilla collision push-back)
    uint8_t* afterCollision = nullptr; // 0x8DA8  (join label after collision handling)
    uint8_t* integrateLabel = nullptr; // 0x8D34  (label: 0x77A0 position integration)

    ComputeBoxFn computeBox = nullptr; // 0x7940
    CollideFn collide = nullptr;       // 0x3440 (object list; resolved as a build fingerprint, not called by the mod:
                                       //         the game's own mode-2 call after the move handles list collisions)
    CellCollideFn cellCollide = nullptr; // 0x61E0 (room cell-map wall collision)
    SetDirFn setDir = nullptr;         // 0x76B0
    SetAnimFn setAnim = nullptr;       // 0x7660

    int32_t* d88 = nullptr;            // 0x33D88 (walk guard flag)
    int32_t* d8c = nullptr;            // 0x33D8C (walk guard flag)
    int32_t* telescope = nullptr;      // 0x33D50 (GM_TelescopeMode)
    int32_t* sinTbl = nullptr;         // 0x29F30 sin[k*22.5 deg] fixed 16.16
    int32_t* cosTbl = nullptr;         // 0x29F40 cos[k*22.5 deg] fixed 16.16
} g;

// Offsets inside this exact mg1.dll build, relative to the walk decision site (0x8B6B).
constexpr ptrdiff_t kIntegrateLabelDelta = 0x8D34 - 0x8B6B;
constexpr ptrdiff_t kAfterCollisionDelta = 0x8DA8 - 0x8B6B;

// ---------------------------------------------------------------- signatures (mg1.dll 2.0.2)

constexpr const char* kSigWalkSite =
    "0F BA E1 0C 0F 83 ?? ?? ?? ?? 41 83 7C 24 3C 00 75 ?? 83 3D ?? ?? ?? ?? 00 75 ?? "
    "8B 13 48 8B CE E8 ?? ?? ?? ?? B9 04 00 00 00 E8 ?? ?? ?? ?? B9 04 00 00 00 E9 ?? ?? ?? ??";
constexpr const char* kSigCollisionSite =
    "48 8D 54 24 50 48 8B CE E8 ?? ?? ?? ?? 48 8B CE E8 ?? ?? ?? ?? 83 3D ?? ?? ?? ?? 00 74";
constexpr const char* kSigSetDir = "89 51 18 44 89 41 1C C3";
constexpr const char* kSigSetAnim =
    "40 53 48 83 EC 20 48 63 49 30 48 8D 05 ?? ?? ?? ?? 8B DA 48 8B 0C C8 "
    "E8 18 9C FF FF 48 8B C8 8B D3 48 83 C4 20 5B E9";
constexpr const char* kSigComputeBox =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B D9 48 8B FA 8B 49 10 E8 ?? ?? ?? ?? "
    "4C 63 43 28 48 8D 35";
constexpr const char* kSigCollide =
    "40 53 55 56 57 41 54 41 56 41 57 48 83 EC 50 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 44 24 40 "
    "8B FA 48 8B D9 48 8B 0D ?? ?? ?? ?? 33 D2 4D 8B E1";
constexpr const char* kSigCellCollide =
    "4C 89 44 24 18 55 57 41 54 41 55 41 56 41 57 48 83 EC 38 44 8B 6A 04 45 33 F6 44 8B 3A "
    "44 8B D1 8B 4A 0C";
constexpr const char* kSigTelescope = "8B 05 ?? ?? ?? ?? 83 F8 01";

// Hard-coded RVAs (validated by all signatures above matching the loaded image).
constexpr uintptr_t kRvaSinTbl = 0x29F30;
constexpr uintptr_t kRvaCosTbl = 0x29F40;

// ---------------------------------------------------------------- logging

FILE* g_logFile = nullptr;
SRWLOCK g_logLock = SRWLOCK_INIT;
char g_exeDir[MAX_PATH] = {};
char g_exeName[MAX_PATH] = {};
HMODULE g_selfModule = nullptr;

void Log(const char* fmt, ...) {
    if (!g_cfg.log.load(std::memory_order_relaxed)) return;
    AcquireSRWLockExclusive(&g_logLock);
    if (g_logFile) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        std::fprintf(g_logFile, "[%02u:%02u:%02u.%03u] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        va_list ap;
        va_start(ap, fmt);
        std::vfprintf(g_logFile, fmt, ap);
        va_end(ap);
        std::fputc('\n', g_logFile);
        std::fflush(g_logFile);
    }
    ReleaseSRWLockExclusive(&g_logLock);
}

void OpenLog() {
    AcquireSRWLockExclusive(&g_logLock);
    if (!g_logFile && g_cfg.log.load(std::memory_order_relaxed)) {
        char path[MAX_PATH];
        std::snprintf(path, sizeof(path), "%s\\metal-gear-mc-diagonal-movement.log", g_exeDir);
        // Keep the previous run's log for crash investigation before opening a fresh one.
        char prev[MAX_PATH + 8];
        std::snprintf(prev, sizeof(prev), "%s.prev", path);
        MoveFileExA(path, prev, MOVEFILE_REPLACE_EXISTING);
        g_logFile = std::fopen(path, "w");
    }
    ReleaseSRWLockExclusive(&g_logLock);
}

// ---------------------------------------------------------------- config file

std::string Trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool ParseBool(const std::string& value, bool def, bool* ok = nullptr) {
    const std::string v = Lower(Trim(value));
    if (ok) *ok = true;
    if (v == "1" || v == "true" || v == "yes" || v == "on") return true;
    if (v == "0" || v == "false" || v == "no" || v == "off") return false;
    if (ok) *ok = false;
    return def;
}

// Accepts: F1..F24, single letter/digit, a few named keys, or None/Off/0 to disable.
uint32_t ParseKey(const std::string& value, bool* ok = nullptr) {
    const std::string v = Lower(Trim(value));
    if (ok) *ok = true;
    if (v == "none" || v == "off" || v == "0" || v == "disabled") return 0;
    if (v.size() >= 2 && v[0] == 'f') {
        char* end = nullptr;
        const long n = std::strtol(v.c_str() + 1, &end, 10);
        if (end && *end == '\0' && n >= 1 && n <= 24) return static_cast<uint32_t>(VK_F1 + (n - 1));
        if (ok) *ok = false;
        return 0;
    }
    if (v.size() == 1) {
        const unsigned char c = static_cast<unsigned char>(v[0]);
        if (c >= 'a' && c <= 'z') return static_cast<uint32_t>(c - 'a' + 'A');
        if (c >= '0' && c <= '9') return static_cast<uint32_t>(c);
        if (ok) *ok = false;
        return 0;
    }
    static const struct { const char* name; uint32_t vk; } kNames[] = {
        {"space", VK_SPACE}, {"tab", VK_TAB}, {"enter", VK_RETURN}, {"return", VK_RETURN},
        {"esc", VK_ESCAPE}, {"escape", VK_ESCAPE}, {"backspace", VK_BACK}, {"insert", VK_INSERT},
        {"delete", VK_DELETE}, {"home", VK_HOME}, {"end", VK_END}, {"pageup", VK_PRIOR},
        {"pagedown", VK_NEXT}, {"left", VK_LEFT}, {"up", VK_UP}, {"right", VK_RIGHT},
        {"down", VK_DOWN}, {"pause", VK_PAUSE},
    };
    for (const auto& n : kNames) {
        if (v == n.name) return n.vk;
    }
    if (ok) *ok = false;
    return 0;
}

void AddConfigWarning(std::vector<std::string>& warnings, int line, const char* fmt, ...) {
    char detail[384];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(detail, sizeof(detail), fmt, ap);
    va_end(ap);
    char full[512];
    std::snprintf(full, sizeof(full), "warning: line %d: %s", line, detail);
    warnings.push_back(full);
}

const char* FacingName(int f) {
    switch (f) {
        case static_cast<int>(mg1d::Facing::Vertical): return "Vertical";
        case static_cast<int>(mg1d::Facing::LastAxis): return "LastAxis";
        default: return "Horizontal";
    }
}

std::vector<std::string> LoadConfig() {
    struct Parsed {
        bool enabled = true;
        int facing = static_cast<int>(mg1d::Facing::Horizontal);
        bool wallSlide = true;
        bool slideFullSpeed = true;
        bool log = false;
        uint32_t toggleKey = VK_F7;
        uint32_t reloadKey = VK_F8;
    } c;
    std::vector<std::string> warnings;

    char path[MAX_PATH];
    std::snprintf(path, sizeof(path), "%s\\metal-gear-mc-diagonal-movement.ini", g_exeDir);
    FILE* f = std::fopen(path, "r");
    if (f) {
        char line[512];
        int lineNo = 0;
        while (std::fgets(line, sizeof(line), f)) {
            ++lineNo;
            std::string s = Trim(line);
            if (s.empty() || s[0] == ';' || s[0] == '#' || s[0] == '[') continue;
            const size_t eq = s.find('=');
            if (eq == std::string::npos) {
                AddConfigWarning(warnings, lineNo, "expected Key=Value (ignored)");
                continue;
            }
            const std::string k = Trim(s.substr(0, eq));
            if (k.empty()) {
                AddConfigWarning(warnings, lineNo, "empty key name (ignored)");
                continue;
            }
            std::string v = Trim(s.substr(eq + 1));
            const size_t cut = v.find_first_of(";#");
            if (cut != std::string::npos) v = Trim(v.substr(0, cut));
            const std::string lv = Lower(v);

            if (_stricmp(k.c_str(), "Enabled") == 0) {
                bool ok = false;
                const bool val = ParseBool(v, c.enabled, &ok);
                if (ok) c.enabled = val;
                else AddConfigWarning(warnings, lineNo, "invalid value '%s' for 'Enabled' (ignored)", v.c_str());
            }
            else if (_stricmp(k.c_str(), "Facing") == 0) {
                if (lv == "vertical") c.facing = static_cast<int>(mg1d::Facing::Vertical);
                else if (lv == "lastaxis" || lv == "last-axis" || lv == "last") c.facing = static_cast<int>(mg1d::Facing::LastAxis);
                else if (lv == "horizontal") c.facing = static_cast<int>(mg1d::Facing::Horizontal);
                else AddConfigWarning(warnings, lineNo, "invalid value '%s' for 'Facing' (ignored)", v.c_str());
            }
            else if (_stricmp(k.c_str(), "WallSlide") == 0) {
                bool ok = false;
                const bool val = ParseBool(v, c.wallSlide, &ok);
                if (ok) c.wallSlide = val;
                else AddConfigWarning(warnings, lineNo, "invalid value '%s' for 'WallSlide' (ignored)", v.c_str());
            }
            else if (_stricmp(k.c_str(), "SlideSpeed") == 0) {
                if (lv == "projected") c.slideFullSpeed = false;
                else if (lv == "full") c.slideFullSpeed = true;
                else AddConfigWarning(warnings, lineNo, "invalid value '%s' for 'SlideSpeed' (ignored)", v.c_str());
            }
            else if (_stricmp(k.c_str(), "ToggleKey") == 0) {
                bool ok = false;
                const uint32_t vk = ParseKey(v, &ok);
                if (ok) c.toggleKey = vk;
                else AddConfigWarning(warnings, lineNo, "invalid key '%s' for 'ToggleKey' (ignored)", v.c_str());
            }
            else if (_stricmp(k.c_str(), "ReloadKey") == 0) {
                bool ok = false;
                const uint32_t vk = ParseKey(v, &ok);
                if (ok) c.reloadKey = vk;
                else AddConfigWarning(warnings, lineNo, "invalid key '%s' for 'ReloadKey' (ignored)", v.c_str());
            }
            else if (_stricmp(k.c_str(), "Log") == 0) {
                bool ok = false;
                const bool val = ParseBool(v, c.log, &ok);
                if (ok) c.log = val;
                else AddConfigWarning(warnings, lineNo, "invalid value '%s' for 'Log' (ignored)", v.c_str());
            }
            else {
                AddConfigWarning(warnings, lineNo, "unknown key '%s' (ignored)", k.c_str());
            }
        }
        std::fclose(f);
    }
    if (c.toggleKey != 0 && c.toggleKey == c.reloadKey) {
        char msg[128];
        std::snprintf(msg, sizeof(msg), "warning: ToggleKey and ReloadKey are both 0x%X (same key)", c.toggleKey);
        warnings.emplace_back(msg);
    }

    g_cfg.enabled.store(c.enabled);
    g_cfg.facing.store(c.facing);
    g_cfg.wallSlide.store(c.wallSlide);
    g_cfg.slideFullSpeed.store(c.slideFullSpeed);
    g_cfg.log.store(c.log);
    g_cfg.toggleKey.store(c.toggleKey);
    g_cfg.reloadKey.store(c.reloadKey);
    return warnings;
}

void LogConfig(const char* prefix) {
    Log("%s: enabled=%d (runtime=%d) facing=%s wallSlide=%d slideSpeed=%s toggleKey=0x%X reloadKey=0x%X",
        prefix, g_cfg.enabled.load() ? 1 : 0, g_runtimeEnabled.load() ? 1 : 0,
        FacingName(g_cfg.facing.load()), g_cfg.wallSlide.load() ? 1 : 0,
        g_cfg.slideFullSpeed.load() ? "Full" : "Projected",
        g_cfg.toggleKey.load(), g_cfg.reloadKey.load());
}

void LogConfigWarnings(const char* prefix, const std::vector<std::string>& warnings) {
    for (const auto& w : warnings) Log("%s: %s", prefix, w.c_str());
}

// ---------------------------------------------------------------- pattern scanning

struct PatByte { uint8_t value; bool wild; };

std::vector<PatByte> ParseSignature(const char* sig) {
    std::vector<PatByte> out;
    const char* p = sig;
    while (*p) {
        while (*p == ' ') ++p;
        if (!*p) break;
        if (p[0] == '?' && p[1] == '?') {
            out.push_back({0, true});
            p += 2;
        } else {
            auto hex = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            int hi = hex(p[0]), lo = hex(p[1]);
            if (hi < 0 || lo < 0) break;
            out.push_back({static_cast<uint8_t>((hi << 4) | lo), false});
            p += 2;
        }
    }
    return out;
}

// Returns up to `maxHits` addresses of matches inside [start, start+size).
std::vector<uint8_t*> FindPattern(uint8_t* start, size_t size, const char* sig, size_t maxHits = 2) {
    std::vector<uint8_t*> hits;
    const auto pat = ParseSignature(sig);
    if (pat.empty() || size < pat.size()) return hits;
    const size_t n = pat.size();
    const size_t last = size - n;
    for (size_t i = 0; i <= last && hits.size() < maxHits; ++i) {
        if (!pat[0].wild && start[i] != pat[0].value) continue;
        size_t j = 1;
        for (; j < n; ++j) {
            if (!pat[j].wild && start[i + j] != pat[j].value) break;
        }
        if (j == n) hits.push_back(start + i);
    }
    return hits;
}

int32_t ReadI32(const uint8_t* p) {
    int32_t v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

// ---------------------------------------------------------------- hooks state

SafetyHookMid g_hookWalk;
SafetyHookMid g_hookCollision;
SafetyHookMid g_hookAfterCollision;

thread_local bool t_diagTick = false;

// proper counters
std::atomic<uint32_t> g_statMoves{0};
std::atomic<uint32_t> g_statDiagonal{0};
std::atomic<uint32_t> g_statSlide{0};
std::atomic<uint32_t> g_statSafety{0};
std::atomic<uint32_t> g_statSkippedGuards{0};
std::atomic<uint32_t> g_statSkippedOther{0};
std::atomic<uint32_t> g_statFallbackStuck{0};
std::atomic<uint32_t> g_statDirMaskLogs{0};
std::atomic<uint32_t> g_statSkipEvents{0};

constexpr uint32_t kMaxMoveLogs = 200;
constexpr uint32_t kMaxSafetyLogs = 120;
constexpr uint32_t kMaxSkipLogs = 120;
constexpr uint32_t kMaxDirMaskLogs = 400;

enum SkipKind : int {
    kSkipNone = 0,
    kSkipGuardD8c, kSkipGuardD88, kSkipGuardTelescope, kSkipGuardR12,
    kSkipBothBlocked, kSkipWallSlideOff, kSkipInvalidPlayer, kSkipZeroSpeed, kSkipInvalidBox,
};

void LogStats(const char* prefix) {
    Log("%s: moves=%u diag=%u slide=%u safety=%u stuck=%u guardSkips=%u otherSkips=%u",
        prefix, g_statMoves.load(), g_statDiagonal.load(), g_statSlide.load(), g_statSafety.load(),
        g_statFallbackStuck.load(), g_statSkippedGuards.load(), g_statSkippedOther.load());
}

// ---------------------------------------------------------------- hook: walk direction decision (0x8B6B)

// LastAxis facing preference: the axis of the last real displacement wins. Diagonal moves change both
// axes equally and therefore keep the previous preference; cardinal moves and single-axis slides update it.
thread_local int32_t t_prevX = 0, t_prevY = 0;
thread_local bool t_hasPrevPos = false;
thread_local int t_lastAxis = 0;  // 0 = horizontal, 1 = vertical

void UpdateLastAxisFromMovement(const Player* p) {
    if (!p) return;
    if (t_hasPrevPos) {
        const int64_t dx = static_cast<int64_t>(p->x) - t_prevX;
        const int64_t dy = static_cast<int64_t>(p->y) - t_prevY;
        const int64_t ax = dx < 0 ? -dx : dx;
        const int64_t ay = dy < 0 ? -dy : dy;
        if (ax > ay) t_lastAxis = 0;
        else if (ay > ax) t_lastAxis = 1;
    }
    t_prevX = p->x;
    t_prevY = p->y;
    t_hasPrevPos = true;
}

int ResolveFacingAxis() {
    const int f = g_cfg.facing.load(std::memory_order_relaxed);
    if (f == static_cast<int>(mg1d::Facing::Horizontal)) return 0;
    if (f == static_cast<int>(mg1d::Facing::Vertical)) return 1;
    return t_lastAxis;
}

// Event-based skip logging: identical consecutive reasons are counted but logged once; a new
// direction mask or a successful move resets the dedup so the next episode is logged again.
thread_local int t_lastSkipKind = kSkipNone;

// Event-based move logging state.
thread_local int t_lastLoggedMode = -1;
thread_local uint32_t t_lastLoggedBits = 0xFFFFFFFFu;
thread_local int t_lastLoggedAnim = -1;
thread_local int32_t t_lastLoggedSpeed = -1;

bool ShouldLogSkip(int kind, uint32_t* outSeq) {
    if (kind == t_lastSkipKind) return false;
    t_lastSkipKind = kind;
    const uint32_t n = ++g_statSkipEvents;
    *outSeq = n;
    if (n == kMaxSkipLogs + 1) Log("diag skip log limit reached; further skip messages are not logged");
    return n <= kMaxSkipLogs;
}

void OnWalkDecision(SafetyHookContext& ctx) {
    t_diagTick = false;

    auto* player = reinterpret_cast<Player*>(ctx.rsi);
    UpdateLastAxisFromMovement(player);

    const bool enabled = g_cfg.enabled.load(std::memory_order_relaxed) &&
                         g_runtimeEnabled.load(std::memory_order_relaxed);
    if (!enabled) return;

    // Periodic stats summary (every 60 s of walk decisions).
    {
        static thread_local uint64_t t_lastStats = 0;
        const uint64_t now = GetTickCount64();
        if (t_lastStats == 0) t_lastStats = now;
        else if (now - t_lastStats >= 60000) {
            t_lastStats = now;
            LogStats("stats");
        }
    }

    const uint32_t held = static_cast<uint32_t>(ctx.rcx);
    const uint32_t dirBits = held & mg1d::kDirMask;

    // Diagnostic: record every change of the direction mask (useful for gamepad input, where the
    // engine may add/remove bits at odd angles or thresholds).
    static thread_local uint32_t t_lastDirBits = 0xFFFFFFFFu;
    if (dirBits != t_lastDirBits) {
        t_lastDirBits = dirBits;
        t_lastSkipKind = kSkipNone;
        t_lastLoggedMode = -1;
        t_lastLoggedBits = 0xFFFFFFFFu;
        t_lastLoggedAnim = -1;
        t_lastLoggedSpeed = -1;
        const uint32_t n = ++g_statDirMaskLogs;
        if (n <= kMaxDirMaskLogs) Log("dir-mask: 0x%X (held=0x%X)", dirBits, held);
        else if (n == kMaxDirMaskLogs + 1) Log("dir-mask log limit reached; further changes are not logged");
    }

    const mg1d::DiagonalDef* diag = nullptr;
    for (const auto& d : mg1d::kDiagonals) {
        if (d.bits == dirBits) { diag = &d; break; }
    }
    if (!diag) return;

    // Same guards the vanilla "normal walk" branches use; in any other state fall back to vanilla.
    auto guardSkip = [&](int kind, const char* why) {
        ++g_statSkippedGuards;
        uint32_t seq = 0;
        if (ShouldLogSkip(kind, &seq)) {
            Log("diag skipped: bits=0x%X reason=%s (d88=%d d8c=%d telescope=%d)",
                dirBits, why, *g.d88, *g.d8c, *g.telescope);
        }
    };
    if (*g.d8c != 0) { guardSkip(kSkipGuardD8c, "d8c"); return; }
    if (*g.d88 != 0) { guardSkip(kSkipGuardD88, "d88"); return; }
    if (*g.telescope != 0) { guardSkip(kSkipGuardTelescope, "telescope"); return; }
    auto* r12 = reinterpret_cast<uint8_t*>(ctx.r12);
    if (!r12 || ReadI32(r12 + 0x3c) != 0) { guardSkip(kSkipGuardR12, "r12+0x3c"); return; }

    auto otherSkip = [&](int kind, const char* why) {
        ++g_statSkippedOther;
        uint32_t seq = 0;
        if (ShouldLogSkip(kind, &seq)) Log("diag skipped: bits=0x%X reason=%s", dirBits, why);
    };

    auto* animTable = reinterpret_cast<int32_t*>(ctx.rbx);
    if (!player || !animTable) { otherSkip(kSkipInvalidPlayer, "invalid-player"); return; }

    const int32_t walkSpeed = player->walkSpeed;
    if (walkSpeed <= 0) { otherSkip(kSkipZeroSpeed, "zero-walk-speed"); return; }

    const int32_t vx = g.cosTbl[diag->angle];
    const int32_t vy = g.sinTbl[diag->angle];

    // ---- collision probes ----
    // Two independent systems can block the player in this port:
    //   1) 0x61E0: room cell map (8 px cells) in the movement axis direction
    //      (called by 0x6730/0x81A0 after the move; mask 1 = solid cells).
    //      Vanilla only asks about ONE dominant axis, which is why a raw diagonal vector would
    //      slip through walls - so we probe both axes ourselves and veto blocked moves here.
    //   2) 0x3440: axis-aligned boxes of room objects/doors (object list). Not pre-vetoed here:
    //      the game's mode-2 call after integration processes door/trigger side effects and
    //      ignores already-active records; any remaining overlap for a diagonal/slide tick is
    //      resolved per axis by the OnCollision safety net at 0x8D9B.
    int32_t box[4] = {};
    g.computeBox(player, box);
    if (box[2] <= 0 || box[3] <= 0) { otherSkip(kSkipInvalidBox, "invalid-box"); return; }

    // Axis codes used by 0x61E0: 0 = up, 1 = right, 2 = down, 3 = left.
    const int32_t axisX = vx > 0 ? 1 : 3;
    const int32_t axisY = vy > 0 ? 0 : 2;

    // Slide vector is the full unit axis (+-1.0). SlideSpeed=Full uses walkSpeed (4 px/tick);
    // SlideSpeed=Projected uses walkSpeed*cos(45°) (2.83 px/tick), i.e. the diagonal's projection.
    const bool slideFull = g_cfg.slideFullSpeed.load(std::memory_order_relaxed);
    const int32_t slideSpeed = slideFull ? walkSpeed : mg1d::ProjectedSlideSpeed(walkSpeed);
    const int32_t unitX = vx > 0 ? 65536 : -65536;
    const int32_t unitY = vy > 0 ? 65536 : -65536;
    const int32_t slideStepX = vx > 0 ? slideSpeed : -slideSpeed;
    const int32_t slideStepY = vy > 0 ? slideSpeed : -slideSpeed;

    const int32_t diagFutureX = player->x + mg1d::MulFixed(vx, walkSpeed);
    const int32_t diagFutureY = player->y - mg1d::MulFixed(vy, walkSpeed);  // 0x77A0 subtracts dirY*speed
    const int32_t boxX = (diagFutureX >> 16) - (box[2] >> 1);
    const int32_t boxY = (diagFutureY >> 16) - (box[3] >> 1);

    int32_t trial[4];
    int32_t cellOut[2];
    auto BlockedCells = [&](int32_t x, int32_t y, bool moveX, bool moveY) -> bool {
        trial[0] = x; trial[1] = y; trial[2] = box[2]; trial[3] = box[3];
        if (moveX && g.cellCollide(axisX, trial, cellOut, 0, 1) != 0) return true;
        if (moveY && g.cellCollide(axisY, trial, cellOut, 0, 1) != 0) return true;
        return false;
    };

    const bool hitDiag = BlockedCells(boxX, boxY, true, true);
    bool hitXOnly = false, hitYOnly = false;
    if (hitDiag && g_cfg.wallSlide.load(std::memory_order_relaxed)) {
        const int32_t slideBoxX = ((player->x + slideStepX) >> 16) - (box[2] >> 1);
        const int32_t slideBoxY = ((player->y - slideStepY) >> 16) - (box[3] >> 1);
        hitXOnly = BlockedCells(slideBoxX, box[1], true, false);
        hitYOnly = BlockedCells(box[0], slideBoxY, false, true);
    }

    mg1d::DecisionInput in;
    in.vx = vx;
    in.vy = vy;
    in.walkSpeed = walkSpeed;
    in.slideVx = unitX;
    in.slideVy = unitY;
    in.slideSpeed = slideSpeed;
    in.hitDiag = hitDiag;
    in.hitXOnly = hitXOnly;
    in.hitYOnly = hitYOnly;
    in.wallSlide = g_cfg.wallSlide.load(std::memory_order_relaxed);
    in.facingAxis = ResolveFacingAxis();
    const mg1d::Decision dec = mg1d::Decide(in);

    if (dec.kind == mg1d::MoveKind::Fallback) {
        ++g_statFallbackStuck;
        uint32_t seq = 0;
        if (ShouldLogSkip(kSkipBothBlocked, &seq)) {
            Log("diag skipped: bits=0x%X reason=both-axes-blocked", dirBits);
        }
        return;  // let vanilla handle the tick
    }

    if (dec.kind == mg1d::MoveKind::Stop) {
        // Wall sliding is disabled and the diagonal is blocked: stand still this tick.
        g.setAnim(player, static_cast<uint32_t>(animTable[dec.animSlot]));
        g.setDir(player, dec.dirX, dec.dirY);
        player->speed = 0;
        otherSkip(kSkipWallSlideOff, "blocked-wallslide-off");
        ctx.rip = reinterpret_cast<uintptr_t>(g.integrateLabel);
        return;
    }

    const uint32_t anim = static_cast<uint32_t>(animTable[dec.animSlot]);
    g.setAnim(player, anim);
    g.setDir(player, dec.dirX, dec.dirY);
    player->speed = dec.speed;
    t_diagTick = true;
    t_lastSkipKind = kSkipNone;

    if (dec.kind == mg1d::MoveKind::Diagonal) ++g_statDiagonal;
    else ++g_statSlide;
    const uint32_t n = ++g_statMoves;

    // Event-based move log: one line when the mode, direction mask, animation or speed changes
    // (plus the very first one after each direction-mask change).
    const int modeId = static_cast<int>(dec.kind);
    const bool changed = modeId != t_lastLoggedMode || dirBits != t_lastLoggedBits ||
                         dec.animSlot != t_lastLoggedAnim || dec.speed != t_lastLoggedSpeed;
    if (changed && n <= kMaxMoveLogs) {
        t_lastLoggedMode = modeId;
        t_lastLoggedBits = dirBits;
        t_lastLoggedAnim = dec.animSlot;
        t_lastLoggedSpeed = dec.speed;
        const char* modeName = dec.kind == mg1d::MoveKind::Diagonal ? "diag"
                             : dec.kind == mg1d::MoveKind::XOnly ? "x-only" : "y-only";
        Log("move: bits=0x%X mode=%s angle=%d anim=%u dir=(%d,%d) speed=%d pos=(%.2f,%.2f)",
            dirBits, modeName, diag->angle, anim, dec.dirX, dec.dirY, dec.speed,
            player->x / 65536.0, player->y / 65536.0);
    }
    if (n == kMaxMoveLogs + 1) Log("move log limit reached; further moves are not logged");

    // Skip the vanilla 4-way decision and continue at the integration label.
    ctx.rip = reinterpret_cast<uintptr_t>(g.integrateLabel);
}

// ---------------------------------------------------------------- hook: collision response safety net (0x8D9B)

void OnCollision(SafetyHookContext& ctx) {
    if (!t_diagTick) return;
    t_diagTick = false;

    auto* player = reinterpret_cast<Player*>(ctx.rsi);
    auto* pen = reinterpret_cast<int32_t*>(ctx.rsp + 0x50);  // local_288 in the tick function
    if (!player || !pen) return;

    const int32_t px = pen[0];
    const int32_t py = pen[1];
    const int32_t dx = player->dirX;
    const int32_t dy = player->dirY;
    const int32_t speedPx = player->walkSpeed >> 16;
    const int32_t maxFresh = std::max<int32_t>(8, speedPx * 2);

    // The vanilla resolver pushes back along a single dominant axis, which is wrong for
    // diagonal vectors. Resolve every axis that was penetrated along the direction of motion,
    // but only when the penetration is "fresh" (small); a huge penetration on the other axis
    // is just side overlap with the blocker and must not cause a push.
    bool resolved = false;
    if (dx > 0 && px > 0 && px <= maxFresh) { player->x -= (px + 1) << 16; resolved = true; }
    else if (dx < 0 && px < 0 && -px <= maxFresh) { player->x += (-px + 1) << 16; resolved = true; }
    if (dy > 0 && py > 0 && py <= maxFresh) { player->y += (py + 1) << 16; resolved = true; }
    else if (dy < 0 && py < 0 && -py <= maxFresh) { player->y -= (-py + 1) << 16; resolved = true; }

    if (resolved) {
        const uint32_t n = ++g_statSafety;
        if (n <= kMaxSafetyLogs) {
            Log("safety-net push: dir=(%d,%d) pen=(%d,%d) pos=(%.2f,%.2f)",
                dx, dy, px, py, player->x / 65536.0, player->y / 65536.0);
        } else if (n == kMaxSafetyLogs + 1) {
            Log("safety-net log limit reached; further pushes are not logged");
        }
        ctx.rip = reinterpret_cast<uintptr_t>(g.afterCollision);  // skip vanilla 0x7580
    }
}

void OnAfterCollision(SafetyHookContext&) {
    t_diagTick = false;
}

// ---------------------------------------------------------------- hotkeys (toggle + config reload)

bool HotkeyDown(uint32_t vk, bool active, bool& prev) {
    if (vk == 0) { prev = false; return false; }
    const bool down = active && (GetAsyncKeyState(static_cast<int>(vk)) & 0x8000) != 0;
    const bool edge = down && !prev;
    prev = down;
    return edge;
}

DWORD WINAPI HotkeyThread(LPVOID) {
    bool prevToggle = false, prevReload = false;
    for (;;) {
        Sleep(25);
        const HWND fg = GetForegroundWindow();
        DWORD fgPid = 0;
        if (fg) GetWindowThreadProcessId(fg, &fgPid);
        const bool active = fgPid == GetCurrentProcessId();

        if (HotkeyDown(g_cfg.toggleKey.load(std::memory_order_relaxed), active, prevToggle)) {
            const bool now = !g_runtimeEnabled.load(std::memory_order_relaxed);
            g_runtimeEnabled.store(now, std::memory_order_relaxed);
            Log("hotkey: toggle -> %s", now ? "enabled" : "disabled");
            LogStats("stats");
        }
        if (HotkeyDown(g_cfg.reloadKey.load(std::memory_order_relaxed), active, prevReload)) {
            const std::vector<std::string> warnings = LoadConfig();
            OpenLog();
            LogConfig("config reloaded");
            LogConfigWarnings("config reloaded", warnings);
            LogStats("stats");
        }
    }
    return 0;
}

// ---------------------------------------------------------------- init

bool ResolveAddresses() {
    auto* base = reinterpret_cast<uint8_t*>(g.base);
    const size_t size = g.imageSize;

    // The hook offsets below are tied to this exact build (mg1.dll 2.0.2). Signatures plus these
    // checks make sure a different build is rejected instead of being patched at the wrong spots.
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(g.base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(g.base + dos->e_lfanew);
    if (nt->FileHeader.TimeDateStamp != 0x68EC6F56u || nt->OptionalHeader.SizeOfImage != 0x3D000u) {
        Log("unsupported mg1.dll build (timestamp=0x%08X size=0x%zX, expected 0x68EC6F56 / 0x3D000); mod disabled",
            nt->FileHeader.TimeDateStamp, static_cast<size_t>(nt->OptionalHeader.SizeOfImage));
        return false;
    }

    auto one = [&](const char* sig, const char* name) -> uint8_t* {
        auto hits = FindPattern(base, size, sig, 2);
        if (hits.size() != 1) {
            Log("sig '%s': %zu matches (expected 1) - unsupported mg1.dll build, mod disabled", name, hits.size());
            return nullptr;
        }
        Log("sig %-14s -> mg1.dll+0x%llX", name, static_cast<unsigned long long>(hits[0] - base));
        return hits[0];
    };

    g.walkDecision = one(kSigWalkSite, "walkSite");
    g.collisionSite = one(kSigCollisionSite, "collisionSite");
    auto* setDirSite = one(kSigSetDir, "setDir");
    auto* setAnimSite = one(kSigSetAnim, "setAnim");
    auto* computeBoxSite = one(kSigComputeBox, "computeBox");
    auto* collideSite = one(kSigCollide, "collide");
    auto* cellCollideSite = one(kSigCellCollide, "cellCollide");
    auto* telescopeSite = one(kSigTelescope, "telescope");
    if (!g.walkDecision || !g.collisionSite || !setDirSite || !setAnimSite || !computeBoxSite ||
        !collideSite || !cellCollideSite || !telescopeSite) {
        return false;
    }

    g.setDir = reinterpret_cast<SetDirFn>(setDirSite);
    g.setAnim = reinterpret_cast<SetAnimFn>(setAnimSite);
    g.computeBox = reinterpret_cast<ComputeBoxFn>(computeBoxSite);
    g.collide = reinterpret_cast<CollideFn>(collideSite);
    g.cellCollide = reinterpret_cast<CellCollideFn>(cellCollideSite);
    g.integrateLabel = g.walkDecision + kIntegrateLabelDelta;
    g.afterCollision = g.walkDecision + kAfterCollisionDelta;

    // Sanity: the label offsets are relative to the walk site, so the layout must match exactly.
    if (g.collisionSite - g.walkDecision != 0x230) {
        Log("unexpected layout: collisionSite - walkDecision = 0x%llX (expected 0x230); mod disabled",
            static_cast<unsigned long long>(g.collisionSite - g.walkDecision));
        return false;
    }
    static const uint8_t kIntegrateHead[4] = {0x48, 0x8B, 0xCE, 0xE8};                 // mov rcx, rsi; call 0x77A0
    static const uint8_t kIntegrateMid[8] = {0x48, 0x8D, 0x54, 0x24, 0x78, 0x48, 0x8B, 0xCE};
    static const uint8_t kAfterHead[4] = {0x48, 0x8B, 0xCE, 0xE8};                     // mov rcx, rsi; call 0x77E0
    if (std::memcmp(g.integrateLabel, kIntegrateHead, 4) != 0 ||
        std::memcmp(g.integrateLabel + 8, kIntegrateMid, 8) != 0 ||
        std::memcmp(g.afterCollision, kAfterHead, 4) != 0) {
        Log("label validation failed (integrate/afterCollision bytes differ); mod disabled");
        return false;
    }

    // rip-relative globals referenced by the walk decision code
    //   0x8B7D: 83 3D <disp32> 00      -> disp at +0x14, next insn at +0x19 -> 0x33D88
    //   0x8C02: 83 3D <disp32> 00      -> disp at +0x99, next insn at +0x9E -> 0x33D8C
    g.d88 = reinterpret_cast<int32_t*>(g.walkDecision + 0x19 + ReadI32(g.walkDecision + 0x14));
    g.d8c = reinterpret_cast<int32_t*>(g.walkDecision + 0x9E + ReadI32(g.walkDecision + 0x99));
    // telescope: 0x11D74  mov eax, [rip+disp] (disp at +2, next insn at +6), 0x33D50
    g.telescope = reinterpret_cast<int32_t*>(telescopeSite + 6 + ReadI32(telescopeSite + 2));
    g.sinTbl = reinterpret_cast<int32_t*>(g.base + kRvaSinTbl);
    g.cosTbl = reinterpret_cast<int32_t*>(g.base + kRvaCosTbl);
    if (g.cosTbl[0] != 65536 || g.cosTbl[2] != 46340 || g.cosTbl[6] != -46341 || g.cosTbl[10] != -46341 ||
        g.cosTbl[14] != 46340 || g.sinTbl[2] != 46340 || g.sinTbl[6] != 46340 || g.sinTbl[10] != -46341 ||
        g.sinTbl[14] != -46341) {
        Log("cos/sin table validation failed; mod disabled");
        return false;
    }

    Log("globals: d88=%p (0x%llX) d8c=%p (0x%llX) telescope=%p (0x%llX)",
        g.d88, static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g.d88) - g.base),
        g.d8c, static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g.d8c) - g.base),
        g.telescope, static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g.telescope) - g.base));
    Log("tables: sin[2]=%d cos[2]=%d sin[6]=%d cos[6]=%d sin[10]=%d cos[10]=%d sin[14]=%d cos[14]=%d",
        g.sinTbl[2], g.cosTbl[2], g.sinTbl[6], g.cosTbl[6], g.sinTbl[10], g.cosTbl[10], g.sinTbl[14], g.cosTbl[14]);
    Log("labels: integrate=mg1.dll+0x%llX afterCollision=mg1.dll+0x%llX",
        static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g.integrateLabel) - g.base),
        static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g.afterCollision) - g.base));
    return true;
}

DWORD WINAPI InitThread(LPVOID) {
    const std::vector<std::string> warnings = LoadConfig();
    OpenLog();
    Log("metal-gear-mc-diagonal-movement %s init pid=%lu exe=%s", kModVersion, GetCurrentProcessId(), g_exeName);
    LogConfig("config");
    LogConfigWarnings("config", warnings);

    HMODULE mod = nullptr;
    for (int i = 0; i < 600 && !mod; ++i) {
        mod = GetModuleHandleA("mg1.dll");
        if (!mod) Sleep(100);
    }
    if (!mod) {
        Log("mg1.dll not loaded after 60s; giving up");
        return 0;
    }
    g.base = reinterpret_cast<uintptr_t>(mod);

    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(g.base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) { Log("bad DOS header"); return 0; }
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(g.base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) { Log("bad NT header"); return 0; }
    g.imageSize = nt->OptionalHeader.SizeOfImage;
    Log("mg1.dll base=%p size=0x%zX timestamp=0x%08X", reinterpret_cast<void*>(g.base), g.imageSize,
        nt->FileHeader.TimeDateStamp);

    if (!ResolveAddresses()) return 0;

    // Install hooks transactionally: if any of them cannot be created, roll back so the game
    // never runs with only a part of the hook set.
    g_hookWalk = safetyhook::create_mid(g.walkDecision, &OnWalkDecision);
    if (!g_hookWalk) {
        Log("failed to create walk hook (mg1.dll+0x%llX); mod disabled",
            static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g.walkDecision) - g.base));
        return 0;
    }
    g_hookCollision = safetyhook::create_mid(g.collisionSite, &OnCollision);
    if (!g_hookCollision) {
        g_hookWalk.reset();
        Log("failed to create collision hook; walk hook rolled back, mod disabled");
        return 0;
    }
    g_hookAfterCollision = safetyhook::create_mid(g.afterCollision, &OnAfterCollision);
    if (!g_hookAfterCollision) {
        g_hookCollision.reset();
        g_hookWalk.reset();
        Log("failed to create after-collision hook; hooks rolled back, mod disabled");
        return 0;
    }
    Log("hooks installed");

    // Start the hotkey thread regardless of the initial key bindings, so the thread's lifetime does
    // not depend on the config loaded at startup.
    HANDLE hk = CreateThread(nullptr, 0, &HotkeyThread, nullptr, 0, nullptr);
    if (hk) CloseHandle(hk);
    else Log("failed to create hotkey thread (error %lu); hotkeys disabled", GetLastError());
    return 0;
}

}  // namespace

extern "C" __declspec(dllexport) void InitializeASI() {
    // Called by Ultimate ASI Loader right after loading; actual init runs on our own thread.
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_selfModule = hModule;
        DisableThreadLibraryCalls(hModule);
        // Ultimate ASI Loader (winhttp/wininet proxy) is loaded by every exe in this folder that
        // imports those DLLs - METAL GEAR.exe, but also launcher.exe. Only the game process may
        // open/truncate metal-gear-mc-diagonal-movement.log and wait for mg1.dll.
        const DWORD len = GetModuleFileNameA(nullptr, g_exeDir, MAX_PATH);
        if (len == 0 || len >= MAX_PATH) return TRUE;
        char* slash = std::strrchr(g_exeDir, '\\');
        const char* exeName = slash ? slash + 1 : g_exeDir;
        if (_stricmp(exeName, "METAL GEAR.exe") != 0) return TRUE;
        std::snprintf(g_exeName, sizeof(g_exeName), "%s", exeName);
        if (slash) *slash = '\0';
        HANDLE th = CreateThread(nullptr, 0, &InitThread, nullptr, 0, nullptr);
        if (th) CloseHandle(th);
    }
    return TRUE;
}
