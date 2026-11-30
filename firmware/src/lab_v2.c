/*
 * AKASO V50 Pro V6 — Lab Firmware v2 (TJT12052018_L2)
 *
 * Continuous 12-bit Bayer RAW video streamer + manual Exposure (Shutter & ISO)
 * + mid-take exposure step + per-frame millisecond timestamps + live ICG-20660 gyro.
 *
 * Compiled with:
 *   clang --target=armv7a-none-eabi -marm -mcpu=cortex-a7 -O2 -Os \
 *         -ffreestanding -fno-pic -fno-builtin -fno-stack-protector -c
 * Linked & injected into dead .text cave 0x40026700..0x40026c08 (1288 bytes).
 * Writable BSS state lives in dead TestBench BSS 0x40902a48..0x40902a90 (72 bytes).
 */

#include <stdint.h>

/* ---- Verified V6_181205 (TJT12052018_V6) firmware addresses ---- */
#define FN_FS_OPEN          ((uint32_t (*)(const char *, uint32_t))0x405C1FB0)
#define FN_FS_READ          ((uint32_t (*)(uint32_t, void *, uint32_t))0x405C2004)
#define FN_FS_SEEK64        ((uint32_t (*)(uint32_t, uint64_t, uint32_t))0x405C2070)
#define FN_FS_WRITE         ((uint32_t (*)(uint32_t, const void *, uint32_t))0x405C232C)
#define FN_FS_CLOSE         ((uint32_t (*)(uint32_t))0x405C1F38)
#define FN_FS_SIMPLE_WRITE  ((uint32_t (*)(const char *, const void *, uint32_t))0x405C238C)
#define FN_OS_TIME_GET      ((uint32_t (*)(void))0x4066B4C8)
#define FN_TIME_DELAY       ((void (*)(uint32_t, uint32_t))0x4043D194)
#define FN_AE_MODE_SET      ((uint32_t (*)(uint32_t, uint32_t))0x40442AEC)
#define FN_PV_EXP_AGC_SET   ((void (*)(int32_t, int32_t, int32_t))0x401D6660)
#define FN_SEN_EXP_GET      ((int32_t (*)(uint32_t))0x40566954)
#define FN_SEN_AGC_GET      ((uint32_t (*)(uint32_t))0x40566968)
#define FN_GYRO_INIT        ((void (*)(void))0x401D9FA0)
#define FN_GYRO_READ        ((void (*)(int16_t *, int16_t *, int16_t *, int16_t *))0x401DA104)
#define FN_CMD_PVRAW        ((void (*)(int32_t, char **))0x404013C8)
#define FN_SD_CLK_GET       ((uint32_t (*)(void))0x405F9A40)
#define FN_SD_CLK_SET       ((uint32_t (*)(uint32_t))0x405FA824)
#define FN_SD_BUS_CFG       ((void (*)(volatile void *, int32_t, int32_t, int32_t))0x4059ED40)
#define FN_SD_CMD19_TUNE    ((uint32_t (*)(volatile void *))0x4059DF40)
#define FN_SD_CMD19_ONE     ((uint32_t (*)(volatile void *, uint32_t))0x405A4414)
#define FN_SD_LOCK          ((void (*)(uint32_t))0x405AAF0C)
#define FN_SD_TO_GET        ((uint32_t (*)(void))0x4063BEE4)
#define FN_SD_TO_SET        ((void (*)(uint32_t))0x4063BEC8)
#define FN_SD_TX_INV        ((void (*)(uint32_t))0x4063FCE0)
#define FN_SD_DRV_SET       ((void (*)(uint32_t))0x4063EBCC)
#define FN_SD_PHASE_SET     ((void (*)(uint32_t))0x4063FCCC)
#define FN_OS_MEM_ALLOC     ((void *(*)(uint32_t))0x4066AB88)
#define FN_OS_MEM_FREE      ((void (*)(void *))0x4066AC4C)

