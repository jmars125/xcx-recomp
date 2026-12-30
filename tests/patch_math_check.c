// Standalone verification harness for runtime/patch_math.h.
// Built and invoked by tests/patch_math_test.py with and without -DRT_VLOCALS=1 and with MXCSR FTZ|DAZ off and on.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpu.h"
#include "simd.h"
#include "patch_math.h"

static uint32_t f2u(float x) {
    uint32_t u;
    memcpy(&u, &x, sizeof u);
    return u;
}

static float u2f(uint32_t u) {
    float x;
    memcpy(&x, &u, sizeof x);
    return x;
}

static int set_ftz_daz(int on) {
    unsigned cur = _mm_getcsr();
    unsigned want = (cur & ~0xE040u) | (on ? 0x8040u : 0u);
    _mm_setcsr(want);
    unsigned after = _mm_getcsr();
    if ((after & 0x8040u) != (on ? 0x8040u : 0u)) {
        fprintf(stderr, "FAIL MXCSR FTZ|DAZ mismatch: got 0x%x want on=%d\n", after, on);
        return 1;
    }
    return 0;
}

static int check_oracle(const char *path, int fz, long expected_count) {
    FILE *fp = fopen(path, "r");
    if (!fp) {
        fprintf(stderr, "cannot open oracle %s\n", path);
        return 1;
    }
    int fails = 0;
    long count = 0;
    char line[256];
    int max_step_keep = 0, max_step_gain = 0;
    unsigned worst_keep_d = 0, worst_keep_s = 0, worst_gain_d = 0, worst_gain_s = 0;

    while (fgets(line, sizeof line, fp)) {
        unsigned mode, du, su, lo_u, hi_u, cr_u;
        char extra;
        if (sscanf(line, "%u %x %x %x %x %x %c", &mode, &du, &su, &lo_u, &hi_u, &cr_u, &extra) != 6) {
            fprintf(stderr, "MALFORMED oracle line %ld: %s", count + 1, line);
            fclose(fp);
            return 1;
        }
        float d = u2f(du);
        float s = u2f(su);
        float out = mode == 0 ? rt_ema_keep(d, s) : rt_ema_gain(d, s);
        uint32_t ou = f2u(out);
        count++;

        // Unit-scale passthrough must return exact original bits even for subnormals under FZ=1.
        if (su == 0x3F800000u) {
            if (ou != du) {
                if (fails < 16)
                    fprintf(stderr, "UNIT PASSTHROUGH FAIL fz=%d mode=%u d=%08x got=%08x\n", fz, mode, du, ou);
                fails++;
            }
            continue;
        }

        if (fz) {
            // Strictly subnormal mathematical result: FTZ must flush to +0.
            if (hi_u < 0x00800000u) {
                if (ou != 0x00000000u) {
                    if (fails < 16)
                        fprintf(stderr, "FZ FLUSH FAIL mode=%u d=%08x s=%08x got=%08x [%08x,%08x]\n",
                                mode, du, su, ou, lo_u, hi_u);
                    fails++;
                }
                continue;
            }
            // Boundary straddling subnormal and MIN_NORMAL: allow +0 (flushed down) or hi_u (rounded up).
            if (lo_u < 0x00800000u) {
                if (ou != 0x00000000u && ou != hi_u) {
                    if (fails < 16)
                        fprintf(stderr, "FZ BOUNDARY FAIL mode=%u d=%08x s=%08x got=%08x [%08x,%08x]\n",
                                mode, du, su, ou, lo_u, hi_u);
                    fails++;
                }
                continue;
            }
        }

        // Strict < 1.0 real ULP: out must equal either the floor or ceiling float32 bracketing the exact real value.
        if (ou != lo_u && ou != hi_u) {
            if (fails < 16)
                fprintf(stderr, "ORACLE FAIL fz=%d mode=%u d=%08x s=%08x got=%08x cr=%08x [%08x,%08x]\n",
                        fz, mode, du, su, ou, cr_u, lo_u, hi_u);
            fails++;
        }
        int step = (int)(ou > cr_u ? ou - cr_u : cr_u - ou);
        if (mode == 0 && step > max_step_keep) {
            max_step_keep = step;
            worst_keep_d = du;
            worst_keep_s = su;
        }
        if (mode == 1 && step > max_step_gain) {
            max_step_gain = step;
            worst_gain_d = du;
            worst_gain_s = su;
        }
        if (step > 1) {
            if (fails < 16)
                fprintf(stderr, "STEP>1 FAIL fz=%d mode=%u d=%08x s=%08x got=%08x cr=%08x step=%d\n",
                        fz, mode, du, su, ou, cr_u, step);
            fails++;
        }
    }
    if (ferror(fp)) {
        fprintf(stderr, "read error on oracle %s\n", path);
        fclose(fp);
        return 1;
    }
    fclose(fp);
    if (count <= 0 || (expected_count > 0 && count != expected_count)) {
        fprintf(stderr, "ORACLE COUNT FAIL: read %ld expected %ld\n", count, expected_count);
        return 1;
    }
    printf("oracle fz=%d: %ld vectors, max_step keep=%d (d=%08x s=%08x) gain=%d (d=%08x s=%08x), fails=%d\n",
           fz, count, max_step_keep, worst_keep_d, worst_keep_s, max_step_gain, worst_gain_d, worst_gain_s, fails);
    return fails ? 1 : 0;
}

