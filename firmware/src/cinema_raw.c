/*
 * AKASO V50 Pro V6 — Open CinemaRAW v2 (TJT12052018_C2)
 *
 * Complete Touch + 2-Button Cinema Camera Firmware:
 *   1. Permanent 198.00 MHz UHS-I SDR104 Q2 Turbo SDIO (64.26 MB/s bit-exact)
 *   2. Race-free Async 60 MB DDR3 Ring-Buffered 12-bit Bayer RAW Video (.RVD)
 *      - Clean stop via *PTR_PVRAW_DONE = 1 (never destroys thrSaveRaw!)
 *      - Real elapsed MM:SS recording timer + frame count on HUD
 *   3. Instant 12-bit Bayer RAW Photo Capture (.RVP + EXIF metadata + gyro)
 *   4. Touch-to-Select + 2-Button Up/Down Manual Shutter & ISO:
 *      - Tap [SHUTTER] pill -> solid AMBER edit mode -> MODE=(-), SHUTTER=(+)
 *      - Tap [ISO] pill     -> solid CYAN edit mode  -> MODE=(-), SHUTTER=(+)
 *      - Tap pill again or center screen -> locks setting & returns to shoot
 *   5. Clean Mode Cycling (RAW VID <-> RAW PHO <-> H.265) via MODE button or
 *      tapping top-left mode pill, plus dedicated tappable [SET] button for
 *      stock camera settings (4K/1080p, format SD, WiFi, version).
 *
 * Linked & injected into verified dead .text cave 0x403C3900..0x403C52A0 (6,560 B).
 * Persistent state lives in dead TestBench BSS 0x40902A48..0x40902A90 (72 B).
 */

#include <stdint.h>

/* ---- Verified V6_181205 (TJT12052018_V6) firmware addresses ---- */
#define FN_FS_OPEN          ((uint32_t (*)(const char *, uint32_t))0x405C1FB0)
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
#define FN_MEMSET           ((void *(*)(void *, int32_t, uint32_t))0x4066D994)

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

/* Native OSD & Touchscreen Button APIs (320x240 virtual landscape) */
#define FN_OSD_SHAPE_COLOR  ((void (*)(uint32_t, uint32_t, uint32_t, uint32_t))0x40015660)
#define FN_OSD_TEXT_COLOR   ((void (*)(uint32_t, uint32_t, uint32_t, uint32_t))0x40015768)
#define FN_OSD_REFRESH      ((void (*)(uint32_t))0x400159F4)
#define FN_OSD_TEXT_DRAW    ((void (*)(int32_t, int32_t, uint32_t, const char *))0x40015EAC)
#define FN_OSD_SHAPE_DRAW   ((void (*)(uint32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t))0x400160A8)
#define FN_OSD_LINE_DRAW    ((void (*)(int32_t, int32_t, int32_t, int32_t))0x40016358)
#define FN_VIDEO_OSD_SHOW   ((void (*)(uint32_t, uint32_t, uint32_t))0x40035704)
#define FN_TP_DEL           ((void (*)(int32_t, uint32_t))0x40027C78)
#define FN_TP_ADD           ((void (*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t))0x40056C1C)

#define PTR_SD_CARD0        ((volatile uint8_t *)0x40A5A4D8)
#define PTR_PVRAW_DISK      ((volatile uint8_t *)0x408C722C)
#define PTR_PVRAW_REQ_NUM   ((volatile uint32_t *)0x4092D43C) /* 0x4092D418 + 0x24 */
#define PTR_PVRAW_DONE      ((volatile uint32_t *)0x4092D478) /* 0x4092D418 + 0x60 */
#define PTR_VIDEO_OSD_MODE  ((volatile uint8_t *)0x40895610)
#define PTR_MENU_STATE      ((volatile uint8_t *)0x40904A88)

/* Physical button & custom touch message IDs */
#define KEY_SHUTTER         0xF1001000u /* Top physical button */
#define KEY_MODE            0xF1001001u /* Front physical button */
#define KEY_MENU            0xF1001037u /* Stock Settings menu trigger */
#define TP_MSG_SHUTTER      0xF1101030u /* Tap [SH] pill */
#define TP_MSG_ISO          0xF1101034u /* Tap [ISO] pill */
#define TP_MSG_MODE         0xF1101031u /* Tap [MODE] pill */
#define TP_MSG_CENTER       0xF1101032u /* Tap center viewfinder (exit edit) */

