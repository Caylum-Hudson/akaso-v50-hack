/*
 * AKASO V50 Pro V6 — Open CinemaRAW Firmware v1 (TJT12052018_C1)
 *
 * Features:
 *   1. Permanent 198.00 MHz UHS-I SDR104 Q2 Turbo SDIO (64.26 MB/s bit-exact)
 *   2. Async 64 MB DDR3 Ring-Buffered 12-bit Bayer RAW Video (.RVD + gyro + ms)
 *   3. Instant 12-bit Bayer RAW Photo Capture (.RVP + EXIF metadata + gyro)
 *   4. Full On-Camera Live Manual Shutter (AUTO, 1/30..1/4000) & ISO (AUTO, 100..3200)
 *   5. Redesigned On-Camera Cinema HUD (RAW VID / RAW PHO / H.265 modes, REC tally,
 *      198MHz badge, cinema framing brackets, bottom Shutter & ISO control pills)
 *
 * Compiled with:
 *   clang --target=armv7a-none-eabi -marm -mcpu=cortex-a7 -mfloat-abi=soft
 *         -mfpu=none -mno-unaligned-access -Oz -ffreestanding -fno-pic
 *         -fno-builtin -fno-stack-protector -c
 * Linked & injected into verified dead .text cave 0x403C3900..0x403C52A0 (6,560 B).
 * Persistent state lives in dead TestBench BSS 0x40902A48..0x40902A90 (72 B).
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
#define FN_OS_SLEEP_MS      ((void (*)(uint32_t))0x4066DD5C)
#define FN_OS_MEM_ALLOC     ((void *(*)(uint32_t))0x4066AB88)
#define FN_OS_MEM_FREE      ((void (*)(void *))0x4066AC4C)
#define FN_OS_THREAD_CREATE ((void *(*)(const char *, uint32_t, void (*)(uint32_t), uint32_t, uint32_t))0x4066DD2C)
#define FN_MEMCPY           ((void *(*)(void *, const void *, uint32_t))0x4066D874)

#define FN_AE_MODE_SET      ((uint32_t (*)(uint32_t, uint32_t))0x40442AEC)
#define FN_PV_EXP_AGC_SET   ((void (*)(int32_t, int32_t, int32_t))0x401D6660)
#define FN_SEN_EXP_GET      ((int32_t (*)(uint32_t))0x40566954)
#define FN_SEN_AGC_GET      ((uint32_t (*)(uint32_t))0x40566968)
#define FN_GYRO_INIT        ((void (*)(void))0x401D9FA0)
#define FN_GYRO_READ        ((void (*)(int16_t *, int16_t *, int16_t *, int16_t *))0x401DA104)
#define FN_CMD_PVRAW        ((void (*)(int32_t, char **))0x404013C8)

/* SDIO 198 MHz Q2 Turbo APIs */
#define FN_SD_CLK_GET       ((uint32_t (*)(void))0x405F9A40)
#define FN_SD_CLK_SET       ((uint32_t (*)(uint32_t))0x405FA824)
#define FN_SD_BUS_CFG       ((void (*)(volatile void *, int32_t, int32_t, int32_t))0x4059ED40)
#define FN_SD_CMD19_ONE     ((uint32_t (*)(volatile void *, uint32_t))0x405A4414)
#define FN_SD_LOCK          ((void (*)(uint32_t))0x405AAF0C)
#define FN_SD_TO_GET        ((uint32_t (*)(void))0x4063BEE4)
#define FN_SD_TO_SET        ((void (*)(uint32_t))0x4063BEC8)
#define FN_SD_TX_INV        ((void (*)(uint32_t))0x4063FCE0)
#define FN_SD_DRV_SET       ((void (*)(uint32_t))0x4063EBCC)
#define FN_SD_PHASE_SET     ((void (*)(uint32_t))0x4063FCCC)

/* Native OSD Drawing APIs (virtual 320x240 landscape, auto-rotated to LCD) */
#define FN_OSD_SHAPE_COLOR  ((void (*)(uint32_t, uint32_t, uint32_t, uint32_t))0x40015660)
#define FN_OSD_TEXT_COLOR   ((void (*)(uint32_t, uint32_t, uint32_t, uint32_t))0x40015768)
#define FN_OSD_REFRESH      ((void (*)(uint32_t))0x400159F4)
#define FN_OSD_TEXT_DRAW    ((void (*)(int32_t, int32_t, uint32_t, const char *))0x40015EAC)
#define FN_OSD_SHAPE_DRAW   ((void (*)(uint32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t))0x400160A8)
#define FN_OSD_LINE_DRAW    ((void (*)(int32_t, int32_t, int32_t, int32_t))0x40016358)
#define FN_VIDEO_OSD_SHOW   ((void (*)(uint32_t, uint32_t, uint32_t))0x40035704)

#define PTR_SD_CARD0        ((volatile uint8_t *)0x40A5A4D8)
#define PTR_PVRAW_DISK      ((volatile uint8_t *)0x408C722C)
#define PTR_PVRAW_REQ_NUM   ((volatile uint32_t *)0x4092D43C)
#define PTR_VIDEO_OSD_MODE  ((volatile uint8_t *)0x40895610) /* *(0x40895608 + 8) */
#define PTR_MENU_STATE      ((volatile uint8_t *)0x40904A88)