static int check_bit(const char *label, uint32_t got, uint32_t want) {
    if (got != want) {
        fprintf(stderr, "FAIL %s: got %08x want %08x\n", label, got, want);
        return 1;
    }
    return 0;
}

static int check_edges(int fz) {
    int fails = 0;
    const uint32_t nan_payload = 0x7fc12345u;
    const uint32_t neg_zero = 0x80000000u;
    const uint32_t pos_zero = 0x00000000u;
    const uint32_t pos_inf = 0x7f800000u;
    const uint32_t neg_inf = 0xff800000u;

    // 0-ULP passthrough at scale == 1.0f (including subnormals under FZ=1)
    uint32_t pass_vals[] = {
        pos_zero, neg_zero, 0x00000001u, 0x007fffffu, 0x3dcccccd, 0x3f000000u, 0x3f666666u,
        0x3f800000u, 0x3fc00000u, 0xbf000000u, 0xbf800000u, pos_inf, neg_inf, nan_payload,
    };
    for (size_t i = 0; i < sizeof(pass_vals) / sizeof(pass_vals[0]); i++) {
        uint32_t u = pass_vals[i];
        fails += check_bit("keep s=1", f2u(rt_ema_keep(u2f(u), 1.0f)), u);
        fails += check_bit("gain s=1", f2u(rt_ema_gain(u2f(u), 1.0f)), u);
        RtPairF32 pr = rt_ema_pair(u2f(u), 1.0f);
        fails += check_bit("pair.a s=1", f2u(pr.a), u);
        if (u != nan_payload)
            fails += check_bit("pair.b s=1", f2u(pr.b), f2u(1.0f - u2f(u)));
    }

    // Out-of-range d/g preservation (negative extrapolation, <= 0, >= 1, NaN)
    uint32_t oor_vals[] = {pos_zero, neg_zero, 0xbf000000u, 0xbf800000u, 0x3f800000u, 0x3fc00000u, pos_inf, neg_inf, nan_payload};
    float scales[] = {0.25f, 0.5f, 2.0f, 0.0f, -1.0f, u2f(pos_inf), u2f(neg_inf), u2f(nan_payload)};
    for (size_t i = 0; i < sizeof(oor_vals) / sizeof(oor_vals[0]); i++) {
        uint32_t u = oor_vals[i];
        for (size_t j = 0; j < sizeof(scales) / sizeof(scales[0]); j++) {
            fails += check_bit("keep oor", f2u(rt_ema_keep(u2f(u), scales[j])), u);
            fails += check_bit("gain oor", f2u(rt_ema_gain(u2f(u), scales[j])), u);
            RtPairF32 pr = rt_ema_pair(u2f(u), scales[j]);
            fails += check_bit("pair.a oor", f2u(pr.a), u);
        }
    }

    // Scale edge cases inside (0, 1)
    fails += check_bit("keep s=0", f2u(rt_ema_keep(0.5f, 0.0f)), 0x3f800000u);
    fails += check_bit("keep s=-2", f2u(rt_ema_keep(0.5f, -2.0f)), 0x3f800000u);
    fails += check_bit("keep s=+inf", f2u(rt_ema_keep(0.5f, u2f(pos_inf))), pos_zero);
    fails += check_bit("keep s=-inf", f2u(rt_ema_keep(0.5f, u2f(neg_inf))), 0x3f800000u);
    fails += check_bit("keep s=nan", f2u(rt_ema_keep(0.5f, u2f(nan_payload))), nan_payload);

    fails += check_bit("gain s=0", f2u(rt_ema_gain(0.5f, 0.0f)), pos_zero);
    fails += check_bit("gain s=-2", f2u(rt_ema_gain(0.5f, -2.0f)), pos_zero);
    fails += check_bit("gain s=+inf", f2u(rt_ema_gain(0.5f, u2f(pos_inf))), 0x3f800000u);
    fails += check_bit("gain s=-inf", f2u(rt_ema_gain(0.5f, u2f(neg_inf))), pos_zero);
    fails += check_bit("gain s=nan", f2u(rt_ema_gain(0.5f, u2f(nan_payload))), nan_payload);

    // rt_ema_keep_dt30: unit-scale precedence over clamps + subnormal/extreme edges
    float dt30 = 1.0f / 30.0f;
    float d_cases[] = {0.0f, -0.5f, 0.1f, 0.3f, 0.9f, 1.0f, 1.5f, u2f(nan_payload), u2f(pos_inf), u2f(neg_inf)};
    for (size_t i = 0; i < sizeof(d_cases) / sizeof(d_cases[0]); i++) {
        float w_orig = (d_cases[i] * dt30) * 30.0f;
        fails += check_bit("keep_dt30 30fps w_orig", f2u(rt_ema_keep_dt30(d_cases[i], dt30, w_orig)), f2u(w_orig));
    }
    fails += check_bit("keep_dt30 custom w_orig", f2u(rt_ema_keep_dt30(0.0f, dt30, u2f(0x3dccccce))), 0x3dccccce);
    fails += check_bit("keep_dt30 dt=0", f2u(rt_ema_keep_dt30(0.9f, 0.0f, 0.5f)), pos_zero);
    fails += check_bit("keep_dt30 dt=-0.0", f2u(rt_ema_keep_dt30(0.9f, u2f(neg_zero), 0.5f)), pos_zero);
    fails += check_bit("keep_dt30 dt=-0.1", f2u(rt_ema_keep_dt30(0.9f, -0.1f, 0.5f)), pos_zero);
    fails += check_bit("keep_dt30 dt=nan", f2u(rt_ema_keep_dt30(0.9f, u2f(nan_payload), 0.5f)), pos_zero);
    fails += check_bit("keep_dt30 d=0", f2u(rt_ema_keep_dt30(0.0f, 1.0f / 60.0f, 0.5f)), pos_zero);
    fails += check_bit("keep_dt30 d=-0.5", f2u(rt_ema_keep_dt30(-0.5f, 1.0f / 60.0f, 0.5f)), pos_zero);
    fails += check_bit("keep_dt30 d=nan", f2u(rt_ema_keep_dt30(u2f(nan_payload), 1.0f / 60.0f, 0.5f)), pos_zero);
    fails += check_bit("keep_dt30 d=1.0", f2u(rt_ema_keep_dt30(1.0f, 1.0f / 60.0f, 0.5f)), 0x3f800000u);
    fails += check_bit("keep_dt30 d=1.5", f2u(rt_ema_keep_dt30(1.5f, 1.0f / 60.0f, 0.5f)), 0x3f800000u);
    fails += check_bit("keep_dt30 d=+inf", f2u(rt_ema_keep_dt30(u2f(pos_inf), 1.0f / 60.0f, 0.5f)), 0x3f800000u);
    fails += check_bit("keep_dt30 dt=+inf", f2u(rt_ema_keep_dt30(0.5f, u2f(pos_inf), 0.5f)), pos_zero);
    // Large finite dt where dt * 30.0f overflows to +inf -> 0.0f
    fails += check_bit("keep_dt30 dt=1e38", f2u(rt_ema_keep_dt30(0.5f, 1e38f, 0.5f)), pos_zero);
    // Positive subnormal d = 0x007fffff at 60 fps recovers normal ~sqrt(0x007fffff) = 0x1fffffff even under FZ=1
    fails += check_bit("keep_dt30 subnormal d 60fps",
                       f2u(rt_ema_keep_dt30(u2f(0x007fffffu), 1.0f / 60.0f, 0.0f)), 0x1fffffffu);
    // Extreme hitch dt >= 1.0 stays bounded in (0, 1) and never negative
    float h = rt_ema_keep_dt30(0.9f, 2.0f, 0.0f);
    if (!(h > 0.0f && h < 1.0f)) {
        fprintf(stderr, "FAIL keep_dt30 hitch: %g\n", h);
        fails++;
    }

    // rt_ema_pair exact complement + boundary cases
    RtPairF32 p = rt_ema_pair(0.9f, 0.25f);
    if (f2u(p.b) != f2u(1.0f - p.a) || f2u(p.a) != f2u(rt_ema_keep(0.9f, 0.25f))) {
        fprintf(stderr, "FAIL pair complement\n");
        fails++;
    }
    RtPairF32 p_near1 = rt_ema_pair(0.99999994f, 1.0f / 12.0f);
    fails += check_bit("pair near1.a", f2u(p_near1.a), 0x3f800000u);
    fails += check_bit("pair near1.b", f2u(p_near1.b), pos_zero);
    RtPairF32 p_nan = rt_ema_pair(0.5f, u2f(nan_payload));
    fails += check_bit("pair nan.a", f2u(p_nan.a), nan_payload);
    fails += check_bit("pair nan.b", f2u(p_nan.b), nan_payload);
    RtPairF32 p_s0 = rt_ema_pair(0.5f, 0.0f);
    fails += check_bit("pair s=0.a", f2u(p_s0.a), 0x3f800000u);
    fails += check_bit("pair s=0.b", f2u(p_s0.b), pos_zero);
    RtPairF32 p_sneg = rt_ema_pair(0.5f, -1.0f);
    fails += check_bit("pair s=-1.a", f2u(p_sneg.a), 0x3f800000u);
    fails += check_bit("pair s=-1.b", f2u(p_sneg.b), pos_zero);
    RtPairF32 p_sinf = rt_ema_pair(0.5f, u2f(pos_inf));
    fails += check_bit("pair s=+inf.a", f2u(p_sinf.a), pos_zero);
    fails += check_bit("pair s=+inf.b", f2u(p_sinf.b), 0x3f800000u);
    RtPairF32 p_dneg = rt_ema_pair(-0.5f, 0.25f);
    fails += check_bit("pair d=-0.5.a", f2u(p_dneg.a), f2u(-0.5f));
    fails += check_bit("pair d=-0.5.b", f2u(p_dneg.b), f2u(1.5f));
    RtPairF32 p_d0 = rt_ema_pair(0.0f, 0.25f);
    fails += check_bit("pair d=0.a", f2u(p_d0.a), pos_zero);
    fails += check_bit("pair d=0.b", f2u(p_d0.b), 0x3f800000u);
    RtPairF32 p_d1 = rt_ema_pair(1.0f, 0.25f);
    fails += check_bit("pair d=1.a", f2u(p_d1.a), 0x3f800000u);
    fails += check_bit("pair d=1.b", f2u(p_d1.b), pos_zero);
    RtPairF32 p_dnan = rt_ema_pair(u2f(nan_payload), 0.25f);
    fails += check_bit("pair d=nan.a", f2u(p_dnan.a), nan_payload);
    if (p_dnan.b == p_dnan.b) {
        fprintf(stderr, "FAIL pair d=nan.b not NaN: %08x\n", f2u(p_dnan.b));
        fails++;
    }

    // Monotonicity & multi-step convergence across all rates (including non-multiples 73, 144, 165)
    float prev = 0.0f;
    for (int i = 1; i < 64; i++) {
        float d = (float)i / 64.0f;
        float k = rt_ema_keep(d, 0.25f);
        float g = rt_ema_gain(d, 0.25f);
        if (!(k > prev && k > d && k < 1.0f)) {
            fprintf(stderr, "FAIL keep monotonic d=%g k=%g prev=%g\n", d, k, prev);
            fails++;
        }
        if (!(g > 0.0f && g < d)) {
            fprintf(stderr, "FAIL gain bounds d=%g g=%g\n", d, g);
            fails++;
        }
        prev = k;
    }
    int fps_list[] = {60, 73, 90, 120, 144, 165, 240, 360};
    const double target_1s = 1.0 / 1073741824.0;   // exact 0.5^30 after 1 second
    for (size_t i = 0; i < sizeof(fps_list) / sizeof(fps_list[0]); i++) {
        int fps = fps_list[i];
        float s = 30.0f / (float)fps;
        float k = rt_ema_keep(0.5f, s);
        double acc = 1.0;
        for (int step = 0; step < fps; step++) acc *= (double)k;
        double rel = (acc > target_1s ? acc - target_1s : target_1s - acc) / target_1s;
        if (rel > 1e-4) {
            fprintf(stderr, "FAIL convergence fps=%d acc=%.12g target=%.12g rel=%g\n", fps, acc, target_1s, rel);
            fails++;
        }
    }

    // FP_SETS state isolation check (both RT_VLOCALS and plain c->v modes; verifies bits 32..127 cleared)
    Cpu c_raw;
    memset(&c_raw, 0, sizeof c_raw);
    Cpu *const c = rt_cpu_rebase(&c_raw);
    c->nzcv = 0xA0000000ull;
    c->fpsr = 0x0000001Full;
    u128 canary = ((u128)0xDEADBEEFCAFEBABEull << 64) | 0x1122334400000000ull;
    c->v[2] = canary | f2u(0.5f);
    c->v[3] = canary | f2u(0.25f);
    c->v[4] = canary | f2u(0.75f);
    c->v[5] = canary | 0x1234u;
    uint32_t slot = f2u(0.25f);
#ifdef RT_VLOCALS
    const unsigned VMASK = (1u << 2) | (1u << 3) | (1u << 4);
    u128 vr[32];
    unsigned vd_ = 0, *const vdp = &vd_;
    char *vb_ = (char *)c->v + 128;
    __asm__("" : "+r"(vb_));
    VSYNC_IN(2); VSYNC_IN(3); VSYNC_IN(4);
#endif
    FP_SETS(2, rt_ema_keep(VSF32(2), rt_patch_load_f32((uint64_t)(uintptr_t)&slot)));
    { RtPairF32 _r = rt_ema_pair(VSF32(3), rt_patch_load_f32((uint64_t)(uintptr_t)&slot)); FP_SETS(3, _r.a); FP_SETS(4, _r.b); }
#ifdef RT_VLOCALS
    VSYNC_OUT_D(2); VSYNC_OUT_D(3); VSYNC_OUT_D(4);
#endif
    if ((c->v[2] >> 32) != 0 || (c->v[3] >> 32) != 0 || (c->v[4] >> 32) != 0) {
        fprintf(stderr, "FAIL FP_SETS did not clear upper 96 bits\n");
        fails++;
    }
    if (c->v[5] != (canary | 0x1234u) || c->nzcv != 0xA0000000ull || c->fpsr != 0x0000001Full) {
        fprintf(stderr, "FAIL unrelated state modified\n");
        fails++;
    }
    if (f2u(u2f((uint32_t)c->v[2])) != f2u(rt_ema_keep(0.5f, 0.25f))) {
        fprintf(stderr, "FAIL keep state mismatch\n");
        fails++;
    }
    if (f2u(u2f((uint32_t)c->v[3])) != f2u(rt_ema_keep(0.25f, 0.25f)) ||
        f2u(u2f((uint32_t)c->v[4])) != f2u(1.0f - rt_ema_keep(0.25f, 0.25f))) {
        fprintf(stderr, "FAIL pair state mismatch\n");
        fails++;
    }
    // Pair aliasing where destination register IS the scale register (sK = s3, scale = s3)
    c->v[2] = canary | f2u(0.75f);
    c->v[3] = canary | f2u(0.25f);
    c->v[4] = canary | f2u(0.5f);
#ifdef RT_VLOCALS
    VSYNC_IN(2); VSYNC_IN(3); VSYNC_IN(4);
#endif
    { RtPairF32 _r = rt_ema_pair(VSF32(2), VSF32(3)); FP_SETS(3, _r.a); FP_SETS(4, _r.b); }
#ifdef RT_VLOCALS
    VSYNC_OUT_D(3); VSYNC_OUT_D(4);
#endif
    if ((c->v[3] >> 32) != 0 || (c->v[4] >> 32) != 0) {
        fprintf(stderr, "FAIL pair scale-alias did not clear upper 96 bits\n");
        fails++;
    }
    if (f2u(u2f((uint32_t)c->v[3])) != f2u(rt_ema_keep(0.75f, 0.25f)) ||
        f2u(u2f((uint32_t)c->v[4])) != f2u(1.0f - rt_ema_keep(0.75f, 0.25f))) {
        fprintf(stderr, "FAIL pair scale-alias mismatch\n");
        fails++;
    }

    printf("edges fz=%d: fails=%d\n", fz, fails);
    return fails ? 1 : 0;
}