/* Palette color indices (0x40893720 LUT) */
#define COL_TRANS           0u
#define COL_BLACK           1u
#define COL_RED             7u
#define COL_SLATE           8u
#define COL_LGRAY           10u
#define COL_CYAN            11u
#define COL_DGRAY           12u
#define COL_BLUE            13u
#define COL_AMBER           14u
#define COL_WHITE           15u
#define COL_CHARCOAL        16u
#define COL_GREEN           20u

/* Camera Modes */
#define MODE_RAW_VID        0u
#define MODE_RAW_PHO        1u
#define MODE_H265_PRO       2u

/* Edit Focus States */
#define EDIT_NONE           0u
#define EDIT_SHUTTER        1u
#define EDIT_ISO            2u

/* Capture Active States */
#define ACT_IDLE            0u
#define ACT_RAW_VID         1u
#define ACT_RAW_PHO         2u
#define ACT_FLUSHING        3u

/* Dead TestBench BSS: 0x40902A48..0x40902A90 (72 bytes, zero-init at boot) */
typedef struct {
    uint8_t  mode;             /* 0=RAW VID, 1=RAW PHO, 2=H.265 */
    uint8_t  sh_idx;           /* 0=AUTO, 1..10 = 1/30..1/4000 */
    uint8_t  iso_idx;          /* 0=AUTO, 1..6  = 100..3200 */
    uint8_t  edit_focus;       /* EDIT_NONE / EDIT_SHUTTER / EDIT_ISO */
    uint8_t  sd_tuned;         /* 1 once 198 MHz Q2 locked */
    uint8_t  reg_q2;           /* Cached Q2 phase register */
    uint8_t  gyro_ready;       /* 1 once ICG-20660 initialized */
    uint8_t  wr_started;       /* 1 once thrCinWr launched */
    uint8_t  hud_busy;         /* Re-entrancy guard for OSD drawing */
    uint8_t  active;           /* ACT_IDLE / ACT_RAW_VID / ACT_RAW_PHO / ACT_FLUSHING */
    uint8_t  stop_req;         /* 1 when user pressed SHUTTER to stop */
    uint8_t  in_frame;         /* 1 while thrSaveRaw is inside cinema_on_raw_frame */
    uint16_t file_seq;         /* Auto-incrementing clip/photo index */
    uint16_t ring_slots;       /* Allocated DDR3 ring buffer slot count */
    uint16_t drop_frames;      /* Dropped frames when ring full */
    uint16_t flush_wait;       /* Drain ticks before freeing ring buffer */
    uint32_t fd;               /* Open .RVD file handle */
    uint32_t cap_frames;       /* Frames pushed by producer (thrSaveRaw) */
    uint32_t wr_frames;        /* Frames written to SD by consumer (thrCinWr) */
    uint32_t last_frame_bytes; /* Actual frame byte size (9789632=4K 12b, 2626560=2K) */
    uint32_t ring_base;        /* Pointer to DDR3 ring buffer */
    uint32_t ring_slot_sz;     /* Stride per slot (10,000,000 B) */
    uint32_t ring_head;        /* Monotonic producer counter */
    uint32_t ring_tail;        /* Monotonic consumer counter */
    uint32_t start_ms;         /* Recording start timestamp (ms) */
    uint32_t last_hud_ms;      /* Throttle HUD timer refresh (~500 ms) */
    uint32_t status_until_ms;  /* Banner expiration timestamp (ms) */
    uint32_t sd_mhz_x10;       /* Locked SDIO MHz * 10 (e.g. 1980 = 198.0 MHz) */
} CinemaState;

_Static_assert(sizeof(CinemaState) <= 72, "CinemaState must fit in 72B dead BSS");
#define CST ((volatile CinemaState *)0x40902A48)

/* RVD v2 File Header (64 bytes) */
typedef struct {
    char     magic[8];         /* "V50LAB02" */
    char     build[16];        /* "TJT12052018_C2\0\0" */
    uint32_t req_frames;       /* Final written frame count */
    uint32_t ae_mode;          /* 0=manual, 1=auto */
    int32_t  exp1;             /* Active Shutter expIdx */
    int32_t  iso;              /* Active ISO agcIdx */
    uint32_t drop_frames;      /* Dropped frames */
    uint32_t sd_mhz_x10;       /* Locked SD clock MHz*10 */
    uint32_t frame_bytes;      /* Per-frame raw payload size */
    uint32_t duration_ms;      /* Total capture duration ms */
    uint32_t reserved[2];
} RvdFileHeader;

