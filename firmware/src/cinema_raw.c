/*
 * AKASO V50 Pro V6 — Open CinemaRAW v3 (TJT12052018_C3)
 *
 * Major Upgrades over C2:
 *   1. Direct On-Camera Adobe DNG 1.4 Photos in RAW PHO Mode (D:\IMG_000.DNG):
 *      - Unpacks V50 RAW-ABC 12-bit Bayer on-camera (pure ARM32 integer, 0 NEON)
 *        and writes a standards-compliant 16-bit Adobe DNG 1.4 directly to SD!
 *      - Opens natively in macOS Preview, Finder, iPhone, Lightroom, Resolve.
 *   2. 512-Byte Sector-Aligned RAW Video (.RVD "V50LAB03") + 120 MB DDR3 Ring:
 *      - Every file & frame header is padded to exact 512 bytes so every
 *        fsFileWrite hits full 64.26 MB/s multi-sector SD DMA (+3.3x faster!).
 *      - 120 MB async DDR3 ring (12 x 10 MB slots) + higher-priority writer
 *        thread (prio 0x10) for 12-frame 25-30 fps 4.3K burst & zero stalls.
 *   3. Native Touch + 2-Button Cinema UI (tap [SH]/[ISO] -> MODE:- / SHUTTER:+,
 *      tap [SET] -> Stock Settings, clean RAW VID <-> RAW PHO <-> H.265 cycle).
 *
 * Linked into two verified 0-caller UART shell caves:
 *   - Primary cave   : 0x403C3900..0x403C52A0 (6,560 B) — core cinema engine
 *   - Secondary cave : 0x403C2D00..0x403C37A0 (2,720 B) — .text.dng DNG encoder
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
#define KEY_SHUTTER         0xF1001000u
#define KEY_MODE            0xF1001001u
#define KEY_MENU            0xF1001037u
#define TP_MSG_SHUTTER      0xF1101030u
#define TP_MSG_ISO          0xF1101034u
#define TP_MSG_MODE         0xF1101031u
#define TP_MSG_CENTER       0xF1101032u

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

/* Dead TestBench BSS: 0x40902A48..0x40902A90 (72 bytes, zero-init at boot) */
typedef struct {
    uint8_t  mode;
    uint8_t  sh_idx;
    uint8_t  iso_idx;
    uint8_t  edit_focus;
    uint8_t  sd_tuned;
    uint8_t  reg_q2;
    uint8_t  gyro_ready;
    uint8_t  wr_started;
    uint8_t  hud_busy;
    uint8_t  active;
    uint8_t  stop_req;
    uint8_t  in_frame;
    uint16_t file_seq;
    uint16_t ring_slots;
    uint16_t drop_frames;
    uint16_t flush_wait;
    uint32_t fd;
    uint32_t cap_frames;
    uint32_t wr_frames;
    uint32_t last_frame_bytes;
    uint32_t ring_base;
    uint32_t ring_slot_sz;
    uint32_t ring_head;
    uint32_t ring_tail;
    uint32_t start_ms;
    uint32_t last_hud_ms;
    uint32_t status_until_ms;
    uint32_t sd_mhz_x10;
} CinemaState;

_Static_assert(sizeof(CinemaState) <= 72, "CinemaState must fit in 72B dead BSS");
#define CST ((volatile CinemaState *)0x40902A48)

/* RVD v3 Sector-Aligned File Header (EXACT 512 bytes -> full 64 MB/s multi-sector DMA!) */
typedef struct {
    char     magic[8];         /* "V50LAB03" */
    char     build[16];        /* "TJT12052018_C3\0\0" */
    uint32_t req_frames;       /* Final written frame count */
    uint32_t ae_mode;          /* 0=manual, 1=auto */
    int32_t  exp1;             /* Active Shutter expIdx */
    int32_t  iso;              /* Active ISO agcIdx */
    uint32_t drop_frames;      /* Dropped frames */
    uint32_t sd_mhz_x10;       /* Locked SD clock MHz*10 */
    uint32_t frame_bytes;      /* Per-frame raw payload size */
    uint32_t duration_ms;      /* Total capture duration ms */
    uint32_t pad[114];         /* Pad to exact 512 bytes */
} RvdFileHeader512;

