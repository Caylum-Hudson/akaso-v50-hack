/*
 * AKASO V50 Pro V6 — Open CinemaRAW v5 / LUMIX Dark-Mode OS (TJT12052018_C5)
 *
 * Full ground-up UI & Settings redesign inspired by modern Panasonic LUMIX
 * (S5 II / GH6 / GH7) dark-mode cinema cameras — ZERO remnants of stock UI:
 *   - True custom 16-bit RGB565 dark-mode palette + translucent alpha HUD bars
 *     via direct sp5kGfxAttrSet (0x4044AFC8) & crisp ENGLISH_22.SFN typography.
 *   - Full-screen 4-Tab LUMIX Dark-Mode Settings UI (REC / EXP / MON / SYS):
 *       * Left sidebar rail (68 px) with 3 px LUMIX Gold active stripe
 *       * Right card list (4 rows x 42 px) with live hardware controls:
 *         Video Resolution (4.3K 12b / 2.7K / 1080p60 / 1080p30 / 720p120),
 *         Mode, Ring Buffer, 198 MHz Q2 SDIO, Shutter, ISO, WB Lock,
 *         Framing Guides (2.39:1 / 3x3 / Corners / Off), HUD Style, Gyro Log,
 *         Beep, 2-step safe Format SD, and live 198 MHz Re-Tune.
 *       * Seamless hybrid Touch + 2-Button navigation:
 *         Tap any tab/row/<EXIT, OR navigate hands-free with MODE (next) + SHUTTER (set).
 *   - Core Cinema Engine:
 *       * Fixed Q2 2D centroid 198.00 MHz SDR104 tuner ((l<<5)|0x08|p -> 64.26 MB/s)
 *       * 512-byte sector-aligned .RVD ("V50LAB03") + 120 MB DDR3 ring + prio 0x10 writer
 *       * Direct on-camera 4.3K 16-bit Adobe DNG 1.4 photos (D:\IMG_xxx.DNG)
 *
 * Tri-Cave Verified Placement (0 external callers, 0 NEON/VFP):
 *   - Cave 1 (core + UI): 0x403E5300..0x403EB940 (26,176 B)
 *   - Cave 2 (.text.dng): 0x403C2D00..0x403C37A0 (2,720 B)
 *   - Cave 3 (.text.sdio): 0x40026700..0x40026C08 (1,288 B)
 * Persistent state: dead TestBench BSS 0x40902A48..0x40902A90 (72 B).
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

/* Sensor, Exposure, WB, Gyro, Resolution & Media APIs */
#define FN_AE_MODE_SET      ((uint32_t (*)(uint32_t, uint32_t))0x40442AEC)
#define FN_AWB_MODE_SET     ((uint32_t (*)(uint32_t, uint32_t))0x40443034)
#define FN_PV_EXP_AGC_SET   ((void (*)(int32_t, int32_t, int32_t))0x401D6660)
#define FN_SEN_EXP_GET      ((int32_t (*)(uint32_t))0x40566954)
#define FN_SEN_AGC_GET      ((uint32_t (*)(uint32_t))0x40566968)
#define FN_GYRO_INIT        ((void (*)(void))0x401D9FA0)
#define FN_GYRO_READ        ((void (*)(int16_t *, int16_t *, int16_t *, int16_t *))0x401DA104)
#define FN_CMD_PVRAW        ((void (*)(int32_t, char **))0x404013C8)
#define FN_VIDEO_SIZE_SET   ((void (*)(void))0x40033E24)
#define FN_DISK_ACTIVE_GET  ((uint32_t (*)(void))0x4000AC9C)
#define FN_DISK_FORMAT      ((uint32_t (*)(uint32_t))0x4000AD14)
#define FN_BEEP_VOL_SET     ((void (*)(uint32_t))0x4000CBA4)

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

/* Native OSD, Direct RGB565 GfxAttr, Font & Touchscreen APIs */
#define FN_GFX_ATTR_SET     ((void (*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t))0x4044AFC8)
#define FN_OSD_TEXT_COLOR   ((void (*)(uint32_t, uint32_t, uint32_t, uint32_t))0x40015768)
#define FN_OSD_FONT_SET     ((void (*)(const char *))0x40015778)
#define FN_RES_PATH         ((const char *(*)(const char *))0x401CE358)
#define FN_OSD_REFRESH      ((void (*)(uint32_t))0x400159F4)
#define FN_OSD_TEXT_DRAW    ((void (*)(int32_t, int32_t, uint32_t, const char *))0x40015EAC)
#define FN_OSD_SHAPE_DRAW   ((void (*)(uint32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t))0x400160A8)
#define FN_OSD_LINE_DRAW    ((void (*)(int32_t, int32_t, int32_t, int32_t))0x40016358)
#define FN_OSD_CLEAR        ((void (*)(void))0x40016BA4)
#define FN_VIDEO_OSD_SHOW   ((void (*)(uint32_t, uint32_t, uint32_t))0x40035704)
#define FN_TP_DEL           ((void (*)(int32_t, uint32_t))0x40027C78)
#define FN_TP_ADD           ((void (*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t))0x40056C1C)

#define STR_FONT_ENG22      ((const char *)0x407C9876) /* "A:\RO_RES\UI\FONT\ENGLISH_22.SFN" */
#define PTR_SD_CARD0        ((volatile uint8_t *)0x40A5A4D8)
#define PTR_PVRAW_DISK      ((volatile uint8_t *)0x408C722C)
#define PTR_PVRAW_REQ_NUM   ((volatile uint32_t *)0x4092D43C)
#define PTR_PVRAW_DONE      ((volatile uint32_t *)0x4092D478)
#define PTR_VIDEO_OSD_MODE  ((volatile uint8_t *)0x40895610)
#define PTR_MENU_STATE      ((volatile uint8_t *)0x40904A88)
#define PTR_UI_SETTING      ((volatile uint8_t *)0x40904288)
#define PTR_VIEW_PARAM_PTR  ((volatile uint8_t * volatile *)0x408936A4)
#define PTR_BATTERY_LEVEL   ((volatile uint32_t *)0x40893678) /* *(0x40893618 + 0x60) */

/* Physical buttons & Custom LUMIX Touch Messages (all 0xF1xxxxxx -> Hook K!) */
#define KEY_SHUTTER         0xF1001000u
#define KEY_MODE            0xF1001001u
#define TP_VF_MODE          0xF1101031u /* Viewfinder: tap Mode pill */
#define TP_VF_SHUTTER       0xF1101030u /* Viewfinder: tap Shutter pill */
#define TP_VF_ISO           0xF1101034u /* Viewfinder: tap ISO pill */
#define TP_VF_MENU          0xF1101035u /* Viewfinder: tap MENU pill -> LUMIX Settings */
#define TP_VF_CENTER        0xF1101032u /* Viewfinder: tap center -> exit edit focus */
#define TP_MENU_EXIT        0xF1101040u /* Settings: tap < EXIT */
#define TP_MENU_TAB0        0xF1101041u /* Settings: tabs 0..3 (REC/EXP/MON/SYS) */
#define TP_MENU_ROW0        0xF1101048u /* Settings: rows 0..3 */

/* ---- True 16-Bit RGB565 Modern Panasonic LUMIX Dark-Mode Palette ---- */
#define RGB_TRANS           0x0000u
#define RGB_OBSIDIAN        0x0841u /* #08080A matte dark canvas */
#define RGB_RAIL_BG         0x10A3u /* #101418 dark carbon left sidebar */
#define RGB_HEADER_BG       0x1082u /* #101014 top/bottom bar surface */
#define RGB_CARD_BG         0x18E4u /* #181C20 elevated setting row */
#define RGB_CARD_SEL        0x2167u /* #202C38 highlighted active row */
#define RGB_PILL_BG         0x2987u /* #283038 subtle value pill bg */
#define RGB_DIVIDER         0x31C8u /* #303840 crisp 1px hairline */
#define RGB_GUIDE_DIM       0x6B4Du /* #686868 subtle viewfinder guide */
#define RGB_LUMIX_GOLD      0xF524u /* #F5A623 Panasonic LUMIX amber-gold */
#define RGB_CINEMA_RED      0xE165u /* #E62E2D cinema REC crimson */
#define RGB_PRO_CYAN        0x2DBEu /* #29B6F6 RAW / ISO electric cyan */
#define RGB_PRO_BLUE        0x13D9u /* #1478CE RAW Photo deep cyan-blue */
#define RGB_PRO_GREEN       0x2689u /* #22D148 198 MHz turbo / ok green */
#define RGB_PURE_WHITE      0xFFFFu