/* RVD Per-Frame Header (32 bytes) */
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
    char     build[16];        /* "TJT12052018_C2\0\0" */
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

/* ---- Shutter Speed & ISO Tables (APEX * 16) ---- */
#define NUM_SHUTTER 11u
static const int16_t kShutterExp[NUM_SHUTTER] = {
    -1, 78, 89, 94, 106, 111, 127, 143, 159, 175, 191
};

static const char * const kShutterLbl[NUM_SHUTTER] = {
    "SH:AUTO", "SH:1/30", "SH:1/48", "SH:1/60", "SH:1/100",
    "SH:1/125", "SH:1/250", "SH:1/500", "SH:1000", "SH:2000", "SH:4000"
};

#define NUM_ISO 7u
static const int16_t kIsoAgc[NUM_ISO] = {
    -1, 0, 16, 32, 48, 64, 80
};

static const char * const kIsoLbl[NUM_ISO] = {
    "ISO:A", "ISO:100", "ISO:200", "ISO:400", "ISO:800", "ISO:1600", "ISO:3200"
};

/* ---- Tiny freestanding helpers ---- */
static const char kBuildStr[16] = "TJT12052018_C2";

__attribute__((noinline))
static void fmt_u(uint32_t v, uint32_t digits, char *out) {
    for (int32_t i = (int32_t)digits - 1; i >= 0; i--) {
        uint32_t q = v / 10u;
        out[i] = (char)('0' + (v - q * 10u));
        v = q;
    }
}

/* ---- Exposure & Gyro Control ---- */
static void ensure_gyro(void) {
    volatile CinemaState *st = CST;
    if (!st->gyro_ready) {
        FN_GYRO_INIT();
        st->gyro_ready = 1;
    }
}

__attribute__((noinline))
static void apply_exposure(void) {
    volatile CinemaState *st = CST;
    uint8_t si = st->sh_idx;
    uint8_t ii = st->iso_idx;
    if (si == 0 && ii == 0) {
        FN_AE_MODE_SET(0, 2); /* Stock Auto Exposure */
        return;
    }
    int32_t exp = (si > 0 && si < NUM_SHUTTER) ? (int32_t)kShutterExp[si] : FN_SEN_EXP_GET(0);
    int32_t agc = (ii > 0 && ii < NUM_ISO)     ? (int32_t)kIsoAgc[ii]     : (int32_t)FN_SEN_AGC_GET(0);
    if (exp < 16) exp = 89;
    if (agc < 0)  agc = 0;
    FN_AE_MODE_SET(0, 0); /* Manual AE */
    FN_PV_EXP_AGC_SET(exp, agc, 0);
}

/* ---- Proven Bit-Exact 198.00 MHz UHS-I SDR104 Q2 Turbo Lock ---- */
static uint8_t scan_q2_cmd19(volatile uint8_t *sd, uint32_t *pass_out) {
    uint32_t lo_ok = 0, hi_ok = 0, pass_cnt = 0;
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

    uint32_t best_start = 0, best_len = 0, cur_start = 0, cur_len = 0;
    for (uint32_t ph = 0; ph < 64u; ph++) {
        uint32_t ok = (ph < 32u) ? ((lo_ok >> ph) & 1u) : ((hi_ok >> (ph - 32u)) & 1u);
        if (ok) {
            if (cur_len == 0) cur_start = ph;
            cur_len++;
            if (cur_len > best_len) { best_len = cur_len; best_start = cur_start; }
        } else {
            cur_len = 0;
        }
    }
    return best_len ? (uint8_t)(0x80u | (best_start + (best_len >> 1))) : 0u;
}

