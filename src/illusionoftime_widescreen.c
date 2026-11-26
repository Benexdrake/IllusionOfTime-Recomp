/*
 * Illusion of Time 16:9 as a mod (package illusionoftime.widescreen).
 *
 * Presentation only: the PPU renders 398x224, the simulation stays 256 wide.
 * Env IOT_WS (natural|clamp|mirror|repeat) overrides the option for testing.
 */
#include "illusionoftime_widescreen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_runtime.h"
#include "snes/ws_shadow.h"
#include "snes/interp_bridge.h"
#include "cpu_state.h"
#include "common_rtl.h"

enum { kPolicyMirror, kPolicyRepeat, kPolicyClamp, kPolicyNatural };

static int s_active;
static int s_field;     /* 1 = field scene (64x32 BG1/BG2 rings) this frame */
static int s_policy = kPolicyNatural;

static int ParsePolicy(const char *v, int fallback)
{
    if (!v || !v[0]) return fallback;
    if (!strcmp(v, "mirror")) return kPolicyMirror;
    if (!strcmp(v, "repeat")) return kPolicyRepeat;
    if (!strcmp(v, "clamp"))  return kPolicyClamp;
    if (!strcmp(v, "natural")) return kPolicyNatural;
    return fallback;
}


/* --- Object / NPC culling ------------------------------------------------------
 * The game rejects objects outside the 256 px view with `CMP #lim / BCS reject` (unsigned,
 * A = screen X). Before the BCS, clear the carry when A lies in the widened window. */
enum { kCullMargin = 150 };   /* up to 142 px of margin on one side when the view is anchored at a map edge */

static void ClearCarry(CpuState *cpu)
{
    cpu->_flag_C = 0;
    cpu->P = (uint8_t)(cpu->P & ~CPU_P_C);
}
/* $C098F7, $C2AE21: A = x+16-cam, reject if unsigned >= $111. Accept [-M, $111+M). */
static void CullView(CpuState *cpu, uint32_t pc24)
{
    (void)pc24;
    if (!s_active || !s_field || !cpu->_flag_C) return;
    int a = (int16_t)cpu->A;
    if (a >= -kCullMargin && a < 0x111 + kCullMargin) ClearCarry(cpu);
}
/* $C3C867: A = left edge - cam, BCC accepts when < $100. Accept [$100, $100+M). */
static void CullObjRight(CpuState *cpu, uint32_t pc24)
{
    (void)pc24;
    if (!s_active || !s_field || !cpu->_flag_C) return;
    int a = (int16_t)cpu->A;
    if (a >= 0x100 && a < 0x100 + kCullMargin) ClearCarry(cpu);
}
/* $C3C87A (BCS after CMP at C877): A = right edge - cam, BCS rejects when >= $100 (negative = off to the left). */
static void CullObjLeft(CpuState *cpu, uint32_t pc24)
{
    (void)pc24;
    if (!s_active || !s_field || !cpu->_flag_C) return;
    int a = (int16_t)cpu->A;
    if (a < 0 && a >= -kCullMargin) ClearCarry(cpu);
}
/* ROM bank b (0..3F) is reachable as $0b, $8b and $Cb. */
static void AddHook(uint32_t bank, uint32_t pc16, InterpPreOpcodeHook fn)
{
    interp_bridge_add_pre_opcode_hook((bank << 16) | pc16, fn);
    interp_bridge_add_pre_opcode_hook(((0x80u | bank) << 16) | pc16, fn);
    interp_bridge_add_pre_opcode_hook(((0xC0u | bank) << 16) | pc16, fn);
}

static void WsReset(void)
{
    s_active = 0;
    s_policy = kPolicyNatural;
}

