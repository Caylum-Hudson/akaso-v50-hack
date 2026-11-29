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
#define FN_SD_CMD19_TUNE    ((uint32_t (*)(volatile void *))0x4059DF40)
#define FN_SD_TX_INV        ((void (*)(uint32_t))0x4063FCE0)
#define FN_SD_DRV_SET       ((void (*)(uint32_t))0x4063EBCC)
#define FN_SD_PHASE_SET     ((void (*)(uint32_t))0x4063FCCC)
#define FN_OS_MEM_ALLOC     ((void *(*)(uint32_t))0x4066AB88)
#define FN_OS_MEM_FREE      ((void (*)(void *))0x4066AC4C)

#define PTR_SD_CARD0        ((volatile uint8_t *)0x40A5A4D8)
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

static uint32_t bench_write_mb(void *buf, uint32_t mb) {
    uint32_t tfd = FN_FS_OPEN("D:\\LAB_TST.BIN", 0x24);
    if (!tfd) return 0;
    uint32_t t0 = FN_OS_TIME_GET();
    uint32_t chunks = mb >> 2; /* 4 MB chunks */
    for (uint32_t k = 0; k < chunks; k++) FN_FS_WRITE(tfd, buf, 0x00400000);
    uint32_t dt = FN_OS_TIME_GET() - t0;
    FN_FS_CLOSE(tfd);
    return dt;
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
        /* Deep SDIO write-speed unlock sweep (L10):
         *  rep[0..3]:   144.6 MHz (723/5) 16MB dt & clk_after for TX=0, TX=1
         *  rep[4..19]:  198.0 MHz 4MB dt & clk_after for drv=0..3 x TX=0..1
         *  rep[20..51]: 198.0 MHz 4MB dt & clk_after for all 16 phase taps (0..15)
         *  rep[52..55]: best_drv, best_tx, best_phase_reg, best_32mb_dt
         */
        uint32_t rep[56];
        volatile uint8_t *sd = PTR_SD_CARD0;
        void *buf = FN_OS_MEM_ALLOC(0x00400000); /* 4 MB */
        if (buf) {
            /* 1. Untested 144.6 MHz (723/5) with TX=0 and TX=1 (16 MB each) */
            for (uint32_t tx = 0; tx < 2; tx++) {
                FN_SD_DRV_SET(3);
                FN_SD_TX_INV(tx);
                FN_SD_CLK_SET(146000);
                FN_SD_CMD19_TUNE(sd);
                rep[tx * 2]     = bench_write_mb(buf, 16);
                rep[tx * 2 + 1] = FN_SD_CLK_GET();
            }

            /* 2. Drive strength (0..3) x TX_INV (0..1) at 198 MHz (4 MB each) */
            uint32_t best_dt = 0xFFFFFFFF, best_drv = 3, best_tx = 0;
            for (uint32_t drv = 0; drv < 4; drv++) {
                for (uint32_t tx = 0; tx < 2; tx++) {
                    FN_SD_DRV_SET(drv);
                    FN_SD_TX_INV(tx);
                    uint32_t act = FN_SD_CLK_SET(200000);
                    FN_SD_CMD19_TUNE(sd);
                    uint32_t dt = bench_write_mb(buf, 4);
                    uint32_t aft = FN_SD_CLK_GET();
                    uint32_t idx = 4 + (drv * 2 + tx) * 2;
                    rep[idx]     = dt;
                    rep[idx + 1] = aft;
                    if (aft == act && dt > 0 && dt < best_dt) {
                        best_dt = dt; best_drv = drv; best_tx = tx;
                    }
                }
            }

            /* 3. Sweep all 16 phase taps (0..15 = 0..+7, -8..-1) at 198 MHz */
            FN_SD_DRV_SET(best_drv);
            FN_SD_TX_INV(best_tx);
            uint32_t best_p_dt = 0xFFFFFFFF, best_reg = 0;
            for (uint32_t ph = 0; ph < 16; ph++) {
                uint32_t act = FN_SD_CLK_SET(200000);
                FN_SD_CMD19_TUNE(sd);
                uint32_t base_latch = (*(volatile uint8_t *)0x100040AD) & 0xF0;
                uint32_t regv = base_latch | ph;
                FN_SD_PHASE_SET(regv);
                uint32_t dt = bench_write_mb(buf, 4);
                uint32_t aft = FN_SD_CLK_GET();
                rep[20 + ph * 2]     = dt;
                rep[20 + ph * 2 + 1] = aft;
                if (aft == act && dt > 0 && dt < best_p_dt) {
                    best_p_dt = dt; best_reg = regv;
                }
            }

            /* 4. Verify 32 MB sustained write at winning 198 MHz config */
            FN_SD_CLK_SET(200000);
            if (best_reg) FN_SD_PHASE_SET(best_reg);
            rep[52] = best_drv;
            rep[53] = best_tx;
            rep[54] = best_reg;
            rep[55] = bench_write_mb(buf, 32);
            FN_OS_MEM_FREE(buf);
        }

        /* Restore safe 99 MHz before saving report */
        FN_SD_DRV_SET(3);
        FN_SD_TX_INV(0);
        FN_SD_CLK_SET(100000);
        FN_SD_CMD19_TUNE(sd);
        FN_FS_SIMPLE_WRITE("D:\\LAB_SD10.BIN", rep, sizeof(rep));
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
            copy_bytes(fhdr.build, "TJT12052018_LA", 14);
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