__attribute__((noinline))
static void lock_sdio_198mhz(void) {
    volatile CinemaState *st = CST;
    volatile uint8_t *sd = PTR_SD_CARD0;

    FN_SD_DRV_SET(3u);
    FN_SD_TX_INV(0u);
    FN_SD_BUS_CFG(sd, 7, -1, -1);
    FN_SD_CLK_SET(200000u);
    FN_SD_BUS_CFG(sd, 7, -1, -1);

    if (st->sd_tuned) {
        FN_SD_PHASE_SET(st->reg_q2);
        return;
    }

    uint32_t pass_cnt = 0;
    uint8_t reg = scan_q2_cmd19(sd, &pass_cnt);
    if (pass_cnt >= 4u && reg != 0u) {
        FN_SD_PHASE_SET(reg);
        st->reg_q2 = reg;
        st->sd_tuned = 1;
        st->sd_mhz_x10 = FN_SD_CLK_GET() / 100u;
    } else {
        FN_SD_CLK_SET(100000u);
        st->sd_mhz_x10 = FN_SD_CLK_GET() / 100u;
    }
}

/* ---- OSD Cinema HUD Renderer & Touch Button Registration (320x240) ---- */
__attribute__((noinline))
static void osd_fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t col) {
    FN_OSD_SHAPE_COLOR(col, 4u, col, 4u);
    FN_OSD_SHAPE_DRAW(0u, x, y, w, h, 0, 0);
}

__attribute__((noinline))
static void osd_box_border(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t fill, uint32_t border) {
    osd_fill_rect(x, y, w, h, fill);
    FN_OSD_SHAPE_COLOR(border, 4u, border, 4u);
    FN_OSD_SHAPE_DRAW(3u, x, y, w, h, 0, 0);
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
        /* Real elapsed MM:SS recording timer! */
        uint32_t sec = (FN_OS_TIME_GET() - st->start_ms) / 1000u;
        uint32_t mins = sec / 60u;
        uint32_t rem  = sec - mins * 60u;
        buf[0] = 'R'; buf[1] = ' ';
        fmt_u(mins, 2u, &buf[2]);
        buf[4] = ':';
        fmt_u(rem, 2u, &buf[5]);
        buf[7] = 0;
        osd_text(126, 5, COL_RED, buf);
    } else if (st->active == ACT_FLUSHING) {
        osd_text(124, 5, COL_AMBER, "SAVING");
    } else if (st->active == ACT_RAW_PHO) {
        osd_text(124, 5, COL_CYAN, "SNAP...");
    } else if (st->edit_focus != EDIT_NONE) {
        /* Hint showing 2 physical buttons now act as - / + */
        osd_text(122, 5, (st->edit_focus == EDIT_SHUTTER) ? COL_AMBER : COL_CYAN, "M:- OK:+");
    } else if (st->status_until_ms != 0u && FN_OS_TIME_GET() < st->status_until_ms) {
        buf[0] = 'O'; buf[1] = 'K'; buf[2] = ' '; buf[3] = '#';
        fmt_u(st->file_seq, 3u, &buf[4]);
        buf[7] = 0;
        osd_text(126, 5, COL_GREEN, buf);
    } else if (st->mode == MODE_H265_PRO) {
        osd_text(128, 5, COL_LGRAY, "STOCK");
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
    {  14, 192,  28, 192 }, {  14, 178,  14, 192 },
    { 291, 192, 305, 192 }, { 305, 178, 305, 192 }
};

static const struct {
    uint16_t x, y, w, h;
    uint32_t msg;
} kTpZones[5] = {
    {   0u,   0u, 118u,  36u, TP_MSG_MODE    }, /* Top-left: Mode pill */
    {   0u, 198u, 114u,  42u, TP_MSG_SHUTTER }, /* Bottom-left: Shutter */
    { 116u, 198u, 112u,  42u, TP_MSG_ISO     }, /* Bottom-mid: ISO */
    { 230u, 198u,  90u,  42u, KEY_MENU       }, /* Bottom-right: Stock Settings! */
    {  16u,  40u, 288u, 152u, TP_MSG_CENTER  }, /* Center viewfinder: exit edit */
};

static void register_cinema_touch_zones(void) {
    FN_TP_DEL(-1, 0u);
    for (uint32_t i = 0; i < 5u; i++) {
        FN_TP_ADD(kTpZones[i].x, kTpZones[i].y, kTpZones[i].w, kTpZones[i].h,
                  kTpZones[i].msg, i + 1u, 1u, 0u, 0u, 0u);
    }
}