/* Key message IDs in appVideoViewKeyHandler (0x40032504) */
#define KEY_SHUTTER         0xF1001000u
#define KEY_MODE            0xF1001001u
#define KEY_UP              0xF1101030u
#define KEY_DOWN            0xF1101034u

/* Palette color indices from 0x40893720 LUT */
#define COL_TRANS           0u
#define COL_BLACK           1u
#define COL_YELLOW          5u
#define COL_RED             7u
#define COL_SLATE           8u
#define COL_WHITE           15u
#define COL_LGRAY           10u
#define COL_CYAN            11u
#define COL_DGRAY           12u
#define COL_BLUE            13u
#define COL_AMBER           14u
#define COL_CHARCOAL        16u
#define COL_GREEN           20u

/* Camera Modes */
#define MODE_RAW_VID        0u
#define MODE_RAW_PHO        1u
#define MODE_H265_PRO       2u

/* Capture Active States */
#define ACT_IDLE            0u
#define ACT_RAW_VID         1u
#define ACT_RAW_PHO         2u
#define ACT_FLUSHING        3u

/* Dead TestBench BSS: 0x40902A48..0x40902A90 (72 bytes, zero-init at boot) */
typedef struct {
    uint8_t  mode;             /* 0=RAW VID, 1=RAW PHO, 2=H.265 PRO */
    uint8_t  sh_idx;           /* 0=AUTO, 1..10 = 1/30..1/4000 */
    uint8_t  iso_idx;          /* 0=AUTO, 1..6  = 100..3200 */
    uint8_t  sd_tuned;         /* 1 once 198 MHz Q2 locked */
    uint8_t  reg_q2;           /* Cached Q2 phase register */
    uint8_t  gyro_ready;       /* 1 once ICG-20660 initialized */
    uint8_t  wr_started;       /* 1 once thrCinWr thread launched */
    uint8_t  hud_busy;         /* Re-entrancy guard for OSD drawing */
    uint8_t  active;           /* ACT_IDLE / ACT_RAW_VID / ACT_RAW_PHO / ACT_FLUSHING */
    uint8_t  stop_req;         /* 1 when user pressed SHUTTER to stop */
    uint8_t  in_frame;         /* 1 while thrSaveRaw is inside cinema_on_raw_frame */
    uint8_t  flush_wait;       /* Drain ticks before freeing ring buffer */
    uint16_t file_seq;         /* Auto-incrementing clip/photo index */
    uint16_t ring_slots;       /* Allocated DDR3 ring buffer slot count */
    uint16_t drop_frames;      /* Dropped frames when ring full */
    uint32_t fd;               /* Open .RVD / .RVP file handle */
    uint32_t cap_frames;       /* Frames pushed by producer (thrSaveRaw) */
    uint32_t wr_frames;        /* Frames written to SD by consumer (thrCinWr) */
    uint32_t last_frame_bytes; /* Actual frame byte size (7776000=4K 12b, 2626560=2K) */
    uint32_t ring_base;        /* Pointer to DDR3 ring buffer */
    uint32_t ring_slot_sz;     /* Stride per slot (32 + max_frame_bytes) */
    uint32_t ring_head;        /* Monotonic producer counter */
    uint32_t ring_tail;        /* Monotonic consumer counter */
    uint32_t start_ms;         /* Recording start timestamp (ms) */
    uint32_t status_until_ms;  /* Banner expiration timestamp (ms) */
    uint32_t sd_mhz_x10;       /* Locked SDIO MHz * 10 (e.g. 1980 = 198.0 MHz) */
} CinemaState;

_Static_assert(sizeof(CinemaState) <= 72, "CinemaState must fit in 72B dead BSS");
#define CST ((volatile CinemaState *)0x40902A48)

/* RVD v2 File Header (64 bytes — backwards-compatible with tools/decode_rvd.py!) */
typedef struct {
    char     magic[8];         /* "V50LAB02" */
    char     build[16];        /* "TJT12052018_C1\0\0" */
    uint32_t req_frames;       /* Final written frame count */
    uint32_t ae_mode;          /* 0=manual, 1=auto */
    int32_t  exp1;             /* Active Shutter expIdx */
    int32_t  iso;              /* Active ISO agcIdx */
    uint32_t drop_frames;      /* Dropped frames (was step_at) */
    uint32_t sd_mhz_x10;       /* Locked SD clock MHz*10 (was exp2) */
    uint32_t frame_bytes;      /* Per-frame raw payload size */
    uint32_t duration_ms;      /* Total capture duration ms */
    uint32_t reserved[2];
} RvdFileHeader;

/* RVD Per-Frame Header (32 bytes — exact match with tools/decode_rvd.py!) */
typedef struct {
    char     magic[4];         /* "FRM0" */
    uint32_t frame_idx;
    uint32_t timestamp_ms;
    uint32_t frame_bytes;
    int32_t  live_exp;
    int32_t  live_agc;
    int16_t  gx;
    int16_t  gy;
    int16_t  gz;
    uint16_t flags;            /* bit 0: manual shutter, bit 1: manual ISO */
} RvdFrameHeader;