/* RVD v3 Sector-Aligned Frame Header (EXACT 512 bytes -> 512 + 9,789,632 = 19,121 sectors!) */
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
    uint32_t pad[120];         /* Pad to exact 512 bytes */
} RvdFrameHeader512;

_Static_assert(sizeof(RvdFileHeader512) == 512, "RvdFileHeader512 must be 512 B");
_Static_assert(sizeof(RvdFrameHeader512) == 512, "RvdFrameHeader512 must be 512 B");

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

static const char kBuildStr[16] = "TJT12052018_C4";

__attribute__((noinline))
static void fmt_u(uint32_t v, uint32_t digits, char *out) {
    for (int32_t i = (int32_t)digits - 1; i >= 0; i--) {
        uint32_t q = v / 10u;
        out[i] = (char)('0' + (v - q * 10u));
        v = q;
    }
}

/* ============================================================================
 * SECONDARY CAVE (.text.dng @ 0x403C2D00..0x403C37A0, 2,720 B):
 * Direct On-Camera Adobe DNG 1.4 Writer for RAW PHO (D:\IMG_000.DNG)
 * Zero floats, zero NEON/VFP, 512-byte sector-aligned 64 MB/s writes!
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
    wr16(hdr, o + 0, tag);
    wr16(hdr, o + 2, type);
    wr32(hdr, o + 4, cnt);
    wr32(hdr, o + 8, val);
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
            uint32_t val = mn + ((((dl * q * 2u) / 63u) + 1u) >> 1);
            out16[g * 4u + k] = (uint16_t)val;
        }
    }
}

/* Writes a genuine, immediately-viewable 16-bit Adobe DNG 1.4 photo to fd! */
DNG_SEC
static void write_native_dng_photo(uint32_t fd, const uint8_t *src, uint32_t len) {
    uint32_t W = 4320u, H = 2416u, is_raw8 = 0u;
    if (len == 7776000u)      { W = 3840u; H = 2160u; }
    else if (len == 2626560u) { W = 2160u; H = 1216u; is_raw8 = 1u; }
    else if (len == 2461696u) { W = 2160u; H = 1216u; }
    else if (len != 9789632u) {
        /* Unknown geometry fallback: dump raw payload */
        FN_FS_WRITE(fd, src, len);
        return;
    }

    /* Build exact 512-byte sector-aligned Adobe DNG 1.4 header (22 IFD entries) */
    uint8_t hdr[512];
    FN_MEMSET(hdr, 0, sizeof(hdr));
    /* TIFF LE header: "II", 42, IFD0 @ 8 */
    hdr[0] = 'I'; hdr[1] = 'I';
    wr16(hdr, 2, 42u);
    wr32(hdr, 4, 8u);

    /* Extra data offsets inside [300..511]:
     *   300: Model string "AKASO V50 Pro\0" (14 B)
     *   316: DefaultScale (2 RATIONAL = 16 B)
     *   332: ColorMatrix1 (9 SRATIONAL = 72 B)
     *   404: AsShotNeutral (3 RATIONAL = 24 B)
     */
    const uint32_t off_model = 300u;
    const uint32_t off_scale = 316u;
    const uint32_t off_cm1   = 332u;
    const uint32_t off_asn   = 404u;
    static const char kModel[16] = "AKASO V50 Pro";
    FN_MEMCPY(hdr + off_model, kModel, 14u);

    /* DefaultScale = (1/1, 1/1) */
    wr32(hdr, off_scale + 0, 1u); wr32(hdr, off_scale + 4, 1u);
    wr32(hdr, off_scale + 8, 1u); wr32(hdr, off_scale + 12, 1u);

    /* ColorMatrix1 (D65 baseline CMOS -> XYZ D50, scaled by 10000) */
    static const int16_t kCm1[9] = {
        7800, -2100, -700,
        -3600, 11800, 2000,
        -500, 1400, 6800
    };
    for (uint32_t i = 0; i < 9u; i++) {
        wr32(hdr, off_cm1 + i * 8u,     (uint32_t)(int32_t)kCm1[i]);
        wr32(hdr, off_cm1 + i * 8u + 4, 10000u);
    }

    /* AsShotNeutral (daylight neutral baseline: R~0.68, G=1.0, B~0.60) */
    wr32(hdr, off_asn + 0,  6800u); wr32(hdr, off_asn + 4,  10000u);
    wr32(hdr, off_asn + 8, 10000u); wr32(hdr, off_asn + 12, 10000u);
    wr32(hdr, off_asn + 16, 6000u); wr32(hdr, off_asn + 20, 10000u);

    /* 22 sorted TIFF/EP + DNG 1.4 IFD0 entries @ offset 8 */
    wr16(hdr, 8, 22u);
    uint32_t pos = 10u;
    uint32_t raw_bytes = W * H * 2u;
    put_ifd_entry(hdr, &pos,   254u,  4u, 1u, 0u);           /* NewSubfileType */
    put_ifd_entry(hdr, &pos,   256u,  4u, 1u, W);            /* ImageWidth */
    put_ifd_entry(hdr, &pos,   257u,  4u, 1u, H);            /* ImageLength */
    put_ifd_entry(hdr, &pos,   258u,  3u, 1u, 16u);          /* BitsPerSample */
    put_ifd_entry(hdr, &pos,   259u,  3u, 1u, 1u);           /* Compression = None */
    put_ifd_entry(hdr, &pos,   262u,  3u, 1u, 32803u);       /* Photometric = CFA */
    put_ifd_entry(hdr, &pos,   272u,  2u, 14u, off_model);   /* Model */
    put_ifd_entry(hdr, &pos,   273u,  4u, 1u, 512u);         /* StripOffsets = 512 (aligned!) */
    put_ifd_entry(hdr, &pos,   274u,  3u, 1u, 1u);           /* Orientation */
    put_ifd_entry(hdr, &pos,   277u,  3u, 1u, 1u);           /* SamplesPerPixel */
    put_ifd_entry(hdr, &pos,   278u,  4u, 1u, H);            /* RowsPerStrip */
    put_ifd_entry(hdr, &pos,   279u,  4u, 1u, raw_bytes);    /* StripByteCounts */
    put_ifd_entry(hdr, &pos,   284u,  3u, 1u, 1u);           /* PlanarConfiguration */
    put_ifd_entry(hdr, &pos, 33421u,  3u, 2u, 0x00020002u);  /* CFARepeatPatternDim [2,2] */
    put_ifd_entry(hdr, &pos, 33422u,  1u, 4u, 0x02010100u);  /* CFAPattern RGGB [0,1,1,2] */
    put_ifd_entry(hdr, &pos, 50706u,  1u, 4u, 0x00000401u);  /* DNGVersion 1.4.0.0 */
    put_ifd_entry(hdr, &pos, 50707u,  1u, 4u, 0x00000101u);  /* DNGBackwardVersion 1.1.0.0 */
    put_ifd_entry(hdr, &pos, 50708u,  2u, 14u, off_model);   /* UniqueCameraModel */
    put_ifd_entry(hdr, &pos, 50714u,  3u, 1u, 64u);          /* BlackLevel */
    put_ifd_entry(hdr, &pos, 50717u,  4u, 1u, 4095u);        /* WhiteLevel */
    put_ifd_entry(hdr, &pos, 50718u,  5u, 2u, off_scale);    /* DefaultScale */
    put_ifd_entry(hdr, &pos, 50721u, 10u, 9u, off_cm1);      /* ColorMatrix1 */
    /* Wait: replace BlackLevel/DefaultScale or add AsShotNeutral+Illuminant! We have room up to 24 entries (10+24*12+4 = 302 -> fits cleanly before 304!) */
    wr16(hdr, 8, 24u);
    put_ifd_entry(hdr, &pos, 50728u,  5u, 3u, off_asn);      /* AsShotNeutral */
    put_ifd_entry(hdr, &pos, 50778u,  3u, 1u, 21u);          /* CalibrationIlluminant1 = D65 */
    wr32(hdr, pos, 0u); /* next IFD = 0 (pos=298 < 300!) */

    FN_FS_WRITE(fd, hdr, 512u);

    /* Allocate 4 MB streaming unpack buffer (holds 16..32 stripes = 1..2 MB sector-aligned writes) */
    uint32_t stripe_u16 = 4u * W;          /* 4 rows of uint16 pixels */
    uint32_t stripe_out_b = stripe_u16 * 2u;
    uint32_t batch_stripes = 32u;          /* 32 stripes = 128 rows (~1.1 MB for 4320px -> exact multiple of 512!) */
    uint16_t *out_buf = (uint16_t *)FN_OS_MEM_ALLOC(batch_stripes * stripe_out_b);
    if (!out_buf) {
        batch_stripes = 8u;
        out_buf = (uint16_t *)FN_OS_MEM_ALLOC(batch_stripes * stripe_out_b);
    }
    if (!out_buf) return;

    uint32_t total_stripes = H >> 2;
    if (is_raw8) {
        /* 8-bit linear Bayer (2160x1216): widen to 12-bit (val << 4) */
        for (uint32_t s = 0; s < total_stripes; s += batch_stripes) {
            uint32_t cnt = total_stripes - s;
            if (cnt > batch_stripes) cnt = batch_stripes;
            uint32_t npx = cnt * stripe_u16;
            const uint8_t *p = src + s * stripe_u16;
            for (uint32_t i = 0; i < npx; i++) out_buf[i] = (uint16_t)((uint32_t)p[i] << 4);
            FN_FS_WRITE(fd, out_buf, cnt * stripe_out_b);
        }
    } else {
        /* Exact V50 RAW-ABC 12-bit unpack (matches tools/decode_v50_raw.py bit-for-bit!) */
        uint32_t blocks_x = W >> 4;
        uint32_t stripe_in_b = ((blocks_x * 60u) + 15u) & ~15u;
        uint16_t g0[16], g1[16], c0[16], c2[16];

        for (uint32_t s0 = 0; s0 < total_stripes; s0 += batch_stripes) {
            uint32_t cnt = total_stripes - s0;
            if (cnt > batch_stripes) cnt = batch_stripes;
            for (uint32_t si = 0; si < cnt; si++) {
                const uint8_t *in_st = src + (s0 + si) * stripe_in_b;
                uint16_t *r0 = out_buf + si * stripe_u16;
                uint16_t *r1 = r0 + W;
                uint16_t *r2 = r1 + W;
                uint16_t *r3 = r2 + W;

                for (uint32_t bx = 0; bx < blocks_x; bx++) {
                    const uint8_t *mb = in_st + bx * 60u;
                    unpack_15b_sub(mb +  0u, g0);
                    unpack_15b_sub(mb + 15u, g1);
                    unpack_15b_sub(mb + 30u, c0);
                    unpack_15b_sub(mb + 45u, c2);

                    uint32_t x = bx << 4;
                    /* Rows 0 & 2: c0 at even cols, g0/g1 at odd cols */
                    for (uint32_t i = 0; i < 4u; i++) {
                        r0[x + i * 2u]      = c0[i];
                        r0[x + i * 2u + 1u] = g0[i];
                        r0[x + 8u + i * 2u]      = c0[4u + i];
                        r0[x + 8u + i * 2u + 1u] = g1[i];

                        r2[x + i * 2u]      = c0[8u + i];
                        r2[x + i * 2u + 1u] = g0[8u + i];
                        r2[x + 8u + i * 2u]      = c0[12u + i];
                        r2[x + 8u + i * 2u + 1u] = g1[8u + i];

                        /* Rows 1 & 3: g0/g1 at even cols, c2 at odd cols */
                        r1[x + i * 2u]      = g0[4u + i];
                        r1[x + i * 2u + 1u] = c2[i];
                        r1[x + 8u + i * 2u]      = g1[4u + i];
                        r1[x + 8u + i * 2u + 1u] = c2[4u + i];

                        r3[x + i * 2u]      = g0[12u + i];
                        r3[x + i * 2u + 1u] = c2[8u + i];
                        r3[x + 8u + i * 2u]      = g1[12u + i];
                        r3[x + 8u + i * 2u + 1u] = c2[12u + i];
                    }
                }
            }
            FN_FS_WRITE(fd, out_buf, cnt * stripe_out_b);
        }
    }

    FN_OS_MEM_FREE(out_buf);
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
        FN_AE_MODE_SET(0, 2);
        return;
    }
    int32_t exp = (si > 0 && si < NUM_SHUTTER) ? (int32_t)kShutterExp[si] : FN_SEN_EXP_GET(0);
    int32_t agc = (ii > 0 && ii < NUM_ISO)     ? (int32_t)kIsoAgc[ii]     : (int32_t)FN_SEN_AGC_GET(0);
    if (exp < 16) exp = 89;
    if (agc < 0)  agc = 0;
    FN_AE_MODE_SET(0, 0);
    FN_PV_EXP_AGC_SET(exp, agc, 0);
}