/* Text color LUT indices (0x40893720) */
#define TCOL_TRANS          0u
#define TCOL_BLACK          1u
#define TCOL_RED            7u
#define TCOL_LGRAY          10u
#define TCOL_CYAN           11u
#define TCOL_DGRAY          12u
#define TCOL_AMBER          14u
#define TCOL_WHITE          15u
#define TCOL_GREEN          20u

#define MODE_RAW_VID        0u
#define MODE_RAW_PHO        1u
#define MODE_H265_PRO       2u

#define EDIT_NONE           0u
#define EDIT_SHUTTER        1u
#define EDIT_ISO            2u

#define ACT_IDLE            0u
#define ACT_RAW_VID         1u
#define ACT_RAW_PHO         2u
#define ACT_FLUSHING        3u

#define GUIDE_SCOPE239      0u
#define GUIDE_THIRDS        1u
#define GUIDE_CORNERS       2u
#define GUIDE_OFF           3u

/* Dead TestBench BSS: 0x40902A48..0x40902A90 (EXACT <= 72 bytes, zero-init at boot) */
typedef struct {
    uint8_t  mode;             /* 0=RAW VID, 1=RAW PHO, 2=H.265 */
    uint8_t  sh_idx;           /* 0=AUTO, 1..10 = 1/30..1/4000 */
    uint8_t  iso_idx;          /* 0=AUTO, 1..6  = 100..3200 */
    uint8_t  edit_focus;       /* EDIT_NONE / EDIT_SHUTTER / EDIT_ISO */
    uint8_t  ui_menu;          /* 0=Viewfinder, 1=LUMIX Settings UI */
    uint8_t  menu_tab;         /* 0=REC, 1=EXP, 2=MON, 3=SYS */
    uint8_t  menu_row;         /* 0..3 */
    uint8_t  wb_lock;          /* 0=AUTO, 1=LOCKED */
    uint8_t  guide_mode;       /* 0=2.39:1, 1=3x3, 2=CORNERS, 3=OFF */
    uint8_t  hud_clean;        /* 0=PRO, 1=CLEAN */
    uint8_t  ring_pref;        /* 0=120MB, 1=60MB, 2=SYNC */
    uint8_t  gyro_off;         /* 0=GYRO LOG ON (default), 1=OFF */
    uint8_t  beep_off;         /* 0=BEEP ON, 1=MUTE */
    uint8_t  fmt_confirm;      /* 0=idle, 1=armed confirm, 2=formatted */
    uint8_t  sd_tuned;         /* 1 once 198 MHz Q2 locked */
    uint8_t  reg_q2;           /* Cached optimal Q2 phase reg */
    uint8_t  gyro_ready;       /* 1 once ICG-20660 initialized */
    uint8_t  wr_started;       /* 1 once thrCinWr created */
    uint8_t  hud_busy;         /* Re-entrancy guard */
    uint8_t  active;           /* ACT_IDLE / ACT_RAW_VID / ACT_RAW_PHO / ACT_FLUSHING */
    uint8_t  stop_req;         /* 1 when stop requested */
    uint8_t  in_frame;         /* 1 while thrSaveRaw inside callback */
    uint8_t  sd_std_mode;      /* 0=198M Q2 Turbo, 1=99M Stock */
    uint8_t  flush_wait;       /* Drain wait ticks */
    uint16_t file_seq;         /* Next clip/photo index */
    uint16_t ring_slots;       /* Allocated ring slot count */
    uint16_t drop_frames;      /* Dropped frames */
    uint16_t sd_mhz_x10;       /* Locked SD MHz * 10 (e.g. 1980) */
    uint32_t fd;
    uint32_t cap_frames;
    uint32_t wr_frames;
    uint32_t last_frame_bytes;
    uint32_t ring_base;
    uint32_t ring_slot_sz;
    uint32_t ring_head;
    uint32_t ring_tail;
    uint32_t start_ms;
    uint32_t status_until_ms;
} CinemaState;

_Static_assert(sizeof(CinemaState) <= 72, "CinemaState must fit in 72B dead BSS");
#define CST ((volatile CinemaState *)0x40902A48)

/* RVD v3 Sector-Aligned File & Frame Headers (exact 512 bytes each!) */
typedef struct {
    char     magic[8];         /* "V50LAB03" */
    char     build[16];        /* "TJT12052018_C5\0\0" */
    uint32_t req_frames;
    uint32_t ae_mode;
    int32_t  exp1;
    int32_t  iso;
    uint32_t drop_frames;
    uint32_t sd_mhz_x10;
    uint32_t frame_bytes;
    uint32_t duration_ms;
    uint32_t pad[114];
} RvdFileHeader512;

typedef struct {
    char     magic[4];         /* "FRM3" */
    uint32_t frame_idx;
    uint32_t timestamp_ms;
    uint32_t frame_bytes;
    int32_t  live_exp;
    int32_t  live_agc;
    int16_t  gx;
    int16_t  gy;
    int16_t  gz;
    uint16_t flags;
    uint32_t pad[120];
} RvdFrameHeader512;

_Static_assert(sizeof(RvdFileHeader512) == 512, "RvdFileHeader512 size");
_Static_assert(sizeof(RvdFrameHeader512) == 512, "RvdFrameHeader512 size");

/* ---- Lookup Tables ---- */
#define NUM_SHUTTER 11u
static const int16_t kShutterExp[NUM_SHUTTER] = {
    -1, 78, 89, 94, 106, 111, 127, 143, 159, 175, 191
};
static const char * const kShutterVal[NUM_SHUTTER] = {
    "AUTO", "1/30", "1/48", "1/60", "1/100",
    "1/125", "1/250", "1/500", "1/1000", "1/2000", "1/4000"
};
static const char * const kShutterPill[NUM_SHUTTER] = {
    "SH AUTO", "SH 1/30", "SH 1/48", "SH 1/60", "SH 1/100",
    "SH 1/125", "SH 1/250", "SH 1/500", "SH 1000", "SH 2000", "SH 4000"
};

#define NUM_ISO 7u
static const int16_t kIsoAgc[NUM_ISO] = {
    -1, 0, 16, 32, 48, 64, 80
};
static const char * const kIsoVal[NUM_ISO] = {
    "AUTO", "100", "200", "400", "800", "1600", "3200"
};
static const char * const kIsoPill[NUM_ISO] = {
    "ISO AUTO", "ISO 100", "ISO 200", "ISO 400", "ISO 800", "ISO 1600", "ISO 3200"
};

static const char * const kResVal[6] = {
    "4.3K 12b", "2.7K 30", "1080P60", "1080P30", "720P120", "720P60"
};
static const char * const kResShort[6] = {
    "4.3K", "2.7K", "2K60", "2K30", "720P", "720P"
};
static const char * const kModeVal[3]   = { "RAW VID", "RAW PHO", "H.265" };
static const char * const kRingVal[3]   = { "120 MB", "60 MB", "SYNC" };
static const char * const kGuideVal[4]  = { "2.39:1", "3x3 GRID", "CORNERS", "OFF" };
static const char * const kTabLbl[4]    = { "REC", "EXP", "MON", "SYS" };
static const char * const kTabHdr[4]    = {
    "REC // CAPTURE", "EXP // EXPOSURE", "MON // DISPLAY", "SYS // SYSTEM"
};

static const char kBuildStr[16] = "TJT12052018_C5";

__attribute__((noinline))
static void fmt_u(uint32_t v, uint32_t digits, char *out) {
    for (int32_t i = (int32_t)digits - 1; i >= 0; i--) {
        uint32_t q = v / 10u;
        out[i] = (char)('0' + (v - q * 10u));
        v = q;
    }
}

/* ============================================================================
 * CAVE 2 (.text.dng @ 0x403C2D00..0x403C37A0, 2,720 B):
 * Direct On-Camera Adobe DNG 1.4 Writer (D:\IMG_xxx.DNG)
 * ============================================================================ */
#define DNG_SEC __attribute__((section(".text.dng"), noinline))

static inline void wr16(uint8_t *p, uint32_t off, uint16_t v) {
    p[off] = (uint8_t)v; p[off + 1] = (uint8_t)(v >> 8);
}

static inline void wr32(uint8_t *p, uint32_t off, uint32_t v) {
    p[off]     = (uint8_t)v;        p[off + 1] = (uint8_t)(v >> 8);
    p[off + 2] = (uint8_t)(v >> 16); p[off + 3] = (uint8_t)(v >> 24);
}

DNG_SEC
static void put_ifd_entry(uint8_t *hdr, uint32_t *pos, uint16_t tag, uint16_t type, uint32_t cnt, uint32_t val) {
    uint32_t o = *pos;
    wr16(hdr, o + 0, tag); wr16(hdr, o + 2, type);
    wr32(hdr, o + 4, cnt); wr32(hdr, o + 8, val);
    *pos = o + 12u;
}