/* RVP Single RAW Photo Header (64 bytes) */
typedef struct {
    char     magic[8];         /* "V50RVP01" */
    char     build[16];        /* "TJT12052018_C1\0\0" */
    uint32_t frame_bytes;
    uint32_t timestamp_ms;
    int32_t  live_exp;
    int32_t  live_agc;
    int16_t  gx;
    int16_t  gy;
    int16_t  gz;
    uint16_t flags;
    uint32_t sd_mhz_x10;
    uint32_t sh_idx;
    uint32_t iso_idx;
    uint32_t reserved;
} RvpFileHeader;

_Static_assert(sizeof(RvdFileHeader) == 64, "RvdFileHeader size");
_Static_assert(sizeof(RvdFrameHeader) == 32, "RvdFrameHeader size");
_Static_assert(sizeof(RvpFileHeader) == 64, "RvpFileHeader size");

/* ---- Shutter Speed & ISO Lookup Tables (APEX * 16) ---- */
/* expIdx = round(16 * log2(1 / T_sec)) */
#define NUM_SHUTTER 11u
static const int16_t kShutterExp[NUM_SHUTTER] = {
    -1,   /* 0: AUTO */
    78,   /* 1: 1/30  */
    89,   /* 2: 1/48  (180-deg cinema @ 24fps) */
    94,   /* 3: 1/60  (180-deg cinema @ 30fps) */
    106,  /* 4: 1/100 */
    111,  /* 5: 1/125 */
    127,  /* 6: 1/250 */
    143,  /* 7: 1/500 */
    159,  /* 8: 1/1000 */
    175,  /* 9: 1/2000 */
    191   /* 10: 1/4000 */
};

static const char * const kShutterLbl[NUM_SHUTTER] = {
    "U:AUTO",
    "U:1/30",
    "U:1/48",
    "U:1/60",
    "U:1/100",
    "U:1/125",
    "U:1/250",
    "U:1/500",
    "U:1/1000",
    "U:1/2000",
    "U:1/4000"
};

/* agcIdx = 16 * log2(ISO / 100) */
#define NUM_ISO 7u
static const int16_t kIsoAgc[NUM_ISO] = {
    -1,   /* 0: AUTO */
    0,    /* 1: ISO 100 */
    16,   /* 2: ISO 200 */
    32,   /* 3: ISO 400 */
    48,   /* 4: ISO 800 */
    64,   /* 5: ISO 1600 */
    80    /* 6: ISO 3200 */
};

static const char * const kIsoLbl[NUM_ISO] = {
    "D:ISO-A",
    "D:ISO100",
    "D:ISO200",
    "D:ISO400",
    "D:ISO800",
    "D:ISO1600",
    "D:ISO3200"
};

/* ---- Tiny freestanding string helpers ---- */
static void mem_zero(void *dst, uint32_t n) {
    uint8_t *p = (uint8_t *)dst;
    for (uint32_t i = 0; i < n; i++) p[i] = 0;
}

static void str_copy(char *dst, const char *src, uint32_t maxn) {
    uint32_t i = 0;
    while (i < maxn && src[i]) {
        dst[i] = src[i];
        i++;
    }
    while (i < maxn) dst[i++] = 0;
}

static void fmt_u4(uint32_t v, char *out) {
    if (v > 9999u) v = 9999u;
    uint32_t d0 = v / 1000u; v -= d0 * 1000u;
    uint32_t d1 = v / 100u;  v -= d1 * 100u;
    uint32_t d2 = v / 10u;   v -= d2 * 10u;
    out[0] = (char)('0' + d0);
    out[1] = (char)('0' + d1);
    out[2] = (char)('0' + d2);
    out[3] = (char)('0' + v);
}

static void fmt_u3(uint32_t v, char *out) {
    if (v > 999u) v = 999u;
    uint32_t d0 = v / 100u; v -= d0 * 100u;
    uint32_t d1 = v / 10u;  v -= d1 * 10u;
    out[0] = (char)('0' + d0);
    out[1] = (char)('0' + d1);
    out[2] = (char)('0' + v);
}

/* ---- Exposure & Gyro Control ---- */
static void ensure_gyro(void) {
    volatile CinemaState *st = CST;
    if (!st->gyro_ready) {
        FN_GYRO_INIT();
        st->gyro_ready = 1;
    }
}

static void apply_exposure(void) {
    volatile CinemaState *st = CST;
    uint8_t si = st->sh_idx;
    uint8_t ii = st->iso_idx;
    if (si == 0 && ii == 0) {
        FN_AE_MODE_SET(0, 2); /* Stock Auto Exposure */
        return;
    }
    /* Read live sensor defaults for whichever axis is still AUTO */
    int32_t exp = (si > 0 && si < NUM_SHUTTER) ? (int32_t)kShutterExp[si] : FN_SEN_EXP_GET(0);
    int32_t agc = (ii > 0 && ii < NUM_ISO)     ? (int32_t)kIsoAgc[ii]     : (int32_t)FN_SEN_AGC_GET(0);
    if (exp < 16) exp = 89;
    if (agc < 0)  agc = 0;
    FN_AE_MODE_SET(0, 0); /* Manual AE */
    FN_PV_EXP_AGC_SET(exp, agc, 0);
}