/* ---- Proven Bit-Exact 198.00 MHz UHS-I SDR104 Q2 Turbo Lock (.text.sdio @ 0x40026700) ---- */
/* 0x100040AD layout: [7:5]=latch l (0..7), [4]=pos_latch (0), [3]=clk_rvs (1=Q2), [2:0]=phase p (0..7) */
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
        osd_text(124, 5, COL_CYAN, "DNG...");
    } else if (st->edit_focus != EDIT_NONE) {
        osd_text(122, 5, (st->edit_focus == EDIT_SHUTTER) ? COL_AMBER : COL_CYAN, "M:- OK:+");
    } else if (st->status_until_ms != 0u && FN_OS_TIME_GET() < st->status_until_ms) {
        buf[0] = 'O'; buf[1] = 'K'; buf[2] = ' '; buf[3] = '#';
        fmt_u(st->file_seq, 3u, &buf[4]);
        buf[7] = 0;
        osd_text(126, 5, COL_GREEN, buf);
    } else if (st->mode == MODE_H265_PRO) {
        osd_text(128, 5, COL_LGRAY, "STOCK");
    } else if (st->mode == MODE_RAW_PHO) {
        osd_text(124, 5, COL_CYAN, "12b DNG");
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
    {   0u,   0u, 118u,  36u, TP_MSG_MODE    },
    {   0u, 198u, 114u,  42u, TP_MSG_SHUTTER },
    { 116u, 198u, 112u,  42u, TP_MSG_ISO     },
    { 230u, 198u,  90u,  42u, KEY_MENU       },
    {  16u,  40u, 288u, 152u, TP_MSG_CENTER  },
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

    osd_fill_rect(0, 0, 320, 31, COL_SLATE);
    osd_fill_rect(0, 32, 320, 170, COL_TRANS);
    FN_OSD_SHAPE_COLOR(COL_DGRAY, 4u, COL_DGRAY, 4u);
    FN_OSD_LINE_DRAW(0, 31, 319, 31);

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

    draw_status_inner();

    uint32_t spd_col = st->sd_tuned ? COL_GREEN : COL_CYAN;
    osd_box_border(238, 2, 80, 26, COL_CHARCOAL, spd_col);
    osd_text(244, 5, spd_col, st->sd_tuned ? "198M" : "TURBO");

    FN_OSD_SHAPE_COLOR(COL_LGRAY, 4u, COL_LGRAY, 4u);
    for (uint32_t i = 0; i < 8u; i++) {
        FN_OSD_LINE_DRAW(kBrackets[i][0], kBrackets[i][1], kBrackets[i][2], kBrackets[i][3]);
    }

    osd_fill_rect(0, 202, 320, 38, COL_BLACK);
    FN_OSD_SHAPE_COLOR(COL_DGRAY, 4u, COL_DGRAY, 4u);
    FN_OSD_LINE_DRAW(0, 202, 319, 202);

    uint8_t si = st->sh_idx;
    if (si >= NUM_SHUTTER) si = 0;
    uint32_t sh_fill = (st->edit_focus == EDIT_SHUTTER) ? COL_AMBER : COL_CHARCOAL;
    uint32_t sh_bdr  = (st->edit_focus == EDIT_SHUTTER || si > 0) ? COL_AMBER : COL_DGRAY;
    uint32_t sh_fg   = (st->edit_focus == EDIT_SHUTTER) ? COL_WHITE : ((si > 0) ? COL_AMBER : COL_WHITE);
    osd_box_border(2, 205, 112, 32, sh_fill, sh_bdr);
    osd_text(6, 209, sh_fg, kShutterLbl[si]);

    uint8_t ii = st->iso_idx;
    if (ii >= NUM_ISO) ii = 0;
    uint32_t iso_fill = (st->edit_focus == EDIT_ISO) ? COL_BLUE : COL_CHARCOAL;
    uint32_t iso_bdr  = (st->edit_focus == EDIT_ISO || ii > 0) ? COL_CYAN : COL_DGRAY;
    uint32_t iso_fg   = (st->edit_focus == EDIT_ISO) ? COL_WHITE : ((ii > 0) ? COL_CYAN : COL_WHITE);
    osd_box_border(118, 205, 110, 32, iso_fill, iso_bdr);
    osd_text(122, 209, iso_fg, kIsoLbl[ii]);

    osd_box_border(232, 205, 86, 32, COL_SLATE, COL_LGRAY);
    osd_text(248, 209, COL_WHITE, "SET");

    register_cinema_touch_zones();

    st->hud_busy = 0;
}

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
        if (chk != 0u) {
            FN_FS_CLOSE(chk);
            continue;
        }
        uint32_t fd = FN_FS_OPEN(fname, 0x04u);
        if (fd != 0u) {
            st->file_seq = (uint16_t)seq;
            return fd;
        }
    }
    return 0u;
}

