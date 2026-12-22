// [sa] Game logic that depends on the frame rate (SLUS_209.46 v1.03), corrected for steps below the PS2's.
//
// SA measures each frame (CTimer's step, 1.0 = 20 ms) and most of its physics scales with it, but some code was only
// ever run at the PS2's 30 fps (step 1.667; the step floor of 0.5 kept it from going below) and does something per
// frame. With the frame cap above 30 (sa_timing.cpp) these run at smaller steps and behave differently; each fix below
// makes the code act as it does at the 30 fps reference (kRefStep) and does nothing at a step of kRefStep or more, so
// the PS2 path (cap 30) is unchanged. Measured with `timing step <ms>` / `timing trace` (internal notes, Phase F3).
//
// - Engine inertia (CTransmission's drive acceleration 0x166730): the drive force is scaled by 1 - inertia x (the
//   change of the engine's rev target since the LAST FRAME), smoothed with 0.85 per frame. At a smaller step the
//   per-frame change is smaller, so the car pulled harder: +20% acceleration in 2nd gear at 4 ms frames (Infernus,
//   10.1 -> 12.4 speed units per s). Corrected: the change is taken over the last kRefStep of game time (as a 30 fps
//   frame saw it, also for the jumps at a start or a gear change) and the smoothing runs per kRefStep
//   (0.85 ^ (step / kRefStep) a frame). SA_TIMING_PHYS_DRIVE=0: off.
// - Jump height (CTaskSimpleJump's launch 0x4C6A80 -> ApplyMoveForce at 0x4C6BA4): the launch is an impulse and the
//   flight is integrated per frame (speed first, then position), which at 30 fps lands lower than the exact curve by
//   gravity x step / 2 of launch speed (0.82 vs 0.90 at 4 ms frames: +10%). Corrected: the launch speed is lowered by
//   gravity x (kRefStep - step) / 2, which gives the 30 fps peak and air time exactly. SA_TIMING_PHYS_JUMP=0: off.
// - Boats' planing lift (CBoat::ProcessControl 0x171840, ApplyMoveForce at 0x171F14): speed^2 x the buoyancy impulse
//   (already x step) x step again, so per second it shrank with the step: at 4 ms frames a Speeder barely planed, sat
//   deeper and topped out at ~25 instead of ~48 speed units after 5 s. Corrected: x kRefStep / step, within the
//   game's own limit for it (0.008 x handling +0x14 x mass x step). SA_TIMING_PHYS_BOAT=0: off.
// - max(step, 0.5): six places divide or multiply by the step floored at 0.5 (written when the step never went below
//   it). Below 0.5 (above 100 fps) they act as at 0.5. Boats' water drag (0x1497B0 / 0x324A80: the buoyancy force /
//   (mass x max(step, 0.5)) turned into pow(1 - .., step) damping), a vehicle in water (0x2B5100, the same), a bike's
//   lean target from the sideways speed change (0x325200), a turn force in 0x171840: the value is scaled back to the
//   one with the real step at the next call (powf 0x53B368 / ApplyTurnForce 0x24C650, by return address).
//   SA_TIMING_PHYS_CLAMP=0: off. (0x478130, a ped's stuck counter in frames against 50 / (4 max(step, 0.5)): not
//   changed, 0.1 s instead of 0.25 s at 240 fps.)
// - Bikes reversing from a stop (0x166730 from 0x325200): brake held at a stop = negative gas; first gear changes down to
//   reverse below -0.01. At 30 fps the BMX reversed at its cap (9 km/h); at small steps the friction ate the push and it
//   never moved back (cars / motorbikes still did). Corrected: a bike's drive with negative gas, not rolling forward, is
//   the 30 fps frame's push (x kRefStep / step). SA_TIMING_PHYS_REVERSE=0: off.
// - Moving while aiming (the use-gun task: MP5, M4 / AK, Desert Eagle and the other weapons that walk while aiming; the
//   player and armed peds): the stick sets a move command that follows it by at most 0.07 x step a frame (0x405910), and
//   the move anims (0x406500) take a command with |x| + |y| below 0.1 as "not moving": stand anim, command set back to 0.
//   At 30 fps the first frame's 0.117 is past 0.1; below a step of 1.43 (above 35 fps) one frame never gets there and
//   the reset starts the ramp over every frame: CJ aimed but did not move (MP5 0 m/s at 60 and 120 fps; 2.8 at 30), or
//   only after a long frame happened to pass 0.1 (M4 0.75 m/s at 60). Corrected: while the stick asks for movement
//   (its target is past 0.1 and the command is still rising toward it), the reset keeps the command, so it reaches 0.1
//   after the same 29 ms of game time as at 30 fps and the walk speed is the 30 fps one. SA_TIMING_PHYS_AIMWALK=0: off.
// - Burnout (gas and brake held at a standstill: the car's +0x8C6, a bike's +0x7F8; the schools' "The 360"): the rear
//   slides freely, a turn force with the steering turns the vehicle and the front wheels hold it. Three parts ran per
//   FRAME: the car's turn force (0x15CCC0, call at 0x15CEB4; the bike's has the step in it), the wheels' grip below
//   its limit, which takes contact speed / wheels out per frame (0x169010 cars, 0x169940 bikes), and the turn speed's
//   damping, x 0.99 per frame (0x24DD30, every physical). Above 30 fps the car's push grew past what the front wheels
//   hold (their limit follows the step): it slid forward, and at 0.01 speed units (0.5 m/s) the game ends the burnout
//   (gas - brake = 0) until the car has slowed down again: it turned in bursts. The bike's push was right but the other
//   two held it back more often, so it turned slowly. Corrected, only in a burnout: the car's turn force x step /
//   kRefStep, the wheels see the contact speed (and the two speeds it is compared with) x step / kRefStep, the damping
//   is 0.99 per kRefStep. Turning speed at 30 / 62 / 91 / 125 / 250 fps in deg/s: car 411 61 / 45 / 75 / 112 / 175 with
//   the burnout cut 11 to 18 times in 8 s, now 61 / 59 / 58 / 58 / 57 without a cut; bike 581 77 / 52 / 39 / 30 / 15,
//   now 77 / 73 / 71 / 70 / 69. SA_TIMING_PHYS_BURNOUT=0: off.
// - A car that starts (script commands 02E3 GET_CAR_SPEED and 01C1 IS_CAR_STOPPED): the schools' lessons begin counting
//   when the player's vehicle is faster than 0.1 m/s with the gas held, and "The 180" and others end when it is stopped
//   in a later frame. "Stopped" is up to 0.01 speed units = 0.5 m/s (0x30B1F0). At 30 fps the first frame's push is past
//   both; at small steps the speed is between the two for some frames and the lesson ended at once with 0 %. Corrected:
//   the speed of the player's vehicle reads as 0 until it is past the "stopped" limit by half (a longer frame after a
//   short one raises that limit). In the disc's script no other read of a player's vehicle compares with a value that
//   low. "The 180" by car at cap 120 ended after 10 ms at 0.15 m/s; now it starts at 0.78 (30 fps: 0.50) and goes on.
//   SA_TIMING_PHYS_CARSTART=0: off.
// - Planes (the toys of Zero's missions too): the same x 0.99 a FRAME of the turn speed (0x24DD30). In the air
//   little else slows a nose going up or down, so at 120 fps the arrow keys / the stick pitched less and the nose came to
//   rest sooner. Corrected: 0.99 per kRefStep. The RC Baron, pitch key held for 1 s, 3 s after the press
//   (30 / 60 / 120 fps): 76 / 68 / 55 degrees before, 76 / 78 / 78 now;
//   Helicopters and the rest of the planes' turn: FlyingControl's own damping counts the step twice (flightDamping), so it
//   faded with short frames. Corrected together, rudder held for 1 s, 3 s after the press (30 / 120 / 240 fps): Maverick
//   127 / 93 / 55 degrees before, 127 / 134 / 132 now; Sparrow 150 / 145 / 109 before, 150 / 158 / 156 now.
// - Lift of planes and helicopters (CVehicle::FlyingControl 0x16C9F0): it follows the fall speed it sees, and that is the speed right after the frame's
//   gravity (0.008 x step), so a helicopter nobody steers sinks by that much less at 30 fps: 0.1 m/s, 0.5 at 60, 0.6 at 120.
//   Corrected: it sees the fall speed a 30 fps frame's gravity would have left. SA_TIMING_PHYS_FLY=0: both off.
// - Bikes standing still (the end of CBike::ProcessControl 0x325200, at 0x329110; bicycles too): with the gas at 0 a bike slower than 0.005
//   (0.25 m/s) on every axis gets the speed 0, in the air as well (cars ask for a wheel on the ground first). A 30 fps frame's gravity,
//   0.0133, is past that at once; below a step of 0.625 (above 80 fps) no frame's is, so a bunny hop on the spot or a drop stopped at the
//   top and the bike hung there, and the back wheel stayed up after a stoppie. Corrected: the limit is 0.005 x step / kRefStep. NRG-500,
//   pitch 1.5 s after a tap on the brake: -3 degrees at 30 fps, -24 / -31 at 8 / 5 ms frames, now -2.5. SA_TIMING_PHYS_STILL=0: off.
// - Rolling without gas (the wheels' 0x169010 / 0x169940): a wheel that rolls freely loses a fixed speed a FRAME (kRollingFriction / mass), so
//   cars and motorbikes were braked harder the higher the frame rate. Corrected: x step / kRefStep. NRG-500 2 s after the gas was let go at
//   33 m/s: 25.0 at 30 fps, 19.1 / 8.7 / 4.5 at 16 / 8 / 5 ms, now 24.4 at all three. SA_TIMING_PHYS_ROLL=0: off.
// - Turning of everything on wheels: the same x 0.99 a FRAME (0x24DD30) as for planes: in the air and on one wheel they turned less.
//   Corrected: 0.99 per kRefStep. A BMX in the air, leaning back, 1 s after the take-off: 76 degrees at 30 fps, 73 / 69 at 8 / 5 ms, now 78.
//   Planes and helicopters: see above. SA_TIMING_PHYS_SPIN=0: off.
// - Bunny hop (0x3DD010, ApplyMoveForce at 0x3DD134): like the jump above, 0.79 m at 30 fps and 0.84 / 0.87 / 0.88 at 16 / 8 / 5 ms frames.
//   Corrected the same way: 0.80. SA_TIMING_PHYS_HOP=0: off.
// - Cars standing still (CAutomobile::ProcessControl 0x14A960). Two rules counted FRAMES; together they froze a car above 80 fps before it
//   had settled, with a wheel in the air. (1) The same stop as for bikes, 0.005 on every axis with the gas at 0 and a wheel on the ground
//   (0x14D330): no frame's gravity got past it, so the height stood still while the car went on tilting. Corrected: the stop comes once per
//   30 fps frame, in between the car keeps its speed as for bikes, or while it still rocks. (2) An empty
//   car that is quiet for 11 frames is held where it is (counter +0xB8): 367 ms at 30 fps, 92 ms at 120. Its averages halve a frame, its
//   speed limits follow the step, its limit for the distance moved does not. Corrected: 11 frames of 30 fps, with that frame's averages and
//   limits. SA_TIMING_PHYS_REST=0: both off.
// - Dampers (0x257620, the car kinds): each takes damping x step of its wheel's speed away. That leaves 0.75 of it after one 30 fps frame, but
//   0.78 after the same time in eight: cars rocked longer the higher the frame rate. Corrected: what a 30 fps frame leaves, to the power of
//   step / kRefStep. SA_TIMING_PHYS_DAMPER=0: off.
// - Hard landings (CAutomobile's collision 0x154790): a wheel pushed up by more than 0.1 m in ONE frame gets a second, soft contact that takes
//   0.4 of the speed it comes down with; that is 3 m/s at 30 fps, 12 at 120, so cars bounced on after a kerb or a drop. Corrected: 0.1 m in a
//   30 fps frame, and 0.4 per 30 fps frame of contact. SA_TIMING_PHYS_LANDING=0: off.
// - A car on its side pushes itself back over (0x15C9F4): the same push every frame. Corrected: x step / kRefStep.
//   SA_TIMING_PHYS_ROLLBACK=0: off.
// SA_TIMING_PHYS=0: all off.
#include "game/sa_ramview.h"
#include "game/sa_timing.h"
#include "game/sa_addr.h" // game addresses (SLUS_209.46)
#include "game/sa_guest.h" // guest RAM readers (inRam, rd32Masked, load, store)
#include "util/env.h" // environment switches: the one parser (docs/HELPERS.md)