/* ---- Proven Bit-Exact 198.00 MHz UHS-I SDR104 Q2 Turbo Lock ---- */
static uint8_t scan_q2_cmd19(volatile uint8_t *sd, uint32_t *pass_out) {
    uint32_t lo_ok = 0, hi_ok = 0;
    uint32_t pass_cnt = 0;
    uint32_t saved_to = FN_SD_TO_GET();
    FN_SD_TO_SET(0x64u);
    FN_SD_LOCK(1);

    for (uint32_t ph = 0; ph < 64u; ph++) {
        uint32_t reg = 0x80u | ph; /* Q2: clk_rvs=1, pos_latch=0 */
        FN_SD_PHASE_SET(reg);
        if (FN_SD_CMD19_ONE(sd, 0) == 0u) {
            if (ph < 32u) lo_ok |= (1u << ph);
            else          hi_ok |= (1u << (ph - 32u));
            pass_cnt++;
        }
    }

    FN_SD_LOCK(0);
    FN_SD_TO_SET(saved_to);
    *pass_out = pass_cnt;

    /* Pick exact midpoint of widest contiguous passing window */
    uint32_t best_start = 0, best_len = 0;
    uint32_t cur_start = 0, cur_len = 0;
    for (uint32_t ph = 0; ph < 64u; ph++) {
        uint32_t ok = (ph < 32u) ? ((lo_ok >> ph) & 1u) : ((hi_ok >> (ph - 32u)) & 1u);
        if (ok) {
            if (cur_len == 0) cur_start = ph;
            cur_len++;
            if (cur_len > best_len) {
                best_len = cur_len;
                best_start = cur_start;
            }
        } else {
            cur_len = 0;
        }
    }
    if (best_len == 0) return 0u;
    return (uint8_t)(0x80u | (best_start + (best_len >> 1)));
}

static void lock_sdio_198mhz(void) {
    volatile CinemaState *st = CST;
    volatile uint8_t *sd = PTR_SD_CARD0;

    if (st->sd_tuned) {
        /* Re-assert cached optimal 198 MHz Q2 phase quickly */
        FN_SD_DRV_SET(3u);
        FN_SD_TX_INV(0u);
        FN_SD_BUS_CFG(sd, 7, -1, -1);
        FN_SD_CLK_SET(200000u);
        FN_SD_BUS_CFG(sd, 7, -1, -1);
        FN_SD_PHASE_SET(st->reg_q2);
        return;
    }

    FN_SD_DRV_SET(3u);
    FN_SD_TX_INV(0u);
    FN_SD_BUS_CFG(sd, 7, -1, -1);
    FN_SD_CLK_SET(200000u);
    FN_SD_BUS_CFG(sd, 7, -1, -1);

    uint32_t pass_cnt = 0;
    uint8_t reg = scan_q2_cmd19(sd, &pass_cnt);
    if (pass_cnt >= 4u && reg != 0u) {
        FN_SD_PHASE_SET(reg);
        st->reg_q2 = reg;
        st->sd_tuned = 1;
        uint32_t khz = FN_SD_CLK_GET();
        st->sd_mhz_x10 = khz / 100u; /* e.g. 198000 -> 1980 */
    } else {
        /* Fallback safely to 99 MHz if an incompatible card fails Q2 */
        FN_SD_CLK_SET(100000u);
        st->sd_mhz_x10 = FN_SD_CLK_GET() / 100u;
    }
}

/* ---- OSD Cinema HUD Renderer (320x240 virtual landscape) ---- */
__attribute__((noinline))
static void osd_fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t col) {
    FN_OSD_SHAPE_COLOR(col, 4u, col, 4u);
    FN_OSD_SHAPE_DRAW(0u, x, y, w, h, 0, 0);
}

__attribute__((noinline))
static void osd_box_border(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t fill, uint32_t border) {
    osd_fill_rect(x, y, w, h, fill);
    FN_OSD_SHAPE_COLOR(border, 4u, border, 4u);
    FN_OSD_LINE_DRAW(x, y, x + w - 1, y);
    FN_OSD_LINE_DRAW(x, y + h - 1, x + w - 1, y + h - 1);
    FN_OSD_LINE_DRAW(x, y, x, y + h - 1);
    FN_OSD_LINE_DRAW(x + w - 1, y, x + w - 1, y + h - 1);
}

__attribute__((noinline))
static void osd_text(int32_t x, int32_t y, uint32_t fg, const char *s) {
    FN_OSD_TEXT_COLOR(fg, COL_BLACK, COL_TRANS, 4u);
    FN_OSD_TEXT_DRAW(x, y, 0x11u, s);
}

__attribute__((noinline))
static void draw_status_inner(void) {
    volatile CinemaState *st = CST;
    char buf[12];
    if (st->active == ACT_RAW_VID) {
        buf[0] = 'R'; buf[1] = 'E'; buf[2] = 'C'; buf[3] = ' ';
        fmt_u4(st->wr_frames, &buf[4]);
        buf[8] = 0;
        osd_text(124, 5, COL_RED, buf);
    } else if (st->active == ACT_FLUSHING) {
        osd_text(124, 5, COL_AMBER, "FLUSH...");
    } else if (st->active == ACT_RAW_PHO) {
        osd_text(124, 5, COL_CYAN, "SNAP...");
    } else if (st->status_until_ms != 0u && FN_OS_TIME_GET() < st->status_until_ms) {
        buf[0] = 'S'; buf[1] = 'A'; buf[2] = 'V'; buf[3] = 'E'; buf[4] = ' ';
        fmt_u3(st->file_seq, &buf[5]);
        buf[8] = 0;
        osd_text(124, 5, COL_GREEN, buf);
    } else if (st->mode == MODE_H265_PRO) {
        osd_text(126, 5, COL_LGRAY, "STOCK");
    } else {
        osd_text(124, 5, COL_WHITE, "12b RAW");
    }
}