DNG_SEC
static void unpack_15b_sub(const uint8_t *s, uint16_t *out16) {
    uint32_t mn = (uint32_t)s[0] | (((uint32_t)s[1] & 0x0Fu) << 8);
    uint32_t dl = ((uint32_t)s[1] >> 4) | ((uint32_t)s[2] << 4);
    for (uint32_t g = 0; g < 4u; g++) {
        const uint8_t *p = s + 3u + g * 3u;
        uint32_t v24 = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);
        for (uint32_t k = 0; k < 4u; k++) {
            uint32_t q = (v24 >> (k * 6u)) & 0x3Fu;
            out16[g * 4u + k] = (uint16_t)(mn + ((((dl * q * 2u) / 63u) + 1u) >> 1));
        }
    }
}

DNG_SEC
static void write_native_dng_photo(uint32_t fd, const uint8_t *src, uint32_t len) {
    uint32_t W = 4320u, H = 2416u, is_raw8 = 0u;
    if (len == 7776000u)      { W = 3840u; H = 2160u; }
    else if (len == 2626560u) { W = 2160u; H = 1216u; is_raw8 = 1u; }
    else if (len == 2461696u) { W = 2160u; H = 1216u; }
    else if (len != 9789632u) { FN_FS_WRITE(fd, src, len); return; }

    uint8_t hdr[512];
    FN_MEMSET(hdr, 0, sizeof(hdr));
    hdr[0] = 'I'; hdr[1] = 'I'; wr16(hdr, 2, 42u); wr32(hdr, 4, 8u);

    const uint32_t off_model = 300u, off_scale = 316u, off_cm1 = 332u, off_asn = 404u;
    static const char kModel[16] = "AKASO V50 Pro";
    FN_MEMCPY(hdr + off_model, kModel, 14u);
    wr32(hdr, off_scale + 0, 1u); wr32(hdr, off_scale + 4, 1u);
    wr32(hdr, off_scale + 8, 1u); wr32(hdr, off_scale + 12, 1u);

    static const int16_t kCm1[9] = { 7800, -2100, -700, -3600, 11800, 2000, -500, 1400, 6800 };
    for (uint32_t i = 0; i < 9u; i++) {
        wr32(hdr, off_cm1 + i * 8u, (uint32_t)(int32_t)kCm1[i]);
        wr32(hdr, off_cm1 + i * 8u + 4, 10000u);
    }
    wr32(hdr, off_asn + 0,  6800u); wr32(hdr, off_asn + 4,  10000u);
    wr32(hdr, off_asn + 8, 10000u); wr32(hdr, off_asn + 12, 10000u);
    wr32(hdr, off_asn + 16, 6000u); wr32(hdr, off_asn + 20, 10000u);

    wr16(hdr, 8, 24u);
    uint32_t pos = 10u, raw_bytes = W * H * 2u;
    put_ifd_entry(hdr, &pos,   254u,  4u, 1u, 0u);
    put_ifd_entry(hdr, &pos,   256u,  4u, 1u, W);
    put_ifd_entry(hdr, &pos,   257u,  4u, 1u, H);
    put_ifd_entry(hdr, &pos,   258u,  3u, 1u, 16u);
    put_ifd_entry(hdr, &pos,   259u,  3u, 1u, 1u);
    put_ifd_entry(hdr, &pos,   262u,  3u, 1u, 32803u);
    put_ifd_entry(hdr, &pos,   272u,  2u, 14u, off_model);
    put_ifd_entry(hdr, &pos,   273u,  4u, 1u, 512u);
    put_ifd_entry(hdr, &pos,   274u,  3u, 1u, 1u);
    put_ifd_entry(hdr, &pos,   277u,  3u, 1u, 1u);
    put_ifd_entry(hdr, &pos,   278u,  4u, 1u, H);
    put_ifd_entry(hdr, &pos,   279u,  4u, 1u, raw_bytes);
    put_ifd_entry(hdr, &pos,   284u,  3u, 1u, 1u);
    put_ifd_entry(hdr, &pos, 33421u,  3u, 2u, 0x00020002u);
    put_ifd_entry(hdr, &pos, 33422u,  1u, 4u, 0x02010100u);
    put_ifd_entry(hdr, &pos, 50706u,  1u, 4u, 0x00000401u);
    put_ifd_entry(hdr, &pos, 50707u,  1u, 4u, 0x00000101u);
    put_ifd_entry(hdr, &pos, 50708u,  2u, 14u, off_model);
    put_ifd_entry(hdr, &pos, 50714u,  3u, 1u, 64u);
    put_ifd_entry(hdr, &pos, 50717u,  4u, 1u, 4095u);
    put_ifd_entry(hdr, &pos, 50718u,  5u, 2u, off_scale);
    put_ifd_entry(hdr, &pos, 50721u, 10u, 9u, off_cm1);
    put_ifd_entry(hdr, &pos, 50728u,  5u, 3u, off_asn);
    put_ifd_entry(hdr, &pos, 50778u,  3u, 1u, 21u);
    wr32(hdr, pos, 0u);
    FN_FS_WRITE(fd, hdr, 512u);

    uint32_t stripe_u16 = 4u * W, stripe_out_b = stripe_u16 * 2u, batch_stripes = 32u;
    uint16_t *out_buf = (uint16_t *)FN_OS_MEM_ALLOC(batch_stripes * stripe_out_b);
    if (!out_buf) { batch_stripes = 8u; out_buf = (uint16_t *)FN_OS_MEM_ALLOC(batch_stripes * stripe_out_b); }
    if (!out_buf) return;

    uint32_t total_stripes = H >> 2;
    if (is_raw8) {
        for (uint32_t s = 0; s < total_stripes; s += batch_stripes) {
            uint32_t cnt = (total_stripes - s > batch_stripes) ? batch_stripes : (total_stripes - s);
            const uint8_t *p = src + s * stripe_u16;
            for (uint32_t i = 0; i < cnt * stripe_u16; i++) out_buf[i] = (uint16_t)((uint32_t)p[i] << 4);
            FN_FS_WRITE(fd, out_buf, cnt * stripe_out_b);
        }
    } else {
        uint32_t blocks_x = W >> 4, stripe_in_b = ((blocks_x * 60u) + 15u) & ~15u;
        uint16_t g0[16], g1[16], c0[16], c2[16];
        for (uint32_t s0 = 0; s0 < total_stripes; s0 += batch_stripes) {
            uint32_t cnt = (total_stripes - s0 > batch_stripes) ? batch_stripes : (total_stripes - s0);
            for (uint32_t si = 0; si < cnt; si++) {
                const uint8_t *in_st = src + (s0 + si) * stripe_in_b;
                uint16_t *r0 = out_buf + si * stripe_u16, *r1 = r0 + W, *r2 = r1 + W, *r3 = r2 + W;
                for (uint32_t bx = 0; bx < blocks_x; bx++) {
                    const uint8_t *mb = in_st + bx * 60u;
                    unpack_15b_sub(mb, g0); unpack_15b_sub(mb + 15u, g1);
                    unpack_15b_sub(mb + 30u, c0); unpack_15b_sub(mb + 45u, c2);
                    uint32_t x = bx << 4;
                    for (uint32_t i = 0; i < 4u; i++) {
                        r0[x + i * 2u] = c0[i];          r0[x + i * 2u + 1u] = g0[i];
                        r0[x + 8u + i * 2u] = c0[4u+i];  r0[x + 8u + i * 2u + 1u] = g1[i];
                        r2[x + i * 2u] = c0[8u+i];       r2[x + i * 2u + 1u] = g0[8u+i];
                        r2[x + 8u + i * 2u] = c0[12u+i]; r2[x + 8u + i * 2u + 1u] = g1[8u+i];
                        r1[x + i * 2u] = g0[4u+i];       r1[x + i * 2u + 1u] = c2[i];
                        r1[x + 8u + i * 2u] = g1[4u+i];  r1[x + 8u + i * 2u + 1u] = c2[4u+i];
                        r3[x + i * 2u] = g0[12u+i];      r3[x + i * 2u + 1u] = c2[8u+i];
                        r3[x + 8u + i * 2u] = g1[12u+i]; r3[x + 8u + i * 2u + 1u] = c2[12u+i];
                    }
                }
            }
            FN_FS_WRITE(fd, out_buf, cnt * stripe_out_b);
        }
    }
    FN_OS_MEM_FREE(out_buf);
}

/* ============================================================================
 * CAVE 3 (.text.sdio @ 0x40026700..0x40026C08, 1,288 B):
 * Fixed 2D Centroid Q2 198.00 MHz SDR104 Tuner ((l<<5)|0x08|p -> 64.26 MB/s)
 * ============================================================================ */
#define SDIO_SEC __attribute__((section(".text.sdio"), noinline))

