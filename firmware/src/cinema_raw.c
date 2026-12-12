/*
 * AKASO V50 Pro V6 — Open CinemaRAW v10 / LUMIX Dark-Mode OS (TJT12052018_CA)
 *
 * Full ground-up OS, Settings, RAW Capture & Native Playback inspired by
 * Panasonic LUMIX (S5 II / GH6 / GH7) dark-mode cinema cameras — zero stock UI:
 *   - Custom 16-bit RGB565 dark-mode palette + hardware alpha HUD bars via
 *     sp5kGfxAttrSet (0x4044AFC8) & ENGLISH_22.SFN typography.
 *   - Edge-to-edge full-screen recording preview (RAW VID & H.265+) with
 *     floating tally pill + 5-second hardware LCD auto-sleep (tap to wake).
 *   - Full-screen 4-Tab LUMIX Dark-Mode Settings UI (REC / EXP / MON / SYS)
 *     with live hardware controls, built-in 16 MB SD speed test, and hybrid
 *     Touch + 2-Button navigation.
 *   - Native Panasonic LUMIX Dark-Mode RAW Playback (ui_menu == 2):
 *       * Plays .RVD RAW videos (4K/4.3K 12-bit RAW-ABC & 1080p/2K 8-bit Bayer,
 *         v2/v3, up to 999 frames) and views 16-bit .DNG photos on the 320x240 LCD.
 *       * Direct-to-framebuffer RGB565 blitter (sp5kGfxPageCapabGet + D-cache
 *         clean), integer sRGB gamma LUT (0 NEON/VFP), auto-exposure + WB.
 *       * Async video playback (PLAY/PAUSE), < PREV / NEXT >, 2-step safe DEL
 *         via sp5kFsFileDelete (0x405C1F80), and < EXIT.
 *   - Core Cinema Engine:
 *       * Fixed Q2 2D centroid 198.00 MHz SDR104 tuner ((l<<5)|0x08|p -> 64.26 MB/s)
 *       * 512-byte sector-aligned .RVD ("V50LAB03") + 120 MB DDR3 ring + prio 0x10 writer
 *       * Real-time SoC active-area crop: 1920x1080 30.0 fps RAW (58-slot ring)
 *         and 3840x2176 4K UHD 12-bit RAW-ABC (15-slot ring)
 *       * Direct on-camera 4.3K 16-bit Adobe DNG 1.4 photos (D:\IMG_xxx.DNG)
 *       * Boosted V50-safe H.265+ (60 Mbps 4K30 / 36 Mbps 1080p30) & H.264+
 *
 * Tri-Cave Verified Placement (0 external callers, 0 NEON/VFP):
 *   - Cave 1 (core + UI + PB): 0x403E5300..0x403EB940 (26,176 B)
 *   - Cave 2 (.text.dng)     : 0x403C2D00..0x403C37A0 (2,720 B)
 *   - Cave 3 (.text.sdio)    : 0x40026700..0x40026C08 (1,288 B)
 * Persistent state: dead TestBench BSS 0x40902A48..0x40902A90 (72 B).
 */

#include <stdint.h>

/* ---- Verified V6_181205 (TJT12052018_V6) firmware addresses ---- */
#define FN_FS_OPEN          ((uint32_t (*)(const char *, uint32_t))0x405C1FB0)
#define FN_FS_READ          ((uint32_t (*)(uint32_t, void *, uint32_t))0x405C2004)
#define FN_FS_SEEK64        ((uint32_t (*)(uint32_t, uint64_t, uint32_t))0x405C2070)
#define FN_FS_WRITE         ((uint32_t (*)(uint32_t, const void *, uint32_t))0x405C232C)
#define FN_FS_CLOSE         ((uint32_t (*)(uint32_t))0x405C1F38)
#define FN_FS_DELETE        ((uint32_t (*)(const char *))0x405C1F80)
#define FN_FS_SIMPLE_WRITE  ((uint32_t (*)(const char *, const void *, uint32_t))0x405C238C)

#define FN_OS_TIME_GET      ((uint32_t (*)(void))0x4066B4C8)
#define FN_OS_SLEEP_MS      ((void (*)(uint32_t))0x4066DD5C)
#define FN_OS_MEM_ALLOC     ((void *(*)(uint32_t))0x4066AB88)
#define FN_OS_MEM_FREE      ((void (*)(void *))0x4066AC4C)
#define FN_OS_THREAD_CREATE ((void *(*)(const char *, uint32_t, void (*)(uint32_t), uint32_t, uint32_t))0x4066DD2C)
#define FN_MEMCPY           ((void *(*)(void *, const void *, uint32_t))0x4066D874)
#define FN_MEMSET           ((void *(*)(void *, int32_t, uint32_t))0x4066D994)
#define FN_DCACHE_CLEAN     ((void (*)(uint32_t, uint32_t))0x4066D730)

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
#define FN_USER_SET_SAVE    ((uint32_t (*)(volatile void *))0x40011CCC)
#define FN_DISK_ACTIVE_GET  ((uint32_t (*)(void))0x4000AC9C)
#define FN_DISK_FORMAT      ((uint32_t (*)(uint32_t))0x4000AD14)
#define FN_BEEP_VOL_SET     ((void (*)(uint32_t))0x4000CBA4)
#define FN_DISP_ATTR_SET    ((void (*)(uint32_t, uint32_t, uint32_t))0x40446080)
#define FN_GPIO_READ        ((uint32_t (*)(uint32_t, uint32_t, uint32_t *))0x405F1D44)
#define FN_GPIO_WRITE       ((uint32_t (*)(uint32_t, uint32_t, uint32_t))0x405F1D88)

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

/* Native OSD, Direct RGB565 GfxAttr, Framebuffer, Font & Touchscreen APIs */
#define FN_GFX_CAPAB_GET    ((uint32_t (*)(uint32_t, uint32_t *))0x4044AEA8)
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
#define PTR_H265_REC_SEC    ((volatile uint32_t *)0x4089560C) /* gVideoCB.recSec */

/* Physical buttons & Custom LUMIX Touch Messages (all 0xF1xxxxxx -> Hook K!) */
#define KEY_SHUTTER         0xF1001000u
#define KEY_MODE            0xF1001001u
#define TP_VF_MODE          0xF1101031u /* Viewfinder: tap Mode pill */
#define TP_VF_SHUTTER       0xF1101030u /* Viewfinder: tap Shutter pill */
#define TP_VF_ISO           0xF1101034u /* Viewfinder: tap ISO pill */
#define TP_VF_MENU          0xF1101035u /* Viewfinder: tap MENU pill -> LUMIX Settings */
#define TP_VF_PB            0xF1101036u /* Viewfinder: tap PB pill -> LUMIX Playback */
#define TP_VF_CENTER        0xF1101032u /* Viewfinder: tap center -> exit edit focus */
#define TP_MENU_EXIT        0xF1101040u /* Settings: tap < EXIT */
#define TP_MENU_TAB0        0xF1101041u /* Settings: tabs 0..3 (REC/EXP/MON/SYS) */
#define TP_MENU_ROW0        0xF1101048u /* Settings: rows 0..3 */
#define TP_PB_EXIT          0xF1101050u /* Playback: tap < EXIT */
#define TP_PB_PREV          0xF1101051u /* Playback: tap < PREV */
#define TP_PB_PLAY          0xF1101052u /* Playback: tap PLAY / PAUSE (or center image) */
#define TP_PB_NEXT          0xF1101053u /* Playback: tap NEXT > */
#define TP_PB_DEL           0xF1101054u /* Playback: tap DEL / DEL? */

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
#define ACT_PHO_SAVE        4u

#define GUIDE_SCOPE239      0u
#define GUIDE_THIRDS        1u
#define GUIDE_CORNERS       2u
#define GUIDE_OFF           3u

#define MON_HUD_CLEAN       0x01u
#define MON_GYRO_OFF        0x02u
#define MON_BEEP_OFF        0x04u