#define PTR_SD_CARD0        ((volatile uint8_t *)0x40A5A4D8)
#define PTR_SD_DMA_MAX_SEC  ((volatile uint32_t *)0x408F02A4) /* default 2048 = 1 MB */
#define PTR_PVRAW_DISK      ((volatile uint8_t *)0x408C722C)
#define PTR_PVRAW_REQ_NUM   ((volatile uint32_t *)0x4092D43C) /* 0x4092d418 + 0x24 */

/* Dead TestBench BSS (0x40902a48..0x40902a90, 72 bytes, zero-init at boot) */
typedef struct {
    uint32_t active;       /* 1 while RAW video take is running */
    uint32_t stop_req;     /* 1 if user pressed Shutter again to stop early */
    uint32_t fd;           /* Open RVD file handle */
    uint32_t saved_frames; /* Frames written in current take */
    uint32_t req_frames;   /* Requested frame count */
    uint32_t ae_mode;      /* 0 = manual, 1 = auto */
    int32_t  exp1;         /* Shutter expIdx (APEX Tv*16: 80=1/32s, 112=1/128s, 144=1/512s) */
    int32_t  iso;          /* ISO agcIdx (0=100, 16=200, 32=400, 48=800, 64=1600) */
    uint32_t step_at;      /* Frame index to step exposure to exp2 (0 = off) */
    int32_t  exp2;         /* Second shutter expIdx after step_at */
    uint32_t keep_manual;  /* 1 = keep manual AE after take ends; 0 = restore AE */
    uint32_t gyro_ready;   /* 1 once ICG-20660 gyro has been initialized */
    uint32_t bench_mode;   /* 1 = run SD clock/RAM/speed probe -> D:\LAB_SD.BIN */
} LabState;

#define LAB_STATE ((volatile LabState *)0x40902A48)

typedef struct {
    char     magic[8];     /* "V50LAB02" */
    char     build[16];    /* "TJT12052018_L3\0\0" */
    uint32_t req_frames;
    uint32_t ae_mode;
    int32_t  exp1;
    int32_t  iso;
    uint32_t step_at;
    int32_t  exp2;
    uint32_t frame_bytes;
    uint32_t reserved[3];
} RvdFileHeader;           /* 64 bytes */

typedef struct {
    char     magic[4];     /* "FRM0" */
    uint32_t frame_idx;
    uint32_t timestamp_ms;
    uint32_t frame_bytes;
    int32_t  live_exp;
    int32_t  live_agc;
    int16_t  gx;
    int16_t  gy;
    int16_t  gz;
    uint16_t flags;        /* bit 0: stepped to exp2 on this frame */
} RvdFrameHeader;          /* 32 bytes */

_Static_assert(sizeof(RvdFileHeader) == 64, "RvdFileHeader size");
_Static_assert(sizeof(RvdFrameHeader) == 32, "RvdFrameHeader size");

/* ---- Minimal helpers (avoid libc / division helpers) ---- */
static int32_t parse_int(const char *p) {
    int32_t neg = 0;
    int32_t val = 0;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '-') { neg = 1; p++; }
    while (*p >= '0' && *p <= '9') {
        val = val * 10 + (*p - '0');
        p++;
    }
    return neg ? -val : val;
}

static void u32_to_dec(uint32_t v, char *out) {
    char tmp[12];
    int n = 0;
    if (v == 0) {
        out[0] = '0';
        out[1] = 0;
        return;
    }
    while (v > 0 && n < 10) {
        uint32_t q = 0;
        while (v >= 10) { v -= 10; q++; }
        tmp[n++] = (char)('0' + v);
        v = q;
    }
    for (int i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    out[n] = 0;
}

static void copy_bytes(char *dst, const char *src, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) dst[i] = src[i];
}

static void format_take_path(uint32_t idx, char *out) {
    copy_bytes(out, "D:\\LAB_000.RVD", 15);
    uint32_t d0 = 0, d1 = 0;
    while (idx >= 100) { idx -= 100; d0++; }
    while (idx >= 10)  { idx -= 10;  d1++; }
    out[7] = (char)('0' + d0);
    out[8] = (char)('0' + d1);
    out[9] = (char)('0' + idx);
}