#include "ps2_runtime.h"
#include "ps2_runtime_macros.h"
#include "runtime/ee_scheduler.h"
#include "runtime/ps2_memory.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>

namespace gtasa::timing
{
    namespace
    {
        constexpr float kRefStep = 50.0f / 30.0f;          // the PS2's 30 fps frame
        constexpr float kGravity = 0.008f;                 // CPhysical gravity per step^2 (0x24E2E0)

        constexpr uint32_t kTransInertia = 0x54u;          // tTransmissionData: engine inertia

        constexpr uint32_t kPhysMass = 0x8Cu, kMoveSpeed = 0x44u, kTurnSpeed = 0x50u, kHitImpulse = 0xD8u; // the last: of this frame's collision
        constexpr float kStillSpeed = 0.005f; // 0.25 m/s (0x329140)

        // max(step, 0.5) sites: at steps below 0.5 these used 0.5 (SA_TIMING_PHYS_CLAMP=0: as they are)
        constexpr float kFloor = 0.5f;

        gtasa::RamPtr g_ram; // game/sa_ramview.h
        PS2Runtime::RecompiledFunction g_origDrive = nullptr, g_origMoveForce = nullptr, g_origPowf = nullptr, g_origTurnForce = nullptr;
        PS2Runtime::RecompiledFunction g_origGunMoveCmd = nullptr, g_origGunMoveAnim = nullptr;
        PS2Runtime::RecompiledFunction g_origCarWheel = nullptr, g_origBikeWheel = nullptr, g_origAirResistance = nullptr, g_origStoreParams = nullptr, g_origFlying = nullptr, g_origBikeControl = nullptr, g_origTimers = nullptr;
        PS2Runtime::RecompiledFunction g_origCarControl = nullptr, g_origCarCollision = nullptr, g_origSoftContact = nullptr, g_origDamper = nullptr;
        bool g_drive = true, g_jump = true, g_clamp = true, g_boat = true, g_reverse = true, g_aimWalk = true, g_burnout = true, g_carStart = true, g_fly = true, g_spin = true, g_roll = true, g_hop = true, g_still = true, g_rest = true, g_landing = true, g_rollBack = true, g_damper = true;
        float g_beforeStill[4] = {}; // the bike's or car's speed and its turning about the upright axis right before that test
        bool g_beforeStillSet = false;
        uint32_t g_reverseCount = 0; // frames reverseFromStop scaled (diagnostics: `timing phys`)
        uint32_t g_aimWalkKept = 0;  // move commands aimWalkAnim kept (diagnostics: `timing phys`)
        uint32_t g_burnoutWheels = 0, g_carStartHeld = 0; // wheel steps scaled, speeds read as 0 (diagnostics: `timing phys`)