/* Dead TestBench BSS: 0x40902A48..0x40902A90 (EXACT <= 72 bytes, zero-init at boot) */
typedef struct {
    uint8_t  mode;             /* 0=RAW VID, 1=RAW PHO, 2=H.265 */
    uint8_t  sh_idx;           /* 0=AUTO, 1..10 = 1/30..1/4000 */
    uint8_t  iso_idx;          /* 0=AUTO, 1..6  = 100..3200 */
    uint8_t  edit_focus;       /* EDIT_NONE / EDIT_SHUTTER / EDIT_ISO */
    uint8_t  ui_menu;          /* 0=Viewfinder, 1=Settings, 2=Playback */
    uint8_t  menu_tab;         /* 0=REC, 1=EXP, 2=MON, 3=SYS */
    uint8_t  menu_row;         /* 0..3 */
    uint8_t  wb_lock;          /* 0=AUTO, 1=LOCKED */
    uint8_t  guide_mode;       /* 0=2.39:1, 1=3x3, 2=CORNERS, 3=OFF */
    uint8_t  mon_flags;        /* MON_HUD_CLEAN | MON_GYRO_OFF | MON_BEEP_OFF */
    uint8_t  ring_pref;        /* 0=120MB, 1=60MB */
    uint8_t  sd_mbps;          /* Last measured SD write speed (MB/s, 0=untested) */
    uint8_t  fmt_confirm;      /* 0=idle, 1=armed confirm, 2=formatted */
    uint8_t  sd_tuned;         /* 1 once 198 MHz Q2 locked */
    uint8_t  reg_q2;           /* Cached optimal Q2 phase reg */
    uint8_t  gyro_ready;       /* 1 once ICG-20660 initialized */
    uint8_t  wr_started;       /* 1 once thrCinWr created */
    uint8_t  hud_busy;         /* Re-entrancy guard */
    uint8_t  active;           /* ACT_IDLE / RAW_VID / RAW_PHO / FLUSHING / PHO_SAVE */
    uint8_t  stop_req;         /* 1 when stop requested */
    uint8_t  in_frame;         /* 1 while thrSaveRaw inside callback */
    uint8_t  sd_std_mode;      /* 0=198M Q2 Turbo, 1=99M Stock */
    uint8_t  flush_wait;       /* Drain wait ticks */
    uint8_t  scr_sleep;        /* Recording screen-off: 0=armed(5s), 1=off, 2=woken */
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
    char     build[16];        /* "TJT12052018_CA\0\0" */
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

/* Only hardware-valid, recordable MN34110 modes (0 = 4K 12-bit RAW, 1 = 1080P30 RAW) */
static const char * const kResVal[2]    = { "4K 12b", "1080P30" };
static const char * const kResShort[2]  = { "4K 12b", "1080P30" };
static const char * const kModeVal[3]   = { "RAW VID", "RAW PHO", "H.265+" };
static const char * const kRingVal[2]   = { "120 MB", "60 MB" };
static const char * const kGuideVal[4]  = { "2.39:1", "3x3 GRID", "CORNERS", "OFF" };
static const char * const kTabLbl[4]    = { "REC", "EXP", "MON", "SYS" };
static const char * const kTabHdr[4]    = {
    "REC // CAPTURE", "EXP // EXPOSURE", "MON // DISPLAY", "SYS // SYSTEM"
};

static const char kBuildStr[16] = "TJT12052018_CA";

/* Integer sRGB gamma LUT (i/255)^(1/2.2)*255 — zero floats, zero NEON/VFP */
static const uint8_t kGamma256[256] = {
      0,  21,  28,  34,  39,  43,  46,  50,  53,  56,  59,  61,  64,  66,  69,  71,
     73,  75,  77,  79,  81,  83,  85,  87,  88,  90,  92,  93,  95,  97,  98, 100,
    101, 103, 104, 105, 107, 108, 110, 111, 112, 114, 115, 116, 117, 119, 120, 121,
    122, 123, 125, 126, 127, 128, 129, 130, 131, 132, 133, 134, 136, 137, 138, 139,
    140, 141, 142, 143, 144, 145, 146, 146, 147, 148, 149, 150, 151, 152, 153, 154,
    155, 156, 156, 157, 158, 159, 160, 161, 162, 162, 163, 164, 165, 166, 167, 167,
    168, 169, 170, 171, 171, 172, 173, 174, 174, 175, 176, 177, 177, 178, 179, 180,
    180, 181, 182, 183, 183, 184, 185, 185, 186, 187, 188, 188, 189, 190, 190, 191,
    192, 192, 193, 194, 194, 195, 196, 196, 197, 198, 198, 199, 200, 200, 201, 201,
    202, 203, 203, 204, 205, 205, 206, 206, 207, 208, 208, 209, 209, 210, 211, 211,
    212, 212, 213, 214, 214, 215, 215, 216, 216, 217, 218, 218, 219, 219, 220, 220,
    221, 222, 222, 223, 223, 224, 224, 225, 225, 226, 226, 227, 227, 228, 229, 229,
    230, 230, 231, 231, 232, 232, 233, 233, 234, 234, 235, 235, 236, 236, 237, 237,
    238, 238, 239, 239, 240, 240, 241, 241, 242, 242, 243, 243, 244, 244, 245, 245,
    246, 246, 247, 247, 248, 248, 249, 249, 249, 250, 250, 251, 251, 252, 252, 253,
    253, 254, 254, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255
};

/* Heap-allocated LUMIX Playback State (stored in st->ring_base while ACT_IDLE -> 0 extra BSS!) */
#define PB_MAX_ITEMS 64u
#define PB_VIEW_Y    29u
#define PB_VIEW_W    320u
#define PB_VIEW_H    174u

#define PB_FMT_RAW12 0u
#define PB_FMT_RAW8  1u
#define PB_FMT_DNG16 2u

typedef struct {
    uint16_t seq;
    uint8_t  is_dng;
    uint8_t  pad;
} PbItem;

typedef struct {
    PbItem   items[PB_MAX_ITEMS];
    uint16_t count;
    uint16_t cur;
    uint32_t total_frames;
    uint32_t cur_frame;
    uint32_t frame_bytes;
    uint32_t hdr_sz;
    uint32_t frm_hdr_sz;
    uint32_t raw_w;
    uint32_t raw_h;
    uint32_t dng_strip_off;
    uint32_t ae_gain_q8;       /* Locked per-clip auto-exposure gain (Q8) */
    int32_t  meta_exp;
    int32_t  meta_iso;
    uint8_t  raw_fmt;          /* PB_FMT_RAW12 / PB_FMT_RAW8 / PB_FMT_DNG16 */
    uint8_t  playing;          /* 1 while async .RVD video playback active */
    uint8_t  del_confirm;      /* 1 when DEL? confirmation armed */
    uint8_t  busy;             /* 1 while background thread decoding a frame */
    uint8_t  need_decode;      /* 1 when fb_img needs decode from SD */
    uint8_t  img_valid;        /* 1 when fb_img holds a decoded frame */
    uint16_t wb_r_q8;          /* Locked per-clip R white-balance gain (Q8) */
    uint16_t wb_b_q8;          /* Locked per-clip B white-balance gain (Q8) */
    uint16_t fb_img[PB_VIEW_W * PB_VIEW_H]; /* 111,360 B decoded RGB565 viewport */
    uint8_t  row_buf[20480];                /* 20 KB SD stripe/row read buffer */
} PbState;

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

    /* Allocate stripe buffer FIRST and reuse its first 512B for header (0 large stack!) */
    uint32_t stripe_u16 = 4u * W, stripe_out_b = stripe_u16 * 2u, batch_stripes = 32u;
    uint16_t *out_buf = (uint16_t *)FN_OS_MEM_ALLOC(batch_stripes * stripe_out_b);
    if (!out_buf) { batch_stripes = 8u; out_buf = (uint16_t *)FN_OS_MEM_ALLOC(batch_stripes * stripe_out_b); }
    if (!out_buf) return;

    uint8_t *hdr = (uint8_t *)out_buf;
    FN_MEMSET(hdr, 0, 512u);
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
/* Only 2 real MN34110 RAW sensor modes: 0 = 4.3K 12-bit (hw 0), 1 = 1080P30 2K (hw 3) */
static uint8_t get_video_res(void) {
    volatile uint8_t *vp = *PTR_VIEW_PARAM_PTR;
    uint8_t sz = vp ? vp[4] : 0u;
    return (sz >= 2u) ? 1u : 0u;
}

static void apply_exposure(void);

static void set_video_res(uint8_t idx) {
    uint8_t hw = (idx & 1u) ? 3u : 0u; /* 0 = 4K/4.3K 12b (0x3C), 3 = 1080P30 2K (0x3A) */
    volatile uint8_t *vp = *PTR_VIEW_PARAM_PTR;
    if (vp) vp[4] = hw;
    PTR_UI_SETTING[0x0A] = hw;
    FN_VIDEO_SIZE_SET();
    FN_OS_SLEEP_MS(120u); /* Let sp5kModeSet(0x21) settle before redrawing Settings UI */
    apply_exposure();     /* Preserve manual Shutter/ISO/WB across sensor mode switch */
    FN_USER_SET_SAVE(PTR_UI_SETTING);
}

static void run_sd_speed_test(void) {
    volatile CinemaState *st = CST;
    lock_sdio_198mhz(1u);
    void *buf = FN_OS_MEM_ALLOC(1048576u); /* 1 MB aligned buffer */
    if (!buf) return;
    FN_MEMSET(buf, 0x5A, 1048576u);
    const char *path = "D:\\_SDTEST.BIN";
    uint32_t fd = FN_FS_OPEN(path, 0x04u);
    if (fd != 0u) {
        uint32_t t0 = FN_OS_TIME_GET();
        uint32_t ok_mb = 0u;
        for (uint32_t i = 0; i < 16u; i++) {
            if (FN_FS_WRITE(fd, buf, 1048576u) == 1048576u) ok_mb++;
            else break;
        }
        FN_FS_CLOSE(fd);
        uint32_t dt = FN_OS_TIME_GET() - t0;
        FN_FS_DELETE(path);
        if (ok_mb > 0u && dt > 0u) {
            uint32_t mbps = (ok_mb * 1000u) / dt;
            if (mbps > 250u) mbps = 250u;
            st->sd_mbps = (uint8_t)mbps;
        }
        uint32_t post_clk = FN_SD_CLK_GET() / 100u;
        if (PTR_SD_CARD0[0x71] != 7u) post_clk >>= 1;
        st->sd_mhz_x10 = (uint16_t)post_clk;
    }
    FN_OS_MEM_FREE(buf);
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

static void lcd_set_power(uint32_t on) {
    if (on) {
        FN_DISP_ATTR_SET(0u, 0x0Eu, 1u);
        FN_DISP_ATTR_SET(0u, 0x08u, 1u);
        FN_GPIO_WRITE(3u, 0x20u, 0x20u);
    } else {
        FN_DISP_ATTR_SET(0u, 0x0Eu, 0u);
        FN_DISP_ATTR_SET(0u, 0x08u, 0u);
        FN_GPIO_WRITE(3u, 0x20u, 0u);
    }
}

static uint32_t lcd_is_on(void) {
    uint32_t val = 1u;
    FN_GPIO_READ(3u, 0x20u, &val);
    return (val != 0u) ? 1u : 0u;
}

static void draw_framing_guides(uint8_t gm) {
    if (gm == GUIDE_SCOPE239) {
        lumix_line(0,  56, 319,  56, RGB_GUIDE_DIM, ALPHA_GUIDE);
        lumix_line(0, 184, 319, 184, RGB_GUIDE_DIM, ALPHA_GUIDE);
    } else if (gm == GUIDE_THIRDS) {
        lumix_line(106, 0, 106, 239, RGB_GUIDE_DIM, ALPHA_GUIDE);
        lumix_line(213, 0, 213, 239, RGB_GUIDE_DIM, ALPHA_GUIDE);
        lumix_line(0,  80, 319,  80, RGB_GUIDE_DIM, ALPHA_GUIDE);
        lumix_line(0, 160, 319, 160, RGB_GUIDE_DIM, ALPHA_GUIDE);
    } else if (gm == GUIDE_CORNERS) {
        lumix_line(14,  18,  28,  18, RGB_GUIDE_DIM, ALPHA_OPAQUE);
        lumix_line(14,  18,  14,  32, RGB_GUIDE_DIM, ALPHA_OPAQUE);
        lumix_line(291, 18, 305,  18, RGB_GUIDE_DIM, ALPHA_OPAQUE);
        lumix_line(305, 18, 305,  32, RGB_GUIDE_DIM, ALPHA_OPAQUE);
        lumix_line(14, 220,  28, 220, RGB_GUIDE_DIM, ALPHA_OPAQUE);
        lumix_line(14, 206,  14, 220, RGB_GUIDE_DIM, ALPHA_OPAQUE);
        lumix_line(291,220, 305, 220, RGB_GUIDE_DIM, ALPHA_OPAQUE);
        lumix_line(305,206, 305, 220, RGB_GUIDE_DIM, ALPHA_OPAQUE);
    }
}

/* Minimal floating corner tally pill for 100% full-screen live recording preview */
static void draw_fullscreen_rec_pill(uint32_t sec, uint8_t is_saving) {
    lumix_rect(6, 6, 86, 22, RGB_HEADER_BG, ALPHA_BAR);
    if (is_saving) {
        lumix_text(13, 7, TCOL_AMBER, "SAVING");
    } else {
        uint32_t mins = sec / 60u, rem = sec - mins * 60u;
        char tbuf[8];
        fmt_u(mins, 2u, &tbuf[0]); tbuf[2] = ':'; fmt_u(rem, 2u, &tbuf[3]); tbuf[5] = 0;
        lumix_rect(12, 13, 7, 7, RGB_CINEMA_RED, ALPHA_OPAQUE);
        lumix_text(24, 7, TCOL_RED, tbuf);
    }
}

/* ---- Viewfinder Status Text (shared by full HUD + 500ms REC timer) ---- */
static void draw_vf_status_text(void) {
    volatile CinemaState *st = CST;
    char buf[12];
    if (st->active == ACT_RAW_VID) {
        uint32_t sec = (FN_OS_TIME_GET() - st->start_ms) / 1000u;
        uint32_t mins = sec / 60u, rem = sec - mins * 60u;
        lumix_rect(128, 10, 7, 7, RGB_CINEMA_RED, ALPHA_OPAQUE);
        fmt_u(mins, 2u, &buf[0]); buf[2] = ':'; fmt_u(rem, 2u, &buf[3]); buf[5] = 0;
        lumix_text(139, 4, TCOL_RED, buf);
    } else if (st->active == ACT_FLUSHING) {
        lumix_text(132, 4, TCOL_AMBER, "SAVING");
    } else if (st->active == ACT_RAW_PHO || st->active == ACT_PHO_SAVE) {
        lumix_text(134, 4, TCOL_CYAN, "DNG..");
    } else if (st->edit_focus != EDIT_NONE) {
        lumix_text(124, 4, (st->edit_focus == EDIT_SHUTTER) ? TCOL_AMBER : TCOL_CYAN, "M:- OK:+");
    } else if (st->status_until_ms != 0u && FN_OS_TIME_GET() < st->status_until_ms) {
        buf[0] = 'O'; buf[1] = 'K'; buf[2] = ' '; buf[3] = '#';
        fmt_u(st->file_seq, 3u, &buf[4]); buf[7] = 0;
        lumix_text(130, 4, TCOL_GREEN, buf);
    } else {
        lumix_text(124, 4, TCOL_LGRAY, kResShort[get_video_res()]);
    }
}

static void draw_vf_status_only(void) {
    volatile CinemaState *st = CST;
    if (st->hud_busy || st->ui_menu || *PTR_MENU_STATE != 0u) return;
    if ((st->active == ACT_RAW_VID || st->active == ACT_FLUSHING) && st->scr_sleep == 1u) return;
    st->hud_busy = 1;
    FN_OSD_REFRESH(0u);
    ensure_lumix_font();
    if (st->active == ACT_RAW_VID || st->active == ACT_FLUSHING) {
        uint32_t sec = (FN_OS_TIME_GET() - st->start_ms) / 1000u;
        draw_fullscreen_rec_pill(sec, (st->active == ACT_FLUSHING) ? 1u : 0u);
    } else {
        lumix_rect(122, 0, 96, 27, RGB_HEADER_BG, ALPHA_BAR);
        draw_vf_status_text();
    }
    FN_OSD_REFRESH(1u);
    st->hud_busy = 0;
}

/* ---- Modern Panasonic LUMIX Dark-Mode Viewfinder ---- */
static void draw_lumix_viewfinder(void) {
    volatile CinemaState *st = CST;

    /* 1. Wipe ALL remnants of stock UI to pure transparent */
    FN_OSD_CLEAR();
    ensure_lumix_font();

    /* 2. Framing Guides (2.39:1 / 3x3 / Corners / Off) */
    draw_framing_guides(st->guide_mode);

    /* Full-screen edge-to-edge preview while recording RAW VID (no top/bottom bars!) */
    if (st->active == ACT_RAW_VID || st->active == ACT_FLUSHING) {
        uint32_t sec = (FN_OS_TIME_GET() - st->start_ms) / 1000u;
        draw_fullscreen_rec_pill(sec, (st->active == ACT_FLUSHING) ? 1u : 0u);
        /* Full-screen touch target so tapping anywhere wakes screen from 5s auto-off */
        FN_TP_DEL(-1, 0u);
        FN_TP_ADD(0u, 0u, 320u, 240u, TP_VF_CENTER, 1u, 1u, 0u, 0u, 0u);
        return;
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
    if (!(st->mon_flags & MON_HUD_CLEAN)) {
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

    /* 4. Bottom LUMIX Exposure, Playback & Menu Strip (y=204..239) */
    lumix_rect(0, 204, 320, 36, RGB_OBSIDIAN, ALPHA_BAR);
    lumix_line(0, 204, 319, 204, RGB_DIVIDER, ALPHA_OPAQUE);

    /* Bottom-left: SHUTTER card (x=4..99, w=96) */
    uint8_t si = (st->sh_idx < NUM_SHUTTER) ? st->sh_idx : 0u;
    uint16_t sh_bg = (st->edit_focus == EDIT_SHUTTER) ? RGB_LUMIX_GOLD : RGB_CARD_BG;
    uint32_t sh_fg = (st->edit_focus == EDIT_SHUTTER) ? TCOL_BLACK : ((si > 0) ? TCOL_AMBER : TCOL_WHITE);
    lumix_rect(4, 208, 96, 28, sh_bg, ALPHA_OPAQUE);
    if (si > 0 && st->edit_focus != EDIT_SHUTTER) lumix_rect(4, 208, 3, 28, RGB_LUMIX_GOLD, ALPHA_OPAQUE);
    lumix_text(10, 212, sh_fg, kShutterPill[si]);

    /* Bottom-middle-left: ISO card (x=104..201, w=98) */
    uint8_t ii = (st->iso_idx < NUM_ISO) ? st->iso_idx : 0u;
    uint16_t iso_bg = (st->edit_focus == EDIT_ISO) ? RGB_PRO_CYAN : RGB_CARD_BG;
    uint32_t iso_fg = (st->edit_focus == EDIT_ISO) ? TCOL_BLACK : ((ii > 0) ? TCOL_CYAN : TCOL_WHITE);
    lumix_rect(104, 208, 98, 28, iso_bg, ALPHA_OPAQUE);
    if (ii > 0 && st->edit_focus != EDIT_ISO) lumix_rect(104, 208, 3, 28, RGB_PRO_CYAN, ALPHA_OPAQUE);
    lumix_text(110, 212, iso_fg, kIsoPill[ii]);

    /* Bottom-middle-right: LUMIX PLAYBACK card (x=206..257, w=52) */
    lumix_rect(206, 208, 52, 28, RGB_CARD_BG, ALPHA_OPAQUE);
    lumix_rect(206, 208, 3, 28, RGB_PRO_CYAN, ALPHA_OPAQUE);
    lumix_frame(206, 208, 52, 28, RGB_DIVIDER, ALPHA_OPAQUE);
    /* Crisp minimalist play triangle icon beside PB */
    lumix_rect(214, 217, 2, 10, RGB_PRO_CYAN, ALPHA_OPAQUE);
    lumix_rect(216, 219, 2,  6, RGB_PRO_CYAN, ALPHA_OPAQUE);
    lumix_rect(218, 221, 2,  2, RGB_PRO_CYAN, ALPHA_OPAQUE);
    lumix_text(224, 212, TCOL_CYAN, "PB");

    /* Bottom-right: LUMIX MENU card (x=262..315, w=54) */
    lumix_rect(262, 208, 54, 28, RGB_CARD_SEL, ALPHA_OPAQUE);
    lumix_frame(262, 208, 54, 28, RGB_DIVIDER, ALPHA_OPAQUE);
    lumix_text(266, 212, TCOL_WHITE, "MENU");

    /* 5. Register Viewfinder Touch Zones */
    FN_TP_DEL(-1, 0u);
    FN_TP_ADD(  0u,   0u, 116u,  34u, TP_VF_MODE,    1u, 1u, 0u, 0u, 0u);
    FN_TP_ADD(  0u, 200u, 102u,  40u, TP_VF_SHUTTER, 2u, 1u, 0u, 0u, 0u);
    FN_TP_ADD(102u, 200u, 102u,  40u, TP_VF_ISO,     3u, 1u, 0u, 0u, 0u);
    FN_TP_ADD(204u, 200u,  56u,  40u, TP_VF_PB,      4u, 1u, 0u, 0u, 0u);
    FN_TP_ADD(260u, 200u,  60u,  40u, TP_VF_MENU,    5u, 1u, 0u, 0u, 0u);
    FN_TP_ADD( 12u,  36u, 296u, 162u, TP_VF_CENTER,  6u, 1u, 0u, 0u, 0u);
}

/* ---- Modern Panasonic LUMIX Full-Screen Dark-Mode Settings UI ---- */
static void get_menu_row_info(uint8_t tab, uint8_t row, const char **lbl, const char **val, uint32_t *val_col, char *dyn) {
    volatile CinemaState *st = CST;
    *val_col = TCOL_WHITE;
    if (tab == 0u) { /* REC // CAPTURE */
        if (row == 0u)      { *lbl = "MODE";     *val = kModeVal[st->mode % 3u]; *val_col = TCOL_AMBER; }
        else if (row == 1u) { *lbl = "RES";      *val = kResVal[get_video_res()]; *val_col = TCOL_CYAN; }
        else if (row == 2u) { *lbl = "RING BUF"; *val = kRingVal[st->ring_pref & 1u]; }
        else                { *lbl = "SDIO BUS"; *val = st->sd_std_mode ? "99M STD" : "198M Q2"; *val_col = st->sd_std_mode ? TCOL_LGRAY : TCOL_GREEN; }
    } else if (tab == 1u) { /* EXP // EXPOSURE */
        if (row == 0u)      { *lbl = "SHUTTER";  *val = kShutterVal[st->sh_idx % NUM_SHUTTER]; *val_col = st->sh_idx ? TCOL_AMBER : TCOL_WHITE; }
        else if (row == 1u) { *lbl = "ISO";      *val = kIsoVal[st->iso_idx % NUM_ISO];        *val_col = st->iso_idx ? TCOL_CYAN : TCOL_WHITE; }
        else if (row == 2u) { *lbl = "WB LOCK";  *val = st->wb_lock ? "LOCKED" : "AUTO";       *val_col = st->wb_lock ? TCOL_AMBER : TCOL_WHITE; }
        else                { *lbl = "EXPOSURE"; *val = "RESET ALL"; *val_col = TCOL_LGRAY; }
    } else if (tab == 2u) { /* MON // DISPLAY */
        if (row == 0u)      { *lbl = "GUIDES";   *val = kGuideVal[st->guide_mode % 4u]; *val_col = TCOL_AMBER; }
        else if (row == 1u) { *lbl = "HUD";      *val = (st->mon_flags & MON_HUD_CLEAN) ? "CLEAN" : "PRO"; }
        else if (row == 2u) { *lbl = "GYRO LOG"; *val = (st->mon_flags & MON_GYRO_OFF) ? "OFF" : "ON"; *val_col = (st->mon_flags & MON_GYRO_OFF) ? TCOL_LGRAY : TCOL_GREEN; }
        else                { *lbl = "BEEP";     *val = (st->mon_flags & MON_BEEP_OFF) ? "MUTE" : "ON"; }
    } else { /* SYS // SYSTEM */
        if (row == 0u) {
            *lbl = "FORMAT";
            if (st->fmt_confirm == 1u)      { *val = "CONFIRM?"; *val_col = TCOL_RED; }
            else if (st->fmt_confirm == 2u) { *val = "DONE!";    *val_col = TCOL_GREEN; }
            else                            { *val = "SD CARD";  *val_col = TCOL_AMBER; }
        } else if (row == 1u) {
            *lbl = "SD TEST";
            if (st->sd_mbps > 0u) {
                fmt_u((uint32_t)st->sd_mbps, 2u, &dyn[0]);
                dyn[2] = ' '; dyn[3] = 'M'; dyn[4] = 'B'; dyn[5] = '/'; dyn[6] = 'S'; dyn[7] = 0;
                *val = dyn;
                *val_col = (st->sd_mbps >= 45u) ? TCOL_GREEN : ((st->sd_mbps >= 30u) ? TCOL_AMBER : TCOL_RED);
            } else {
                *val = "RUN 16M"; *val_col = TCOL_CYAN;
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

/* Forward declarations for Playback + Capture */
static void make_filename(char *out, const char *prefix, uint32_t seq, const char *ext);
static void trigger_hud_redraw(void);
static void cinema_writer_thread(uint32_t arg);

/* ============================================================================
 * NATIVE PANASONIC LUMIX DARK-MODE RAW PLAYBACK ENGINE (ui_menu == 2)
 * Supports .RVD (V50LAB03 & legacy V50LAB02, 4.3K 12-bit RAW-ABC & 2K 8-bit)
 * and on-camera 16-bit .DNG photos — direct RGB565 OSD Page 8 framebuffer blit!
 * ============================================================================ */

static inline uint16_t rd16(const uint8_t *p, uint32_t off) {
    return (uint16_t)((uint32_t)p[off] | ((uint32_t)p[off + 1u] << 8));
}

static inline uint32_t rd32(const uint8_t *p, uint32_t off) {
    return (uint32_t)p[off] | ((uint32_t)p[off + 1u] << 8)
         | ((uint32_t)p[off + 2u] << 16) | ((uint32_t)p[off + 3u] << 24);
}

static uint32_t pb_sub_px(const uint8_t *s, uint32_t idx) {
    uint32_t mn = (uint32_t)s[0] | (((uint32_t)s[1] & 0x0Fu) << 8);
    uint32_t dl = ((uint32_t)s[1] >> 4) | ((uint32_t)s[2] << 4);
    const uint8_t *p = s + 3u + (idx >> 2) * 3u;
    uint32_t v24 = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);
    uint32_t q = (v24 >> ((idx & 3u) * 6u)) & 0x3Fu;
    return mn + ((dl * q) >> 6);
}

static uint16_t pb_pack_rgb565(uint32_t r12, uint32_t g12, uint32_t b12,
                               uint32_t gain_q8, uint32_t rw_q8, uint32_t bw_q8,
                               uint32_t apply_gamma) {
    uint32_t r = (((r12 * rw_q8) >> 8) * gain_q8) >> 8;
    uint32_t g = (g12 * gain_q8) >> 8;
    uint32_t b = (((b12 * bw_q8) >> 8) * gain_q8) >> 8;
    if (r > 255u) r = 255u;
    if (g > 255u) g = 255u;
    if (b > 255u) b = 255u;
    uint32_t rg = apply_gamma ? kGamma256[r] : r;
    uint32_t gg = apply_gamma ? kGamma256[g] : g;
    uint32_t bg = apply_gamma ? kGamma256[b] : b;
    uint16_t px = (uint16_t)(((rg & 0xF8u) << 8) | ((gg & 0xFCu) << 3) | (bg >> 3));
    return (px == 0u) ? RGB_OBSIDIAN : px; /* Never 0x0000 color-key transparent! */
}

static void pb_make_item_path(const PbItem *it, char *out) {
    if (it->is_dng) make_filename(out, "IMG", it->seq, "DNG");
    else            make_filename(out, "CIN", it->seq, "RVD");
}

static void pb_scan_media(PbState *pb) {
    volatile CinemaState *st = CST;
    pb->count = 0u;
    char fname[20];
    uint32_t start = (st->file_seq > 50u) ? (uint32_t)(st->file_seq - 50u) : 0u;
    uint32_t end = start + 100u;
    if (end > 1000u) end = 1000u;

    for (uint32_t s = start; s < end && pb->count < PB_MAX_ITEMS; s++) {
        make_filename(fname, "CIN", s, "RVD");
        uint32_t fd = FN_FS_OPEN(fname, 0x10u);
        if (fd != 0u) {
            FN_FS_CLOSE(fd);
            pb->items[pb->count].seq = (uint16_t)s;
            pb->items[pb->count].is_dng = 0u;
            pb->count++;
        }
        if (pb->count >= PB_MAX_ITEMS) break;
        make_filename(fname, "IMG", s, "DNG");
        fd = FN_FS_OPEN(fname, 0x10u);
        if (fd != 0u) {
            FN_FS_CLOSE(fd);
            pb->items[pb->count].seq = (uint16_t)s;
            pb->items[pb->count].is_dng = 1u;
            pb->count++;
        }
    }
    if (pb->count > 0u) {
        if (pb->cur >= pb->count) pb->cur = (uint16_t)(pb->count - 1u);
    } else {
        pb->cur = 0u;
    }
}

static uint32_t pb_parse_current(PbState *pb, uint32_t fd) {
    if (pb->count == 0u) return 0u;
    const PbItem *it = &pb->items[pb->cur];
    uint8_t *hdr = pb->row_buf;
    FN_FS_SEEK64(fd, 0ULL, 0u);
    if (FN_FS_READ(fd, hdr, 512u) < 64u) return 0u;

    if (it->is_dng) {
        if (hdr[0] != 'I' || hdr[1] != 'I') return 0u;
        uint32_t n_ifd = rd16(hdr, 8u);
        if (n_ifd > 32u) n_ifd = 32u;
        pb->raw_w = 4320u; pb->raw_h = 2416u; pb->dng_strip_off = 512u;
        for (uint32_t i = 0; i < n_ifd; i++) {
            uint32_t o = 10u + i * 12u;
            uint16_t tag = rd16(hdr, o);
            uint32_t val = rd32(hdr, o + 8u);
            if (tag == 256u)      pb->raw_w = val;
            else if (tag == 257u) pb->raw_h = val;
            else if (tag == 273u) pb->dng_strip_off = val;
        }
        pb->raw_fmt = PB_FMT_DNG16;
        pb->total_frames = 1u;
        pb->cur_frame = 0u;
        pb->frame_bytes = pb->raw_w * pb->raw_h * 2u;
        pb->hdr_sz = pb->dng_strip_off;
        pb->frm_hdr_sz = 0u;
        pb->meta_exp = -1; pb->meta_iso = -1;
        return 1u;
    }

    /* .RVD: V50LAB03 (512B aligned) or legacy V50LAB02 (64B/32B) */
    if (hdr[0] == 'V' && hdr[1] == '5' && hdr[2] == '0' && hdr[7] == '3') {
        pb->hdr_sz = 512u; pb->frm_hdr_sz = 512u;
    } else if (hdr[0] == 'V' && hdr[1] == '5' && hdr[2] == '0' && hdr[7] == '2') {
        pb->hdr_sz = 64u; pb->frm_hdr_sz = 32u;
    } else {
        return 0u;
    }
    pb->total_frames = rd32(hdr, 24u);
    if (pb->total_frames == 0u) pb->total_frames = 1u;
    pb->meta_exp = (int32_t)rd32(hdr, 32u);
    pb->meta_iso = (int32_t)rd32(hdr, 36u);
    pb->frame_bytes = rd32(hdr, 48u);
    if (pb->frame_bytes == 0u) {
        uint8_t fh[32];
        FN_FS_SEEK64(fd, (uint64_t)pb->hdr_sz, 0u);
        if (FN_FS_READ(fd, fh, 32u) == 32u) pb->frame_bytes = rd32(fh, 12u);
    }
    if (pb->frame_bytes == 9789632u)      { pb->raw_w = 4320u; pb->raw_h = 2416u; pb->raw_fmt = PB_FMT_RAW12; }
    else if (pb->frame_bytes == 7833600u) { pb->raw_w = 3840u; pb->raw_h = 2176u; pb->raw_fmt = PB_FMT_RAW12; }
    else if (pb->frame_bytes == 7776000u) { pb->raw_w = 3840u; pb->raw_h = 2160u; pb->raw_fmt = PB_FMT_RAW12; }
    else if (pb->frame_bytes == 2626560u) { pb->raw_w = 2160u; pb->raw_h = 1216u; pb->raw_fmt = PB_FMT_RAW8; }
    else if (pb->frame_bytes == 2073600u) { pb->raw_w = 1920u; pb->raw_h = 1080u; pb->raw_fmt = PB_FMT_RAW8; }
    else if (pb->frame_bytes == 2461696u) { pb->raw_w = 2160u; pb->raw_h = 1216u; pb->raw_fmt = PB_FMT_RAW12; }
    else return 0u;

    if (pb->cur_frame >= pb->total_frames) pb->cur_frame = 0u;
    return 1u;
}

static void pb_read_quad_from_rowbuf(const PbState *pb, uint32_t sx, uint32_t *ro, uint32_t *go, uint32_t *bo) {
    const uint8_t *rb = pb->row_buf;
    if (pb->raw_fmt == PB_FMT_RAW12) {
        uint32_t bx = sx >> 4;
        uint32_t lx = (sx & 15u) >> 1;
        const uint8_t *mb = rb + bx * 60u;
        uint32_t r  = pb_sub_px(mb + 30u, lx);
        uint32_t b  = pb_sub_px(mb + 45u, lx);
        uint32_t g1 = (lx < 4u) ? pb_sub_px(mb, lx)       : pb_sub_px(mb + 15u, lx - 4u);
        uint32_t g2 = (lx < 4u) ? pb_sub_px(mb, 4u + lx)  : pb_sub_px(mb + 15u, lx);
        uint32_t g  = (g1 + g2) >> 1;
        *ro = (r > 64u) ? (r - 64u) : 0u;
        *go = (g > 64u) ? (g - 64u) : 0u;
        *bo = (b > 64u) ? (b - 64u) : 0u;
    } else if (pb->raw_fmt == PB_FMT_RAW8) {
        const uint8_t *r0 = rb;
        const uint8_t *r1 = rb + pb->raw_w;
        uint32_t r = r0[sx], g = ((uint32_t)r0[sx + 1u] + (uint32_t)r1[sx]) >> 1, b = r1[sx + 1u];
        *ro = (r > 4u) ? ((r - 4u) << 4) : 0u;
        *go = (g > 4u) ? ((g - 4u) << 4) : 0u;
        *bo = (b > 4u) ? ((b - 4u) << 4) : 0u;
    } else { /* PB_FMT_DNG16 */
        const uint16_t *r0 = (const uint16_t *)rb;
        const uint16_t *r1 = r0 + pb->raw_w;
        uint32_t r = r0[sx], g = ((uint32_t)r0[sx + 1u] + (uint32_t)r1[sx]) >> 1, b = r1[sx + 1u];
        *ro = (r > 64u) ? (r - 64u) : 0u;
        *go = (g > 64u) ? (g - 64u) : 0u;
        *bo = (b > 64u) ? (b - 64u) : 0u;
    }
}

static uint32_t pb_read_src_stripe(PbState *pb, uint32_t fd, uint64_t payload_off, uint32_t sy) {
    uint64_t off;
    uint32_t bytes;
    if (pb->raw_fmt == PB_FMT_RAW12) {
        uint32_t stripe_b = (((pb->raw_w >> 4) * 60u) + 15u) & ~15u;
        off = payload_off + (uint64_t)(sy >> 2) * (uint64_t)stripe_b;
        bytes = stripe_b;
    } else if (pb->raw_fmt == PB_FMT_RAW8) {
        off = payload_off + (uint64_t)(sy & ~1u) * (uint64_t)pb->raw_w;
        bytes = pb->raw_w * 2u;
    } else { /* PB_FMT_DNG16 */
        off = payload_off + (uint64_t)(sy & ~1u) * (uint64_t)pb->raw_w * 2ULL;
        bytes = pb->raw_w * 4u;
    }
    if (bytes > sizeof(pb->row_buf)) return 0u;
    FN_FS_SEEK64(fd, off, 0u);
    return (FN_FS_READ(fd, pb->row_buf, bytes) == bytes) ? 1u : 0u;
}

__attribute__((noinline))
static uint32_t pb_decode_current(PbState *pb, uint32_t recompute_ae) {
    if (pb->count == 0u) { pb->img_valid = 0u; return 0u; }
    char fname[20];
    pb_make_item_path(&pb->items[pb->cur], fname);
    uint32_t fd = FN_FS_OPEN(fname, 0x10u);
    if (fd == 0u) { pb->img_valid = 0u; return 0u; }

    if (!pb_parse_current(pb, fd)) {
        FN_FS_CLOSE(fd);
        pb->img_valid = 0u;
        return 0u;
    }

    uint64_t payload_off;
    if (pb->raw_fmt == PB_FMT_DNG16) {
        payload_off = (uint64_t)pb->dng_strip_off;
    } else {
        uint64_t stride = (uint64_t)pb->frm_hdr_sz + (uint64_t)pb->frame_bytes;
        payload_off = (uint64_t)pb->hdr_sz + (uint64_t)pb->cur_frame * stride + (uint64_t)pb->frm_hdr_sz;
    }

    /* Fast sparse 12x32 auto-exposure + WB pass (locked on frame 0 per clip!) */
    if (recompute_ae || pb->ae_gain_q8 == 0u) {
        uint16_t hist[64];
        FN_MEMSET(hist, 0, sizeof(hist));
        uint32_t sum_r = 0u, sum_g = 0u, sum_b = 0u, cnt_wb = 0u, total_s = 0u;
        for (uint32_t i = 0; i < 12u; i++) {
            uint32_t sy = (((i * 2u + 1u) * pb->raw_h) / 24u) & ~3u;
            if (!pb_read_src_stripe(pb, fd, payload_off, sy)) continue;
            for (uint32_t j = 0; j < 32u; j++) {
                uint32_t sx = (((j * 2u + 1u) * pb->raw_w) / 64u) & ~1u;
                uint32_t r, g, b;
                pb_read_quad_from_rowbuf(pb, sx, &r, &g, &b);
                uint32_t bin = g >> 6;
                if (bin > 63u) bin = 63u;
                hist[bin]++;
                total_s++;
                if (g > 20u && r < 3800u && g < 3800u && b < 3800u) {
                    sum_r += r; sum_g += g; sum_b += b; cnt_wb++;
                }
            }
        }
        uint32_t p97 = 1600u;
        if (total_s > 0u) {
            uint32_t target = (total_s >> 5) + 1u; /* ~97th percentile */
            uint32_t acc = 0u;
            for (int32_t k = 63; k >= 0; k--) {
                acc += hist[k];
                if (acc >= target) { p97 = ((uint32_t)k + 1u) << 6; break; }
            }
        }
        if (p97 < 160u)  p97 = 160u;
        if (p97 > 3900u) p97 = 3900u;
        pb->ae_gain_q8 = (242u * 256u) / p97;
        uint32_t rw = 376u, bw = 427u; /* Panasonic MN34110 daylight default */
        if (cnt_wb >= 16u && sum_r > 0u && sum_b > 0u) {
            uint32_t r_est = (sum_g << 8) / sum_r;
            uint32_t b_est = (sum_g << 8) / sum_b;
            rw = (r_est + 376u) >> 1;
            bw = (b_est + 427u) >> 1;
            if (rw < 260u) rw = 260u;
            if (rw > 520u) rw = 520u;
            if (bw < 280u) bw = 280u;
            if (bw > 560u) bw = 560u;
        }
        pb->wb_r_q8 = (uint16_t)rw;
        pb->wb_b_q8 = (uint16_t)bw;
    }
    uint32_t gain_q8 = pb->ae_gain_q8;
    uint32_t rw_q8 = pb->wb_r_q8 ? (uint32_t)pb->wb_r_q8 : 376u;
    uint32_t bw_q8 = pb->wb_b_q8 ? (uint32_t)pb->wb_b_q8 : 427u;

    /* Decode 320 x 174 viewport directly into pb->fb_img */
    uint32_t last_sy = 0xFFFFFFFFu;
    for (uint32_t dy = 0; dy < PB_VIEW_H; dy++) {
        uint32_t sy = (dy * pb->raw_h) / PB_VIEW_H;
        uint32_t key_sy = (pb->raw_fmt == PB_FMT_RAW12) ? (sy & ~3u) : (sy & ~1u);
        if (key_sy != last_sy) {
            if (!pb_read_src_stripe(pb, fd, payload_off, key_sy)) {
                FN_MEMSET(pb->fb_img + dy * PB_VIEW_W, 0x08, PB_VIEW_W * 2u);
                continue;
            }
            last_sy = key_sy;
        }
        uint32_t apply_gamma = (pb->raw_fmt != PB_FMT_RAW8) ? 1u : 0u;
        uint16_t *dst = pb->fb_img + dy * PB_VIEW_W;
        for (uint32_t dx = 0; dx < PB_VIEW_W; dx++) {
            uint32_t sx = ((dx * pb->raw_w) / PB_VIEW_W) & ~1u;
            uint32_t r, g, b;
            pb_read_quad_from_rowbuf(pb, sx, &r, &g, &b);
            dst[dx] = pb_pack_rgb565(r, g, b, gain_q8, rw_q8, bw_q8, apply_gamma);
        }
    }

    FN_FS_CLOSE(fd);
    pb->need_decode = 0u;
    pb->img_valid = 1u;
    return 1u;
}

static void pb_blit_viewport(const PbState *pb) {
    uint32_t cap[16];
    FN_MEMSET(cap, 0, sizeof(cap));
    if (FN_GFX_CAPAB_GET(8u, cap) != 0u || cap[0] == 0u) return;

    uint16_t *fb = (uint16_t *)cap[0];
    uint32_t fw = cap[1], fh = cap[2];

    if (fw == 240u && fh >= 320u) {
        /* Native V50 Pro LCD: physical 240x320 rotated 270 deg -> hx = 239 - vy, hy = vx */
        for (uint32_t vy = 0; vy < PB_VIEW_H; vy++) {
            const uint16_t *src = pb->fb_img + vy * PB_VIEW_W;
            uint32_t hx = 239u - (PB_VIEW_Y + vy);
            uint16_t *col = fb + hx;
            for (uint32_t vx = 0; vx < PB_VIEW_W; vx++) {
                col[vx * 240u] = src[vx];
            }
        }
    } else if (fw >= 320u && fh >= 240u) {
        /* Landscape display (e.g. HDMI) */
        for (uint32_t vy = 0; vy < PB_VIEW_H; vy++) {
            FN_MEMCPY(fb + (PB_VIEW_Y + vy) * fw, pb->fb_img + vy * PB_VIEW_W, PB_VIEW_W * 2u);
        }
    }
    FN_DCACHE_CLEAN(cap[0], fw * fh * 2u);
}

static void pb_draw_header_and_scrubber(const PbState *pb) {
    /* Top Header Bar (y=0..28) */
    lumix_rect(0, 0, 320, 28, RGB_HEADER_BG, ALPHA_OPAQUE);
    lumix_line(0, 28, 319, 28, RGB_DIVIDER, ALPHA_OPAQUE);

    if (pb->count > 0u) {
        const PbItem *it = &pb->items[pb->cur];
        uint16_t stripe = it->is_dng ? RGB_PRO_CYAN : RGB_CINEMA_RED;
        lumix_rect(4, 3, 106, 22, RGB_CARD_BG, ALPHA_OPAQUE);
        lumix_rect(4, 3, 4, 22, stripe, ALPHA_OPAQUE);

        char name[12];
        if (it->is_dng) { name[0]='I'; name[1]='M'; name[2]='G'; }
        else            { name[0]='C'; name[1]='I'; name[2]='N'; }
        name[3] = '_';
        fmt_u(it->seq, 3u, &name[4]);
        name[7] = 0;
        lumix_text(13, 4, TCOL_WHITE, name);

        /* Top-center: Resolution + 3-Digit Frame Counter (up to 999/999) */
        char meta[16];
        if (it->is_dng) {
            meta[0]='4'; meta[1]='.'; meta[2]='3'; meta[3]='K'; meta[4]=' ';
            meta[5]='D'; meta[6]='N'; meta[7]='G'; meta[8]=0;
            lumix_text(118, 4, TCOL_CYAN, meta);
        } else {
            uint32_t cf = pb->cur_frame + 1u;
            uint32_t tf = pb->total_frames;
            if (cf > 999u) cf = 999u;
            if (tf > 999u) tf = 999u;
            if (pb->raw_w >= 3800u)      { meta[0]='4'; meta[1]='K'; meta[2]=' '; }
            else if (pb->raw_w == 1920u) { meta[0]='H'; meta[1]='D'; meta[2]=' '; }
            else                         { meta[0]='2'; meta[1]='K'; meta[2]=' '; }
            fmt_u(cf, 3u, &meta[3]); meta[6] = '/'; fmt_u(tf, 3u, &meta[7]); meta[10] = 0;
            lumix_text(116, 4, pb->playing ? TCOL_AMBER : TCOL_LGRAY, meta);
        }
    } else {
        lumix_rect(4, 3, 4, 22, RGB_LUMIX_GOLD, ALPHA_OPAQUE);
        lumix_text(14, 4, TCOL_WHITE, "PLAYBACK");
    }

    /* Top-right < EXIT pill */
    lumix_rect(240, 3, 76, 22, RGB_CARD_SEL, ALPHA_OPAQUE);
    lumix_frame(240, 3, 76, 22, RGB_CINEMA_RED, ALPHA_OPAQUE);
    lumix_text(248, 4, TCOL_WHITE, "< EXIT");

    /* 2px LUMIX Gold Video Scrubber Progress Bar at bottom edge of viewport */
    if (pb->count > 0u && !pb->items[pb->cur].is_dng && pb->total_frames > 1u) {
        lumix_rect(0, 201, 320, 3, RGB_HEADER_BG, ALPHA_OPAQUE);
        uint32_t pw = ((pb->cur_frame + 1u) * 320u) / pb->total_frames;
        if (pw < 4u) pw = 4u;
        if (pw > 320u) pw = 320u;
        lumix_rect(0, 201, (int32_t)pw, 3, RGB_LUMIX_GOLD, ALPHA_OPAQUE);
    }
}

static void draw_lumix_playback(void) {
    volatile CinemaState *st = CST;
    PbState *pb = (PbState *)st->ring_base;
    if (!pb) return;

    if (pb->need_decode && pb->count > 0u) {
        pb_decode_current(pb, 1u);
    }

    FN_OSD_CLEAR();
    ensure_lumix_font();

    /* 1. Full matte obsidian canvas */
    lumix_rect(0, 0, 320, 240, RGB_OBSIDIAN, ALPHA_OPAQUE);

    /* 2. Blit decoded RAW frame directly into OSD Page 8 framebuffer (y=29..202) */
    if (pb->count > 0u && pb->img_valid) {
        pb_blit_viewport(pb);
        /* Subtle translucent gallery counter badge when paused (top-left of image) */
        if (!pb->playing) {
            char idx_s[12];
            idx_s[0] = '#';
            fmt_u((uint32_t)pb->cur + 1u, 2u, &idx_s[1]);
            idx_s[3] = '/';
            fmt_u((uint32_t)pb->count, 2u, &idx_s[4]);
            idx_s[6] = 0;
            lumix_rect(6, 174, 72, 22, RGB_HEADER_BG, ALPHA_BAR);
            lumix_text(11, 176, TCOL_LGRAY, idx_s);
        }
    } else if (pb->count == 0u) {
        lumix_rect(36, 82, 248, 68, RGB_CARD_BG, ALPHA_OPAQUE);
        lumix_frame(36, 82, 248, 68, RGB_DIVIDER, ALPHA_OPAQUE);
        lumix_rect(36, 82, 4, 68, RGB_LUMIX_GOLD, ALPHA_OPAQUE);
        lumix_text(58, 94, TCOL_AMBER, "NO RAW FILES ON SD");
        lumix_text(54, 122, TCOL_LGRAY, "SHOOT RAW VID OR DNG");
    } else {
        lumix_rect(56, 94, 208, 44, RGB_CARD_BG, ALPHA_OPAQUE);
        lumix_frame(56, 94, 208, 44, RGB_CINEMA_RED, ALPHA_OPAQUE);
        lumix_text(82, 106, TCOL_RED, "DECODE ERROR");
    }

    /* 3. Top Header & Scrubber */
    pb_draw_header_and_scrubber(pb);

    /* 4. Bottom LUMIX Playback Control Dock (y=204..239) */
    lumix_rect(0, 204, 320, 36, RGB_OBSIDIAN, ALPHA_OPAQUE);
    lumix_line(0, 204, 319, 204, RGB_DIVIDER, ALPHA_OPAQUE);

    /* < PREV (x=4, w=74) */
    lumix_rect(4, 208, 74, 28, RGB_CARD_BG, ALPHA_OPAQUE);
    lumix_frame(4, 208, 74, 28, RGB_DIVIDER, ALPHA_OPAQUE);
    lumix_text(10, 212, TCOL_WHITE, "< PREV");

    /* PLAY / PAUSE / DNG (x=82, w=78) */
    uint8_t is_vid = (pb->count > 0u && !pb->items[pb->cur].is_dng && pb->total_frames > 1u);
    uint16_t pbg = (is_vid && pb->playing) ? RGB_LUMIX_GOLD : RGB_CARD_SEL;
    uint32_t pfg = (is_vid && pb->playing) ? TCOL_BLACK : (is_vid ? TCOL_AMBER : TCOL_CYAN);
    lumix_rect(82, 208, 78, 28, pbg, ALPHA_OPAQUE);
    lumix_frame(82, 208, 78, 28, is_vid ? RGB_LUMIX_GOLD : RGB_DIVIDER, ALPHA_OPAQUE);
    lumix_text(92, 212, pfg, is_vid ? (pb->playing ? "PAUSE" : "PLAY") : "PHOTO");

    /* NEXT > (x=164, w=74) */
    lumix_rect(164, 208, 74, 28, RGB_CARD_BG, ALPHA_OPAQUE);
    lumix_frame(164, 208, 74, 28, RGB_DIVIDER, ALPHA_OPAQUE);
    lumix_text(170, 212, TCOL_WHITE, "NEXT >");

    /* DEL / DEL? (x=242, w=74) */
    uint16_t dbg = pb->del_confirm ? RGB_CINEMA_RED : RGB_CARD_BG;
    uint16_t dfr = pb->del_confirm ? RGB_PURE_WHITE : RGB_CINEMA_RED;
    lumix_rect(242, 208, 74, 28, dbg, ALPHA_OPAQUE);
    lumix_frame(242, 208, 74, 28, dfr, ALPHA_OPAQUE);
    lumix_text(pb->del_confirm ? 252 : 258, 212, pb->del_confirm ? TCOL_WHITE : TCOL_RED,
               pb->del_confirm ? "DEL?" : "DEL");

    /* 5. Register Playback Touch Zones */
    FN_TP_DEL(-1, 0u);
    FN_TP_ADD(236u,   0u,  84u,  34u, TP_PB_EXIT, 1u, 1u, 0u, 0u, 0u);
    FN_TP_ADD(  0u, 200u,  80u,  40u, TP_PB_PREV, 2u, 1u, 0u, 0u, 0u);
    FN_TP_ADD( 80u, 200u,  82u,  40u, TP_PB_PLAY, 3u, 1u, 0u, 0u, 0u);
    FN_TP_ADD(162u, 200u,  78u,  40u, TP_PB_NEXT, 4u, 1u, 0u, 0u, 0u);
    FN_TP_ADD(240u, 200u,  80u,  40u, TP_PB_DEL,  5u, 1u, 0u, 0u, 0u);
    FN_TP_ADD( 12u,  34u, 296u, 166u, TP_PB_PLAY, 6u, 1u, 0u, 0u, 0u);
}

static void pb_draw_playing_frame(PbState *pb) {
    volatile CinemaState *st = CST;
    if (st->hud_busy || st->ui_menu != 2u || *PTR_MENU_STATE != 0u) return;
    st->hud_busy = 1;
    FN_OSD_REFRESH(0u);
    ensure_lumix_font();
    pb_blit_viewport(pb);
    pb_draw_header_and_scrubber(pb);
    FN_OSD_REFRESH(1u);
    st->hud_busy = 0;
}

static void pb_enter(void) {
    volatile CinemaState *st = CST;
    if (st->active != ACT_IDLE || st->ring_base != 0u) return;
    PbState *pb = (PbState *)FN_OS_MEM_ALLOC(sizeof(PbState));
    if (!pb) return;
    FN_MEMSET(pb, 0, sizeof(PbState));
    pb_scan_media(pb);
    if (pb->count > 0u) pb->cur = (uint16_t)(pb->count - 1u); /* Open newest file first */
    pb->need_decode = 1u;
    st->ring_base = (uint32_t)pb;
    st->ui_menu = 2u;
    if (!st->wr_started) {
        st->wr_started = 1;
        FN_OS_THREAD_CREATE("thrCinWr", 0x10u, cinema_writer_thread, 1u, 0x2000u);
    }
    trigger_hud_redraw();
}

static void pb_exit(void) {
    volatile CinemaState *st = CST;
    PbState *pb = (PbState *)st->ring_base;
    if (pb) {
        pb->playing = 0u;
        __sync_synchronize();
        for (uint32_t w = 0; w < 80u && (pb->busy || st->hud_busy); w++) {
            FN_OS_SLEEP_MS(5u);
        }
        st->ui_menu = 0u;
        st->ring_base = 0u;
        FN_OS_MEM_FREE(pb);
    } else {
        st->ui_menu = 0u;
    }
    trigger_hud_redraw();
}

static void pb_step_item(PbState *pb, int32_t delta) {
    pb->playing = 0u;
    pb->del_confirm = 0u;
    __sync_synchronize();
    for (uint32_t w = 0; w < 60u && pb->busy; w++) FN_OS_SLEEP_MS(5u);
    if (pb->count == 0u) return;
    int32_t nxt = (int32_t)pb->cur + delta;
    if (nxt < 0) nxt = (int32_t)pb->count - 1;
    else if (nxt >= (int32_t)pb->count) nxt = 0;
    pb->cur = (uint16_t)nxt;
    pb->cur_frame = 0u;
    pb->ae_gain_q8 = 0u;
    pb->need_decode = 1u;
    trigger_hud_redraw();
}

static void pb_delete_current(PbState *pb) {
    if (pb->count == 0u) return;
    pb->playing = 0u;
    for (uint32_t w = 0; w < 60u && pb->busy; w++) FN_OS_SLEEP_MS(5u);
    char fname[20];
    pb_make_item_path(&pb->items[pb->cur], fname);
    FN_FS_DELETE(fname);
    pb->del_confirm = 0u;
    pb_scan_media(pb);
    pb->cur_frame = 0u;
    pb->ae_gain_q8 = 0u;
    pb->need_decode = 1u;
    trigger_hud_redraw();
}

static void draw_cinema_ui(void) {
    volatile CinemaState *st = CST;
    if (st->hud_busy || *PTR_MENU_STATE != 0u) return;
    st->hud_busy = 1;
    if (st->ui_menu == 2u)      draw_lumix_playback();
    else if (st->ui_menu == 1u) draw_lumix_settings();
    else                        draw_lumix_viewfinder();
    st->hud_busy = 0;
}

/* Hook C (0x400358CC): tail-called at end of appVideoOsdShow before OSD refresh */
void cinema_on_osd_draw(uint32_t refresh_flag) {
    (void)refresh_flag;
    volatile CinemaState *st = CST;
    if (st->active == ACT_IDLE && st->scr_sleep != 0u) {
        st->scr_sleep = 0u;
        lcd_set_power(1u);
    }
    draw_cinema_ui();
    /* Always flush LCD (appVideoPreview passes 0 after H.265+ stop & res switch!) */
    FN_OSD_REFRESH(1u);
}

/* Hook D (0x400358E0): full-screen H.265+ recording HUD + 5s auto screen-off */
void cinema_on_h265_rec_osd(void) {
    volatile CinemaState *st = CST;
    if (st->hud_busy) return;
    uint32_t sec = *PTR_H265_REC_SEC;

    /* 5 seconds after recording starts -> turn off LCD backlight until interaction */
    if (st->scr_sleep == 0u && sec >= 5u) {
        st->scr_sleep = 1u;
        lcd_set_power(0u);
        return;
    }
    if (st->scr_sleep == 1u) {
        if (!lcd_is_on()) return; /* Still asleep; stay dark to preserve battery */
        st->scr_sleep = 2u;       /* User interacted -> stay awake for rest of clip */
    }

    st->hud_busy = 1;
    FN_OSD_CLEAR();
    ensure_lumix_font();
    draw_framing_guides(st->guide_mode);
    draw_fullscreen_rec_pill(sec, 0u);
    if (sec == 0u) {
        /* Full-screen touch target so tapping anywhere wakes screen from 5s auto-off */
        FN_TP_DEL(-1, 0u);
        FN_TP_ADD(0u, 0u, 320u, 240u, TP_VF_CENTER, 1u, 1u, 0u, 0u, 0u);
    }
    st->hud_busy = 0;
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
            uint8_t next_res = (uint8_t)(get_video_res() ^ 1u);
            set_video_res(next_res);
        } else if (row == 2u) {
            st->ring_pref = (uint8_t)((st->ring_pref + 1u) & 1u);
        } else {
            st->sd_std_mode = st->sd_std_mode ? 0u : 1u;
            st->sd_mbps = 0u;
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
            st->mon_flags ^= MON_HUD_CLEAN;
        } else if (row == 2u) {
            st->mon_flags ^= MON_GYRO_OFF;
        } else {
            st->mon_flags ^= MON_BEEP_OFF;
            uint32_t on = (st->mon_flags & MON_BEEP_OFF) ? 0u : 1u;
            PTR_UI_SETTING[0x1D] = (uint8_t)on;
            FN_BEEP_VOL_SET(on);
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
            run_sd_speed_test();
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
    st->scr_sleep = 0u;
    lcd_set_power(1u);
    st->status_until_ms = FN_OS_TIME_GET() + 2500u;
    st->file_seq = (uint16_t)((st->file_seq + 1u) % 1000u);
    trigger_hud_redraw(); /* Restore full LUMIX Viewfinder HUD after full-screen recording */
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
                if (st->active == ACT_RAW_VID) {
                    if (st->scr_sleep == 0u && (now - st->start_ms) >= 5000u) {
                        st->scr_sleep = 1u;
                        lcd_set_power(0u);
                    } else if (st->scr_sleep == 1u && lcd_is_on()) {
                        st->scr_sleep = 2u; /* User woke screen -> keep awake */
                    }
                }
                if (st->scr_sleep != 1u && (now - last_hud) >= 500u) {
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
        } else if (st->active == ACT_PHO_SAVE && st->ring_base != 0u) {
            /* Offloaded on 8 KB stack -> zero thrSaveRaw 2 KB stack overflow! */
            uint32_t fd = open_next_file("IMG", "DNG");
            if (fd != 0u) {
                write_native_dng_photo(fd, (const uint8_t *)st->ring_base, st->last_frame_bytes);
                FN_FS_CLOSE(fd);
                st->status_until_ms = FN_OS_TIME_GET() + 2500u;
                st->file_seq = (uint16_t)((st->file_seq + 1u) % 1000u);
            }
            FN_OS_MEM_FREE((void *)st->ring_base);
            st->ring_base = 0u;
            st->ring_slots = 0u;
            st->active = ACT_IDLE;
            st->stop_req = 0;
            draw_vf_status_only();
        } else if (st->active == ACT_IDLE && st->ui_menu == 2u && st->ring_base != 0u) {
            PbState *pb = (PbState *)st->ring_base;
            if (pb->playing && pb->count > 0u && !pb->items[pb->cur].is_dng && pb->total_frames > 1u) {
                pb->busy = 1u;
                __sync_synchronize();
                pb->cur_frame = (pb->cur_frame + 1u) % pb->total_frames;
                if (pb_decode_current(pb, 0u) && pb->playing && st->ui_menu == 2u) {
                    pb_draw_playing_frame(pb);
                }
                __sync_synchronize();
                pb->busy = 0u;
            }
        }
        FN_OS_SLEEP_MS(10u);
    }
}

__attribute__((noinline))
static void begin_stop_flush(void) {
    volatile CinemaState *st = CST;
    request_pvraw_stop();
    st->scr_sleep = 2u;
    lcd_set_power(1u); /* Wake LCD immediately when user stops recording */
    if (st->ring_base != 0u) {
        st->flush_wait = 0;
        st->active = ACT_FLUSHING;
        draw_vf_status_only();
    } else {
        finalize_rvd_file();
    }
}

/* ---- Hook B (0x40401D70): Sensor RAW Frame Callback (thrSaveRaw has 2 KB stack!) ---- */
__attribute__((noinline))
static void write_sync_frame_fallback(const void *buf, uint32_t len, uint32_t t_ms,
                                      int32_t live_exp, int32_t live_agc,
                                      int16_t gx, int16_t gy, int16_t gz, uint16_t flags) {
    volatile CinemaState *st = CST;
    RvdFrameHeader512 *fh = (RvdFrameHeader512 *)FN_OS_MEM_ALLOC(sizeof(RvdFrameHeader512));
    if (!fh) return;
    FN_MEMSET(fh, 0, sizeof(RvdFrameHeader512));
    fh->magic[0] = 'F'; fh->magic[1] = 'R'; fh->magic[2] = 'M'; fh->magic[3] = '3';
    fh->frame_idx = st->cap_frames; fh->timestamp_ms = t_ms; fh->frame_bytes = len;
    fh->live_exp = live_exp; fh->live_agc = live_agc;
    fh->gx = gx; fh->gy = gy; fh->gz = gz; fh->flags = flags;
    if (st->fd != 0u) {
        FN_FS_WRITE(st->fd, fh, sizeof(RvdFrameHeader512));
        FN_FS_WRITE(st->fd, buf, len);
    }
    FN_OS_MEM_FREE(fh);
    st->last_frame_bytes = len;
    st->cap_frames++;
    st->wr_frames++;
    if ((st->wr_frames & 3u) == 0u) draw_vf_status_only();
    if (st->stop_req) begin_stop_flush();
}

uint32_t cinema_on_raw_frame(const char *path, const void *buf, uint32_t len) {
    volatile CinemaState *st = CST;
    if (st->active == ACT_IDLE) return FN_FS_SIMPLE_WRITE(path, buf, len);
    if (st->active == ACT_FLUSHING || st->active == ACT_PHO_SAVE) { request_pvraw_stop(); return 0u; }

    st->in_frame = 1;
    __sync_synchronize();

    if (st->active == ACT_RAW_PHO) {
        /* Copy RAW snapshot into DDR3 and let thrCinWr (8 KB stack) encode+write DNG! */
        if (st->ring_base != 0u && len <= st->ring_slot_sz) {
            FN_MEMCPY((void *)st->ring_base, buf, len);
            st->last_frame_bytes = len;
            __sync_synchronize();
            st->active = ACT_PHO_SAVE;
        } else {
            if (st->ring_base != 0u) { FN_OS_MEM_FREE((void *)st->ring_base); st->ring_base = 0u; }
            st->active = ACT_IDLE;
        }
        st->stop_req = 0;
        request_pvraw_stop();
        __sync_synchronize();
        st->in_frame = 0;
        return 0u;
    }

    uint32_t t_ms = FN_OS_TIME_GET();
    int32_t live_exp = FN_SEN_EXP_GET(0);
    int32_t live_agc = (int32_t)FN_SEN_AGC_GET(0);
    int16_t gtmp = 0, gx = 0, gy = 0, gz = 0;
    if (st->gyro_ready && !(st->mon_flags & MON_GYRO_OFF)) FN_GYRO_READ(&gtmp, &gx, &gy, &gz);
    uint16_t flags = (uint16_t)((st->sh_idx > 0 ? 1u : 0u) | (st->iso_idx > 0 ? 2u : 0u));

    if (st->active == ACT_RAW_VID) {
        if (st->stop_req) {
            begin_stop_flush();
        } else {
            /* SoC real-time active-area EIS border crop (0% quality loss, -21% bandwidth!) */
            uint32_t out_len = len;
            uint32_t crop_kind = 0u; /* 0=raw copy, 1=2160x1216->1920x1080, 2=4320x2416->3840x2176 */
            if (len == 2626560u)      { out_len = 2073600u; crop_kind = 1u; }
            else if (len == 9789632u) { out_len = 7833600u; crop_kind = 2u; }

            if (st->ring_base != 0u && (out_len + sizeof(RvdFrameHeader512)) <= st->ring_slot_sz) {
                if ((st->ring_head - st->ring_tail) < st->ring_slots) {
                    uint8_t *slot = (uint8_t *)(st->ring_base + (st->ring_head % st->ring_slots) * st->ring_slot_sz);
                    RvdFrameHeader512 *fh = (RvdFrameHeader512 *)slot;
                    FN_MEMSET(fh, 0, sizeof(RvdFrameHeader512));
                    fh->magic[0] = 'F'; fh->magic[1] = 'R'; fh->magic[2] = 'M'; fh->magic[3] = '3';
                    fh->frame_idx = st->cap_frames; fh->timestamp_ms = t_ms; fh->frame_bytes = out_len;
                    fh->live_exp = live_exp; fh->live_agc = live_agc;
                    fh->gx = gx; fh->gy = gy; fh->gz = gz; fh->flags = flags;
                    uint8_t *dst = slot + sizeof(RvdFrameHeader512);
                    const uint8_t *src = (const uint8_t *)buf;
                    if (crop_kind == 1u) {
                        /* Center-crop 2160x1216 -> 1920x1080 (y_off=68, x_off=120, even RGGB!) */
                        for (uint32_t r = 0; r < 1080u; r++) {
                            FN_MEMCPY(dst + r * 1920u, src + (r + 68u) * 2160u + 120u, 1920u);
                        }
                    } else if (crop_kind == 2u) {
                        /* Macroblock-aligned crop 4320x2416 -> 3840x2176 RAW-ABC (y_st=30, x_blk=15) */
                        for (uint32_t s = 0; s < 544u; s++) {
                            FN_MEMCPY(dst + s * 14400u, src + (s + 30u) * 16208u + 900u, 14400u);
                        }
                    } else {
                        FN_MEMCPY(dst, src, len);
                    }
                    __sync_synchronize();
                    st->cap_frames++;
                    st->ring_head++;
                } else {
                    st->drop_frames++;
                }
                if (st->stop_req) begin_stop_flush();
            } else {
                write_sync_frame_fallback(buf, len, t_ms, live_exp, live_agc, gx, gy, gz, flags);
            }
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
        st->scr_sleep = 0u;
        lcd_set_power(1u);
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
    if (!(st->mon_flags & MON_GYRO_OFF)) ensure_gyro();
    apply_exposure();
    *PTR_PVRAW_DISK = 'D';
    *PTR_PVRAW_DONE = 0u;

    if (!st->wr_started) {
        st->wr_started = 1;
        FN_OS_THREAD_CREATE("thrCinWr", 0x10u, cinema_writer_thread, 1u, 0x2000u);
    }

    if (st->mode == MODE_RAW_PHO) {
        void *pbuf = FN_OS_MEM_ALLOC(10000384u);
        if (!pbuf) return 1u;
        st->ring_base    = (uint32_t)pbuf;
        st->ring_slot_sz = 10000384u;
        st->ring_slots   = 1u;
        st->active       = ACT_RAW_PHO;
        st->stop_req     = 0;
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

    /* Dynamic sector-aligned ring slots for SoC-cropped active frames:
     *   1080P30 (1920x1080 = 2,073,600 B): 58 slots (120 MB) -> 59.3 MB/s @ 30fps (45+s/continuous!)
     *   4K 12b  (3840x2176 = 7,833,600 B): 15 slots (117 MB) -> 15-frame 30fps burst, ~8fps cont! */
    uint8_t is_1080 = get_video_res();
    uint32_t slot_sz = is_1080 ? 2074112u : 7834112u;
    uint32_t max_slots = is_1080 ? ((st->ring_pref & 1u) ? 28u : 58u)
                                 : ((st->ring_pref & 1u) ? 8u  : 15u);
    uint32_t slots = 0u;
    void *ring = 0;
    for (uint32_t s = max_slots; s >= 2u; s = (s > 4u) ? (s - 2u) : (s - 1u)) {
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
    st->scr_sleep    = 0u;
    lcd_set_power(1u);
    st->active       = ACT_RAW_VID;

    trigger_hud_redraw();
    start_pvraw("9999");
    return 1u;
}

/* ---- Hook K (0x4003251C): Unified Hybrid Touch + 2-Button Controller ---- */
uint32_t cinema_on_key(uint32_t msg) {
    volatile CinemaState *st = CST;

    /* Any touch or button wakes the LCD immediately if recording screen-off is active */
    if (st->scr_sleep == 1u) {
        st->scr_sleep = 2u;
        lcd_set_power(1u);
        draw_vf_status_only();
        return 1u;
    }

    /* ======== A0. INSIDE NATIVE PANASONIC LUMIX PLAYBACK MODE ======== */
    if (st->ui_menu == 2u) {
        PbState *pb = (PbState *)st->ring_base;
        if (!pb || msg == TP_PB_EXIT) {
            pb_exit();
            return 1u;
        }
        if (msg == TP_PB_PREV) {
            pb_step_item(pb, -1);
            return 1u;
        }
        if (msg == TP_PB_NEXT || msg == KEY_MODE) {
            pb_step_item(pb, 1);
            return 1u;
        }
        if (msg == TP_PB_PLAY || msg == KEY_SHUTTER) {
            pb->del_confirm = 0u;
            if (pb->count > 0u && !pb->items[pb->cur].is_dng && pb->total_frames > 1u) {
                pb->playing = pb->playing ? 0u : 1u;
                trigger_hud_redraw();
            } else if (msg == KEY_SHUTTER) {
                pb_exit();
            }
            return 1u;
        }
        if (msg == TP_PB_DEL) {
            if (pb->count == 0u) return 1u;
            if (!pb->del_confirm) {
                pb->playing = 0u;
                pb->del_confirm = 1u;
                trigger_hud_redraw();
            } else {
                pb_delete_current(pb);
            }
            return 1u;
        }
        return 1u; /* Swallow stray touches while in LUMIX Playback */
    }

    /* ======== A. INSIDE FULL-SCREEN PANASONIC LUMIX SETTINGS UI ======== */
    if (st->ui_menu == 1u) {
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
    if (msg == TP_VF_PB) {
        if (st->active != ACT_IDLE) return 1u;
        st->edit_focus = EDIT_NONE;
        pb_enter();
        return 1u;
    }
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