static void parse_config(const char *buf, uint32_t len, volatile LabState *st) {
    st->req_frames  = 30;
    st->ae_mode     = 1;
    st->exp1        = 112;
    st->iso         = 16;
    st->step_at     = 0;
    st->exp2        = 112;
    st->keep_manual = 0;
    st->bench_mode  = 0;

    uint32_t i = 0;
    while (i < len) {
        while (i < len && (buf[i] <= ' ')) i++;
        if (i >= len) break;
        const char *line = &buf[i];
        uint32_t eq = 0;
        while (i + eq < len && buf[i + eq] != '=' && buf[i + eq] != '\n') eq++;
        if (i + eq < len && buf[i + eq] == '=') {
            int32_t v = parse_int(line + eq + 1);
            char c0 = line[0], c1 = line[1];
            if      (c0 == 'F')                 st->req_frames  = (uint32_t)v;
            else if (c0 == 'A')                 st->ae_mode     = (uint32_t)v;
            else if (c0 == 'E' && eq == 3)      st->exp1        = v;
            else if (c0 == 'E' && eq == 4)      st->exp2        = v;
            else if (c0 == 'I')                 st->iso         = v;
            else if (c0 == 'S')                 st->step_at     = (uint32_t)v;
            else if (c0 == 'K')                 st->keep_manual = (uint32_t)v;
            else if (c0 == 'B' && c1 == 'E')    st->bench_mode  = (uint32_t)v;
        }
        while (i < len && buf[i] != '\n') i++;
    }
    if (st->req_frames < 1)   st->req_frames = 1;
    if (st->req_frames > 999) st->req_frames = 999;
}

static uint32_t bench_write_chunks(void *buf, uint32_t total_bytes, uint32_t chunk_bytes) {
    uint32_t tfd = FN_FS_OPEN("D:\\LAB_TST.BIN", 0x24);
    if (!tfd) return 0;
    uint32_t t0 = FN_OS_TIME_GET();
    uint32_t rem = total_bytes;
    while (rem >= chunk_bytes) {
        FN_FS_WRITE(tfd, buf, chunk_bytes);
        rem -= chunk_bytes;
    }
    uint32_t dt = FN_OS_TIME_GET() - t0;
    FN_FS_CLOSE(tfd);
    return dt;
}

/*
 * Scan one 8x8 quadrant of 0x100040AD via CMD19 (0x405A4414):
 *   quad bit1 = clk_rvs (bit3 of 0x40AD)
 *   quad bit0 = pos_latch (bit4 of 0x40AD)
 * Returns: (pass_count & 0xFF) | (best_reg << 8)
 */
static uint32_t scan_quadrant_cmd19(volatile uint8_t *sd, uint32_t quad) {
    uint8_t pass[64];
    uint32_t clk_rvs   = (quad >> 1) & 1;
    uint32_t pos_latch = quad & 1;
    uint32_t pass_cnt  = 0;

    FN_SD_LOCK(1);
    uint32_t old_to = FN_SD_TO_GET();
    FN_SD_TO_SET(0x64);

    for (uint32_t p = 0; p < 8; p++) {
        for (uint32_t l = 0; l < 8; l++) {
            uint32_t reg = (l << 5) | (pos_latch << 4) | (clk_rvs << 3) | p;
            FN_SD_PHASE_SET(reg);
            uint32_t ok = (FN_SD_CMD19_ONE(sd, 2) == 0) ? 1 : 0;
            pass[(p << 3) | l] = (uint8_t)ok;
            pass_cnt += ok;
        }
    }

    FN_SD_TO_SET(old_to);
    FN_SD_LOCK(0);

    /* Find center of widest passing 2D eye (3x3 + 5x5 pass score) */
    uint32_t best_score = 0, best_p = 0, best_l = 0;
    for (uint32_t p = 0; p < 8; p++) {
        for (uint32_t l = 0; l < 8; l++) {
            if (!pass[(p << 3) | l]) continue;
            uint32_t sc = 1;
            for (int dp = -2; dp <= 2; dp++) {
                int pp = (int)p + dp;
                if (pp < 0 || pp > 7) continue;
                for (int dl = -2; dl <= 2; dl++) {
                    int ll = (int)l + dl;
                    if (ll < 0 || ll > 7) continue;
                    if (pass[(pp << 3) | ll]) {
                        int d2 = dp * dp + dl * dl;
                        sc += (d2 <= 1) ? 4 : (d2 <= 2) ? 2 : 1;
                    }
                }
            }
            if (sc > best_score) {
                best_score = sc;
                best_p = p;
                best_l = l;
            }
        }
    }
    uint32_t best_reg = (best_l << 5) | (pos_latch << 4) | (clk_rvs << 3) | best_p;
    return (pass_cnt & 0xFF) | (best_reg << 8);
}