SDIO_SEC
static uint8_t scan_q2_cmd19(volatile uint8_t *sd, uint32_t *pass_out) {
    uint8_t pass[64];
    uint32_t pass_cnt = 0;
    uint32_t saved_to = FN_SD_TO_GET();
    FN_SD_TO_SET(0x64u);
    FN_SD_LOCK(1);

    for (uint32_t l = 0; l < 8u; l++) {
        for (uint32_t p = 0; p < 8u; p++) {
            uint32_t reg = (l << 5) | 0x08u | p; /* Q2: clk_rvs=1, pos_latch=0 */
            FN_SD_PHASE_SET(reg);
            uint8_t ok = (FN_SD_CMD19_ONE(sd, 0) == 0u) ? 1u : 0u;
            pass[(l << 3) | p] = ok;
            pass_cnt += ok;
        }
    }

    FN_SD_LOCK(0);
    FN_SD_TO_SET(saved_to);
    *pass_out = pass_cnt;
    if (pass_cnt == 0u) return 0u;

    uint32_t best_sc = 0, best_reg = 0xC9u;
    for (uint32_t l = 0; l < 8u; l++) {
        for (uint32_t p = 0; p < 8u; p++) {
            if (!pass[(l << 3) | p]) continue;
            uint32_t sc = 1u;
            for (int32_t dl = -1; dl <= 1; dl++) {
                int32_t nl = (int32_t)l + dl;
                if (nl < 0 || nl > 7) continue;
                for (int32_t dp = -1; dp <= 1; dp++) {
                    int32_t np = (int32_t)p + dp;
                    if (np >= 0 && np <= 7 && pass[(nl << 3) | np]) sc++;
                }
            }
            if (sc > best_sc) {
                best_sc = sc;
                best_reg = (l << 5) | 0x08u | p;
            }
        }
    }
    return (uint8_t)best_reg;
}

SDIO_SEC
static void lock_sdio_198mhz(uint32_t force_retune) {
    volatile CinemaState *st = CST;
    volatile uint8_t *sd = PTR_SD_CARD0;

    if (st->sd_std_mode) {
        FN_SD_CLK_SET(100000u);
        st->sd_tuned = 0;
        st->sd_mhz_x10 = (uint16_t)(FN_SD_CLK_GET() / 100u);
        return;
    }

    FN_SD_DRV_SET(3u);
    FN_SD_TX_INV(0u);
    FN_SD_BUS_CFG(sd, 7, -1, -1);
    FN_SD_CLK_SET(200000u);
    FN_SD_BUS_CFG(sd, 7, -1, -1);

    if (st->sd_tuned && !force_retune) {
        FN_SD_PHASE_SET(st->reg_q2);
        return;
    }

    uint32_t pass_cnt = 0;
    uint8_t reg = scan_q2_cmd19(sd, &pass_cnt);
    if (pass_cnt >= 4u && reg != 0u) {
        FN_SD_PHASE_SET(reg);
        st->reg_q2 = reg;
        st->sd_tuned = 1;
        st->sd_mhz_x10 = (uint16_t)(FN_SD_CLK_GET() / 100u);
    } else {
        FN_SD_CLK_SET(100000u);
        st->sd_tuned = 0;
        st->sd_mhz_x10 = (uint16_t)(FN_SD_CLK_GET() / 100u);
    }
}

/* ============================================================================
 * CAVE 1 (Core Engine + Panasonic LUMIX Dark-Mode UI @ 0x403E5300..0x403EB940)
 * ============================================================================ */

/* ---- Direct Hardware Helpers ---- */
static uint8_t get_video_res(void) {
    volatile uint8_t *vp = *PTR_VIEW_PARAM_PTR;
    uint8_t sz = vp ? vp[4] : 0u;
    return (sz < 6u) ? sz : 0u;
}

static void set_video_res(uint8_t sz) {
    if (sz >= 6u) sz = 0u;
    volatile uint8_t *vp = *PTR_VIEW_PARAM_PTR;
    if (vp) vp[4] = sz;
    PTR_UI_SETTING[0x0A] = sz;
    FN_VIDEO_SIZE_SET();
}

static void ensure_gyro(void) {
    volatile CinemaState *st = CST;
    if (!st->gyro_ready) {
        FN_GYRO_INIT();
        st->gyro_ready = 1;
    }
}

static void apply_exposure(void) {
    volatile CinemaState *st = CST;
    uint8_t si = st->sh_idx, ii = st->iso_idx;
    if (si == 0 && ii == 0) {
        FN_AE_MODE_SET(0, 2);
    } else {
        int32_t exp = (si > 0 && si < NUM_SHUTTER) ? (int32_t)kShutterExp[si] : FN_SEN_EXP_GET(0);
        int32_t agc = (ii > 0 && ii < NUM_ISO)     ? (int32_t)kIsoAgc[ii]     : (int32_t)FN_SEN_AGC_GET(0);
        if (exp < 16) exp = 89;
        if (agc < 0)  agc = 0;
        FN_AE_MODE_SET(0, 0);
        FN_PV_EXP_AGC_SET(exp, agc, 0);
    }
    FN_AWB_MODE_SET(0, st->wb_lock ? 0u : 1u);
}

/* ---- Direct RGB565 LUMIX Drawing Primitives ---- */
static void gfx_set_rgb(uint16_t fill_rgb, uint16_t pen_rgb, uint8_t alpha) {
    FN_GFX_ATTR_SET(9u, (uint32_t)alpha,    0u, 0u, 0u);
    FN_GFX_ATTR_SET(5u, (uint32_t)fill_rgb, 0u, 0u, 0u);
    FN_GFX_ATTR_SET(2u, (uint32_t)pen_rgb,  0u, 0u, 0u);
}

static void lumix_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t rgb, uint8_t alpha) {
    gfx_set_rgb(rgb, rgb, alpha);
    FN_OSD_SHAPE_DRAW(0u, x, y, w, h, 0, 0);
}

static void lumix_frame(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t rgb, uint8_t alpha) {
    gfx_set_rgb(rgb, rgb, alpha);
    FN_OSD_SHAPE_DRAW(3u, x, y, w, h, 0, 0);
}

static void lumix_line(int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint16_t rgb, uint8_t alpha) {
    gfx_set_rgb(rgb, rgb, alpha);
    FN_OSD_LINE_DRAW(x1, y1, x2, y2);
}

/* Hardware OSD alpha scale @ 0x406D961F is 0..128 (0x80 = 100% opaque!) */
#define ALPHA_OPAQUE        0x80u
#define ALPHA_BAR           0x68u /* ~81% sleek dark translucent viewfinder bar */
#define ALPHA_GUIDE         0x50u /* ~62% subtle viewfinder framing guide */

static void lumix_text(int32_t x, int32_t y, uint32_t fg_lut, const char *s) {
    uint32_t outline = (fg_lut == TCOL_BLACK) ? TCOL_TRANS : TCOL_BLACK;
    FN_OSD_TEXT_COLOR(fg_lut, outline, TCOL_TRANS, 4u);
    FN_OSD_TEXT_DRAW(x, y, 0x11u, s);
}

static void ensure_lumix_font(void) {
    const char *p = FN_RES_PATH(STR_FONT_ENG22);
    if (p) FN_OSD_FONT_SET(p);
}

/* ---- Viewfinder Status Text (shared by full HUD + 500ms REC timer) ---- */
static void draw_vf_status_text(void) {
    volatile CinemaState *st = CST;
    char buf[12];
    if (st->active == ACT_RAW_VID) {
        uint32_t sec = (FN_OS_TIME_GET() - st->start_ms) / 1000u;
        uint32_t mins = sec / 60u, rem = sec - mins * 60u;
        lumix_rect(128, 10, 7, 7, RGB_CINEMA_RED, ALPHA_OPAQUE); /* Red tally dot */
        fmt_u(mins, 2u, &buf[0]); buf[2] = ':'; fmt_u(rem, 2u, &buf[3]); buf[5] = 0;
        lumix_text(139, 4, TCOL_RED, buf);
    } else if (st->active == ACT_FLUSHING) {
        lumix_text(132, 4, TCOL_AMBER, "SAVING");
    } else if (st->active == ACT_RAW_PHO) {
        lumix_text(136, 4, TCOL_CYAN, "DNG..");
    } else if (st->edit_focus != EDIT_NONE) {
        lumix_text(124, 4, (st->edit_focus == EDIT_SHUTTER) ? TCOL_AMBER : TCOL_CYAN, "M:- OK:+");
    } else if (st->status_until_ms != 0u && FN_OS_TIME_GET() < st->status_until_ms) {
        buf[0] = 'O'; buf[1] = 'K'; buf[2] = ' '; buf[3] = '#';
        fmt_u(st->file_seq, 3u, &buf[4]); buf[7] = 0;
        lumix_text(130, 4, TCOL_GREEN, buf);
    } else {
        lumix_text(136, 4, TCOL_LGRAY, kResShort[get_video_res()]);
    }
}