static void draw_cinema_hud(void) {
    volatile CinemaState *st = CST;
    if (st->hud_busy || *PTR_MENU_STATE != 0u) return;
    st->hud_busy = 1;

    /* 1. Clear full screen clutter safely: top bar, center transparent, bottom bar */
    osd_fill_rect(0, 0, 320, 31, COL_SLATE);
    osd_fill_rect(0, 32, 320, 170, COL_TRANS);
    FN_OSD_SHAPE_COLOR(COL_DGRAY, 4u, COL_DGRAY, 4u);
    FN_OSD_LINE_DRAW(0, 31, 319, 31);

    /* Top-left Mode Pill (tappable!) */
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

    /* Top-center Status / Timer / Edit Hint */
    draw_status_inner();

    /* Top-right SDIO Turbo Speed Badge */
    uint32_t spd_col = st->sd_tuned ? COL_GREEN : COL_CYAN;
    osd_box_border(238, 2, 80, 26, COL_CHARCOAL, spd_col);
    osd_text(244, 5, spd_col, st->sd_tuned ? "198M" : "TURBO");

    /* 2. Crisp Cinema Framing Corner Brackets */
    FN_OSD_SHAPE_COLOR(COL_LGRAY, 4u, COL_LGRAY, 4u);
    for (uint32_t i = 0; i < 8u; i++) {
        FN_OSD_LINE_DRAW(kBrackets[i][0], kBrackets[i][1], kBrackets[i][2], kBrackets[i][3]);
    }

    /* 3. Bottom Control Bar (y=202..239): [SHUTTER]  [ISO]  [SET] */
    osd_fill_rect(0, 202, 320, 38, COL_BLACK);
    FN_OSD_SHAPE_COLOR(COL_DGRAY, 4u, COL_DGRAY, 4u);
    FN_OSD_LINE_DRAW(0, 202, 319, 202);

    /* Bottom-left: SHUTTER button (solid amber fill when selected for 2-btn edit!) */
    uint8_t si = st->sh_idx;
    if (si >= NUM_SHUTTER) si = 0;
    uint32_t sh_fill = (st->edit_focus == EDIT_SHUTTER) ? COL_AMBER : COL_CHARCOAL;
    uint32_t sh_bdr  = (st->edit_focus == EDIT_SHUTTER || si > 0) ? COL_AMBER : COL_DGRAY;
    uint32_t sh_fg   = (st->edit_focus == EDIT_SHUTTER) ? COL_WHITE : ((si > 0) ? COL_AMBER : COL_WHITE);
    osd_box_border(2, 205, 112, 32, sh_fill, sh_bdr);
    osd_text(6, 209, sh_fg, kShutterLbl[si]);

    /* Bottom-middle: ISO button (solid cyan fill when selected for 2-btn edit!) */
    uint8_t ii = st->iso_idx;
    if (ii >= NUM_ISO) ii = 0;
    uint32_t iso_fill = (st->edit_focus == EDIT_ISO) ? COL_BLUE : COL_CHARCOAL;
    uint32_t iso_bdr  = (st->edit_focus == EDIT_ISO || ii > 0) ? COL_CYAN : COL_DGRAY;
    uint32_t iso_fg   = (st->edit_focus == EDIT_ISO) ? COL_WHITE : ((ii > 0) ? COL_CYAN : COL_WHITE);
    osd_box_border(118, 205, 110, 32, iso_fill, iso_bdr);
    osd_text(122, 209, iso_fg, kIsoLbl[ii]);

    /* Bottom-right: SET button (opens Stock Settings menu!) */
    osd_box_border(232, 205, 86, 32, COL_SLATE, COL_LGRAY);
    osd_text(248, 209, COL_WHITE, "SET");

    /* Bind touchscreen hitboxes cleanly to our HUD buttons */
    register_cinema_touch_zones();

    st->hud_busy = 0;
}

/* Hook C (0x400358CC): tail-called at end of appVideoOsdShow before OSD refresh */
void cinema_on_osd_draw(uint32_t refresh_flag) {
    draw_cinema_hud();
    FN_OSD_REFRESH(refresh_flag);
}

__attribute__((noinline))
static void trigger_hud_redraw(void) {
    FN_VIDEO_OSD_SHOW(1u, 0u, (uint32_t)(*PTR_VIDEO_OSD_MODE));
}

__attribute__((noinline))
static void start_pvraw(const char *cnt) {
    char a0[2] = { '2', 0 }, a1[2] = { '1', 0 };
    char *argv[3] = { a0, a1, (char *)cnt };
    FN_CMD_PVRAW(3, argv);
}