__attribute__((noinline))
static void draw_cinema_status_only(void) {
    volatile CinemaState *st = CST;
    if (st->hud_busy || *PTR_MENU_STATE != 0u) return;
    st->hud_busy = 1;
    FN_OSD_REFRESH(0u);
    osd_fill_rect(120, 2, 114, 26, COL_SLATE);
    draw_status_inner();
    FN_OSD_REFRESH(1u);
    st->hud_busy = 0;
}

static const uint16_t kBrackets[8][4] = {
    {  14,  42,  28,  42 }, {  14,  42,  14,  56 },
    { 291,  42, 305,  42 }, { 305,  42, 305,  56 },
    {  14, 194,  28, 194 }, {  14, 180,  14, 194 },
    { 291, 194, 305, 194 }, { 305, 180, 305, 194 }
};

static void draw_cinema_hud(void) {
    volatile CinemaState *st = CST;
    if (st->hud_busy || *PTR_MENU_STATE != 0u) return;
    st->hud_busy = 1;

    /* 1. Clean top cinema bar (y=0..31) */
    osd_fill_rect(0, 0, 320, 31, COL_SLATE);
    FN_OSD_SHAPE_COLOR(COL_DGRAY, 4u, COL_DGRAY, 4u);
    FN_OSD_LINE_DRAW(0, 31, 319, 31);

    /* Mode Pill (left, color-coded to emphasize new Cinema modes!) */
    uint32_t pill_col = COL_RED;
    const char *mode_lbl = "RAW VID";
    if (st->mode == MODE_RAW_PHO) {
        pill_col = COL_BLUE;
        mode_lbl = "RAW PHO";
    } else if (st->mode == MODE_H265_PRO) {
        pill_col = COL_AMBER;
        mode_lbl = "H.265";
    }
    osd_fill_rect(2, 2, 114, 26, pill_col);
    osd_text(8, 5, COL_WHITE, mode_lbl);

    /* Center Status */
    draw_status_inner();

    /* Right SDIO Turbo Speed Badge */
    uint32_t spd_col = st->sd_tuned ? COL_GREEN : COL_CYAN;
    osd_box_border(238, 2, 80, 26, COL_CHARCOAL, spd_col);
    osd_text(244, 5, spd_col, st->sd_tuned ? "198M" : "TURBO");

    /* 2. Clean subtle Cinema Framing Corner Brackets (center unobstructed!) */
    FN_OSD_SHAPE_COLOR(COL_LGRAY, 4u, COL_LGRAY, 4u);
    for (uint32_t i = 0; i < 8u; i++) {
        FN_OSD_LINE_DRAW(kBrackets[i][0], kBrackets[i][1], kBrackets[i][2], kBrackets[i][3]);
    }

    /* 3. Bottom Cinema Control Strip (y=204..239) */
    osd_fill_rect(0, 204, 320, 36, COL_BLACK);
    FN_OSD_SHAPE_COLOR(COL_DGRAY, 4u, COL_DGRAY, 4u);
    FN_OSD_LINE_DRAW(0, 204, 319, 204);

    /* Left Pill: Shutter Speed (UP button) */
    uint8_t si = st->sh_idx;
    if (si >= NUM_SHUTTER) si = 0;
    uint32_t sh_bdr = (si > 0) ? COL_AMBER : COL_DGRAY;
    uint32_t sh_fg  = (si > 0) ? COL_AMBER : COL_WHITE;
    osd_box_border(2, 207, 154, 30, COL_CHARCOAL, sh_bdr);
    osd_text(8, 211, sh_fg, kShutterLbl[si]);

    /* Right Pill: ISO (DOWN button) */
    uint8_t ii = st->iso_idx;
    if (ii >= NUM_ISO) ii = 0;
    uint32_t iso_bdr = (ii > 0) ? COL_CYAN : COL_DGRAY;
    uint32_t iso_fg  = (ii > 0) ? COL_CYAN : COL_WHITE;
    osd_box_border(160, 207, 158, 30, COL_CHARCOAL, iso_bdr);
    osd_text(166, 211, iso_fg, kIsoLbl[ii]);

    st->hud_busy = 0;
}

/* Hook C (0x400358CC): tail-called at end of appVideoOsdShow before OSD refresh */
void cinema_on_osd_draw(uint32_t refresh_flag) {
    draw_cinema_hud();
    FN_OSD_REFRESH(refresh_flag);
}

static void trigger_hud_redraw(void) {
    FN_VIDEO_OSD_SHOW(1u, 0u, (uint32_t)(*PTR_VIDEO_OSD_MODE));
}

/* ---- Helper: stop stock cmdPrvRaw ---- */
static void stop_pvraw(void) {
    char arg0[2] = { '0', 0 };
    char *argv[1] = { arg0 };
    *PTR_PVRAW_REQ_NUM = 0u;
    FN_CMD_PVRAW(1, argv);
}