static void draw_vf_status_only(void) {
    volatile CinemaState *st = CST;
    if (st->hud_busy || st->ui_menu || *PTR_MENU_STATE != 0u) return;
    st->hud_busy = 1;
    FN_OSD_REFRESH(0u);
    ensure_lumix_font();
    lumix_rect(122, 0, 96, 27, RGB_HEADER_BG, ALPHA_BAR);
    draw_vf_status_text();
    FN_OSD_REFRESH(1u);
    st->hud_busy = 0;
}

/* ---- Modern Panasonic LUMIX Dark-Mode Viewfinder ---- */
static void draw_lumix_viewfinder(void) {
    volatile CinemaState *st = CST;

    /* 1. Wipe ALL remnants of stock UI to pure transparent */
    FN_OSD_CLEAR();
    ensure_lumix_font();

    /* 2. Framing Guides in Center Viewfinder (2.39:1 / 3x3 / Corners / Off) */
    if (st->guide_mode == GUIDE_SCOPE239) {
        /* 2.39:1 Anamorphic Cinema Scope guide lines (y=56 & y=184) */
        lumix_line(0,  56, 319,  56, RGB_GUIDE_DIM, ALPHA_GUIDE);
        lumix_line(0, 184, 319, 184, RGB_GUIDE_DIM, ALPHA_GUIDE);
    } else if (st->guide_mode == GUIDE_THIRDS) {
        /* Rule-of-Thirds 3x3 Grid */
        lumix_line(106, 30, 106, 203, RGB_GUIDE_DIM, ALPHA_GUIDE);
        lumix_line(213, 30, 213, 203, RGB_GUIDE_DIM, ALPHA_GUIDE);
        lumix_line(0,   88, 319,  88, RGB_GUIDE_DIM, ALPHA_GUIDE);
        lumix_line(0,  146, 319, 146, RGB_GUIDE_DIM, ALPHA_GUIDE);
    } else if (st->guide_mode == GUIDE_CORNERS) {
        lumix_line(14,  40,  28,  40, RGB_GUIDE_DIM, ALPHA_OPAQUE);
        lumix_line(14,  40,  14,  54, RGB_GUIDE_DIM, ALPHA_OPAQUE);
        lumix_line(291, 40, 305,  40, RGB_GUIDE_DIM, ALPHA_OPAQUE);
        lumix_line(305, 40, 305,  54, RGB_GUIDE_DIM, ALPHA_OPAQUE);
        lumix_line(14, 192,  28, 192, RGB_GUIDE_DIM, ALPHA_OPAQUE);
        lumix_line(14, 178,  14, 192, RGB_GUIDE_DIM, ALPHA_OPAQUE);
        lumix_line(291,192, 305, 192, RGB_GUIDE_DIM, ALPHA_OPAQUE);
        lumix_line(305,178, 305, 192, RGB_GUIDE_DIM, ALPHA_OPAQUE);
    }

    /* 3. Sleek Translucent Top Bar (y=0..28) */
    lumix_rect(0, 0, 320, 28, RGB_HEADER_BG, ALPHA_BAR);
    lumix_line(0, 28, 319, 28, RGB_DIVIDER, ALPHA_OPAQUE);

    /* Top-left Mode Badge with 4px LUMIX color stripe */
    uint16_t m_stripe = (st->mode == MODE_RAW_VID) ? RGB_CINEMA_RED
                      : (st->mode == MODE_RAW_PHO) ? RGB_PRO_CYAN : RGB_LUMIX_GOLD;
    lumix_rect(4, 3, 108, 22, RGB_CARD_BG, ALPHA_OPAQUE);
    lumix_rect(4, 3, 4, 22, m_stripe, ALPHA_OPAQUE);
    lumix_text(13, 4, TCOL_WHITE, kModeVal[st->mode % 3u]);

    /* Top-center Status / Resolution / Timer / Edit Hint */
    draw_vf_status_text();

    /* Top-right: 198M Turbo indicator + Crisp Battery Bar (hidden in CLEAN HUD) */
    if (!st->hud_clean) {
        if (!st->sd_std_mode) {
            lumix_text(224, 4, st->sd_tuned ? TCOL_GREEN : TCOL_AMBER, st->sd_tuned ? "198M" : "Q2");
        }
        uint32_t bat = *PTR_BATTERY_LEVEL;
        if (bat > 3u) bat = 3u;
        lumix_frame(284, 7, 26, 14, RGB_DIVIDER, ALPHA_OPAQUE);
        lumix_rect(310, 11, 3, 6, RGB_DIVIDER, ALPHA_OPAQUE);
        uint16_t bcol = (bat == 0u) ? RGB_CINEMA_RED : (bat == 1u ? RGB_LUMIX_GOLD : RGB_PRO_GREEN);
        uint32_t bw = (bat == 0u) ? 5u : (bat == 1u ? 10u : (bat == 2u ? 16u : 22u));
        lumix_rect(286, 9, (int32_t)bw, 10, bcol, ALPHA_OPAQUE);
    }

    /* 4. Bottom LUMIX Exposure & Menu Strip (y=204..239) */
    lumix_rect(0, 204, 320, 36, RGB_OBSIDIAN, ALPHA_BAR);
    lumix_line(0, 204, 319, 204, RGB_DIVIDER, ALPHA_OPAQUE);

    /* Bottom-left: SHUTTER card */
    uint8_t si = (st->sh_idx < NUM_SHUTTER) ? st->sh_idx : 0u;
    uint16_t sh_bg = (st->edit_focus == EDIT_SHUTTER) ? RGB_LUMIX_GOLD : RGB_CARD_BG;
    uint32_t sh_fg = (st->edit_focus == EDIT_SHUTTER) ? TCOL_BLACK : ((si > 0) ? TCOL_AMBER : TCOL_WHITE);
    lumix_rect(4, 208, 112, 28, sh_bg, ALPHA_OPAQUE);
    if (si > 0 && st->edit_focus != EDIT_SHUTTER) lumix_rect(4, 208, 3, 28, RGB_LUMIX_GOLD, ALPHA_OPAQUE);
    lumix_text(11, 212, sh_fg, kShutterPill[si]);

    /* Bottom-middle: ISO card */
    uint8_t ii = (st->iso_idx < NUM_ISO) ? st->iso_idx : 0u;
    uint16_t iso_bg = (st->edit_focus == EDIT_ISO) ? RGB_PRO_CYAN : RGB_CARD_BG;
    uint32_t iso_fg = (st->edit_focus == EDIT_ISO) ? TCOL_BLACK : ((ii > 0) ? TCOL_CYAN : TCOL_WHITE);
    lumix_rect(120, 208, 112, 28, iso_bg, ALPHA_OPAQUE);
    if (ii > 0 && st->edit_focus != EDIT_ISO) lumix_rect(120, 208, 3, 28, RGB_PRO_CYAN, ALPHA_OPAQUE);
    lumix_text(127, 212, iso_fg, kIsoPill[ii]);

    /* Bottom-right: LUMIX MENU card */
    lumix_rect(236, 208, 80, 28, RGB_CARD_SEL, ALPHA_OPAQUE);
    lumix_frame(236, 208, 80, 28, RGB_DIVIDER, ALPHA_OPAQUE);
    lumix_text(249, 212, TCOL_WHITE, "MENU");

    /* 5. Register Viewfinder Touch Zones */
    FN_TP_DEL(-1, 0u);
    FN_TP_ADD(  0u,   0u, 116u,  34u, TP_VF_MODE,    1u, 1u, 0u, 0u, 0u);
    FN_TP_ADD(  0u, 200u, 118u,  40u, TP_VF_SHUTTER, 2u, 1u, 0u, 0u, 0u);
    FN_TP_ADD(118u, 200u, 116u,  40u, TP_VF_ISO,     3u, 1u, 0u, 0u, 0u);
    FN_TP_ADD(234u, 200u,  86u,  40u, TP_VF_MENU,    4u, 1u, 0u, 0u, 0u);
    FN_TP_ADD( 12u,  36u, 296u, 162u, TP_VF_CENTER,  5u, 1u, 0u, 0u, 0u);
}