/* Helper: force TRUE 1x SDIO bus clock (sd[0x71]=7, clears any /2 fallback!) */
static uint32_t sd_force_1x_clk(volatile uint8_t *sd, uint32_t target_khz, uint32_t drv, uint32_t tx) {
    FN_SD_DRV_SET(drv);
    FN_SD_TX_INV(tx);
    FN_SD_BUS_CFG(sd, 7, -1, -1); /* restore 1x full pin clock (not /2!) */
    uint32_t act = FN_SD_CLK_SET(target_khz);
    FN_SD_BUS_CFG(sd, 7, -1, -1); /* re-assert 1x after PLL change */
    return act;
}

static uint32_t sd_pack_clk_state(volatile uint8_t *sd) {
    /* Low 24 bits: PLL KHz; bits[31:24]: sd[0x71] (7 = 1x full, 4 = /2 half!) */
    return (FN_SD_CLK_GET() & 0x00FFFFFF) | ((uint32_t)sd[0x71] << 24);
}

/*
 * Hook A entry (called from 0x400325d0 Video PV Shutter press).
 * Returns 0 -> fall through to normal H.264/H.265 video recording.
 * Returns 1 -> handled by Lab RAW video controller.
 */
__attribute__((section(".text.entry_shutter"), noinline))
int lab_on_shutter(void) {
    volatile LabState *st = LAB_STATE;

    if (st->active) {
        st->stop_req = 1;
        return 1;
    }

    uint32_t fd = FN_FS_OPEN("D:\\LABCAP.TXT", 0x10);
    if (!fd) {
        return 0;
    }

    char cfg_buf[256];
    uint32_t n = FN_FS_READ(fd, cfg_buf, sizeof(cfg_buf) - 1);
    FN_FS_CLOSE(fd);
    if (n >= sizeof(cfg_buf)) n = sizeof(cfg_buf) - 1;
    cfg_buf[n] = 0;

    parse_config(cfg_buf, n, st);

    if (st->bench_mode) {
        /*
         * Deep Overclock + DMA Burst + Integrity Verify (LD -> D:\LAB_SD13.BIN, 96 x u32 = 384B):
         *   [0..15]  : 198.0 MHz Q2 drv=0..3 x tx=0..1 (16 MB each -> dt, clk_st)
         *   [16..21] : 198.0 MHz winner DMA burst sweep (32 MB each):
         *                [16,17] 2048 sec (1MB), [18,19] 8192 sec (4MB), [20,21] 16384 sec (8MB)
         *   [22..23] : sdCard0->flags (*(sd+0x40), bit25=CMD23) & reg 0x10000180 pad drive
         *   [24..55] : Overclock 4-quadrant (Q0..Q3) at 216.0 MHz (648/3) & 241.0 MHz (723/3):
         *                8 x 4 u32: [pass | (best_reg<<8), dt_4mb, clk_st_aft, act_clk]
         *   [56..63] : 216.0 MHz (best Q2/Q3 clk_rvs=1 eye) drv=0..3, tx=1 (4 x 2 u32: dt_4mb, clk_st)
         *   [64..79] : 198.0 MHz Q2 fine clk_delay sweep (p=0..7 with clk_rvs=1, winning drv, 4 MB)
         *   [80..95] : Overall Winner 32 MB PRNG Write + Readback Integrity Verify:
         *                [80] win_clk, [81] win_drv, [82] win_tx, [83] win_reg,
         *                [84] win_dma_sec, [85] dt_32mb_write, [86] clk_st_w,
         *                [87] dt_32mb_read, [88] clk_st_r, [89] bad_words, [90] first_bad_idx,
         *                [91] q2_198_info, [92..95] reserved
         */
        uint32_t rep[96];
        for (uint32_t i = 0; i < 96; i++) rep[i] = 0;
        volatile uint8_t *sd = PTR_SD_CARD0;
        rep[22] = *(volatile uint32_t *)(sd + 0x40);
        rep[23] = *(volatile uint32_t *)0x10000180;

        void *buf = FN_OS_MEM_ALLOC(0x00800000); /* 8 MB safe contiguous DDR3 */
        if (buf) {
            uint32_t win_clk = 0, win_drv = 3, win_tx = 1, win_reg = 0xAA, win_mbps_dt = 0xFFFFFFFF;
            uint32_t win_dma = 2048;

            /* ---- Section A1: 198.0 MHz Q2 (clk_rvs=1) Drive(0..3) x TX(0..1) (16 MB each) ---- */
            uint32_t act198 = sd_force_1x_clk(sd, 200000, 3, 1);
            uint32_t q2_198 = scan_quadrant_cmd19(sd, 2);
            uint32_t reg198 = (q2_198 >> 8) & 0xFF;
            if ((q2_198 & 0xFF) == 0) reg198 = 0xAA;
            rep[91] = q2_198;

            uint32_t best198_drv = 3, best198_tx = 1, best198_dt = 0xFFFFFFFF;
            for (uint32_t drv = 0; drv < 4; drv++) {
                for (uint32_t tx = 0; tx < 2; tx++) {
                    sd_force_1x_clk(sd, 200000, drv, tx);
                    FN_SD_PHASE_SET(reg198);
                    FN_SD_TX_INV(tx);
                    uint32_t dt = bench_write_chunks(buf, 0x01000000, 0x00800000);
                    uint32_t st_aft = sd_pack_clk_state(sd);
                    uint32_t idx = (drv * 2 + tx) * 2;
                    rep[idx]     = dt;
                    rep[idx + 1] = st_aft;
                    if ((st_aft >> 24) == 7 && (st_aft & 0x00FFFFFF) == act198 && dt > 0) {
                        if (dt < best198_dt) {
                            best198_dt = dt; best198_drv = drv; best198_tx = tx;
                        }
                    }
                }
            }
            if (best198_dt < 0xFFFFFFFF) {
                win_clk = act198; win_drv = best198_drv; win_tx = best198_tx;
                win_reg = reg198; win_mbps_dt = best198_dt >> 2;
            }

            /* ---- Section A2: 198.0 MHz Hardware DMA Burst Size Sweep (32 MB each) ---- */
            uint32_t dma_secs[3] = { 2048, 8192, 16384 };
            uint32_t best_dma_dt = 0xFFFFFFFF;
            for (uint32_t di = 0; di < 3; di++) {
                *PTR_SD_DMA_MAX_SEC = dma_secs[di];
                sd_force_1x_clk(sd, 200000, best198_drv, best198_tx);
                FN_SD_PHASE_SET(reg198);
                FN_SD_TX_INV(best198_tx);
                uint32_t dt = bench_write_chunks(buf, 0x02000000, 0x00800000);
                uint32_t st_aft = sd_pack_clk_state(sd);
                rep[16 + di * 2]     = dt;
                rep[16 + di * 2 + 1] = st_aft;
                if ((st_aft >> 24) == 7 && (st_aft & 0x00FFFFFF) == act198 && dt > 0 && dt < best_dma_dt) {
                    best_dma_dt = dt;
                    win_dma = dma_secs[di];
                }
            }
            *PTR_SD_DMA_MAX_SEC = 2048;

            /* ---- Section C: 198 MHz Q2 Fine clk_delay Tap Sweep (p=0..7) ---- */
            uint32_t latch198 = reg198 & 0xF0;
            for (uint32_t p = 0; p < 8; p++) {
                uint32_t treg = latch198 | 0x08 | p; /* clk_rvs=1, p=0..7 */
                sd_force_1x_clk(sd, 200000, best198_drv, best198_tx);
                FN_SD_PHASE_SET(treg);
                FN_SD_TX_INV(best198_tx);
                uint32_t dt = bench_write_chunks(buf, 0x00400000, 0x00400000);
                uint32_t st_aft = sd_pack_clk_state(sd);
                rep[64 + p * 2]     = dt;
                rep[64 + p * 2 + 1] = st_aft;
                if ((st_aft >> 24) == 7 && (st_aft & 0x00FFFFFF) == act198 && dt > 0 && dt < win_mbps_dt) {
                    win_mbps_dt = dt; win_reg = treg;
                }
            }

            /* ---- Section B: Overclock 216.0 MHz (648/3) & 241.0 MHz (723/3) 4-Quadrant ---- */
            uint32_t oc_khz[2] = { 218000, 243000 };
            uint32_t best_oc216_reg = 0, best_oc216_cnt = 0;
            for (uint32_t fi = 0; fi < 2; fi++) {
                for (uint32_t q = 0; q < 4; q++) {
                    uint32_t act = sd_force_1x_clk(sd, oc_khz[fi], best198_drv, 1);
                    uint32_t info = scan_quadrant_cmd19(sd, q);
                    uint32_t pcnt = info & 0xFF;
                    uint32_t reg  = (info >> 8) & 0xFF;
                    if (fi == 0 && q >= 2 && pcnt > best_oc216_cnt) {
                        best_oc216_cnt = pcnt;
                        best_oc216_reg = reg;
                    }
                    uint32_t dt = 0, st_aft = 0;
                    if (pcnt > 0) {
                        FN_SD_PHASE_SET(reg);
                        FN_SD_TX_INV(1);
                        dt = bench_write_chunks(buf, 0x00400000, 0x00400000);
                        st_aft = sd_pack_clk_state(sd);
                        if ((st_aft >> 24) == 7 && (st_aft & 0x00FFFFFF) == act && dt > 0
                            && (act > win_clk || (act == win_clk && dt < win_mbps_dt))) {
                            win_clk = act; win_drv = best198_drv; win_tx = 1; win_reg = reg; win_mbps_dt = dt;
                        }
                    }
                    uint32_t idx = 24 + (fi * 4 + q) * 4;
                    rep[idx]     = pcnt | (reg << 8);
                    rep[idx + 1] = dt;
                    rep[idx + 2] = st_aft;
                    rep[idx + 3] = act;
                }
            }

            /* 216.0 MHz Drive(0..3) sweep with best Q2/Q3 (clk_rvs=1) eye */
            if (best_oc216_cnt > 0) {
                for (uint32_t drv = 0; drv < 4; drv++) {
                    uint32_t act = sd_force_1x_clk(sd, 218000, drv, 1);
                    FN_SD_PHASE_SET(best_oc216_reg);
                    FN_SD_TX_INV(1);
                    uint32_t dt = bench_write_chunks(buf, 0x00400000, 0x00400000);
                    uint32_t st_aft = sd_pack_clk_state(sd);
                    rep[56 + drv * 2]     = dt;
                    rep[56 + drv * 2 + 1] = st_aft;
                    if ((st_aft >> 24) == 7 && (st_aft & 0x00FFFFFF) == act && dt > 0
                        && (act > win_clk || (act == win_clk && dt < win_mbps_dt))) {
                        win_clk = act; win_drv = drv; win_tx = 1; win_reg = best_oc216_reg; win_mbps_dt = dt;
                    }
                }
            }

            /* ---- Section D: 32 MB PRNG Write + Byte-for-Byte Readback Integrity Verify ---- */
            rep[80] = win_clk;
            rep[81] = win_drv;
            rep[82] = win_tx;
            rep[83] = win_reg;
            rep[84] = win_dma;

            if (win_clk >= 190000) {
                *PTR_SD_DMA_MAX_SEC = win_dma;
                sd_force_1x_clk(sd, win_clk + 2000, win_drv, win_tx);
                FN_SD_PHASE_SET(win_reg);
                FN_SD_TX_INV(win_tx);

                /* Fill 8 MB buffer with xorshift32 PRNG pattern */
                uint32_t *wbuf = (uint32_t *)buf;
                uint32_t rng = 0xA5A51234;
                for (uint32_t k = 0; k < 0x00200000; k++) {
                    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
                    wbuf[k] = rng;
                }

                /* Write 32 MB (4 x 8 MB) */
                uint32_t wfd = FN_FS_OPEN("D:\\LAB_CHK.BIN", 0x24);
                if (wfd) {
                    uint32_t t0 = FN_OS_TIME_GET();
                    for (uint32_t c = 0; c < 4; c++) {
                        wbuf[0] = 0xC0DE0000 | c;
                        FN_FS_WRITE(wfd, buf, 0x00800000);
                    }
                    rep[85] = FN_OS_TIME_GET() - t0;
                    rep[86] = sd_pack_clk_state(sd);
                    FN_FS_CLOSE(wfd);
                }

                /* Read back all 32 MB and verify every single 32-bit word! */
                uint32_t rfd = FN_FS_OPEN("D:\\LAB_CHK.BIN", 0x10);
                if (rfd) {
                    uint32_t bad = 0, first_bad = 0xFFFFFFFF;
                    uint32_t t_read = 0;
                    for (uint32_t c = 0; c < 4; c++) {
                        uint32_t tr0 = FN_OS_TIME_GET();
                        FN_FS_READ(rfd, buf, 0x00800000);
                        t_read += FN_OS_TIME_GET() - tr0;
                        uint32_t exp = 0xA5A51234;
                        for (uint32_t k = 0; k < 0x00200000; k++) {
                            exp ^= exp << 13; exp ^= exp >> 17; exp ^= exp << 5;
                            uint32_t want = (k == 0) ? (0xC0DE0000 | c) : exp;
                            if (wbuf[k] != want) {
                                if (bad == 0) first_bad = (c << 21) | k;
                                bad++;
                            }
                        }
                    }
                    rep[87] = t_read;
                    rep[88] = sd_pack_clk_state(sd);
                    rep[89] = bad;
                    rep[90] = first_bad;
                    FN_FS_CLOSE(rfd);
                }
                *PTR_SD_DMA_MAX_SEC = 2048;
            }

            FN_OS_MEM_FREE(buf);
        }

        /* Restore rock-solid 99 MHz TRUE 1x before saving report */
        *PTR_SD_DMA_MAX_SEC = 2048;
        sd_force_1x_clk(sd, 100000, 3, 0);
        FN_SD_CMD19_TUNE(sd);
        FN_FS_SIMPLE_WRITE("D:\\LAB_SD13.BIN", rep, sizeof(rep));
        return 1;
    }

    /* Ensure ICG-20660 gyro is initialized once */
    if (!st->gyro_ready) {
        FN_GYRO_INIT();
        st->gyro_ready = 1;
    }

    /* Apply manual shutter & ISO if AE=0 */
    if (st->ae_mode == 0) {
        FN_AE_MODE_SET(0, 0);
        FN_PV_EXP_AGC_SET(st->exp1, st->iso, 0);
        FN_TIME_DELAY(3, 300);
    }

    st->fd = 0;
    st->saved_frames = 0;
    st->stop_req = 0;
    st->active = 1;

    *PTR_PVRAW_DISK = 'D';

    char s_opt[2] = { '2', 0 };
    char s_sen[2] = { '1', 0 };
    char s_num[12];
    u32_to_dec(st->req_frames, s_num);
    char *argv[3] = { s_opt, s_sen, s_num };
    FN_CMD_PVRAW(3, argv);

    return 1;
}