static void WsActivate(void)
{
    char buf[32] = {0};
    s_active = 1;
    static int hooks_set;
    if (!hooks_set) {
        hooks_set = 1;
        AddHook(0x00, 0x98F7, CullView);
        AddHook(0x02, 0xAE21, CullView);
        /* $C2:AD7A: twin of AE21 (A = x+16-cam, CMP #$111 / BCS). */
        AddHook(0x02, 0xAD7A, CullView);
        /* OAM part emitters in $C3:C9xx..CCxx: A = part x + 16 (screen), CMP #$110 / BCS drops the
         * part. Without these, NPCs/sprites vanish part by part at the old 4:3 edge although the
         * object list above already accepted them (compare Terranigma's six OAM sites). */
        AddHook(0x03, 0xCA0B, CullView);
        AddHook(0x03, 0xCB32, CullView);
        AddHook(0x03, 0xCC0F, CullView);
        AddHook(0x03, 0xC867, CullObjRight);
        AddHook(0x03, 0xC87A, CullObjLeft);
    }
    if (snes_mod_runtime_feature_option_value_c("illusionoftime.widescreen", "widescreen",
                                                "edge_policy", buf, sizeof buf))
        s_policy = ParsePolicy(buf, kPolicyNatural);
    s_policy = ParsePolicy(getenv("IOT_WS"), s_policy);
}

int IotWsActive(void) { return s_active; }

int IotWsFrameWidth(void)
{
    return s_active ? kIotWsFrameWidth : 256;
}

/* Field scenes: BG1/BG2 are 64x32 tilemaps, WRAM $068A/$068C hold the world camera
 * (equal to the PPU scroll of BG1). Everything else (menus, title, intro) clamps. */
#define LW(a) ((unsigned)(g_ram[(a)] | (g_ram[(a) + 1] << 8)))

static int Signed10(int d)
{
    d &= 1023;
    return d >= 512 ? d - 1024 : d;
}


/* --- Margin columns from the game's own column builder -------------------------------
 * The game streams the 64x32 BG rings only 32 tile columns ahead (exactly the 256 px view), so the
 * 9 margin columns on the east side hold stale ring data. $C2:B6A6 is the game's own column
 * builder: X = layer offset (0 = BG1, 2 = BG2), $18 = world X, $1C = world Y; it fills a WRAM
 * staging buffer ($06B2,X): [dest][32 words] for the left tile column, then [dest][32 words] for
 * the right one, words in ring-row order. We run it on a copy of the CPU for the margin columns,
 * keep the words and restore WRAM, so nothing in the simulation changes. */
#include "cpu_state.h"

enum { kBias = 512, kCacheCols = 128 };
typedef struct { int mx; unsigned key; uint16_t w[2][32]; } ColEntry;
static ColEntry s_cache[2][kCacheCols];
static unsigned s_cache_epoch;
static unsigned s_map_w[2] = { 0xFFFF, 0xFFFF };

static int RunBuilder(int layerOff, unsigned wx, unsigned wy)
{
    CpuState cpu = g_cpu;
    cpu.emulation = 0; cpu.m_flag = 0; cpu.x_flag = 0;
    cpu.P = (uint8_t)(cpu.P & ~0x30);
    cpu.D = 0; cpu.DB = 0; cpu.X = (uint16_t)layerOff; cpu.host_return_valid = 0;
    g_ram[0x18] = (uint8_t)wx; g_ram[0x19] = (uint8_t)(wx >> 8);
    g_ram[0x1C] = (uint8_t)wy; g_ram[0x1D] = (uint8_t)(wy >> 8);
    return interp_bridge_run(&cpu, 0xC2B6A6);
}

/* Fills the cache entry of metatile column mx (16 px) for layer L; WRAM is snapshotted by the caller. */
static void BuildColumn(int L, int mx, unsigned camy, unsigned key)
{
    ColEntry *e = &s_cache[L][mx & (kCacheCols - 1)];
    e->mx = mx; e->key = key;
    memset(e->w, 0, sizeof e->w);
    if (!RunBuilder(L * 2, (unsigned)mx * 16u, camy)) return;
    unsigned base = LW(0x6B2 + L * 2);
    for (int part = 0; part < 2; part++)
        for (int r = 0; r < 32; r++)
            e->w[part][r] = (uint16_t)LW(base + part * 0x42 + 2 + r * 2);
}