static int gcd_int(int a, int b) {
    while (b != 0) {
        int t = a % b;
        a = b;
        b = t;
    }
    return a;
}

static int is_finite_d(double x) {
    return x == x && (x - x) == 0.0;
}

// Strict IEEE-754 sqrt for test oracle / error measurement: propagates NaN and negative inputs (never masks to 0).
static double test_sqrt_strict(double x) {
    double r;
#if defined(__AVX__)
    __asm__("vsqrtsd %1, %1, %0" : "=x"(r) : "x"(x));
#elif defined(__SSE2__)
    __asm__("sqrtsd %1, %0" : "=x"(r) : "x"(x));
#else
    if (!(x >= 0.0)) return 0.0 / 0.0;
    if (x == 0.0) return 0.0;
    r = x > 1.0 ? x : 1.0;
    for (int i = 0; i < 64; i++) {
        double next = 0.5 * (r + x / r);
        if (next == r) break;
        r = next;
    }
#endif
    return r;
}

static void nlerp_step_2d(double *ux, double *uy, float g) {
    double nx = *ux + (double)g * (1.0 - *ux);
    double ny = *uy + (double)g * (0.0 - *uy);
    double norm2 = nx * nx + ny * ny;
    double inv = 1.0 / test_sqrt_strict(norm2);
    *ux = nx * inv;
    *uy = ny * inv;
}