        // [sa] bugs3: sa_guest::inRam (was `a >= kGuestRamLow && a + 4 <= PS2_RAM_SIZE`, which wraps for a >= 0xFFFFFFFC)
        float rdF(uint32_t a) { return sa_guest::load<float>(g_ram, a, sa_guest::inRam(a, 4)); }
        void wrF(uint32_t a, float f) { sa_guest::store(g_ram, a, sa_guest::inRam(a, 4), f); }
        float step() { return rdF(addr::kTimerTimeStep); }
        uint32_t frameCounter()
        {
            uint32_t f = 0;
            std::memcpy(&f, g_ram + addr::kFrameCounter, 4);
            return f;
        }


        // 0x166730 (a0 transmission, a1 gas pedal*, a2 gear*, a3 gear change*, t0 speed*, t1 rev*, t2 inertia*, t3 all
        // wheels on the ground, stack: handling cheat). On the ground it ends with: d = (rev target - *t1) x cheat factor;
        // f = clamp(1 - d x inertia, 0.1, 1); *t2 = 0.85 *t2 + 0.15 f; result *= *t2; *t1 = rev target; later factors
        // (rev limit) only multiply. Corrected: d is the change of the rev target over the last kRefStep of game time
        // (each vehicle's targets kept for that long), as a 30 fps frame saw it, and the smoothing runs per kRefStep;
        // from *t1 / *t2 before and after the call the result is rescaled to that.
        struct RevHistory
        {
            static constexpr int kN = 64;
            float t[kN], rev[kN];
            int head = 0, count = 0;
            uint32_t lastFrame = 0;
        };
        std::unordered_map<uint32_t, RevHistory> g_revHistory; // by rev* (the vehicle's +0x864), game thread only
        uint32_t g_clockFrame = 0;
        double g_stepClock = 0.0; // game time in steps, advanced once per frame on the first call

        float revAgo(RevHistory &h, float now, float rev, float step)
        {
            // the target kRefStep ago (interpolated); history shorter than that: extrapolated from the oldest
            const float want = now - kRefStep;
            float tNewer = now, revNewer = rev;
            for (int i = 1; i <= h.count; ++i)
            {
                const int k = (h.head - i + RevHistory::kN) % RevHistory::kN;
                if (h.t[k] <= want)
                {
                    const float span = tNewer - h.t[k];
                    const float a = span > 0.0f ? (want - h.t[k]) / span : 0.0f;
                    return h.rev[k] + (revNewer - h.rev[k]) * a;
                }
                tNewer = h.t[k];
                revNewer = h.rev[k];
            }
            const float age = now - tNewer;
            return age > 0.0f ? rev - (rev - revNewer) * (kRefStep / age) : rev - (rev - revNewer) * (kRefStep / step);
        }

        // Bikes reversing (0x325200 -> 0x166730 at 0x326CFC, a1 = bike +0x4A4 gas, t0 = forward speed): the control code
        // turns the brake held at a stop into negative gas; first gear changes down to reverse below its change-down speed
        // (-0.01 for the BMX), reverse is capped at the transmission's own reverse limit (-0.05). The wheel friction takes
        // back most of each frame's reverse drive, so what is left depends on the step: at 30 fps the BMX reached the cap
        // (9 km/h) in about a second; at 4-10 ms frames it settled at -0.0007 (first gear, did not move back), and with
        // the push corrected only up to |0.01| it crept at 1-2 km/h. Corrected: a bike's (types 9, 10) drive with negative
        // gas, not rolling forward (speed < 0.01), is scaled by kRefStep / step (the 30 fps frame's push); the cap is the
        // game's. SA_TIMING_PHYS_REVERSE=0: off.
        constexpr uint32_t kVehGas = 0x4A4u, kVehType = 0x5D0u;
        constexpr float kStopSpeed = 0.01f;
        bool reverseFromStop(R5900Context *ctx, float s)
        {
            const uint32_t gasPtr = GPR_U32(ctx, 5) & PS2_RAM_MASK, speedPtr = GPR_U32(ctx, 8) & PS2_RAM_MASK;
            if (!g_reverse || !(s > 0.0f) || s >= kRefStep * 0.999f || gasPtr < addr::kGuestRamLow + kVehGas || gasPtr + 0x200u >= PS2_RAM_SIZE)
                return false;
            const uint8_t type = g_ram[gasPtr - kVehGas + kVehType];
            return (type == 9u || type == 10u) && rdF(gasPtr) < 0.0f && rdF(speedPtr) < kStopSpeed;
        }

        PS2_GUEST_CC void driveAccel(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const float s = step();
            if (reverseFromStop(ctx, s))
            {
                g_origDrive(rdram, ctx, runtime);
                ctx->f[0] *= kRefStep / s;
                wrF(addr::kDriveResult, ctx->f[0]);
                ++g_reverseCount;
                return;
            }
            const uint32_t trans = GPR_U32(ctx, 4) & PS2_RAM_MASK, revPtr = GPR_U32(ctx, 9) & PS2_RAM_MASK,
                           smoothPtr = GPR_U32(ctx, 10) & PS2_RAM_MASK;
            const bool onGround = (GPR_U32(ctx, 11) & 0xFFu) != 0u;
            const bool fix = g_drive && s > 0.0f && s < kRefStep * 0.999f && revPtr >= addr::kGuestRamLow && smoothPtr >= addr::kGuestRamLow && onGround;
            const float rev0 = fix ? rdF(revPtr) : 0.0f, smooth0 = fix ? rdF(smoothPtr) : 0.0f;
            const uint8_t cheat = fix ? rdram[GPR_U32(ctx, 29) & PS2_RAM_MASK] : 0u;
            g_origDrive(rdram, ctx, runtime);
            if (!fix)
                return;
            const float result = ctx->f[0];
            const float rev1 = rdF(revPtr), smooth1 = rdF(smoothPtr);
            const float c = rdF(addr::kDriveInertiaSmooth), k = rdF(trans + kTransInertia);
            const float mul = cheat == 1u ? rdF(addr::kDriveCheatMul1) : cheat == 2u ? rdF(addr::kDriveCheatMul2) : 1.0f;
            const auto factor = [&](float d) { return std::max(std::min(1.0f, 1.0f - d * mul * k), 0.1f); };
            const float origSmooth = c * smooth0 + (1.0f - c) * factor(rev1 - rev0);
            // not the path above (early return, in the air, the recursive gear-change call): leave it
            if (!(origSmooth > 0.0f) || std::fabs(origSmooth - smooth1) > 1e-4f * std::max(1.0f, std::fabs(smooth1)))
                return;
            uint32_t frame;
            std::memcpy(&frame, rdram + addr::kFrameCounter, 4);
            if (frame != g_clockFrame)
            {
                g_stepClock += s;
                g_clockFrame = frame;
                if (g_revHistory.size() > 256u)
                    g_revHistory.clear();
            }
            const float now = static_cast<float>(std::fmod(g_stepClock, 100000.0));
            RevHistory &h = g_revHistory[revPtr];
            if (h.lastFrame + 1u != frame && h.lastFrame != frame)
                h.count = 0; // not driven last frame: start over
            const float d = rev1 - revAgo(h, now, rev1, s);
            if (h.lastFrame != frame)
            {
                h.t[h.head] = now;
                h.rev[h.head] = rev1;
                h.head = (h.head + 1) % RevHistory::kN;
                h.count = std::min(h.count + 1, RevHistory::kN);
                h.lastFrame = frame;
            }
            const float cEff = std::pow(c, s / kRefStep);
            const float smooth = cEff * smooth0 + (1.0f - cEff) * factor(d);
            const float fixed = result * smooth / origSmooth;
            wrF(smoothPtr, smooth);
            ctx->f[0] = fixed;
            wrF(addr::kDriveResult, fixed);
        }