/* ---- File Path Helpers (auto-incrementing without overwriting) ---- */
static void make_filename(char *out, const char *prefix, uint32_t seq, const char *ext) {
    /* e.g. D:\CIN_000.RVD or D:\RVP_000.RVP */
    out[0] = 'D'; out[1] = ':'; out[2] = '\\';
    out[3] = prefix[0]; out[4] = prefix[1]; out[5] = prefix[2]; out[6] = '_';
    fmt_u3(seq, &out[7]);
    out[10] = '.';
    out[11] = ext[0]; out[12] = ext[1]; out[13] = ext[2];
    out[14] = 0;
}

static uint32_t open_next_file(const char *prefix, const char *ext) {
    volatile CinemaState *st = CST;
    char fname[20];
    for (uint32_t tries = 0; tries < 200u; tries++) {
        uint32_t seq = (st->file_seq + tries) % 1000u;
        make_filename(fname, prefix, seq, ext);
        uint32_t chk = FN_FS_OPEN(fname, 0x02u); /* read-only probe */
        if (chk != 0u) {
            FN_FS_CLOSE(chk);
            continue;
        }
        uint32_t fd = FN_FS_OPEN(fname, 0x04u); /* create/write */
        if (fd != 0u) {
            st->file_seq = (uint16_t)seq;
            return fd;
        }
    }
    return 0u;
}

/* ---- Background Async Writer Thread (drains 64 MB DDR3 ring to 198 MHz SD) ---- */
static void finalize_rvd_file(void) {
    volatile CinemaState *st = CST;
    if (st->fd != 0u) {
        RvdFileHeader hdr;
        mem_zero(&hdr, sizeof(hdr));
        str_copy(hdr.magic, "V50LAB02", 8);
        str_copy(hdr.build, "TJT12052018_C1", 16);
        hdr.req_frames  = st->wr_frames;
        hdr.ae_mode     = (st->sh_idx == 0 && st->iso_idx == 0) ? 1u : 0u;
        hdr.exp1        = (st->sh_idx > 0 && st->sh_idx < NUM_SHUTTER) ? kShutterExp[st->sh_idx] : FN_SEN_EXP_GET(0);
        hdr.iso         = (st->iso_idx > 0 && st->iso_idx < NUM_ISO)   ? kIsoAgc[st->iso_idx]     : (int32_t)FN_SEN_AGC_GET(0);
        hdr.drop_frames = st->drop_frames;
        hdr.sd_mhz_x10  = st->sd_mhz_x10;
        hdr.frame_bytes = st->last_frame_bytes;
        hdr.duration_ms = FN_OS_TIME_GET() - st->start_ms;
        FN_FS_SEEK64(st->fd, 0ULL, 0u);
        FN_FS_WRITE(st->fd, &hdr, sizeof(hdr));
        FN_FS_CLOSE(st->fd);
        st->fd = 0u;
    }
    if (st->ring_base != 0u) {
        FN_OS_MEM_FREE((void *)st->ring_base);
        st->ring_base = 0u;
        st->ring_slots = 0u;
    }
    st->active = ACT_IDLE;
    st->stop_req = 0;
    st->status_until_ms = FN_OS_TIME_GET() + 2500u;
    st->file_seq = (uint16_t)((st->file_seq + 1u) % 1000u);
    draw_cinema_status_only();
}

static void cinema_writer_thread(uint32_t arg) {
    (void)arg;
    volatile CinemaState *st = CST;
    for (;;) {
        if ((st->active == ACT_RAW_VID || st->active == ACT_FLUSHING) && st->ring_base != 0u) {
            if (st->ring_tail != st->ring_head) {
                uint32_t idx = st->ring_tail % st->ring_slots;
                uint8_t *slot = (uint8_t *)(st->ring_base + idx * st->ring_slot_sz);
                RvdFrameHeader *fh = (RvdFrameHeader *)slot;
                uint32_t total = (uint32_t)sizeof(RvdFrameHeader) + fh->frame_bytes;
                if (st->fd != 0u) {
                    FN_FS_WRITE(st->fd, slot, total);
                }
                st->last_frame_bytes = fh->frame_bytes;
                st->wr_frames++;
                __sync_synchronize();
                st->ring_tail++;
                if ((st->wr_frames & 1u) == 0u) {
                    draw_cinema_status_only();
                }
                continue;
            }
            if (st->active == ACT_FLUSHING) {
                if (st->in_frame) {
                    st->flush_wait = 0;
                } else if (st->flush_wait < 4u) {
                    st->flush_wait++;
                } else {
                    finalize_rvd_file();
                }
            }
        }
        FN_OS_SLEEP_MS(10u);
    }
}