static int check_nlerp(int fz) {
    int fails = 0;
    const uint32_t nan_payload = 0x7fc12345u;
    const uint32_t neg_zero = 0x80000000u;
    const uint32_t pos_zero = 0x00000000u;
    const uint32_t pos_inf = 0x7f800000u;
    const uint32_t neg_inf = 0xff800000u;

    // 1. 0-ULP passthrough at scale == 1.0f (including subnormals under FZ=1, <=0, >=1, inf, NaN)
    uint32_t pass_vals[] = {
        pos_zero, neg_zero, 0x00000001u, 0x007fffffu, 0x3dcccccd, 0x3f000000u, 0x3f666666u,
        0x3f800000u, 0x3fc00000u, 0xbf000000u, 0xbf800000u, pos_inf, neg_inf, nan_payload,
    };
    float chords_pass[] = {0.0f, 1.0f, 2.0f, 3.0f, -1.0f, u2f(nan_payload)};
    for (size_t i = 0; i < sizeof(pass_vals) / sizeof(pass_vals[0]); i++) {
        for (size_t j = 0; j < sizeof(chords_pass) / sizeof(chords_pass[0]); j++) {
            fails += check_bit("nlerp s=1", f2u(rt_nlerp_gain(u2f(pass_vals[i]), chords_pass[j], 1.0f)), pass_vals[i]);
        }
    }

    // 2. Out-of-range g preservation
    uint32_t oor_vals[] = {pos_zero, neg_zero, 0xbf000000u, 0x3f800000u, 0x3fc00000u, pos_inf, neg_inf, nan_payload};
    float scales_edge[] = {0.25f, 0.5f, 2.0f, 0.0f, -1.0f, u2f(pos_inf), u2f(neg_inf), u2f(nan_payload)};
    for (size_t i = 0; i < sizeof(oor_vals) / sizeof(oor_vals[0]); i++) {
        for (size_t j = 0; j < sizeof(scales_edge) / sizeof(scales_edge[0]); j++) {
            fails += check_bit("nlerp oor", f2u(rt_nlerp_gain(u2f(oor_vals[i]), 1.4f, scales_edge[j])), oor_vals[i]);
        }
    }

    // 3. Scale edge cases inside g in (0, 0.35], including antipodal d == 2.0f
    float d_edges[] = {0.0f, 1.0f, 2.0f, 2.005f};
    for (size_t j = 0; j < sizeof(d_edges) / sizeof(d_edges[0]); j++) {
        float d = d_edges[j];
        fails += check_bit("nlerp s=0", f2u(rt_nlerp_gain(0.1f, d, 0.0f)), pos_zero);
        fails += check_bit("nlerp s=-2", f2u(rt_nlerp_gain(0.1f, d, -2.0f)), pos_zero);
        fails += check_bit("nlerp s=-inf", f2u(rt_nlerp_gain(0.1f, d, u2f(neg_inf))), pos_zero);
        fails += check_bit("nlerp s=+inf", f2u(rt_nlerp_gain(0.1f, d, u2f(pos_inf))), 0x3f800000u);
        fails += check_bit("nlerp s=nan", f2u(rt_nlerp_gain(0.1f, d, u2f(nan_payload))), nan_payload);
    }

    // 4. Positive subnormal g recovers normal float32 at scale == 2.0f even under MXCSR.DAZ = 1
    fails += check_bit("nlerp subnormal g s=2",
                       f2u(rt_nlerp_gain(u2f(0x007fffffu), 1.5f, 2.0f)),
                       f2u(rt_ema_gain(u2f(0x007fffffu), 2.0f)));

    // 5. Small-chord limit matches rt_ema_gain within 1 ULP; antipodal clamp d in (2.0, 2.01] matches d == 2.0
    float g_small[] = {0.03f, 0.10f, 0.20f, 0.35f};
    float s_small[] = {0.25f, 0.5f, 2.0f, 5.0f};
    for (size_t i = 0; i < sizeof(g_small) / sizeof(g_small[0]); i++) {
        for (size_t j = 0; j < sizeof(s_small) / sizeof(s_small[0]); j++) {
            uint32_t u_ema = f2u(rt_ema_gain(g_small[i], s_small[j]));
            uint32_t u_d0 = f2u(rt_nlerp_gain(g_small[i], 0.0f, s_small[j]));
            uint32_t u_dn0 = f2u(rt_nlerp_gain(g_small[i], u2f(neg_zero), s_small[j]));
            uint32_t diff0 = u_d0 > u_ema ? u_d0 - u_ema : u_ema - u_d0;
            if (diff0 > 1u || u_dn0 != u_d0) {
                fprintf(stderr, "FAIL nlerp d=0 g=%g s=%g: got=%08x ema=%08x dn0=%08x\n",
                        g_small[i], s_small[j], u_d0, u_ema, u_dn0);
                fails++;
            }
            uint32_t u_d2 = f2u(rt_nlerp_gain(g_small[i], 2.0f, s_small[j]));
            uint32_t u_d2c = f2u(rt_nlerp_gain(g_small[i], 2.005f, s_small[j]));
            fails += check_bit("nlerp d=2.005 clamp", u_d2c, u_d2);
        }
    }

    // 6. Out-of-domain chords and gains fall back bit-for-bit to rt_ema_gain (including d == 2.0f)
    float bad_chords[] = {-0.01f, 2.02f, 5.0f, u2f(pos_inf), u2f(neg_inf), u2f(nan_payload)};
    for (size_t i = 0; i < sizeof(bad_chords) / sizeof(bad_chords[0]); i++) {
        fails += check_bit("nlerp bad chord",
                           f2u(rt_nlerp_gain(0.1f, bad_chords[i], 0.25f)),
                           f2u(rt_ema_gain(0.1f, 0.25f)));
    }
    float hi_gains[] = {0.36f, 0.5f, 0.8f};
    for (size_t i = 0; i < sizeof(hi_gains) / sizeof(hi_gains[0]); i++) {
        fails += check_bit("nlerp hi gain fallback d=1.5",
                           f2u(rt_nlerp_gain(hi_gains[i], 1.5f, 0.25f)),
                           f2u(rt_ema_gain(hi_gains[i], 0.25f)));
        fails += check_bit("nlerp hi gain fallback d=2.0",
                           f2u(rt_nlerp_gain(hi_gains[i], 2.0f, 0.25f)),
                           f2u(rt_ema_gain(hi_gains[i], 0.25f)));
    }
    // High-g / near-180 two-step accuracy (regression for rt_pm_log_series range reduction)
    fails += check_bit("nlerp s=2 exact g=0.3494 d=1.9984",
                       f2u(rt_nlerp_gain(0.349399984f, 1.99839997f, 2.0f)),
                       0x3ee19762u);

    // 7. Monotonically non-decreasing float32 output across scales in the cubic domain + antipodal non-zero check
    float mono_scales[] = {0.05f, 0.25f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 2.5f, 5.0f, 20.0f, 24.0f, 100.0f, u2f(pos_inf)};
    float mono_ds[] = {0.0f, 0.5f, 1.4f, 1.95f, 2.0f};
    float mono_gs[] = {0.03f, 0.10f, 0.20f, 0.35f};
    for (size_t gi = 0; gi < sizeof(mono_gs) / sizeof(mono_gs[0]); gi++) {
        for (size_t di = 0; di < sizeof(mono_ds) / sizeof(mono_ds[0]); di++) {
            float prev = 0.0f;
            for (size_t si = 0; si < sizeof(mono_scales) / sizeof(mono_scales[0]); si++) {
                float s = mono_scales[si];
                float v = rt_nlerp_gain(mono_gs[gi], mono_ds[di], s);
                if (!(v >= prev && v > 0.0f && v <= 1.0f)) {
                    fprintf(stderr, "FAIL nlerp mono g=%g d=%g s=%g v=%g prev=%g\n",
                            mono_gs[gi], mono_ds[di], s, v, prev);
                    fails++;
                }
                // Antipodal u = (-1, 0), t = (1, 0): |u + v*(t - u)| = |1 - 2*v| stays well above 1e-6f
                if (mono_ds[di] == 2.0f) {
                    float rem = 1.0f - 2.0f * v;
                    if (rem < 0.0f) rem = -rem;
                    if (rem < 1.5e-5f) {
                        fprintf(stderr, "FAIL nlerp antipodal near-zero vector g=%g s=%g v=%08x rem=%g\n",
                                mono_gs[gi], s, f2u(v), rem);
                        fails++;
                    }
                }
                prev = v;
            }
        }
    }

    // 8. 2-step identity at scale == 2.0f and multi-step 30 vs high-FPS angular accuracy (0.1..179.99 deg)
    // Unit vectors parameterized by chord d = 2*sin(theta/2): ux = 1 - d^2/2, uy = sqrt(1 - ux^2) (no <math.h>).
    float test_ds[] = {0.00175f, 0.261f, 0.765f, 1.4142135f, 1.7320508f, 1.9318517f, 1.9828897f, 1.9980964f, 1.9999985f};
    float test_gs[] = {0.03f, 0.07f, 0.10f, 0.13f, 0.20f};
    int fps_list[] = {60, 73, 90, 120, 144, 240};
    const double rad_per_deg = 3.14159265358979323846 / 180.0;
    double max_err_13 = 0.0, max_err_20 = 0.0, max_err_s2 = 0.0;

    for (size_t gi = 0; gi < sizeof(test_gs) / sizeof(test_gs[0]); gi++) {
        float g = test_gs[gi];
        for (size_t di = 0; di < sizeof(test_ds) / sizeof(test_ds[0]); di++) {
            double d0 = (double)test_ds[di];
            double ux0 = 1.0 - 0.5 * d0 * d0;
            double uy0 = test_sqrt_strict(1.0 - ux0 * ux0);

            // scale == 2.0 2-step identity
            double rx = ux0, ry = uy0, sx = ux0, sy = uy0;
            nlerp_step_2d(&rx, &ry, g);
            nlerp_step_2d(&rx, &ry, g);
            float gs2 = rt_nlerp_gain(g, (float)d0, 2.0f);
            nlerp_step_2d(&sx, &sy, gs2);
            double sq_s2 = (sx - rx) * (sx - rx) + (sy - ry) * (sy - ry);
            double err_s2_deg = test_sqrt_strict(sq_s2) / rad_per_deg;
            if (!is_finite_d(sx) || !is_finite_d(sy) || !is_finite_d(sq_s2) || !is_finite_d(err_s2_deg)) {
                fprintf(stderr, "FAIL nlerp s=2 non-finite g=%g d0=%g gs2=%g\n", g, d0, gs2);
                fails++;
            } else if (err_s2_deg > max_err_s2) {
                max_err_s2 = err_s2_deg;
            }

            for (size_t fi = 0; fi < sizeof(fps_list) / sizeof(fps_list[0]); fi++) {
                int fps = fps_list[fi];
                int g_div = gcd_int(fps, 30);
                int ref_steps = 30 / g_div;
                int hi_steps = fps / g_div;
                int chunks = 24 / ref_steps;
                if (chunks < 1) chunks = 1;
                float s = 30.0f / (float)fps;

                double ux_ref = ux0, uy_ref = uy0;
                double ux_hi = ux0, uy_hi = uy0;
                for (int ch = 0; ch < chunks; ch++) {
                    for (int r = 0; r < ref_steps; r++) nlerp_step_2d(&ux_ref, &uy_ref, g);
                    for (int h = 0; h < hi_steps; h++) {
                        double dx = 1.0 - ux_hi;
                        double dy = -uy_hi;
                        float d_cur = (float)test_sqrt_strict(dx * dx + dy * dy);
                        nlerp_step_2d(&ux_hi, &uy_hi, rt_nlerp_gain(g, d_cur, s));
                    }
                    double sq_err = (ux_hi - ux_ref) * (ux_hi - ux_ref) + (uy_hi - uy_ref) * (uy_hi - uy_ref);
                    double err_deg = test_sqrt_strict(sq_err) / rad_per_deg;
                    if (!is_finite_d(ux_hi) || !is_finite_d(uy_hi) || !is_finite_d(sq_err) || !is_finite_d(err_deg)) {
                        fprintf(stderr, "FAIL nlerp non-finite g=%g d0=%g fps=%d\n", g, d0, fps);
                        fails++;
                    } else {
                        if (g <= 0.13f && err_deg > max_err_13) max_err_13 = err_deg;
                        if (err_deg > max_err_20) max_err_20 = err_deg;
                    }
                }
            }
        }
    }
    // 8b. Multi-second temporal convergence at 179.95 deg and 179.99 deg (including non-integer ratios 73, 144 fps)
    {
        double near_eps_deg[] = {0.05, 0.01};
        float near_gs[] = {0.10f, 0.13f};
        int near_fps[] = {60, 73, 120, 144, 240};
        for (size_t ei = 0; ei < sizeof(near_eps_deg) / sizeof(near_eps_deg[0]); ei++) {
            double eps = near_eps_deg[ei] * rad_per_deg;
            double uy0 = eps - (eps * eps * eps) / 6.0;
            double ux0 = -test_sqrt_strict(1.0 - uy0 * uy0);
            for (size_t gi = 0; gi < sizeof(near_gs) / sizeof(near_gs[0]); gi++) {
                float g = near_gs[gi];
                for (size_t fi = 0; fi < sizeof(near_fps) / sizeof(near_fps[0]); fi++) {
                    int fps = near_fps[fi];
                    int g_div = gcd_int(fps, 30);
                    int ref_steps = 30 / g_div;
                    int hi_steps = fps / g_div;
                    int chunks = (72 + ref_steps - 1) / ref_steps;
                    float s = 30.0f / (float)fps;
                    double ux_ref = ux0, uy_ref = uy0, ux_hi = ux0, uy_hi = uy0;
                    for (int ch = 0; ch < chunks; ch++) {
                        for (int r = 0; r < ref_steps; r++) nlerp_step_2d(&ux_ref, &uy_ref, g);
                        for (int h = 0; h < hi_steps; h++) {
                            double dx = 1.0 - ux_hi, dy = -uy_hi;
                            float d_cur = (float)test_sqrt_strict(dx * dx + dy * dy);
                            nlerp_step_2d(&ux_hi, &uy_hi, rt_nlerp_gain(g, d_cur, s));
                        }
                        double sq_err = (ux_hi - ux_ref) * (ux_hi - ux_ref) + (uy_hi - uy_ref) * (uy_hi - uy_ref);
                        double err_deg = test_sqrt_strict(sq_err) / rad_per_deg;
                        if (!(err_deg < 0.015)) {
                            fprintf(stderr, "FAIL nlerp near-anti eps=%g g=%g fps=%d ch=%d err=%.6f deg\n",
                                    near_eps_deg[ei], g, fps, ch, err_deg);
                            fails++;
                        }
                    }
                }
            }
        }
    }
    if (max_err_s2 > 0.001) {
        fprintf(stderr, "FAIL nlerp s=2 err=%.6f deg > 0.001\n", max_err_s2);
        fails++;
    }
    if (max_err_13 > 0.002) {
        fprintf(stderr, "FAIL nlerp g<=0.13 err=%.6f deg > 0.002\n", max_err_13);
        fails++;
    }
    if (max_err_20 > 0.02) {
        fprintf(stderr, "FAIL nlerp g<=0.20 err=%.6f deg > 0.02\n", max_err_20);
        fails++;
    }

    // 9. FP_SETS state isolation (s2 = nlerp_gain(s2, s0, p+0x4c), matching main+0xa9c44)
    Cpu c_raw;
    memset(&c_raw, 0, sizeof c_raw);
    Cpu *const c = rt_cpu_rebase(&c_raw);
    c->nzcv = 0x60000000ull;
    c->fpsr = 0x0000000Au;
    u128 canary = ((u128)0xDEADBEEFCAFEBABEull << 64) | 0x1122334400000000ull;
    c->v[0] = canary | f2u(1.9318517f);
    c->v[2] = canary | f2u(0.10f);
    c->v[4] = canary | 0x5678u;
    uint32_t slot = f2u(0.25f);
#ifdef RT_VLOCALS
    const unsigned VMASK = (1u << 0) | (1u << 2);
    u128 vr[32];
    unsigned vd_ = 0, *const vdp = &vd_;
    char *vb_ = (char *)c->v + 128;
    __asm__("" : "+r"(vb_));
    VSYNC_IN(0); VSYNC_IN(2);
#endif
    FP_SETS(2, rt_nlerp_gain(VSF32(2), VSF32(0), rt_patch_load_f32((uint64_t)(uintptr_t)&slot)));
#ifdef RT_VLOCALS
    VSYNC_OUT_D(0); VSYNC_OUT_D(2);
#endif
    if ((c->v[2] >> 32) != 0) {
        fprintf(stderr, "FAIL nlerp FP_SETS did not clear upper 96 bits\n");
        fails++;
    }
    if (c->v[0] != (canary | f2u(1.9318517f)) || c->v[4] != (canary | 0x5678u) ||
        c->nzcv != 0x60000000ull || c->fpsr != 0x0000000Au) {
        fprintf(stderr, "FAIL nlerp modified unrelated state\n");
        fails++;
    }
    fails += check_bit("nlerp FP_SETS result", (uint32_t)c->v[2], f2u(rt_nlerp_gain(0.10f, 1.9318517f, 0.25f)));

    printf("nlerp fz=%d: max_err(s=2)=%.6f deg, max_err(g<=0.13)=%.6f deg, max_err(g<=0.20)=%.6f deg, fails=%d\n",
           fz, max_err_s2, max_err_13, max_err_20, fails);
    return fails ? 1 : 0;
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: %s <0|1 ftz_daz> <oracle_file> <expected_count>\n", argv[0]);
        return 2;
    }
    int fz = atoi(argv[1]);
    long expected = strtol(argv[3], NULL, 10);
    if (set_ftz_daz(fz)) return 1;
    int rc = check_oracle(argv[2], fz, expected);
    rc |= check_edges(fz);
    rc |= check_nlerp(fz);
    return rc;
}