        // 0x171E14..0x171F14: lift = |speed|^2 x handling +0x10 x 0.5 x step x (the buoyancy impulse's z, itself
        // already x step), at most 0.008 x handling +0x14 x mass x step, along the boat's up axis
        void boatLift(R5900Context *ctx, float s)
        {
            const uint32_t boat = GPR_U32(ctx, 4) & PS2_RAM_MASK, force = GPR_U32(ctx, 5) & PS2_RAM_MASK,
                           handling = GPR_U32(ctx, 19) & PS2_RAM_MASK; // $s3
            float f[3], len2 = 0.0f;
            for (int i = 0; i < 3; ++i)
            {
                f[i] = rdF(force + 4u * i);
                len2 += f[i] * f[i];
            }
            const float len = std::sqrt(len2);
            const float limit = rdF(addr::kBoatLiftLimitK) * rdF(handling + 0x14u) * rdF(boat + kPhysMass) * s;
            if (!(len > 0.0f) || !(limit > 0.0f))
                return;
            const float k = std::min(kRefStep / s, std::max(1.0f, limit / len));
            for (int i = 0; i < 3; ++i)
                wrF(force + 4u * i, f[i] * k);
        }

        // a guest vector times k for one call, put back after it
        struct ScaledVector
        {
            uint32_t at;
            float v[3];
            ScaledVector(uint32_t guest, float k) : at(guest & PS2_RAM_MASK)
            {
                for (int i = 0; i < 3; ++i)
                {
                    v[i] = rdF(at + 4u * i);
                    wrF(at + 4u * i, v[i] * k);
                }
            }
            ~ScaledVector()
            {
                for (int i = 0; i < 3; ++i)
                    wrF(at + 4u * i, v[i]);
            }
            ScaledVector(const ScaledVector &) = delete;
            ScaledVector &operator=(const ScaledVector &) = delete;
        };

        // 0x24C580, ApplyMoveForce: the jump launch's impulse and a boat's planing lift (see the top of the file)
        PS2_GUEST_CC void moveForce(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const float s = step();
            if (g_boat && GPR_U32(ctx, 31) == addr::kBoatLiftRa && s > 0.0f && s < kRefStep * 0.999f)
            {
                const uint32_t force = GPR_U32(ctx, 5) & PS2_RAM_MASK;
                float f[3];
                for (int i = 0; i < 3; ++i)
                    f[i] = rdF(force + 4u * i);
                boatLift(ctx, s);
                g_origMoveForce(rdram, ctx, runtime);
                for (int i = 0; i < 3; ++i)
                    wrF(force + 4u * i, f[i]);
                return;
            }
            const uint32_t from = GPR_U32(ctx, 31);
            if (g_rollBack && from == addr::kCarRollBackMoveRa && s > 0.0f && s < kRefStep * 0.999f)
            {
                const ScaledVector push(GPR_U32(ctx, 5), s / kRefStep);
                return g_origMoveForce(rdram, ctx, runtime);
            }
            if (!((g_jump && from == addr::kJumpLaunchRa) || (g_hop && from == addr::kBunnyHopRa)) || !(s > 0.0f) || s >= kRefStep)
                return g_origMoveForce(rdram, ctx, runtime);
            const uint32_t ent = GPR_U32(ctx, 4) & PS2_RAM_MASK, force = GPR_U32(ctx, 5) & PS2_RAM_MASK;
            const float mass = rdF(ent + kPhysMass), fz = rdF(force + 8u);
            if (mass > 0.0f && fz > 0.0f)
                wrF(force + 8u, fz - mass * kGravity * (kRefStep - s) * 0.5f);
            g_origMoveForce(rdram, ctx, runtime);
            wrF(force + 8u, fz);
        }
        // powf: the max(step, 0.5) sites that end in a pow (see the constants): the clamped value scaled back to the
        // one computed with the step itself
        PS2_GUEST_CC void powf(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const float s = step();
            if (g_clamp && s > 0.0f && s < kFloor)
            {
                const float r = kFloor / s; // > 1
                switch (GPR_U32(ctx, 31))
                {
                case addr::kBoatWaterRa:
                    ctx->f[21] *= r;
                    ctx->f[12] = std::max(0.5f, 1.0f - 0.05f * ctx->f[21]);
                    break;
                case addr::kBoatWater2Ra:
                    ctx->f[20] *= r;
                    ctx->f[12] = std::max(0.5f, 1.0f - 0.05f * ctx->f[20]);
                    break;
                case addr::kCarWaterRa:
                    ctx->f[12] = 1.0f - (1.0f - ctx->f[12]) * r;
                    break;
                case addr::kBikeLeanRa:
                {
                    // 0x328710..0x3287A0: limit = handling +0x14 (x 0.4 when the bike's byte +0x698 is 1)
                    const uint32_t bike = GPR_U32(ctx, 20) & PS2_RAM_MASK;
                    uint32_t handling = 0;
                    if (bike >= addr::kGuestRamLow && bike + 0x700u <= PS2_RAM_SIZE)
                        std::memcpy(&handling, rdram + bike + 0x678u, 4);
                    handling &= PS2_RAM_MASK;
                    if (handling >= addr::kGuestRamLow)
                    {
                        float limit = rdF(handling + 0x14u);
                        if (rdram[bike + 0x698u] == 1u)
                            limit *= 0.4f;
                        ctx->f[20] = std::clamp(ctx->f[20] * r, -std::fabs(limit), std::fabs(limit));
                    }
                    break;
                }
                default:
                    break;
                }
            }
            g_origPowf(rdram, ctx, runtime);
        }

        // ApplyTurnForce: 0x171840's force scaled with max(step, 0.5); a car's burnout turn, which has no step in it
        PS2_GUEST_CC void turnForce(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const float s = step();
            const uint32_t ra = GPR_U32(ctx, 31);
            float k = 1.0f;
            if (g_clamp && ra == addr::kTurnForceRa && s > 0.0f && s < kFloor)
                k = s / kFloor;
            else if (g_burnout && ra == addr::kCarBurnoutTurnRa && s > 0.0f && s < kRefStep * 0.999f)
                k = s / kRefStep;
            else if (g_rollBack && ra == addr::kCarRollBackTurnRa && s > 0.0f && s < kRefStep * 0.999f)
                k = s / kRefStep;
            if (k == 1.0f)
                return g_origTurnForce(rdram, ctx, runtime);
            const ScaledVector force(GPR_U32(ctx, 5), k);
            g_origTurnForce(rdram, ctx, runtime);
        }