/*
 * Hook B entry (replaces bl fsSimpleWrite at 0x40401d70 inside Sen0 RAW save loop).
 * Exact same signature as fsSimpleWrite(path, buf, size).
 */
__attribute__((section(".text.entry_frame"), noinline))
uint32_t lab_on_raw_frame(const char *path, const void *buf, uint32_t size) {
    volatile LabState *st = LAB_STATE;
    if (!st->active) {
        return FN_FS_SIMPLE_WRITE(path, buf, size);
    }

    /* Capture timestamp, gyro, and live exposure immediately */
    uint32_t t_ms = FN_OS_TIME_GET();
    int16_t temp = 0, gx = 0, gy = 0, gz = 0;
    FN_GYRO_READ(&temp, &gx, &gy, &gz);
    int32_t live_exp = FN_SEN_EXP_GET(0);
    int32_t live_agc = (int32_t)FN_SEN_AGC_GET(0);

    uint32_t idx = st->saved_frames;
    uint16_t flags = 0;

    /* Mid-take exposure step (e.g., 2ms -> 8ms) */
    if (st->ae_mode == 0 && st->step_at > 0 && idx == st->step_at) {
        FN_PV_EXP_AGC_SET(st->exp2, st->iso, 0);
        flags |= 1;
    }

    /* Open next free D:\LAB_xxx.RVD on frame 0 and write 64-byte file header */
    if (st->fd == 0) {
        char rvd_path[16];
        uint32_t take = 0;
        for (; take < 999; take++) {
            format_take_path(take, rvd_path);
            uint32_t probe = FN_FS_OPEN(rvd_path, 0x10);
            if (!probe) break;
            FN_FS_CLOSE(probe);
        }
        format_take_path(take, rvd_path);
        uint32_t fd = FN_FS_OPEN(rvd_path, 0x24);
        st->fd = fd;
        if (fd) {
            RvdFileHeader fhdr;
            uint32_t *p = (uint32_t *)&fhdr;
            for (int k = 0; k < 16; k++) p[k] = 0;
            copy_bytes(fhdr.magic, "V50LAB02", 8);
            copy_bytes(fhdr.build, "TJT12052018_LD", 14);
            fhdr.req_frames  = st->req_frames;
            fhdr.ae_mode     = st->ae_mode;
            fhdr.exp1        = st->exp1;
            fhdr.iso         = st->iso;
            fhdr.step_at     = st->step_at;
            fhdr.exp2        = st->exp2;
            fhdr.frame_bytes = size;
            FN_FS_WRITE(fd, &fhdr, sizeof(fhdr));
        }
    }

    /* Write 32-byte per-frame header + raw Bayer payload */
    if (st->fd) {
        RvdFrameHeader rh;
        rh.magic[0]='F'; rh.magic[1]='R'; rh.magic[2]='M'; rh.magic[3]='0';
        rh.frame_idx    = idx;
        rh.timestamp_ms = t_ms;
        rh.frame_bytes  = size;
        rh.live_exp     = live_exp;
        rh.live_agc     = live_agc;
        rh.gx           = gx;
        rh.gy           = gy;
        rh.gz           = gz;
        rh.flags        = flags;
        FN_FS_WRITE(st->fd, &rh, sizeof(rh));
        FN_FS_WRITE(st->fd, buf, size);
    }

    idx++;
    st->saved_frames = idx;

    /* Finish take on last frame or early stop request */
    if (idx >= st->req_frames || st->stop_req) {
        if (st->fd) {
            FN_FS_CLOSE(st->fd);
            st->fd = 0;
        }
        if (st->stop_req) {
            *PTR_PVRAW_REQ_NUM = idx;
        }
        if (st->ae_mode == 0 && st->keep_manual == 0) {
            FN_AE_MODE_SET(0, 2); /* restore Auto Exposure */
        }
        st->stop_req = 0;
        st->active = 0;
    }

    return 0;
}