static WsShadowSource MarginProvider(void *ctx, uint32_t tx, uint32_t ty, uint16_t *entry)
{
    int L = (int)(intptr_t)ctx;
    int wtx = (int)tx - kBias / 8;
    /* Outside the map the ring only holds stale wrapped content: draw empty tiles instead. */
    if (wtx < 0 || (unsigned)wtx * 8u >= s_map_w[L]) {
        *entry = 0;
        return kWsShadowMarginOverride;
    }
    const ColEntry *e = &s_cache[L][(wtx >> 1) & (kCacheCols - 1)];
    if (e->mx != (wtx >> 1) || e->key != s_cache_epoch) return kWsShadowMiss;
    *entry = e->w[wtx & 1][ty & 31];
    return kWsShadowExact;
}

/* The builder parameters ($0692.., $06B2..) are zero before the game has set up a map. */
static int MapParamsValid(void)
{
    return LW(0x6B2) == 0x3100 && LW(0x6B6) == 0x3184 && LW(0x69A) != 0 && LW(0x69E) != 0 &&
           LW(0x6B4) != 0 && LW(0x6BA) != 0;
}

/* Builds every margin column that is missing for this frame. Only the columns outside the native
 * 256 px view are built (the native ones are correct in VRAM); the whole machine is restored once
 * after all builder runs. */
typedef struct { int L, mx; } PendingCol;
static PendingCol s_pending[2 * 2 * 40];
static int s_pending_n;
static unsigned s_pending_camy;

/* Runs inside RtlGuestScopeRun: the core restores CPU, WRAM, PPU, DMA and the APU/audio ring itself
 * afterwards, so a full snapshot load (which reset the audio every frame while moving) is not needed. */
static bool BuildPendingScope(void *ctx)
{
    (void)ctx;
    for (int i = 0; i < s_pending_n; i++)
        BuildColumn(s_pending[i].L, s_pending[i].mx, s_pending_camy, s_cache_epoch);
    return true;
}

static void PrepareMargins(unsigned camx, unsigned camy)
{
    static unsigned last_camy_bucket = ~0u;
    static int last_frame;
    unsigned bucket = camy >> 4;
    last_frame++;
    if (bucket != last_camy_bucket || (last_frame & 255) == 0) {   /* new row window or slow refresh */
        last_camy_bucket = bucket;
        s_cache_epoch++;
    }
    s_map_w[0] = LW(0x692); s_map_w[1] = LW(0x694);
    int tc = (int)(camx >> 3);
    /* tile ranges [a,b] left and right of the native view, with a little slack for the PPU/world lag */
    const int ranges[2][2] = { { tc - 22, tc + 1 }, { tc + 30, tc + 54 } };   /* up to 142 px + slack per side */
    s_pending_n = 0;
    s_pending_camy = camy;
    for (int L = 0; L < 2; L++)
        for (int r = 0; r < 2; r++) {
            int ta = ranges[r][0] < 0 ? 0 : ranges[r][0];
            for (int mx = ta >> 1; mx <= (ranges[r][1] >> 1); mx++) {
                const ColEntry *e = &s_cache[L][mx & (kCacheCols - 1)];
                if (e->mx == mx && e->key == s_cache_epoch) continue;
                if ((unsigned)mx * 16u >= LW(0x692 + L * 2)) continue;   /* beyond the map: builder may not terminate */
                if (s_pending_n < (int)(sizeof s_pending / sizeof s_pending[0])) {
                    s_pending[s_pending_n].L = L; s_pending[s_pending_n].mx = mx; s_pending_n++;
                }
            }
        }
    if (s_pending_n) RtlGuestScopeRun(BuildPendingScope, NULL, 4000000u);
}

/* Room change detection: the map parameters ($0692.. map size, $06B2.. builder setup) change when a
 * new room is loaded. Until the game has streamed the new room, the margin cache (built from the old
 * room) and the ring contents are stale, which showed up as tile-atlas garbage right of the view in
 * small rooms (church). Drop the cache and fall back to clamp for a short settle window. */