        // 0x169010 / 0x169940 (vehicle, forward, right, contact speed *, ...): one wheel's grip; a burnout's contact speed
        // is scaled to the step (see the top of the file)
        constexpr uint32_t kCarBurnout = 0x8C6u, kBikeBurnout = 0x7F8u; // u16: gas and brake at a standstill this frame
        bool burnoutAt(uint32_t vehicle, uint32_t flag, float s)
        {
            return g_burnout && s > 0.0f && s < kRefStep * 0.999f && sa_guest::inRam(vehicle, flag + 2u) &&
                   (g_ram[vehicle + flag] | g_ram[vehicle + flag + 1u]) != 0u;
        }
        void burnoutWheel(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, PS2Runtime::RecompiledFunction orig, uint32_t flag)
        {
            const float s = step();
            if (!burnoutAt(GPR_U32(ctx, 4) & PS2_RAM_MASK, flag, s))
            {
                if (!g_roll || !(s > 0.0f) || s >= kRefStep * 0.999f)
                    return orig(rdram, ctx, runtime);
                const float rolling = rdF(addr::kRollingFriction); // what a freely rolling wheel loses a frame: to the step
                wrF(addr::kRollingFriction, rolling * (s / kRefStep));
                orig(rdram, ctx, runtime);
                return wrF(addr::kRollingFriction, rolling);
            }
            ++g_burnoutWheels;
            // the two speeds the grip compares the contact speed with are scaled the same for the call: a locked wheel
            // counts as sliding (less grip in the next frame) at the speed it does at 30 fps
            const float k = s / kRefStep, locked = rdF(addr::kWheelLockedSpeed), slip = rdF(addr::kWheelSlipSpeed);
            wrF(addr::kWheelLockedSpeed, locked * k);
            wrF(addr::kWheelSlipSpeed, slip * k);
            {
                const ScaledVector contactSpeed(GPR_U32(ctx, 7), k);
                orig(rdram, ctx, runtime);
            }
            wrF(addr::kWheelLockedSpeed, locked);
            wrF(addr::kWheelSlipSpeed, slip);
        }
        // 0x24DD30 (physical): its turn speed x 0.99 per call becomes 0.99 per 30 fps frame for planes, helicopters (flightDamping is the other
        // half: without it both turn too far) and everything on wheels. +0x36 & 7: entity type, 2 = vehicle; +0x5D0: vehicle type, 0 car, 3 helicopter, 4 plane, 9 bike; +0x50: turn speed
        // (things that are not vehicles and have much air resistance take the function's other branch, with the step in it)
        PS2_GUEST_CC void airResistance(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            constexpr uint32_t kEntType = 0x36u;
            constexpr float kTurnKeep = 0.99f;
            const uint32_t v = GPR_U32(ctx, 4) & PS2_RAM_MASK;
            g_origAirResistance(rdram, ctx, runtime);
            if (!sa_guest::inRam(v, kVehType + 4u) || (rdram[v + kEntType] & 7u) != 2u)
                return;
            const uint32_t type = rdram[v + kVehType];
            const float s = step();
            const bool small = s > 0.0f && s < kRefStep * 0.999f;
            const bool turns = small && (type == 3u || type == 4u ? g_fly : g_spin && (type <= 2u || type == 9u || type == 10u));
            if (!turns && ((type != 0u && type != 9u) || !burnoutAt(v, type == 9u ? kBikeBurnout : kCarBurnout, s)))
                return;
            const float k = std::pow(kTurnKeep, s / kRefStep - 1.0f);
            for (uint32_t i = 0; i < 3u; ++i)
                wrF(v + kTurnSpeed + 4u * i, rdF(v + kTurnSpeed + 4u * i) * k);
        }
        // FlyingControl's own damping of the turn speed (0x16FA30-0x170028), about the vehicle's right, forward and up axes: the handling's keep value to
        // the power of the step, divided by 1 + drag x turn speed^2, and that to the power of the step AGAIN. So keep counts step x step: at 120 fps it slows
        // a turn a quarter as much per second as at 30. This replaces what the frame took by keep ^ (step x kRefStep). Where drag is 0 the step counts once: left.
        void flightDamping(uint32_t v, uint32_t kind, float s)
        {
            constexpr uint32_t kMatrix = 0x14u, kFlyHandling = 0x390u, kKeep = 0x40u, kDrag = 0x4Cu, kAxes = 3u;
            const auto pointer = [v](uint32_t at) { return sa_guest::load<uint32_t>(g_ram, v + at, true) & PS2_RAM_MASK; };
            const auto dot = [](uint32_t a, uint32_t b) { return rdF(a) * rdF(b) + rdF(a + 4u) * rdF(b + 4u) + rdF(a + 8u) * rdF(b + 8u); };
            if (!sa_guest::inRam(v, kFlyHandling + 4u))
                return;
            const uint32_t matrix = pointer(kMatrix), handling = pointer(kFlyHandling);
            if (!matrix || !handling || !sa_guest::inRam(matrix, 0x30u) || !sa_guest::inRam(handling, kDrag + 12u))
                return;
            const float speed = std::sqrt(dot(v + kMoveSpeed, v + kMoveSpeed));
            // how much of the damping the kind of flight takes (0x16FA94-0x16FB5C)
            const float share = kind == 1u ? 6.0f * speed : kind >= 3u && kind <= 5u ? 2.0f * speed : kind == 6u || kind == 8u ? 1.0f + speed : 1.0f;
            for (uint32_t i = 0; i < kAxes; ++i)
            {
                const uint32_t axis = matrix + 0x10u * i;
                const float keep = rdF(handling + kKeep + 4u * i), drag = rdF(handling + kDrag + 4u * i), after = dot(v + kTurnSpeed, axis);
                if (!(drag > 0.0f) || !(keep > 0.0f) || !(keep < 1.0f))
                    continue;
                float was = 1.0f, wanted = 1.0f, before = after; // the part of the turn speed a frame leaves, the turn speed it was taken from
                for (int n = 0; n < 3; ++n)
                {
                    const float air = 1.0f + drag * before * before;
                    was = 1.0f + share * (std::pow(std::pow(keep, s) / air, s) - 1.0f);
                    wanted = 1.0f + share * (std::pow(std::pow(keep, kRefStep) / air, s) - 1.0f);
                    if (!(was > 0.1f) || !(wanted > 0.1f))
                        break;
                    before = after / was;
                }
                if (!(was > 0.1f) || !(wanted > 0.1f))
                    continue;
                const float add = before * (wanted - was);
                for (uint32_t k = 0; k < 3u; ++k)
                    wrF(v + kTurnSpeed + 4u * k, rdF(v + kTurnSpeed + 4u * k) + add * rdF(axis + 4u * k));
            }
        }
        // 0x16ADA0 (vehicle) from a bike's or a car's control: its speed now is the one the test for standing still sees
        PS2_GUEST_CC void vehicleTimers(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (GPR_U32(ctx, 31) == addr::kBikeTimersRa || GPR_U32(ctx, 31) == addr::kCarTimersRa)
            {
                const uint32_t v = GPR_U32(ctx, 4) & PS2_RAM_MASK;
                for (uint32_t i = 0; i < 3u; ++i)
                    g_beforeStill[i] = rdF(v + kMoveSpeed + 4u * i);
                g_beforeStill[3] = rdF(v + kTurnSpeed + 8u);
                g_beforeStillSet = true;
            }
            g_origTimers(rdram, ctx, runtime);
        }
        // the stop has just taken the speed g_beforeStill away: given back when a 30 fps frame's push would have been past the limit
        void moveOnAgain(uint32_t v, float s)
        {
            constexpr uint32_t kPinned = 0x0Cu;                                                             // +0x40: both bits: held by a script or in a replay
            if (rdF(v + kHitImpulse) > 0.0f || (g_ram[v + 0x40u] & kPinned) == kPinned) // the game has let it move
                return;
            const float fastest = std::max({std::fabs(g_beforeStill[0]), std::fabs(g_beforeStill[1]), std::fabs(g_beforeStill[2])});
            if (!(fastest < kStillSpeed) || fastest < kStillSpeed * s / kRefStep)
                return;
            for (uint32_t i = 0; i < 3u; ++i)
                wrF(v + kMoveSpeed + 4u * i, rdF(v + kMoveSpeed + 4u * i) + g_beforeStill[i]);
            wrF(v + kTurnSpeed + 8u, rdF(v + kTurnSpeed + 8u) + g_beforeStill[3]);
        }
        // 0x325200 (bike): standing still is 0.005 for a 30 fps frame's push (see the top of the file)
        PS2_GUEST_CC void bikeControl(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t v = GPR_U32(ctx, 4) & PS2_RAM_MASK;
            const float s = step();
            g_beforeStillSet = false;
            g_origBikeControl(rdram, ctx, runtime);
            if (!g_still || !g_beforeStillSet || !(s > 0.0f) || s >= kRefStep * 0.999f || rdF(v + kVehGas) != 0.0f)
                return;
            moveOnAgain(v, s);
        }
        // CAutomobile's counter of quiet frames (see the top of the file): the 30 fps frames that have passed, one clock for all cars
        bool referenceTick(float s)
        {
            static uint32_t frame = 0;
            static float passed = 0.0f;
            static bool tick = false;
            if (const uint32_t now = frameCounter(); now != frame)
            {
                frame = now;
                passed += s;
                tick = passed >= kRefStep;
                if (tick)
                    passed = std::min(passed - kRefStep, kRefStep);
            }
            return tick;
        }
        // 0x14A960 (car; planes, helicopters and the other kinds call it too): standing still, for 30 fps frames
        PS2_GUEST_CC void carControl(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            constexpr float kRocking = 0.0005f; // turn speed about the level axes: 1.4 degrees a second
            constexpr uint32_t kStatus = 0x36u, kAverages = 0x74u, kQuiet = 0xB8u, kMoved = 0xD4u; // status 4: left by its driver, 5: wrecked
            const uint32_t v = GPR_U32(ctx, 4) & PS2_RAM_MASK;
            const float s = step();
            if (!g_rest || !(s > 0.0f) || s >= kRefStep * 0.999f || !sa_guest::inRam(v, kVehType + 4u))
                return g_origCarControl(rdram, ctx, runtime);
            const float k = s / kRefStep;
            const bool tick = referenceTick(s);
            const uint32_t status = rdram[v + kStatus] >> 3;
            const bool counts = status == 4u || status == 5u;
            const uint8_t quiet = rdram[v + kQuiet];
            const float moved = rdF(v + kMoved);
            float average[6] = {};
            if (counts)
            {
                // the game halves (average + speed now) and compares it with limit x step: what it is given makes that the 30 fps average x k
                const float keep = std::pow(0.5f, k);
                for (uint32_t i = 0; i < 6u; ++i)
                {
                    const float now = rdF(v + kMoveSpeed + 4u * i);
                    average[i] = rdF(v + kAverages + 4u * i) * keep + now * (1.0f - keep);
                    wrF(v + kAverages + 4u * i, 2.0f * average[i] * k - now);
                }
                wrF(v + kMoved, moved / k);
            }
            g_beforeStillSet = false;
            g_origCarControl(rdram, ctx, runtime);
            if (counts)
            {
                for (uint32_t i = 0; i < 6u; ++i)
                    wrF(v + kAverages + 4u * i, average[i]);
                if (rdF(v + kMoved) == moved / k)
                    wrF(v + kMoved, moved);
                if (!tick && rdram[v + kQuiet] == quiet + 1u)
                    rdram[v + kQuiet] = quiet;
            }
            // Stopped: right once per 30 fps frame. In between a car that still rocks keeps the speed its tyres give it sideways (they take their
            // slip out at once, so stopping it more often makes them brake the rocking more often), any other what gravity gives it.
            const auto rocks = [v] { return std::fabs(rdF(v + kTurnSpeed)) + std::fabs(rdF(v + kTurnSpeed + 4u)) > kRocking; };
            if (!tick && g_beforeStillSet && rdF(v + kMoveSpeed) == 0.0f && rdF(v + kMoveSpeed + 4u) == 0.0f && rdF(v + kMoveSpeed + 8u) == 0.0f)
                moveOnAgain(v, rocks() ? 0.0f : s);
        }
        // 0x154790 (car, the other thing): how far a wheel may be pushed up in this frame before it counts as a hard landing
        PS2_GUEST_CC void carCollision(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const float s = step(), rise = rdF(addr::kWheelHardRise);
            if (!g_landing || !(s > 0.0f) || s >= kRefStep * 0.999f)
                return g_origCarCollision(rdram, ctx, runtime);
            wrF(addr::kWheelHardRise, rise * (s / kRefStep));
            g_origCarCollision(rdram, ctx, runtime);
            wrF(addr::kWheelHardRise, rise);
        }
        // 0x257620 (physical, ..., f12 the handling's damping): one wheel's damper, the share a 30 fps frame leaves to the power of the step
        PS2_GUEST_CC void damper(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            constexpr float kMostShare = 0.25f; // a frame, the game's own limit (0x6661F4)
            const uint32_t v = GPR_U32(ctx, 4) & PS2_RAM_MASK;
            const float s = step(), damping = ctx->f[12];
            if (g_damper && s > 0.0f && s < kRefStep * 0.999f && damping > 0.0f && sa_guest::inRam(v, kVehType + 4u) && rdram[v + kVehType] != 9u && rdram[v + kVehType] != 10u)
            {
                const float heavy = (rdram[v + 0x40u] & 1u) ? 2.0f : 1.0f; // the game doubles it
                const float share = std::min(damping * kRefStep * heavy, kMostShare);
                ctx->f[12] = (1.0f - std::pow(1.0f - share, s / kRefStep)) / (s * heavy);
            }
            g_origDamper(rdram, ctx, runtime);
        }
        // 0x254450 (physical, ...): the soft contact's answer; what it takes of a wheel's speed a frame
        PS2_GUEST_CC void softContact(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const float s = step(), share = rdF(addr::kWheelHardShare);
            if (!g_landing || !(s > 0.0f) || s >= kRefStep * 0.999f)
                return g_origSoftContact(rdram, ctx, runtime);
            wrF(addr::kWheelHardShare, 1.0f - std::pow(1.0f - share, s / kRefStep));
            g_origSoftContact(rdram, ctx, runtime);
            wrF(addr::kWheelHardShare, share);
        }
        // 0x16C9F0 (vehicle, kind of flight): the fall speed (+0x4C) as a 30 fps frame's gravity leaves it, for the call
        PS2_GUEST_CC void flyingControl(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            constexpr uint32_t kFallSpeed = 0x4Cu;
            const uint32_t v = GPR_U32(ctx, 4) & PS2_RAM_MASK, kind = GPR_U32(ctx, 5);
            const float s = step();
            if (!g_fly || !(s > 0.0f) || s >= kRefStep * 0.999f || !sa_guest::inRam(v, kFallSpeed + 4u))
                return g_origFlying(rdram, ctx, runtime);
            // put back on every way out; no checkpoint in between (it would leave the call half done)
            struct Seen
            {
                EeScheduler &scheduler;
                uint32_t at;
                float less;
                ~Seen()
                {
                    wrF(at, rdF(at) + less);
                    scheduler.resumeCheckpoints();
                }
            } seen{runtime->eeScheduler(), v + kFallSpeed, kGravity * (kRefStep - s)};
            seen.scheduler.deferCheckpoints();
            wrF(seen.at, rdF(seen.at) - seen.less);
            g_origFlying(rdram, ctx, runtime);
            flightDamping(v, kind, s);
        }
        PS2_GUEST_CC void carWheel(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            burnoutWheel(rdram, ctx, runtime, g_origCarWheel, kCarBurnout);
        }
        PS2_GUEST_CC void bikeWheel(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            burnoutWheel(rdram, ctx, runtime, g_origBikeWheel, kBikeBurnout);
        }