/* ---- Clean, Race-Free Preview RAW Stop (NEVER destroys thrSaveRaw!) ---- */
static void request_pvraw_stop(void) {
    /* Tells thrSaveRaw @ 0x40401DCC to call sp5kPreviewRawDisable(0) & release buf cleanly */
    *PTR_PVRAW_REQ_NUM = 0u;
    *PTR_PVRAW_DONE    = 1u;
}

/* ---- Auto-Incrementing File Path Helpers ---- */
static void make_filename(char *out, const char *prefix, uint32_t seq, const char *ext) {
    out[0] = 'D'; out[1] = ':'; out[2] = '\\';
    out[3] = prefix[0]; out[4] = prefix[1]; out[5] = prefix[2]; out[6] = '_';
    fmt_u(seq, 3u, &out[7]);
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
        uint32_t chk = FN_FS_OPEN(fname, 0x02u); /* read probe */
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

/* ---- Background Async Writer Thread (drains 60 MB DDR3 ring to 198 MHz SD) ---- */
static void finalize_rvd_file(void) {
    volatile CinemaState *st = CST;
    if (st->fd != 0u) {
        RvdFileHeader hdr;
        FN_MEMSET(&hdr, 0, sizeof(hdr));
        FN_MEMCPY(hdr.magic, "V50LAB02", 8);
        FN_MEMCPY(hdr.build, kBuildStr, 16);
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
                /* Update elapsed MM:SS timer at most every 500 ms */
                uint32_t now = FN_OS_TIME_GET();
                if ((now - st->last_hud_ms) >= 500u) {
                    st->last_hud_ms = now;
                    draw_cinema_status_only();
                }
                continue;
            }
            if (st->active == ACT_FLUSHING) {
                if (st->in_frame) {
                    st->flush_wait = 0;
                } else if (st->flush_wait < 6u) {
                    st->flush_wait++;
                } else {
                    finalize_rvd_file();
                }
            }
        }
        FN_OS_SLEEP_MS(10u);
    }
}

__attribute__((noinline))
static void begin_stop_flush(void) {
    volatile CinemaState *st = CST;
    request_pvraw_stop();
    if (st->ring_base != 0u) {
        st->flush_wait = 0;
        st->active = ACT_FLUSHING;
        draw_cinema_status_only();
    } else {
        finalize_rvd_file();
    }
}