enum { kSettleFrames = 6 };
static int s_settle;

static void TrackRoomChange(void)
{
    unsigned h = 2166136261u;
    for (unsigned a = 0x692; a < 0x6A0; a++) h = (h ^ g_ram[a]) * 16777619u;
    for (unsigned a = 0x6B2; a < 0x6BC; a++) h = (h ^ g_ram[a]) * 16777619u;
    static unsigned last_hash;
    if (h != last_hash) {
        last_hash = h;
        s_cache_epoch++;
        s_settle = kSettleFrames;
    } else if (s_settle > 0) {
        s_settle--;
    }
}

void IotWsApplyPolicy(Ppu *ppu)
{
    if (!s_active) return;
    if (s_policy == kPolicyNatural) {
        TrackRoomChange();
        s_field = (ppu->bgXsc[0] & 3) == 1 && (ppu->bgXsc[1] & 3) == 1 &&
                  abs(Signed10((int)LW(0x68A) - ppu->hScroll[0])) < 64 &&   /* $068A leads the PPU by a few px */
                  MapParamsValid() && s_settle == 0;
        if (s_field) {
            unsigned camx = LW(0x68A);
            PrepareMargins(camx, LW(0x68E));
            for (int L = 0; L < 2; L++) {
                WsShadowSetWorld(L, (uint32_t)((int)camx + kBias + Signed10(ppu->hScroll[L] - (int)camx)),
                                 (uint32_t)ppu->vScroll[L]);
                WsShadowSetScroll(L, ppu->hScroll[L], ppu->vScroll[L]);
                WsShadowSetRetainHistory(L, false);
                WsShadowSetWorldProvider(L, MarginProvider, (void *)(intptr_t)L, false);
            }
            WsShadowFrame(ppu);
            PpuSetWidescreenLayerClamp(ppu, 0x04);   /* BG3 = HUD */
            /* Keep the view inside the map: the margins share one 2*budget allowance, so at a map
             * edge the missing side is shown as extra world on the other side instead of black. */
            {
                const int budget = (kIotWsFrameWidth - 256) / 2;
                int mapw = (int)LW(0x692);
                int px = (int)camx + Signed10(ppu->hScroll[0] - (int)camx);   /* world X of native column 0 */
                int availL = px < 0 ? 0 : px;
                int availR = mapw - 256 - px;
                if (availR < 0) availR = 0;
                int left  = availL < budget + (budget > availR ? budget - availR : 0)
                          ? availL : budget + (budget > availR ? budget - availR : 0);
                int right = availR < budget + (budget > availL ? budget - availL : 0)
                          ? availR : budget + (budget > availL ? budget - availL : 0);
                PpuSetWidescreenViewAnchor(ppu, true);
                PpuSetExtraSideSpace(ppu, left, right, 0);
                /* BG3 (HUD, top lines) stays centred in the frame; it must not slide with the view. */
                PpuSetWidescreenHudSplit(ppu, 127, 1, 255);   /* left_end 0 would disable the split */
            }
            return;
        }
        PpuSetWidescreenViewAnchor(ppu, false);
        PpuSetWidescreenHudSplit(ppu, 0, 0, 0);
        for (int L = 0; L < 2; L++) WsShadowUseVram(L);
        PpuSetWidescreenLayerClamp(ppu, 0x07);
        return;
    }
    switch (s_policy) {
    case kPolicyMirror: PpuSetWidescreenLayerMirror(ppu, 0x07); break;
    case kPolicyRepeat: PpuSetWidescreenLayerRepeat(ppu, 0x07); break;
    default:            PpuSetWidescreenLayerClamp(ppu, 0x07); break;
    }
}

SNES_MOD_CONSTRUCTOR(register_illusionoftime_widescreen)
{
    (void)snes_mod_register_reset_callback(WsReset);
    (void)snes_mod_register_presentation_plugin("illusionoftime.widescreen", WsActivate);
}