        // StoreParameters from GET_CAR_SPEED ($s1 = the vehicle, the value in ScriptParams[0]): see the top of the file.
        // +0xD4: the distance moved in the last frame (0x30B1F0 compares it with 0.01 x step); +0x36 >> 3: the status,
        // 0 = driven by the player
        constexpr uint32_t kVehMoved = 0xD4u, kVehStatus = 0x36u;
        constexpr float kStoppedSpeed = 0.01f, kStartMargin = 1.5f;
        PS2_GUEST_CC void storeParams(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (GPR_U32(ctx, 31) == addr::kCarSpeedStoreRa && g_carStart)
            {
                const uint32_t vehicle = GPR_U32(ctx, 17) & PS2_RAM_MASK;
                const float s = step();
                if (s > 0.0f && s < kRefStep * 0.999f && sa_guest::inRam(vehicle, kVehMoved + 4u) &&
                    (rdram[vehicle + kVehStatus] >> 3) == 0u && rdF(vehicle + kVehMoved) <= kStoppedSpeed * kStartMargin * s)
                {
                    wrF(addr::byfile::cleo_arity::kParams, 0.0f);
                    ++g_carStartHeld;
                }
            }
            g_origStoreParams(rdram, ctx, runtime);
        }

        // Moving while aiming (see the top of the file). The use-gun task: +0x0A move command set this frame (byte),
        // +0x10 last gun command (int8), +0x14 / +0x18 the move command, +0x30 its weapon info (flags +0x18). The ped:
        // +0x4A7 bit 2 crouching (0x406584).
        constexpr uint32_t kGunMoveSet = 0x0Au, kGunLastCmd = 0x10u, kGunMoveX = 0x14u, kGunMoveY = 0x18u, kGunWeaponInfo = 0x30u;
        constexpr uint32_t kWeaponInfoFlags = 0x18u, kPedDuckByte = 0x4A7u;
        struct GunTarget
        {
            uint32_t frame;
            float sum; // |x| + |y| of the stick's target
        };
        std::unordered_map<uint32_t, GunTarget> g_gunTargets; // by task, game thread only