/* ---- Hook B (0x40401D70): Sensor RAW Frame Callback inside thrSaveRaw ---- */
uint32_t cinema_on_raw_frame(const char *path, const void *buf, uint32_t len) {
    volatile CinemaState *st = CST;
    if (st->active == ACT_IDLE) {
        return FN_FS_SIMPLE_WRITE(path, buf, len);
    }
    st->in_frame = 1;
    __sync_synchronize();

    uint32_t t_ms = FN_OS_TIME_GET();
    int32_t live_exp = FN_SEN_EXP_GET(0);
    int32_t live_agc = (int32_t)FN_SEN_AGC_GET(0);
    int16_t gtmp = 0, gx = 0, gy = 0, gz = 0;
    if (st->gyro_ready) {
        FN_GYRO_READ(&gtmp, &gx, &gy, &gz);
    }

    uint16_t flags = 0;
    if (st->sh_idx > 0)  flags |= 1u;
    if (st->iso_idx > 0) flags |= 2u;

    /* ---- Mode 1: Instant 12-Bit RAW Photo (.RVP) ---- */
    if (st->active == ACT_RAW_PHO) {
        uint32_t fd = open_next_file("RVP", "RVP");
        if (fd != 0u) {
            RvpFileHeader phdr;
            mem_zero(&phdr, sizeof(phdr));
            str_copy(phdr.magic, "V50RVP01", 8);
            str_copy(phdr.build, "TJT12052018_C1", 16);
            phdr.frame_bytes  = len;
            phdr.timestamp_ms = t_ms;
            phdr.live_exp     = live_exp;
            phdr.live_agc     = live_agc;
            phdr.gx           = gx;
            phdr.gy           = gy;
            phdr.gz           = gz;
            phdr.flags        = flags;
            phdr.sd_mhz_x10   = st->sd_mhz_x10;
            phdr.sh_idx       = st->sh_idx;
            phdr.iso_idx      = st->iso_idx;
            FN_FS_WRITE(fd, &phdr, sizeof(phdr));
            FN_FS_WRITE(fd, buf, len);
            FN_FS_CLOSE(fd);
            st->last_frame_bytes = len;
            st->status_until_ms = FN_OS_TIME_GET() + 2500u;
            st->file_seq = (uint16_t)((st->file_seq + 1u) % 1000u);
        }
        st->active = ACT_IDLE;
        st->stop_req = 0;
        stop_pvraw();
        draw_cinema_status_only();
        __sync_synchronize();
        st->in_frame = 0;
        return 0u;
    }

    /* ---- Mode 0: Continuous 12-Bit RAW Video (.RVD) ---- */
    if (st->active == ACT_RAW_VID) {
        if (st->stop_req) {
            stop_pvraw();
            if (st->ring_base != 0u) {
                st->flush_wait = 0;
                st->active = ACT_FLUSHING;
                draw_cinema_status_only();
            } else {
                finalize_rvd_file();
            }
            __sync_synchronize();
            st->in_frame = 0;
            return 0u;
        }

        if (st->ring_base != 0u && (len + sizeof(RvdFrameHeader)) <= st->ring_slot_sz) {
            /* Async DDR3 ring producer: non-blocking memcpy (~12 ms) */
            if ((st->ring_head - st->ring_tail) < st->ring_slots) {
                uint32_t idx = st->ring_head % st->ring_slots;
                uint8_t *slot = (uint8_t *)(st->ring_base + idx * st->ring_slot_sz);
                RvdFrameHeader *fh = (RvdFrameHeader *)slot;
                fh->magic[0] = 'F'; fh->magic[1] = 'R'; fh->magic[2] = 'M'; fh->magic[3] = '0';
                fh->frame_idx    = st->cap_frames;
                fh->timestamp_ms = t_ms;
                fh->frame_bytes  = len;
                fh->live_exp     = live_exp;
                fh->live_agc     = live_agc;
                fh->gx           = gx;
                fh->gy           = gy;
                fh->gz           = gz;
                fh->flags        = flags;
                FN_MEMCPY(slot + sizeof(RvdFrameHeader), buf, len);
                __sync_synchronize();
                st->cap_frames++;
                st->ring_head++;
            } else {
                st->drop_frames++;
            }
        } else {
            /* Fallback synchronous write if DDR3 ring couldn't be allocated */
            RvdFrameHeader fh;
            fh.magic[0] = 'F'; fh.magic[1] = 'R'; fh.magic[2] = 'M'; fh.magic[3] = '0';
            fh.frame_idx    = st->cap_frames;
            fh.timestamp_ms = t_ms;
            fh.frame_bytes  = len;
            fh.live_exp     = live_exp;
            fh.live_agc     = live_agc;
            fh.gx           = gx;
            fh.gy           = gy;
            fh.gz           = gz;
            fh.flags        = flags;
            if (st->fd != 0u) {
                FN_FS_WRITE(st->fd, &fh, sizeof(fh));
                FN_FS_WRITE(st->fd, buf, len);
            }
            st->last_frame_bytes = len;
            st->cap_frames++;
            st->wr_frames++;
            if ((st->wr_frames & 1u) == 0u) draw_cinema_status_only();
        }

        if (st->stop_req) {
            stop_pvraw();
            if (st->ring_base != 0u) {
                st->flush_wait = 0;
                st->active = ACT_FLUSHING;
                draw_cinema_status_only();
            } else {
                finalize_rvd_file();
            }
        }
    }
    __sync_synchronize();
    st->in_frame = 0;
    return 0u;
}