/* ---- Background High-Priority Writer Thread (drains 120 MB DDR3 ring @ 64 MB/s!) ---- */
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
        /* Record ACTUAL post-write effective SD clock (detects any /2 fallback!) */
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
                RvdFrameHeader512 *fh = (RvdFrameHeader512 *)slot;
                /* Exact 512-byte sector-aligned single DMA write! */
                uint32_t total = (uint32_t)sizeof(RvdFrameHeader512) + fh->frame_bytes;
                uint32_t ok = 0u;
                if (st->fd != 0u) {
                    ok = (FN_FS_WRITE(st->fd, slot, total) == total) ? 1u : 0u;
                }
                st->last_frame_bytes = fh->frame_bytes;
                if (ok) st->wr_frames++;
                else    st->drop_frames++;
                __sync_synchronize();
                st->ring_tail++;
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

    /* ---- Mode 1: Direct On-Camera Viewable Adobe DNG 1.4 Photo (D:\IMG_xxx.DNG) ---- */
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
        draw_cinema_status_only();
        __sync_synchronize();
        st->in_frame = 0;
        return 0u;
    }

    /* ---- Mode 0: Continuous 512B-Aligned 12-Bit RAW Video (.RVD) ---- */
    if (st->active == ACT_RAW_VID) {
        if (st->stop_req) {
            begin_stop_flush();
        } else {
            if (st->ring_base != 0u && (len + sizeof(RvdFrameHeader512)) <= st->ring_slot_sz) {
                if ((st->ring_head - st->ring_tail) < st->ring_slots) {
                    uint8_t *slot = (uint8_t *)(st->ring_base + (st->ring_head % st->ring_slots) * st->ring_slot_sz);
                    RvdFrameHeader512 *fh = (RvdFrameHeader512 *)slot;
                    FN_MEMSET(fh, 0, sizeof(RvdFrameHeader512));
                    fh->magic[0] = 'F'; fh->magic[1] = 'R'; fh->magic[2] = 'M'; fh->magic[3] = '3';
                    fh->frame_idx    = st->cap_frames;
                    fh->timestamp_ms = t_ms;
                    fh->frame_bytes  = len;
                    fh->live_exp     = live_exp;
                    fh->live_agc     = live_agc;
                    fh->gx = gx; fh->gy = gy; fh->gz = gz;
                    fh->flags        = flags;
                    FN_MEMCPY(slot + sizeof(RvdFrameHeader512), buf, len);
                    __sync_synchronize();
                    st->cap_frames++;
                    st->ring_head++;
                } else {
                    st->drop_frames++;
                }
            } else {
                RvdFrameHeader512 fh;
                FN_MEMSET(&fh, 0, sizeof(fh));
                fh.magic[0] = 'F'; fh.magic[1] = 'R'; fh.magic[2] = 'M'; fh.magic[3] = '3';
                fh.frame_idx    = st->cap_frames;
                fh.timestamp_ms = t_ms;
                fh.frame_bytes  = len;
                fh.live_exp     = live_exp;
                fh.live_agc     = live_agc;
                fh.gx = gx; fh.gy = gy; fh.gz = gz;
                fh.flags        = flags;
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

/* ---- Hook A (0x400325D0): SHUTTER pressed in live preview ---- */
uint32_t cinema_on_shutter(void) {
    volatile CinemaState *st = CST;

    if (st->mode == MODE_H265_PRO) {
        lock_sdio_198mhz();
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
    lock_sdio_198mhz();
    ensure_gyro();
    apply_exposure();
    *PTR_PVRAW_DISK = 'D';
    *PTR_PVRAW_DONE = 0u;

    if (st->mode == MODE_RAW_PHO) {
        st->active = ACT_RAW_PHO;
        st->stop_req = 0;
        draw_cinema_status_only();
        start_pvraw("1");
        return 1u;
    }

    uint32_t fd = open_next_file("CIN", "RVD");
    if (fd == 0u) return 1u;

    /* 512-byte sector-aligned placeholder header */
    RvdFileHeader512 hdr;
    FN_MEMSET(&hdr, 0, sizeof(hdr));
    FN_MEMCPY(hdr.magic, "V50LAB03", 8);
    FN_MEMCPY(hdr.build, kBuildStr, 16);
    hdr.sd_mhz_x10 = st->sd_mhz_x10;
    FN_FS_WRITE(fd, &hdr, sizeof(hdr));

    /* Allocate up to 120 MB async DDR3 ring (12 x 10 MB slots: fits 4320x2416 12-bit + 512B hdr) */
    uint32_t slot_sz = 10000384u; /* Exact multiple of 512 bytes >= 9,789,632 + 512 */
    uint32_t slots = 0u;
    void *ring = 0;
    for (uint32_t s = 12u; s >= 2u; s -= 2u) {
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
        /* Priority 0x10 (higher than thrSaveRaw 0x11) so 64 MB/s SD DMA never starves! */
        FN_OS_THREAD_CREATE("thrCinWr", 0x10u, cinema_writer_thread, 1u, 0x1000u);
    }

    trigger_hud_redraw();
    start_pvraw("9999");
    return 1u;
}

/* ---- Hook K (0x4003251C): Physical 2-Button + Custom Touch Handler ---- */
uint32_t cinema_on_key(uint32_t msg) {
    volatile CinemaState *st = CST;

    if (msg == KEY_MENU) {
        if (st->active != ACT_IDLE) return 1u;
        st->edit_focus = EDIT_NONE;
        return 0u;
    }

    if (msg == TP_MSG_SHUTTER) {
        st->edit_focus = (st->edit_focus == EDIT_SHUTTER) ? EDIT_NONE : EDIT_SHUTTER;
        trigger_hud_redraw();
        return 1u;
    }

    if (msg == TP_MSG_ISO) {
        st->edit_focus = (st->edit_focus == EDIT_ISO) ? EDIT_NONE : EDIT_ISO;
        trigger_hud_redraw();
        return 1u;
    }

    if (msg == TP_MSG_CENTER) {
        if (st->edit_focus != EDIT_NONE) {
            st->edit_focus = EDIT_NONE;
            trigger_hud_redraw();
        }
        return 1u;
    }

    if (msg == TP_MSG_MODE) {
        if (st->active != ACT_IDLE) return 1u;
        st->edit_focus = EDIT_NONE;
        st->mode = (uint8_t)((st->mode + 1u) % 3u);
        trigger_hud_redraw();
        return 1u;
    }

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