        // 0x405910 (task, CVector2D *target): note the target of this frame's move command
        PS2_GUEST_CC void gunMoveCommand(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t task = GPR_U32(ctx, 4) & PS2_RAM_MASK, target = GPR_U32(ctx, 5) & PS2_RAM_MASK;
            if (g_aimWalk && sa_guest::inRam(task, 0x40u) && sa_guest::inRam(target, 8u))
            {
                if (g_gunTargets.size() > 256u)
                    g_gunTargets.clear();
                g_gunTargets[task] = {frameCounter(), std::fabs(rdF(target)) + std::fabs(rdF(target + 4u))};
            }
            g_origGunMoveCmd(rdram, ctx, runtime);
        }

        // 0x406500 (task, ped): a command still rising toward a target past the threshold is kept through the reset
        PS2_GUEST_CC void aimWalkAnim(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const uint32_t task = GPR_U32(ctx, 4) & PS2_RAM_MASK, ped = GPR_U32(ctx, 5) & PS2_RAM_MASK;
            const float s = step();
            if (!g_aimWalk || !(s > 0.0f) || s >= kRefStep * 0.999f || !sa_guest::inRam(task, 0x40u) ||
                !sa_guest::inRam(ped, 0x600u) || !rdram[task + kGunMoveSet] || (rdram[ped + kPedDuckByte] & 4u))
                return g_origGunMoveAnim(rdram, ctx, runtime);
            const float x = rdF(task + kGunMoveX), y = rdF(task + kGunMoveY), sum = std::fabs(x) + std::fabs(y);
            const float threshold = rdF(addr::kGunMoveThreshold);
            const auto it = g_gunTargets.find(task);
            // the game's own "not moving" cases stay as they are: no command, the last gun command 2 without weapon flag
            // 0x20 (0x406608), a released or small stick, a command coming down
            const uint32_t info = sa_guest::rd32Masked(rdram, task + kGunWeaponInfo) & PS2_RAM_MASK;
            const bool cmd2Stops = static_cast<int8_t>(rdram[task + kGunLastCmd]) == 2 &&
                                   !(sa_guest::rd32Masked(rdram, info + kWeaponInfoFlags) & 0x20u);
            const bool rising = it != g_gunTargets.end() && it->second.frame == frameCounter() && it->second.sum >= threshold &&
                                sum > 0.0f && sum < threshold && sum < it->second.sum;
            g_origGunMoveAnim(rdram, ctx, runtime);
            if (!rising || cmd2Stops || rdF(task + kGunMoveX) != 0.0f || rdF(task + kGunMoveY) != 0.0f)
                return;
            wrF(task + kGunMoveX, x); // the stand anim and the flag reset stay; the next frame's command adds to this
            wrF(task + kGunMoveY, y);
            ++g_aimWalkKept;
        }
    }