/* ---- Modern Panasonic LUMIX Full-Screen Dark-Mode Settings UI ---- */
static void get_menu_row_info(uint8_t tab, uint8_t row, const char **lbl, const char **val, uint32_t *val_col, char *dyn) {
    volatile CinemaState *st = CST;
    *val_col = TCOL_WHITE;
    if (tab == 0u) { /* REC // CAPTURE */
        if (row == 0u)      { *lbl = "MODE";     *val = kModeVal[st->mode % 3u]; *val_col = TCOL_AMBER; }
        else if (row == 1u) { *lbl = "RES";      *val = kResVal[get_video_res()]; *val_col = TCOL_CYAN; }
        else if (row == 2u) { *lbl = "RING BUF"; *val = kRingVal[st->ring_pref % 3u]; }
        else                { *lbl = "SDIO BUS"; *val = st->sd_std_mode ? "99M STD" : "198M Q2"; *val_col = st->sd_std_mode ? TCOL_LGRAY : TCOL_GREEN; }
    } else if (tab == 1u) { /* EXP // EXPOSURE */
        if (row == 0u)      { *lbl = "SHUTTER";  *val = kShutterVal[st->sh_idx % NUM_SHUTTER]; *val_col = st->sh_idx ? TCOL_AMBER : TCOL_WHITE; }
        else if (row == 1u) { *lbl = "ISO";      *val = kIsoVal[st->iso_idx % NUM_ISO];        *val_col = st->iso_idx ? TCOL_CYAN : TCOL_WHITE; }
        else if (row == 2u) { *lbl = "WB LOCK";  *val = st->wb_lock ? "LOCKED" : "AUTO";       *val_col = st->wb_lock ? TCOL_AMBER : TCOL_WHITE; }
        else                { *lbl = "EXPOSURE"; *val = "RESET ALL"; *val_col = TCOL_LGRAY; }
    } else if (tab == 2u) { /* MON // DISPLAY */
        if (row == 0u)      { *lbl = "GUIDES";   *val = kGuideVal[st->guide_mode % 4u]; *val_col = TCOL_AMBER; }
        else if (row == 1u) { *lbl = "HUD";      *val = st->hud_clean ? "CLEAN" : "PRO"; }
        else if (row == 2u) { *lbl = "GYRO LOG"; *val = st->gyro_off ? "OFF" : "ON"; *val_col = st->gyro_off ? TCOL_LGRAY : TCOL_GREEN; }
        else                { *lbl = "BEEP";     *val = st->beep_off ? "MUTE" : "ON"; }
    } else { /* SYS // SYSTEM */
        if (row == 0u) {
            *lbl = "FORMAT";
            if (st->fmt_confirm == 1u)      { *val = "CONFIRM?"; *val_col = TCOL_RED; }
            else if (st->fmt_confirm == 2u) { *val = "DONE!";    *val_col = TCOL_GREEN; }
            else                            { *val = "SD CARD";  *val_col = TCOL_AMBER; }
        } else if (row == 1u) {
            *lbl = "TUNE SD";
            if (st->sd_tuned) {
                dyn[0] = '1'; dyn[1] = '9'; dyn[2] = '8'; dyn[3] = 'M'; dyn[4] = ' ';
                dyn[5] = 'O'; dyn[6] = 'K'; dyn[7] = 0;
                *val = dyn; *val_col = TCOL_GREEN;
            } else {
                *val = "RUN Q2"; *val_col = TCOL_CYAN;
            }
        } else if (row == 2u) {
            *lbl = "CLIP #";
            dyn[0] = '#'; fmt_u(st->file_seq, 3u, &dyn[1]); dyn[4] = 0;
            *val = dyn;
        } else {
            *lbl = "EXIT"; *val = "VIEWFIND"; *val_col = TCOL_AMBER;
        }
    }
}

static void draw_lumix_settings(void) {
    volatile CinemaState *st = CST;
    FN_OSD_CLEAR();
    ensure_lumix_font();

    /* 1. Matte Obsidian Full-Screen Dark Background */
    lumix_rect(0, 0, 320, 240, RGB_OBSIDIAN, ALPHA_OPAQUE);

    /* 2. Top Header Bar (y=0..31) */
    lumix_rect(0, 0, 320, 31, RGB_HEADER_BG, ALPHA_OPAQUE);
    lumix_line(0, 31, 319, 31, RGB_DIVIDER, ALPHA_OPAQUE);
    lumix_rect(0, 0, 4, 31, RGB_LUMIX_GOLD, ALPHA_OPAQUE);
    lumix_text(12, 6, TCOL_WHITE, kTabHdr[st->menu_tab & 3u]);

    /* Top-right < EXIT pill */
    lumix_rect(240, 4, 76, 23, RGB_CARD_SEL, ALPHA_OPAQUE);
    lumix_frame(240, 4, 76, 23, RGB_CINEMA_RED, ALPHA_OPAQUE);
    lumix_text(248, 6, TCOL_WHITE, "< EXIT");

    /* 3. Iconic Panasonic LUMIX Left Category Rail (x=0..67, y=32..210) */
    lumix_rect(0, 32, 67, 178, RGB_RAIL_BG, ALPHA_OPAQUE);
    lumix_line(67, 32, 67, 210, RGB_DIVIDER, ALPHA_OPAQUE);

    for (uint8_t t = 0; t < 4u; t++) {
        int32_t ty = 34 + (int32_t)t * 43;
        uint8_t is_act = (t == (st->menu_tab & 3u));
        if (is_act) {
            lumix_rect(0, ty, 66, 40, RGB_CARD_SEL, ALPHA_OPAQUE);
            lumix_rect(0, ty, 4, 40, RGB_LUMIX_GOLD, ALPHA_OPAQUE);
        }
        lumix_text(12, ty + 11, is_act ? TCOL_AMBER : TCOL_LGRAY, kTabLbl[t]);
        lumix_line(8, ty + 41, 60, ty + 41, RGB_DIVIDER, ALPHA_GUIDE);
    }

    /* 4. Right Settings Cards (x=72..316, 4 rows x 42 px) */
    for (uint8_t r = 0; r < 4u; r++) {
        int32_t ry = 35 + (int32_t)r * 43;
        uint8_t is_sel = (r == (st->menu_row & 3u));
        uint16_t cbg = is_sel ? RGB_CARD_SEL : RGB_CARD_BG;
        lumix_rect(72, ry, 244, 38, cbg, ALPHA_OPAQUE);
        if (is_sel) {
            lumix_rect(72, ry, 4, 38, RGB_LUMIX_GOLD, ALPHA_OPAQUE);
            lumix_frame(72, ry, 244, 38, RGB_LUMIX_GOLD, ALPHA_OPAQUE);
        } else {
            lumix_frame(72, ry, 244, 38, RGB_DIVIDER, ALPHA_OPAQUE);
        }

        const char *lbl = "", *val = "";
        uint32_t vcol = TCOL_WHITE;
        char dyn[12];
        get_menu_row_info(st->menu_tab & 3u, r, &lbl, &val, &vcol, dyn);

        lumix_text(82, ry + 10, is_sel ? TCOL_WHITE : TCOL_LGRAY, lbl);

        /* Right-aligned value pill */
        lumix_rect(194, ry + 5, 116, 28, RGB_PILL_BG, ALPHA_OPAQUE);
        lumix_text(200, ry + 10, vcol, val);
    }

    /* 5. Bottom Hybrid Navigation Legend (y=211..239) */
    lumix_rect(0, 211, 320, 29, RGB_HEADER_BG, ALPHA_OPAQUE);
    lumix_line(0, 211, 319, 211, RGB_DIVIDER, ALPHA_OPAQUE);
    lumix_text(10, 216, TCOL_LGRAY, "M:NEXT  OK:SET  TAP:OPT");

    /* 6. Register Exact Settings Touch Hitboxes (1 <EXIT + 4 Tabs + 4 Rows = 9 buttons) */
    FN_TP_DEL(-1, 0u);
    FN_TP_ADD(236u, 0u, 84u, 34u, TP_MENU_EXIT, 1u, 1u, 0u, 0u, 0u);
    for (uint32_t t = 0; t < 4u; t++) {
        FN_TP_ADD(0u, 34u + t * 43u, 67u, 41u, TP_MENU_TAB0 + t, 2u + t, 1u, 0u, 0u, 0u);
    }
    for (uint32_t r = 0; r < 4u; r++) {
        FN_TP_ADD(72u, 35u + r * 43u, 244u, 40u, TP_MENU_ROW0 + r, 6u + r, 1u, 0u, 0u, 0u);
    }
}

static void draw_cinema_ui(void) {
    volatile CinemaState *st = CST;
    if (st->hud_busy || *PTR_MENU_STATE != 0u) return;
    st->hud_busy = 1;
    if (st->ui_menu) draw_lumix_settings();
    else             draw_lumix_viewfinder();
    st->hud_busy = 0;
}

/* Hook C (0x400358CC): tail-called at end of appVideoOsdShow before OSD refresh */
void cinema_on_osd_draw(uint32_t refresh_flag) {
    draw_cinema_ui();
    FN_OSD_REFRESH(refresh_flag);
}

__attribute__((noinline))
static void trigger_hud_redraw(void) {
    FN_VIDEO_OSD_SHOW(1u, 0u, (uint32_t)(*PTR_VIDEO_OSD_MODE));
}