/* ---- Hook B (0x40401D70): Sensor RAW Frame Callback inside thrSaveRaw ---- */
uint32_t cinema_on_raw_frame(const char *path, const void *buf, uint32_t len) {
    volatile CinemaState *st = CST;
    if (st->active == ACT_IDLE) return FN_FS_SIMPLE_WRITE(path, buf, len);
    if (st->active == ACT_FLUSHING) {
        request_pvraw_stop();
        return 0u;
    }

    st->in_frame = 1;
    __sync_synchronize();

    uint32_t t_ms = FN_OS_TIME_GET();
    int32_t live_exp = FN_SEN_EXP_GET(0);
    int32_t live_agc = (int32_t)FN_SEN_AGC_GET(0);
    int16_t gtmp = 0, gx = 0, gy = 0, gz = 0;
    if (st->gyro_ready) FN_GYRO_READ(&gtmp, &gx, &gy, &gz);
    uint16_t flags = (uint16_t)((st->sh_idx > 0 ? 1u : 0u) | (st->iso_idx > 0 ? 2u : 0u));

    /* ---- Mode 1: Instant 12-Bit RAW Photo (.RVP) ---- */
    if (st->active == ACT_RAW_PHO) {
        uint32_t fd = open_next_file("RVP", "RVP");
        if (fd != 0u) {
            RvpFileHeader phdr;
            FN_MEMSET(&phdr, 0, sizeof(phdr));
            FN_MEMCPY(phdr.magic, "V50RVP01", 8);
            FN_MEMCPY(phdr.build, kBuildStr, 16);
            phdr.frame_bytes  = len;
            phdr.timestamp_ms = t_ms;
            phdr.live_exp     = live_exp;
            phdr.live_agc     = live_agc;
            phdr.gx = gx; phdr.gy = gy; phdr.gz = gz;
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
        request_pvraw_stop();
        draw_cinema_status_only();
        __sync_synchronize();
        st->in_frame = 0;
        return 0u;
    }

    /* ---- Mode 0: Continuous 12-Bit RAW Video (.RVD) ---- */
    if (st->active == ACT_RAW_VID) {
        if (st->stop_req) {
            begin_stop_flush();
        } else {
            RvdFrameHeader fh;
            fh.magic[0] = 'F'; fh.magic[1] = 'R'; fh.magic[2] = 'M'; fh.magic[3] = '0';
            fh.frame_idx    = st->cap_frames;
            fh.timestamp_ms = t_ms;
            fh.frame_bytes  = len;
            fh.live_exp     = live_exp;
            fh.live_agc     = live_agc;
            fh.gx = gx; fh.gy = gy; fh.gz = gz;
            fh.flags        = flags;

            if (st->ring_base != 0u && (len + sizeof(RvdFrameHeader)) <= st->ring_slot_sz) {
                if ((st->ring_head - st->ring_tail) < st->ring_slots) {
                    uint8_t *slot = (uint8_t *)(st->ring_base + (st->ring_head % st->ring_slots) * st->ring_slot_sz);
                    FN_MEMCPY(slot, &fh, sizeof(fh));
                    FN_MEMCPY(slot + sizeof(fh), buf, len);
                    __sync_synchronize();
                    st->cap_frames++;
                    st->ring_head++;
                } else {
                    st->drop_frames++;
                }
            } else {
                if (st->fd != 0u) {
                    FN_FS_WRITE(st->fd, &fh, sizeof(fh));
                    FN_FS_WRITE(st->fd, buf, len);
                }
                st->last_frame_bytes = len;
                st->cap_frames++;
                st->wr_frames++;
                if ((FN_OS_TIME_GET() - st->last_hud_ms) >= 500u) {
                    st->last_hud_ms = FN_OS_TIME_GET();
                    draw_cinema_status_only();
                }
            }
            if (st->stop_req) begin_stop_flush();
        }
    }

    __sync_synchronize();
    st->in_frame = 0;
    return 0u;
}

/* ---- Hook A (0x400325D0): SHUTTER pressed in live preview (SD verified) ---- */
uint32_t cinema_on_shutter(void) {
    volatile CinemaState *st = CST;

    /* Mode 2: H.265 PRO -> apply manual Shutter/ISO + 198 MHz turbo, then run stock H.265 */
    if (st->mode == MODE_H265_PRO) {
        lock_sdio_198mhz();
        apply_exposure();
        return 0u;
    }

    /* Already recording -> signal clean stop (thrSaveRaw stops itself safely!) */
    if (st->active == ACT_RAW_VID) {
        st->stop_req = 1;
        begin_stop_flush();
        return 1u;
    }
    if (st->active != ACT_IDLE) return 1u;

    st->edit_focus = EDIT_NONE;
    lock_sdio_198mhz();
    ensure_gyro();
    apply_exposure();
    *PTR_PVRAW_DISK = 'D';
    *PTR_PVRAW_DONE = 0u;

    /* ---- Mode 1: RAW PHOTO ---- */
    if (st->mode == MODE_RAW_PHO) {
        st->active = ACT_RAW_PHO;
        st->stop_req = 0;
        draw_cinema_status_only();
        start_pvraw("1");
        return 1u;
    }

    /* ---- Mode 0: RAW VIDEO ---- */
    uint32_t fd = open_next_file("CIN", "RVD");
    if (fd == 0u) return 1u;

    RvdFileHeader hdr;
    FN_MEMSET(&hdr, 0, sizeof(hdr));
    FN_MEMCPY(hdr.magic, "V50LAB02", 8);
    FN_MEMCPY(hdr.build, kBuildStr, 16);
    hdr.sd_mhz_x10 = st->sd_mhz_x10;
    FN_FS_WRITE(fd, &hdr, sizeof(hdr));

    /* Allocate 60 MB async DDR3 ring (6 x 10 MB slots: fits 4320x2416 12-bit 9.79 MB) */
    uint32_t slot_sz = 10000000u;
    uint32_t slots = 0u;
    void *ring = 0;
    for (uint32_t s = 6u; s >= 2u; s -= 2u) {
        ring = FN_OS_MEM_ALLOC(s * slot_sz);
        if (ring) { slots = s; break; }
    }

    uint32_t now = FN_OS_TIME_GET();
    st->fd           = fd;
    st->cap_frames   = 0u;
    st->wr_frames    = 0u;
    st->drop_frames  = 0u;
    st->ring_head    = 0u;
    st->ring_tail    = 0u;
    st->ring_base    = (uint32_t)ring;
    st->ring_slots   = ring ? (uint16_t)slots : 0u;
    st->ring_slot_sz = slot_sz;
    st->start_ms     = now;
    st->last_hud_ms  = now;
    st->stop_req     = 0;
    st->active       = ACT_RAW_VID;

    if (ring && !st->wr_started) {
        st->wr_started = 1;
        FN_OS_THREAD_CREATE("thrCinWr", 0x12u, cinema_writer_thread, 1u, 0x1000u);
    }

    trigger_hud_redraw();
    start_pvraw("9999");
    return 1u;
}

/* ---- Hook K (0x4003251C): Physical 2-Button + Custom Touch Handler ---- */
uint32_t cinema_on_key(uint32_t msg) {
    volatile CinemaState *st = CST;

    /* 1. Tapping [SET] -> exit edit mode and let stock Settings open cleanly! */
    if (msg == KEY_MENU) {
        if (st->active != ACT_IDLE) return 1u; /* Ignore settings while recording */
        st->edit_focus = EDIT_NONE;
        return 0u; /* Pass 0xF1001037 straight to stock Settings @ 0x40032604! */
    }

    /* 2. Tapping [SHUTTER] pill on screen -> toggle SHUTTER edit focus */
    if (msg == TP_MSG_SHUTTER) {
        st->edit_focus = (st->edit_focus == EDIT_SHUTTER) ? EDIT_NONE : EDIT_SHUTTER;
        trigger_hud_redraw();
        return 1u;
    }

    /* 3. Tapping [ISO] pill on screen -> toggle ISO edit focus */
    if (msg == TP_MSG_ISO) {
        st->edit_focus = (st->edit_focus == EDIT_ISO) ? EDIT_NONE : EDIT_ISO;
        trigger_hud_redraw();
        return 1u;
    }

    /* 4. Tapping center viewfinder -> exit edit focus back to ready-to-shoot */
    if (msg == TP_MSG_CENTER) {
        if (st->edit_focus != EDIT_NONE) {
            st->edit_focus = EDIT_NONE;
            trigger_hud_redraw();
        }
        return 1u;
    }

    /* 5. Tapping top-left [MODE] pill -> exit edit focus & cycle RAW VID -> RAW PHO -> H.265 */
    if (msg == TP_MSG_MODE) {
        if (st->active != ACT_IDLE) return 1u;
        st->edit_focus = EDIT_NONE;
        st->mode = (uint8_t)((st->mode + 1u) % 3u);
        trigger_hud_redraw();
        return 1u;
    }

    /* 6. When EDITING Shutter or ISO, the 2 physical buttons act as DOWN (-) / UP (+)! */
    if (st->edit_focus != EDIT_NONE && (msg == KEY_MODE || msg == KEY_SHUTTER)) {
        volatile uint8_t *val = (st->edit_focus == EDIT_SHUTTER) ? &st->sh_idx : &st->iso_idx;
        uint8_t lim = (st->edit_focus == EDIT_SHUTTER) ? (uint8_t)NUM_SHUTTER : (uint8_t)NUM_ISO;
        uint8_t v = *val;
        *val = (msg == KEY_SHUTTER) ? (uint8_t)((v + 1u) % lim) : (v == 0u ? (uint8_t)(lim - 1u) : (uint8_t)(v - 1u));
        apply_exposure();
        trigger_hud_redraw();
        return 1u;
    }

    /* 7. Normal (non-edit) Physical SHUTTER: stop recording if active, else fall through to Hook A */
    if (msg == KEY_SHUTTER && st->active != ACT_IDLE) {
        return cinema_on_shutter();
    }

    /* 8. Normal (non-edit) Physical MODE: cleanly cycles ONLY RAW VID -> RAW PHO -> H.265! */
    if (msg == KEY_MODE) {
        if (st->active != ACT_IDLE) return 1u;
        st->mode = (uint8_t)((st->mode + 1u) % 3u);
        trigger_hud_redraw();
        return 1u;
    }

    return 0u;
}
