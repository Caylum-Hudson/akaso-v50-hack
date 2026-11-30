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
#define FN_PIN_DRV_SET      ((void (*)(uint32_t, uint32_t, uint32_t))0x40652660)
#define FN_SD_PHASE_SET     ((void (*)(uint32_t))0x4063FCCC)
#define FN_DCACHE_CLEAN     ((void (*)(const void *, uint32_t))0x4066D730)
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
         * 198 MHz Precision Tuning + Asymmetric Drive + 32 MB Bit-Exact Integrity + 64 MB Sustained
         * (LE -> D:\LAB_SD14.BIN, 96 x u32 = 384B):
         *   [0..1]   : dcacheClean(8 MB) x 4 = 32 MB CPU flush cost (ms), and raw_reg198_q2
         *   [2..19]  : 198.0 MHz drv=3 tx=0 3x3 fine 2D sweep around 0xAA:
         *                latch in {4,5,6} (0x80,0xA0,0xC0) x phase in {1,2,3} (0x09,0x0A,0x0B)
         *                = 9 x (dt_16mb, clk_st)
         *   [20..31] : Asymmetric pad drive at 198 MHz (1 pin = 11 [max], other 5 pins = 10 [mid])
         *                for each of the 6 pins p=5..10 = 6 x (dt_16mb, clk_st)
         *   [32..37] : 64 MB continuous sustained write at winning 198 MHz config (8 x 8 MB):
         *                [32] win_reg, [33] win_pin_val, [34] dt_64mb, [35] clk_st_64mb,
         *                [36] dt_16mb_single_chunk (1x16MB? no, 8MB safe), [37] best_dt16
         *   [38..47] : TRUE 32 MB PRNG Write + WIPE + Readback Bit-Exact Integrity Verify (dma=2048):
         *                [38] dt_32mb_write, [39] clk_st_w, [40] dt_32mb_read, [41] clk_st_r,
         *                [42] bad_words, [43] first_bad_idx, [44] first_got, [45] first_want,
         *                [46] bytes_written_check, [47] bytes_read_check
         */
        uint32_t rep[96];
        for (uint32_t i = 0; i < 96; i++) rep[i] = 0;
        volatile uint8_t *sd = PTR_SD_CARD0;
        *PTR_SD_DMA_MAX_SEC = 2048; /* hardware 20-bit DMA ceiling = 1 MB */

        void *buf = FN_OS_MEM_ALLOC(0x00800000); /* 8 MB safe contiguous DDR3 */
        if (buf) {
            /* 0. Measure pure Cortex-A7 dcacheClean(32 MB) overhead */
            uint32_t tc0 = FN_OS_TIME_GET();
            for (uint32_t k = 0; k < 4; k++) FN_DCACHE_CLEAN(buf, 0x00800000);
            rep[0] = FN_OS_TIME_GET() - tc0;

            uint32_t act198 = sd_force_1x_clk(sd, 200000, 3, 0);
            uint32_t q2 = scan_quadrant_cmd19(sd, 2);
            rep[1] = q2;

            uint32_t win_reg = ((q2 & 0xFF) > 0) ? ((q2 >> 8) & 0xFF) : 0xAA;
            uint32_t win_pin = 0x003FFC00; /* drv=3 all 6 pins */
            uint32_t best_dt16 = 0xFFFFFFFF;

            /* 1. 3x3 Fine 2D (latch x phase) sweep around Q2 center (16 MB each) */
            uint32_t latches[3] = { 0x80, 0xA0, 0xC0 };
            uint32_t phases[3]  = { 0x09, 0x0A, 0x0B };
            for (uint32_t li = 0; li < 3; li++) {
                for (uint32_t pi = 0; pi < 3; pi++) {
                    uint32_t reg = latches[li] | phases[pi];
                    sd_force_1x_clk(sd, 200000, 3, 0);
                    FN_SD_PHASE_SET(reg);
                    uint32_t dt = bench_write_chunks(buf, 0x01000000, 0x00800000);
                    uint32_t st_aft = sd_pack_clk_state(sd);
                    uint32_t idx = 2 + (li * 3 + pi) * 2;
                    rep[idx]     = dt;
                    rep[idx + 1] = st_aft;
                    if ((st_aft >> 24) == 7 && (st_aft & 0x00FFFFFF) == act198 && dt > 0 && dt < best_dt16) {
                        best_dt16 = dt;
                        win_reg = reg;
                    }
                }
            }

            /* 2. Asymmetric pad drive: 1 pin = 11 (max), other 5 pins = 10 (mid) at 198 MHz (16 MB) */
            for (uint32_t p = 0; p < 6; p++) {
                uint32_t val = 0x002AA800 | (0x3u << (10 + p * 2));
                sd_force_1x_clk(sd, 200000, 3, 0);
                FN_PIN_DRV_SET(0, val, 0x7E0);
                FN_SD_PHASE_SET(win_reg);
                uint32_t dt = bench_write_chunks(buf, 0x01000000, 0x00800000);
                uint32_t st_aft = sd_pack_clk_state(sd);
                rep[20 + p * 2]     = dt;
                rep[20 + p * 2 + 1] = st_aft;
                if ((st_aft >> 24) == 7 && (st_aft & 0x00FFFFFF) == act198 && dt > 0 && dt < best_dt16) {
                    best_dt16 = dt;
                    win_pin = val;
                }
            }

            /* 2b. Q3 (clk_rvs=1, pos_latch=1) at 198 MHz drv=3 tx=0 (4 taps x 16 MB -> rep[72..79]) */
            uint32_t q3_taps[4] = { 0x99, 0x9A, 0x9B, 0xBA };
            for (uint32_t qi = 0; qi < 4; qi++) {
                sd_force_1x_clk(sd, 200000, 3, 0);
                FN_SD_PHASE_SET(q3_taps[qi]);
                uint32_t dt = bench_write_chunks(buf, 0x01000000, 0x00800000);
                uint32_t st_aft = sd_pack_clk_state(sd);
                rep[72 + qi * 2]     = dt;
                rep[72 + qi * 2 + 1] = st_aft;
                if ((st_aft >> 24) == 7 && (st_aft & 0x00FFFFFF) == act198 && dt > 0 && dt < best_dt16) {
                    best_dt16 = dt;
                    win_reg = q3_taps[qi];
                    win_pin = 0x003FFC00;
                }
            }

            /* 3. 64 MB Continuous Sustained Write at Winning 198 MHz Config */
            rep[32] = win_reg;
            rep[33] = win_pin;
            rep[37] = best_dt16;
            sd_force_1x_clk(sd, 200000, 3, 0);
            FN_PIN_DRV_SET(0, win_pin, 0x7E0);
            FN_SD_PHASE_SET(win_reg);
            rep[34] = bench_write_chunks(buf, 0x04000000, 0x00800000); /* 64 MB (8x8 MB) */
            rep[35] = sd_pack_clk_state(sd);

            /* Snapshot peripheral clock muxes (0x10000080..9F), PLL2 regs (0x10000340..47),
             * sdWrite stats (0x40A5A4A8), and SDIO ctrl regs (0x10004080..8F, A0..AF) while at 198 MHz! */
            volatile uint32_t *mux = (volatile uint32_t *)0x10000080;
            for (uint32_t m = 0; m < 8; m++) rep[48 + m] = mux[m];
            rep[56] = *(volatile uint32_t *)0x10000340;
            rep[57] = *(volatile uint32_t *)0x10000344;
            volatile uint32_t *sdst = (volatile uint32_t *)0x40A5A4A8;
            rep[58] = sdst[4];   /* +0x10 */
            rep[59] = sdst[5];   /* +0x14 */
            rep[60] = sdst[93];  /* +0x174 last >=256KB write dt */
            rep[61] = sdst[94];  /* +0x178 last KB/s */
            volatile uint32_t *sdio = (volatile uint32_t *)0x10004080;
            for (uint32_t k = 0; k < 4; k++) rep[64 + k] = sdio[k];       /* 0x10004080..8F */
            for (uint32_t k = 0; k < 4; k++) rep[68 + k] = sdio[8 + k];   /* 0x100040A0..AF */

            /* 4. TRUE 32 MB Bit-Exact PRNG Write + RAM WIPE + Readback Verify (dma=2048!) */
            sd_force_1x_clk(sd, 200000, 3, 0);
            FN_PIN_DRV_SET(0, win_pin, 0x7E0);
            FN_SD_PHASE_SET(win_reg);

            uint32_t *wbuf = (uint32_t *)buf;
            uint32_t rng = 0xA5A51234;
            for (uint32_t k = 0; k < 0x00200000; k++) {
                rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
                wbuf[k] = rng;
            }

            uint32_t wfd = FN_FS_OPEN("D:\\LAB_CHK.BIN", 0x24);
            if (wfd) {
                uint32_t wsum = 0;
                uint32_t t0 = FN_OS_TIME_GET();
                for (uint32_t c = 0; c < 4; c++) {
                    wbuf[0] = 0xC0DE0000 | c;
                    wsum += FN_FS_WRITE(wfd, buf, 0x00800000);
                }
                rep[38] = FN_OS_TIME_GET() - t0;
                rep[39] = sd_pack_clk_state(sd);
                rep[46] = wsum;
                FN_FS_CLOSE(wfd);
            }

            /* Read back 32 MB after WIPING RAM to 0xDEADBEEF before EVERY chunk! */
            uint32_t rfd = FN_FS_OPEN("D:\\LAB_CHK.BIN", 0x10);
            if (rfd) {
                uint32_t bad = 0, first_bad = 0xFFFFFFFF, first_got = 0, first_want = 0;
                uint32_t t_read = 0, rsum = 0;
                for (uint32_t c = 0; c < 4; c++) {
                    for (uint32_t k = 0; k < 0x00200000; k++) wbuf[k] = 0xDEADBEEF;
                    uint32_t tr0 = FN_OS_TIME_GET();
                    rsum += FN_FS_READ(rfd, buf, 0x00800000);
                    t_read += FN_OS_TIME_GET() - tr0;
                    uint32_t exp = 0xA5A51234;
                    for (uint32_t k = 0; k < 0x00200000; k++) {
                        exp ^= exp << 13; exp ^= exp >> 17; exp ^= exp << 5;
                        uint32_t want = (k == 0) ? (0xC0DE0000 | c) : exp;
                        if (wbuf[k] != want) {
                            if (bad == 0) {
                                first_bad = (c << 21) | k;
                                first_got = wbuf[k];
                                first_want = want;
                            }
                            bad++;
                        }
                    }
                }
                rep[40] = t_read;
                rep[41] = sd_pack_clk_state(sd);
                rep[42] = bad;
                rep[43] = first_bad;
                rep[44] = first_got;
                rep[45] = first_want;
                rep[47] = rsum;
                FN_FS_CLOSE(rfd);
            }

            FN_OS_MEM_FREE(buf);
        }

        /* Restore rock-solid 99 MHz TRUE 1x before saving report */
        sd_force_1x_clk(sd, 100000, 3, 0);
        FN_SD_CMD19_TUNE(sd);
        FN_FS_SIMPLE_WRITE("D:\\LAB_SD14.BIN", rep, sizeof(rep));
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
            copy_bytes(fhdr.build, "TJT12052018_LE", 14);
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