    std::string physicsCommand(const std::string &args)
    {
        char name[32] = {};
        int on = -1;
        if (std::sscanf(args.c_str(), "%31s %d", name, &on) == 2)
        {
            if (!std::strcmp(name, "drive"))
                g_drive = on != 0;
            else if (!std::strcmp(name, "jump"))
                g_jump = on != 0;
            else if (!std::strcmp(name, "clamp"))
                g_clamp = on != 0;
            else if (!std::strcmp(name, "boat"))
                g_boat = on != 0;
            else if (!std::strcmp(name, "reverse"))
                g_reverse = on != 0;
            else if (!std::strcmp(name, "aimwalk"))
                g_aimWalk = on != 0;
            else if (!std::strcmp(name, "burnout"))
                g_burnout = on != 0;
            else if (!std::strcmp(name, "carstart"))
                g_carStart = on != 0;
            else if (!std::strcmp(name, "fly"))
                g_fly = on != 0;
            else if (!std::strcmp(name, "spin"))
                g_spin = on != 0;
            else if (!std::strcmp(name, "roll"))
                g_roll = on != 0;
            else if (!std::strcmp(name, "hop"))
                g_hop = on != 0;
            else if (!std::strcmp(name, "still"))
                g_still = on != 0;
            else if (!std::strcmp(name, "rest"))
                g_rest = on != 0;
            else if (!std::strcmp(name, "landing"))
                g_landing = on != 0;
            else if (!std::strcmp(name, "rollback"))
                g_rollBack = on != 0;
            else if (!std::strcmp(name, "damper"))
                g_damper = on != 0;
            else if (!std::strcmp(name, "all"))
                g_drive = g_jump = g_clamp = g_boat = g_reverse = g_aimWalk = g_burnout = g_carStart = g_fly = g_spin = g_roll = g_hop = g_still = g_rest = g_landing = g_rollBack = g_damper = on != 0;
        }
        char buf[320];
        std::snprintf(buf, sizeof buf, "ok drive=%d jump=%d clamp=%d boat=%d reverse=%d reversed=%u aimwalk=%d kept=%u burnout=%d wheels=%u carstart=%d held=%u fly=%d spin=%d roll=%d hop=%d still=%d rest=%d landing=%d rollback=%d damper=%d", g_drive ? 1 : 0,
                      g_jump ? 1 : 0, g_clamp ? 1 : 0, g_boat ? 1 : 0, g_reverse ? 1 : 0, g_reverseCount, g_aimWalk ? 1 : 0, g_aimWalkKept,
                      g_burnout ? 1 : 0, g_burnoutWheels, g_carStart ? 1 : 0, g_carStartHeld, g_fly ? 1 : 0,
                      g_spin ? 1 : 0, g_roll ? 1 : 0, g_hop ? 1 : 0, g_still ? 1 : 0,
                      g_rest ? 1 : 0, g_landing ? 1 : 0, g_rollBack ? 1 : 0, g_damper ? 1 : 0);
        return buf;
    }

    void installPhysicsFixes(PS2Runtime &runtime)
    {
        g_ram = runtime.memory().getRDRAM();
        if (sa_env::off("SA_TIMING_PHYS"))
        {
            std::fprintf(stderr, "[timing] frame-rate physics fixes off (SA_TIMING_PHYS=0)\n");
            return;
        }
        g_drive = !sa_env::off("SA_TIMING_PHYS_DRIVE");
        g_jump = !sa_env::off("SA_TIMING_PHYS_JUMP");
        g_clamp = !sa_env::off("SA_TIMING_PHYS_CLAMP");
        g_boat = !sa_env::off("SA_TIMING_PHYS_BOAT");
        g_reverse = !sa_env::off("SA_TIMING_PHYS_REVERSE");
        g_aimWalk = sa_env::defaultOn("SA_TIMING_PHYS_AIMWALK");
        g_burnout = sa_env::defaultOn("SA_TIMING_PHYS_BURNOUT");
        g_carStart = sa_env::defaultOn("SA_TIMING_PHYS_CARSTART");
        g_fly = sa_env::defaultOn("SA_TIMING_PHYS_FLY");
        g_spin = sa_env::defaultOn("SA_TIMING_PHYS_SPIN");
        g_roll = sa_env::defaultOn("SA_TIMING_PHYS_ROLL");
        g_hop = sa_env::defaultOn("SA_TIMING_PHYS_HOP");
        g_still = sa_env::defaultOn("SA_TIMING_PHYS_STILL");
        g_rest = sa_env::defaultOn("SA_TIMING_PHYS_REST");
        g_landing = sa_env::defaultOn("SA_TIMING_PHYS_LANDING");
        g_rollBack = sa_env::defaultOn("SA_TIMING_PHYS_ROLLBACK");
        g_damper = sa_env::defaultOn("SA_TIMING_PHYS_DAMPER");
        hookIfFound(runtime, addr::kFnDamper, g_origDamper, &damper);
        const bool bikes = hookIfFound(runtime, addr::kFnBikeControl, g_origBikeControl, &bikeControl);
        const bool cars = hookIfFound(runtime, addr::kFnCarControl, g_origCarControl, &carControl);
        if (bikes || cars)
            hookIfFound(runtime, addr::kFnVehicleTimers, g_origTimers, &vehicleTimers);
        if (hookIfFound(runtime, addr::kFnSoftContact, g_origSoftContact, &softContact))
            hookIfFound(runtime, addr::kFnCarCollision, g_origCarCollision, &carCollision);
        hookIfFound(runtime, addr::kFnWheelForces, g_origCarWheel, &carWheel);
        hookIfFound(runtime, addr::kFnBikeWheelForces, g_origBikeWheel, &bikeWheel);
        hookIfFound(runtime, addr::kFnAirResistance, g_origAirResistance, &airResistance);
        hookIfFound(runtime, addr::kFnFlyingControl, g_origFlying, &flyingControl);
        hookIfFound(runtime, addr::byfile::cleo_arity::kStore, g_origStoreParams, &storeParams);
        hookIfFound(runtime, addr::kFnPowf, g_origPowf, &powf);
        hookIfFound(runtime, addr::kFnApplyTurnForce, g_origTurnForce, &turnForce);
        hookIfFound(runtime, addr::kFnDriveAccel, g_origDrive, &driveAccel);
        hookIfFound(runtime, addr::kFnApplyMoveForce, g_origMoveForce, &moveForce);
        hookIfFound(runtime, addr::kFnGunMoveCommand, g_origGunMoveCmd, &gunMoveCommand);
        if (g_origGunMoveCmd)
            hookIfFound(runtime, addr::kFnGunSetMoveAnim, g_origGunMoveAnim, &aimWalkAnim);
        if (!g_origGunMoveAnim)
            g_aimWalk = false;
        std::fprintf(stderr, "[timing] frame-rate physics fixes below the 30 fps step: drive inertia %s, jump %s, step clamps %s, boat lift %s, bike reverse %s, aim-walk start %s, burnout %s, car start %s, flying %s, vehicle turning %s, rolling %s, bicycle hop %s, bikes standing still %s, cars standing still %s, hard landings %s, rolling back over %s, dampers %s\n",
                     g_drive && g_origDrive ? "on" : "off", g_jump && g_origMoveForce ? "on" : "off",
                     g_clamp && g_origPowf && g_origTurnForce ? "on" : "off", g_boat && g_origMoveForce ? "on" : "off",
                     g_reverse && g_origDrive ? "on" : "off", g_aimWalk ? "on" : "off",
                     g_burnout && g_origCarWheel && g_origBikeWheel && g_origAirResistance && g_origTurnForce ? "on" : "off", g_carStart && g_origStoreParams ? "on" : "off", g_fly && g_origAirResistance && g_origFlying ? "on" : "off",
                     g_spin && g_origAirResistance ? "on" : "off", g_roll && g_origCarWheel && g_origBikeWheel ? "on" : "off", g_hop && g_origMoveForce ? "on" : "off",
                     g_still && g_origTimers ? "on" : "off", g_rest && g_origCarControl && g_origTimers ? "on" : "off",
                     g_landing && g_origCarCollision ? "on" : "off", g_rollBack && g_origMoveForce && g_origTurnForce ? "on" : "off", g_damper && g_origDamper ? "on" : "off");
    }
}