/* ---- Execute Currently Selected Setting in LUMIX Menu ---- */
static void execute_menu_action(void) {
    volatile CinemaState *st = CST;
    uint8_t tab = st->menu_tab & 3u, row = st->menu_row & 3u;

    if (!(tab == 3u && row == 0u)) st->fmt_confirm = 0u;

    if (tab == 0u) { /* REC */
        if (row == 0u) {
            st->mode = (uint8_t)((st->mode + 1u) % 3u);
        } else if (row == 1u) {
            uint8_t next_res = (uint8_t)((get_video_res() + 1u) % 6u);
            set_video_res(next_res);
        } else if (row == 2u) {
            st->ring_pref = (uint8_t)((st->ring_pref + 1u) % 3u);
        } else {
            st->sd_std_mode = st->sd_std_mode ? 0u : 1u;
            lock_sdio_198mhz(1u);
        }
    } else if (tab == 1u) { /* EXP */
        if (row == 0u) {
            st->sh_idx = (uint8_t)((st->sh_idx + 1u) % NUM_SHUTTER);
            apply_exposure();
        } else if (row == 1u) {
            st->iso_idx = (uint8_t)((st->iso_idx + 1u) % NUM_ISO);
            apply_exposure();
        } else if (row == 2u) {
            st->wb_lock = st->wb_lock ? 0u : 1u;
            apply_exposure();
        } else {
            st->sh_idx = 0u; st->iso_idx = 0u; st->wb_lock = 0u;
            apply_exposure();
        }
    } else if (tab == 2u) { /* MON */
        if (row == 0u) {
            st->guide_mode = (uint8_t)((st->guide_mode + 1u) % 4u);
        } else if (row == 1u) {
            st->hud_clean = st->hud_clean ? 0u : 1u;
        } else if (row == 2u) {
            st->gyro_off = st->gyro_off ? 0u : 1u;
        } else {
            st->beep_off = st->beep_off ? 0u : 1u;
            PTR_UI_SETTING[0x1D] = st->beep_off ? 0u : 1u;
            FN_BEEP_VOL_SET(st->beep_off ? 0u : 1u);
        }
    } else { /* SYS */
        if (row == 0u) {
            if (st->fmt_confirm != 1u) {
                st->fmt_confirm = 1u;
            } else {
                uint32_t drv = FN_DISK_ACTIVE_GET();
                FN_DISK_FORMAT(drv);
                st->file_seq = 0u;
                st->fmt_confirm = 2u;
            }
        } else if (row == 1u) {
            st->sd_std_mode = 0u;
            lock_sdio_198mhz(1u);
        } else if (row == 2u) {
            st->file_seq = 0u;
        } else {
            st->ui_menu = 0u;
        }
    }
}

/* ---- RAW Capture Engine (C4 fixed Q2 + 512B aligned + 120MB ring + DNG) ---- */
__attribute__((noinline))
static void start_pvraw(const char *cnt) {
    char a0[2] = { '2', 0 }, a1[2] = { '1', 0 };
    char *argv[3] = { a0, a1, (char *)cnt };
    FN_CMD_PVRAW(3, argv);
}

static void request_pvraw_stop(void) {
    *PTR_PVRAW_REQ_NUM = 0u;
    *PTR_PVRAW_DONE    = 1u;
}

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
        uint32_t chk = FN_FS_OPEN(fname, 0x02u);
        if (chk != 0u) { FN_FS_CLOSE(chk); continue; }
        uint32_t fd = FN_FS_OPEN(fname, 0x04u);
        if (fd != 0u) { st->file_seq = (uint16_t)seq; return fd; }
    }
    return 0u;
}