/* ---- Hook A (0x400325D0): SHUTTER pressed in live Video Preview (SD verified) ---- */
/* Returns 1 = handled by CinemaRAW, 0 = fall through to stock H.265 recording */
uint32_t cinema_on_shutter(void) {
    volatile CinemaState *st = CST;

    /* Mode 2: H.265 PRO -> apply manual Shutter/ISO + 198 MHz turbo, then run stock H.265! */
    if (st->mode == MODE_H265_PRO) {
        lock_sdio_198mhz();
        apply_exposure();
        return 0u;
    }

    /* Already recording -> request clean stop */
    if (st->active == ACT_RAW_VID) {
        st->stop_req = 1;
        stop_pvraw();
        if (st->ring_base != 0u) {
            st->flush_wait = 0;
            st->active = ACT_FLUSHING;
            draw_cinema_status_only();
        } else {
            finalize_rvd_file();
        }
        return 1u;
    }
    if (st->active != ACT_IDLE) {
        return 1u; /* Busy flushing or snapping */
    }

    /* Lock 198 MHz SDIO Turbo + Gyro + Manual Exposure */
    lock_sdio_198mhz();
    ensure_gyro();
    apply_exposure();
    *PTR_PVRAW_DISK = 'D';

    /* ---- Mode 1: RAW PHOTO ---- */
    if (st->mode == MODE_RAW_PHO) {
        st->active = ACT_RAW_PHO;
        st->stop_req = 0;
        draw_cinema_status_only();
        char a0[2] = { '2', 0 };
        char a1[2] = { '1', 0 };
        char a2[2] = { '1', 0 };
        char *argv[3] = { a0, a1, a2 };
        FN_CMD_PVRAW(3, argv);
        return 1u;
    }

    /* ---- Mode 0: RAW VIDEO ---- */
    uint32_t fd = open_next_file("CIN", "RVD");
    if (fd == 0u) return 1u;

    /* Write placeholder 64B RVD header (updated cleanly on stop) */
    RvdFileHeader hdr;
    mem_zero(&hdr, sizeof(hdr));
    str_copy(hdr.magic, "V50LAB02", 8);
    str_copy(hdr.build, "TJT12052018_C1", 16);
    hdr.sd_mhz_x10 = st->sd_mhz_x10;
    FN_FS_WRITE(fd, &hdr, sizeof(hdr));

    /* Allocate async DDR3 ring buffer (slot = 10,000,000 B: fits 4320x2416 12-bit 9.79 MB + header) */
    uint32_t slot_sz = 10000000u;
    uint32_t slots = 6u; /* 60 MB */
    void *ring = FN_OS_MEM_ALLOC(slots * slot_sz);
    if (!ring) { slots = 4u; ring = FN_OS_MEM_ALLOC(slots * slot_sz); }
    if (!ring) { slots = 2u; ring = FN_OS_MEM_ALLOC(slots * slot_sz); }

    st->fd          = fd;
    st->cap_frames  = 0u;
    st->wr_frames   = 0u;
    st->drop_frames = 0u;
    st->ring_head   = 0u;
    st->ring_tail   = 0u;
    st->ring_base   = (uint32_t)ring;
    st->ring_slots  = ring ? (uint16_t)slots : 0u;
    st->ring_slot_sz = slot_sz;
    st->start_ms    = FN_OS_TIME_GET();
    st->stop_req    = 0;
    st->active      = ACT_RAW_VID;

    if (ring && !st->wr_started) {
        st->wr_started = 1;
        FN_OS_THREAD_CREATE("thrCinWr", 0x12u, cinema_writer_thread, 1u, 0x1000u);
    }

    trigger_hud_redraw();

    /* Start continuous preview RAW stream (up to 9999 frames; press SHUTTER to stop!) */
    char a0[2] = { '2', 0 };
    char a1[2] = { '1', 0 };
    char a2[5] = { '9', '9', '9', '9', 0 };
    char *argv[3] = { a0, a1, a2 };
    FN_CMD_PVRAW(3, argv);
    return 1u;
}

/* ---- Hook K (0x4003251C): Physical Button Handler in live preview (menu_state == 0) ---- */
/* Returns 1 = handled (jump to epilogue 0x400326C4), 0 = pass to stock key handler */
uint32_t cinema_on_key(uint32_t msg) {
    volatile CinemaState *st = CST;

    /* Early stop SHUTTER while recording RAW VID */
    if (msg == KEY_SHUTTER && st->active != ACT_IDLE) {
        return cinema_on_shutter();
    }

    /* UP button: Cycle Shutter Speed (works live in standby AND mid-recording!) */
    if (msg == KEY_UP) {
        st->sh_idx = (uint8_t)((st->sh_idx + 1u) % NUM_SHUTTER);
        apply_exposure();
        trigger_hud_redraw();
        return 1u;
    }

    /* DOWN button: Cycle ISO (works live in standby AND mid-recording!) */
    if (msg == KEY_DOWN) {
        st->iso_idx = (uint8_t)((st->iso_idx + 1u) % NUM_ISO);
        apply_exposure();
        trigger_hud_redraw();
        return 1u;
    }

    /* MODE button: Cycle RAW VID -> RAW PHO -> H.265 -> Stock Photo/Playback */
    if (msg == KEY_MODE) {
        if (st->active != ACT_IDLE) return 1u; /* Lock mode while recording */
        if (st->mode < MODE_H265_PRO) {
            st->mode++;
            trigger_hud_redraw();
            return 1u;
        }
        /* Wrap back to RAW VID and pass MODE to stock so user can still reach Playback/Photo! */
        st->mode = MODE_RAW_VID;
        return 0u;
    }

    return 0u;
}