static void finalize_rvd_file(void) {
    volatile CinemaState *st = CST;
    if (st->fd != 0u) {
        RvdFileHeader512 hdr;
        FN_MEMSET(&hdr, 0, sizeof(hdr));
        FN_MEMCPY(hdr.magic, "V50LAB03", 8);
        FN_MEMCPY(hdr.build, kBuildStr, 16);
        hdr.req_frames  = st->wr_frames;
        hdr.ae_mode     = (st->sh_idx == 0 && st->iso_idx == 0) ? 1u : 0u;
        hdr.exp1        = (st->sh_idx > 0 && st->sh_idx < NUM_SHUTTER) ? kShutterExp[st->sh_idx] : FN_SEN_EXP_GET(0);
        hdr.iso         = (st->iso_idx > 0 && st->iso_idx < NUM_ISO)   ? kIsoAgc[st->iso_idx]     : (int32_t)FN_SEN_AGC_GET(0);
        uint32_t post_clk = FN_SD_CLK_GET() / 100u;
        if (PTR_SD_CARD0[0x71] != 7u) post_clk >>= 1;
        hdr.drop_frames = st->drop_frames;
        hdr.sd_mhz_x10  = post_clk;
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
    draw_vf_status_only();
}

static void cinema_writer_thread(uint32_t arg) {
    (void)arg;
    volatile CinemaState *st = CST;
    uint32_t last_hud = 0u;
    for (;;) {
        if ((st->active == ACT_RAW_VID || st->active == ACT_FLUSHING) && st->ring_base != 0u) {
            if (st->ring_tail != st->ring_head) {
                uint32_t idx = st->ring_tail % st->ring_slots;
                uint8_t *slot = (uint8_t *)(st->ring_base + idx * st->ring_slot_sz);
                RvdFrameHeader512 *fh = (RvdFrameHeader512 *)slot;
                uint32_t total = (uint32_t)sizeof(RvdFrameHeader512) + fh->frame_bytes;
                uint32_t ok = (st->fd != 0u && FN_FS_WRITE(st->fd, slot, total) == total) ? 1u : 0u;
                st->last_frame_bytes = fh->frame_bytes;
                if (ok) st->wr_frames++;
                else    st->drop_frames++;
                __sync_synchronize();
                st->ring_tail++;
                uint32_t now = FN_OS_TIME_GET();
                if ((now - last_hud) >= 500u) {
                    last_hud = now;
                    draw_vf_status_only();
                }
                continue;
            }
            if (st->active == ACT_FLUSHING) {
                if (st->in_frame) st->flush_wait = 0;
                else if (st->flush_wait < 6u) st->flush_wait++;
                else finalize_rvd_file();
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
        draw_vf_status_only();
    } else {
        finalize_rvd_file();
    }
}

/* ---- Hook B (0x40401D70): Sensor RAW Frame Callback ---- */
uint32_t cinema_on_raw_frame(const char *path, const void *buf, uint32_t len) {
    volatile CinemaState *st = CST;
    if (st->active == ACT_IDLE) return FN_FS_SIMPLE_WRITE(path, buf, len);
    if (st->active == ACT_FLUSHING) { request_pvraw_stop(); return 0u; }

    st->in_frame = 1;
    __sync_synchronize();

    uint32_t t_ms = FN_OS_TIME_GET();
    int32_t live_exp = FN_SEN_EXP_GET(0);
    int32_t live_agc = (int32_t)FN_SEN_AGC_GET(0);
    int16_t gtmp = 0, gx = 0, gy = 0, gz = 0;
    if (st->gyro_ready && !st->gyro_off) FN_GYRO_READ(&gtmp, &gx, &gy, &gz);
    uint16_t flags = (uint16_t)((st->sh_idx > 0 ? 1u : 0u) | (st->iso_idx > 0 ? 2u : 0u));

    if (st->active == ACT_RAW_PHO) {
        uint32_t fd = open_next_file("IMG", "DNG");
        if (fd != 0u) {
            write_native_dng_photo(fd, (const uint8_t *)buf, len);
            FN_FS_CLOSE(fd);
            st->last_frame_bytes = len;
            st->status_until_ms = FN_OS_TIME_GET() + 2500u;
            st->file_seq = (uint16_t)((st->file_seq + 1u) % 1000u);
        }
        st->active = ACT_IDLE;
        st->stop_req = 0;
        request_pvraw_stop();
        draw_vf_status_only();
        __sync_synchronize();
        st->in_frame = 0;
        return 0u;
    }

    if (st->active == ACT_RAW_VID) {
        if (st->stop_req) {
            begin_stop_flush();
        } else if (st->ring_base != 0u && (len + sizeof(RvdFrameHeader512)) <= st->ring_slot_sz) {
            if ((st->ring_head - st->ring_tail) < st->ring_slots) {
                uint8_t *slot = (uint8_t *)(st->ring_base + (st->ring_head % st->ring_slots) * st->ring_slot_sz);
                RvdFrameHeader512 *fh = (RvdFrameHeader512 *)slot;
                FN_MEMSET(fh, 0, sizeof(RvdFrameHeader512));
                fh->magic[0] = 'F'; fh->magic[1] = 'R'; fh->magic[2] = 'M'; fh->magic[3] = '3';
                fh->frame_idx = st->cap_frames; fh->timestamp_ms = t_ms; fh->frame_bytes = len;
                fh->live_exp = live_exp; fh->live_agc = live_agc;
                fh->gx = gx; fh->gy = gy; fh->gz = gz; fh->flags = flags;
                FN_MEMCPY(slot + sizeof(RvdFrameHeader512), buf, len);
                __sync_synchronize();
                st->cap_frames++;
                st->ring_head++;
            } else {
                st->drop_frames++;
            }
            if (st->stop_req) begin_stop_flush();
        } else {
            RvdFrameHeader512 fh;
            FN_MEMSET(&fh, 0, sizeof(fh));
            fh.magic[0] = 'F'; fh.magic[1] = 'R'; fh.magic[2] = 'M'; fh.magic[3] = '3';
            fh.frame_idx = st->cap_frames; fh.timestamp_ms = t_ms; fh.frame_bytes = len;
            fh.live_exp = live_exp; fh.live_agc = live_agc;
            fh.gx = gx; fh.gy = gy; fh.gz = gz; fh.flags = flags;
            if (st->fd != 0u) {
                FN_FS_WRITE(st->fd, &fh, sizeof(fh));
                FN_FS_WRITE(st->fd, buf, len);
            }
            st->last_frame_bytes = len;
            st->cap_frames++;
            st->wr_frames++;
            if ((st->wr_frames & 3u) == 0u) draw_vf_status_only();
            if (st->stop_req) begin_stop_flush();
        }
    }

    __sync_synchronize();
    st->in_frame = 0;
    return 0u;
}

/* ---- Hook A (0x400325D0): SHUTTER pressed in live viewfinder ---- */
uint32_t cinema_on_shutter(void) {
    volatile CinemaState *st = CST;
    if (st->ui_menu) return 1u;

    if (st->mode == MODE_H265_PRO) {
        lock_sdio_198mhz(0u);
        apply_exposure();
        return 0u;
    }

    if (st->active == ACT_RAW_VID) {
        st->stop_req = 1;
        begin_stop_flush();
        return 1u;
    }
    if (st->active != ACT_IDLE) return 1u;

    st->edit_focus = EDIT_NONE;
    lock_sdio_198mhz(0u);
    if (!st->gyro_off) ensure_gyro();
    apply_exposure();
    *PTR_PVRAW_DISK = 'D';
    *PTR_PVRAW_DONE = 0u;

    if (st->mode == MODE_RAW_PHO) {
        st->active = ACT_RAW_PHO;
        st->stop_req = 0;
        draw_vf_status_only();
        start_pvraw("1");
        return 1u;
    }

    uint32_t fd = open_next_file("CIN", "RVD");
    if (fd == 0u) return 1u;

    RvdFileHeader512 hdr;
    FN_MEMSET(&hdr, 0, sizeof(hdr));
    FN_MEMCPY(hdr.magic, "V50LAB03", 8);
    FN_MEMCPY(hdr.build, kBuildStr, 16);
    hdr.sd_mhz_x10 = st->sd_mhz_x10;
    FN_FS_WRITE(fd, &hdr, sizeof(hdr));

    uint32_t slot_sz = 10000384u;
    uint32_t max_slots = (st->ring_pref == 0u) ? 12u : ((st->ring_pref == 1u) ? 6u : 0u);
    uint32_t slots = 0u;
    void *ring = 0;
    for (uint32_t s = max_slots; s >= 2u; s -= 2u) {
        ring = FN_OS_MEM_ALLOC(s * slot_sz);
        if (ring) { slots = s; break; }
    }

    st->fd           = fd;
    st->cap_frames   = 0u;
    st->wr_frames    = 0u;
    st->drop_frames  = 0u;
    st->ring_head    = 0u;
    st->ring_tail    = 0u;
    st->ring_base    = (uint32_t)ring;
    st->ring_slots   = ring ? (uint16_t)slots : 0u;
    st->ring_slot_sz = slot_sz;
    st->start_ms     = FN_OS_TIME_GET();
    st->stop_req     = 0;
    st->active       = ACT_RAW_VID;

    if (ring && !st->wr_started) {
        st->wr_started = 1;
        FN_OS_THREAD_CREATE("thrCinWr", 0x10u, cinema_writer_thread, 1u, 0x1000u);
    }

    trigger_hud_redraw();
    start_pvraw("9999");
    return 1u;
}

/* ---- Hook K (0x4003251C): Unified Hybrid Touch + 2-Button Controller ---- */
uint32_t cinema_on_key(uint32_t msg) {
    volatile CinemaState *st = CST;

    /* ======== A. INSIDE FULL-SCREEN PANASONIC LUMIX SETTINGS UI ======== */
    if (st->ui_menu) {
        if (msg == TP_MENU_EXIT) {
            st->ui_menu = 0u;
            st->fmt_confirm = 0u;
            trigger_hud_redraw();
            return 1u;
        }
        /* Touch left category rail (REC / EXP / MON / SYS) */
        if (msg >= TP_MENU_TAB0 && msg < TP_MENU_TAB0 + 4u) {
            st->menu_tab = (uint8_t)(msg - TP_MENU_TAB0);
            st->menu_row = 0u;
            st->fmt_confirm = 0u;
            trigger_hud_redraw();
            return 1u;
        }
        /* Touch any setting row -> highlight & execute/cycle immediately! */
        if (msg >= TP_MENU_ROW0 && msg < TP_MENU_ROW0 + 4u) {
            st->menu_row = (uint8_t)(msg - TP_MENU_ROW0);
            execute_menu_action();
            trigger_hud_redraw();
            return 1u;
        }
        /* Front MODE button: move cursor DOWN (wraps across all 4 tabs!) */
        if (msg == KEY_MODE) {
            st->fmt_confirm = 0u;
            st->menu_row++;
            if (st->menu_row >= 4u) {
                st->menu_row = 0u;
                st->menu_tab = (uint8_t)((st->menu_tab + 1u) & 3u);
            }
            trigger_hud_redraw();
            return 1u;
        }
        /* Top SHUTTER button: change / toggle / execute highlighted row! */
        if (msg == KEY_SHUTTER) {
            execute_menu_action();
            trigger_hud_redraw();
            return 1u;
        }
        return 1u; /* Swallow stray touches while in LUMIX Settings */
    }

    /* ======== B. LIVE LUMIX VIEWFINDER ======== */
    if (msg == TP_VF_MENU) {
        if (st->active != ACT_IDLE) return 1u;
        st->edit_focus = EDIT_NONE;
        st->fmt_confirm = 0u;
        st->ui_menu = 1u;
        trigger_hud_redraw();
        return 1u;
    }
    if (msg == TP_VF_SHUTTER) {
        st->edit_focus = (st->edit_focus == EDIT_SHUTTER) ? EDIT_NONE : EDIT_SHUTTER;
        trigger_hud_redraw();
        return 1u;
    }
    if (msg == TP_VF_ISO) {
        st->edit_focus = (st->edit_focus == EDIT_ISO) ? EDIT_NONE : EDIT_ISO;
        trigger_hud_redraw();
        return 1u;
    }
    if (msg == TP_VF_CENTER) {
        if (st->edit_focus != EDIT_NONE) {
            st->edit_focus = EDIT_NONE;
            trigger_hud_redraw();
        }
        return 1u;
    }
    if (msg == TP_VF_MODE) {
        if (st->active != ACT_IDLE) return 1u;
        st->edit_focus = EDIT_NONE;
        st->mode = (uint8_t)((st->mode + 1u) % 3u);
        trigger_hud_redraw();
        return 1u;
    }

    /* 2-Button Up/Down when Shutter or ISO pill is focused */
    if (st->edit_focus != EDIT_NONE && (msg == KEY_MODE || msg == KEY_SHUTTER)) {
        volatile uint8_t *val = (st->edit_focus == EDIT_SHUTTER) ? &st->sh_idx : &st->iso_idx;
        uint8_t lim = (st->edit_focus == EDIT_SHUTTER) ? (uint8_t)NUM_SHUTTER : (uint8_t)NUM_ISO;
        uint8_t v = *val;
        *val = (msg == KEY_SHUTTER) ? (uint8_t)((v + 1u) % lim) : (v == 0u ? (uint8_t)(lim - 1u) : (uint8_t)(v - 1u));
        apply_exposure();
        trigger_hud_redraw();
        return 1u;
    }

    if (msg == KEY_SHUTTER && st->active != ACT_IDLE) {
        return cinema_on_shutter();
    }

    if (msg == KEY_MODE) {
        if (st->active != ACT_IDLE) return 1u;
        st->mode = (uint8_t)((st->mode + 1u) % 3u);
        trigger_hud_redraw();
        return 1u;
    }

    return 0u;
}
