/*
 * IlaMED - own public screen (RTG or native), palette in OctaMED SS style
 * License: GPL-2.0-or-later
 */
#include "ila_amiga.h"
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include <proto/asl.h>
#include <proto/diskfont.h>
#include <libraries/asl.h>
#include <graphics/modeid.h>
#include <graphics/displayinfo.h>
#include <string.h>

/* OctaMED SoundStudio-like palette: grey panels, black text, blue accent,
 * dark editor area. 0xRRGGBB */
static const ULONG pal[NUM_PENS] = {
    0x9C9C9C, /* BG       */ 0x000000, /* BLACK    */ 0xFFFFFF, /* WHITE   */ 0x5874A8, /* ACCENT */
    0x585858, /* DARK     */ 0xF0C850, /* CURSOR   */ 0x18202C, /* ED_BG   */ 0xB8C4D0, /* ED_TEXT */
    0x283448, /* ED_BEAT  */ 0xFFFFFF, /* ED_NOTE  */ 0x88C8FF, /* ED_INSTR*/ 0xFFC080, /* ED_CMD  */
    0x3C5A88, /* ED_PLAY  */ 0x606870, /* ED_MUTED */ 0xE04040, /* RED     */ 0x50D060  /* GREEN   */
};

static UWORD pens[] = {
    PEN_BG,      /* DETAILPEN */
    PEN_BLACK,   /* BLOCKPEN */
    PEN_BLACK,   /* TEXTPEN */
    PEN_WHITE,   /* SHINEPEN */
    PEN_BLACK,   /* SHADOWPEN */
    PEN_ACCENT,  /* FILLPEN */
    PEN_WHITE,   /* FILLTEXTPEN */
    PEN_BG,      /* BACKGROUNDPEN */
    PEN_WHITE,   /* HIGHLIGHTTEXTPEN */
    PEN_BLACK,   /* BARDETAILPEN */
    PEN_WHITE,   /* BARBLOCKPEN */
    PEN_BLACK,   /* BARTRIMPEN */
    (UWORD)~0
};

static struct TextAttr topaz8 = { (STRPTR)"topaz.font", 8, FS_NORMAL, FPF_ROMFONT };
static struct TextAttr user_ta;          /* the font chosen in the prefs */
static struct TextFont *user_font;

/* The GUI is laid out on a character grid, so the font must be fixed
 * width; anything else (or a font that cannot be loaded) falls back to
 * topaz 8. */
static struct TextAttr *open_user_font(void)
{
    user_ta.ta_Name = (STRPTR)app.prefs.font_name;
    user_ta.ta_YSize = app.prefs.font_size;
    user_ta.ta_Style = FS_NORMAL;
    user_ta.ta_Flags = 0;
    if (!strcmp(app.prefs.font_name, "topaz.font") && app.prefs.font_size == 8) return &topaz8;
    user_font = DiskfontBase ? OpenDiskFont(&user_ta) : OpenFont(&user_ta);
    if (user_font && (user_font->tf_Flags & FPF_PROPORTIONAL)) {
        ila_log("font %s/%u is proportional, using topaz 8", app.prefs.font_name, (unsigned)app.prefs.font_size);
        CloseFont(user_font); user_font = NULL;
    }
    if (!user_font) {
        ila_log("font %s/%u not available, using topaz 8", app.prefs.font_name, (unsigned)app.prefs.font_size);
        return &topaz8;
    }
    user_ta.ta_YSize = user_font->tf_YSize;
    return &user_ta;
}

BOOL screen_ask_font(void)
{
    struct FontRequester *fo;
    BOOL ok = FALSE;
    if (!AslBase) return FALSE;
    fo = (struct FontRequester *)AllocAslRequestTags(ASL_FontRequest,
            ASLFO_TitleText, (ULONG)"IlaMED - screen font (fixed width)",
            ASLFO_InitialName, (ULONG)app.prefs.font_name,
            ASLFO_InitialSize, app.prefs.font_size,
            ASLFO_FixedWidthOnly, TRUE,
            ASLFO_MinHeight, 6, ASLFO_MaxHeight, 32,
            ASLFO_Screen, (ULONG)app.scr,
            TAG_END);
    if (!fo) return FALSE;
    if (AslRequest(fo, NULL) && fo->fo_Attr.ta_Name) {
        strncpy(app.prefs.font_name, (const char *)fo->fo_Attr.ta_Name, sizeof(app.prefs.font_name) - 1);
        app.prefs.font_name[sizeof(app.prefs.font_name) - 1] = 0;
        app.prefs.font_size = fo->fo_Attr.ta_YSize;
        ok = TRUE;
    }
    FreeAslRequest(fo);
    return ok;
}

/* RTG (P96/CGX) modes are "foreign" to graphics.library or live on a
 * non-native monitor (native monitor IDs end at DBLPAL, 0x000A1000):
 * prefer the 8-bit one whose size is closest to the wanted one. */
static ULONG best_rtg_mode(void)
{
    ULONG id = INVALID_ID, best = INVALID_ID;
    ULONG best_d = 0xFFFFFFFFUL;
    while ((id = NextDisplayInfo(id)) != INVALID_ID) {
        struct DisplayInfo di;
        struct DimensionInfo dim;
        LONG w, h, dw, dh;
        ULONG d;
        if (!GetDisplayInfoData(NULL, (UBYTE *)&di, sizeof(di), DTAG_DISP, id)) continue;
        if (ModeNotAvailable(id)) continue;
        if (!(di.PropertyFlags & DIPF_IS_FOREIGN) && (id >> 16) <= 0x000A) continue;
        if (!GetDisplayInfoData(NULL, (UBYTE *)&dim, sizeof(dim), DTAG_DIMS, id)) continue;
        if (dim.MaxDepth != 8) continue;
        w = dim.Nominal.MaxX - dim.Nominal.MinX + 1;
        h = dim.Nominal.MaxY - dim.Nominal.MinY + 1;
        if (w < 640 || h < 256) continue;
        dw = w - app.prefs.scr_w; dh = h - app.prefs.scr_h;
        d = (ULONG)(dw < 0 ? -dw : dw) + (ULONG)(dh < 0 ? -dh : dh);
        if (d < best_d) { best_d = d; best = id; }
    }
    return best;
}

static ULONG best_mode(void)
{
    ULONG id = best_rtg_mode();
    if (id != INVALID_ID) return id;
    id = BestModeID(BIDTAG_NominalWidth, app.prefs.scr_w,
                          BIDTAG_NominalHeight, app.prefs.scr_h,
                          BIDTAG_Depth, 8,
                          TAG_END);
    if (id == INVALID_ID) id = BestModeID(BIDTAG_NominalWidth, 640, BIDTAG_NominalHeight, 256, BIDTAG_Depth, 4, TAG_END);
    if (id == INVALID_ID) id = HIRES_KEY;
    return id;
}

BOOL screen_ask_mode(void)
{
    struct ScreenModeRequester *smr;
    BOOL ok = FALSE;
    ULONG init = app.prefs.display_id != INVALID_ID ? app.prefs.display_id : best_mode();
    if (!AslBase) return FALSE;
    smr = (struct ScreenModeRequester *)AllocAslRequestTags(ASL_ScreenModeRequest,
            ASLSM_TitleText, (ULONG)"IlaMED - choose screen mode (RTG recommended)",
            ASLSM_InitialDisplayID, init,
            ASLSM_InitialDisplayWidth, app.prefs.scr_w,
            ASLSM_InitialDisplayHeight, app.prefs.scr_h,
            ASLSM_InitialDisplayDepth, app.prefs.scr_depth,
            ASLSM_DoWidth, TRUE, ASLSM_DoHeight, TRUE, ASLSM_DoDepth, TRUE,
            ASLSM_MinWidth, 640, ASLSM_MinHeight, 256, ASLSM_MinDepth, 4,
            ASLSM_Screen, (ULONG)app.scr,
            TAG_END);
    if (!smr) return FALSE;
    if (AslRequest(smr, NULL)) {
        app.prefs.display_id = smr->sm_DisplayID;
        app.prefs.scr_w = (UWORD)smr->sm_DisplayWidth;
        app.prefs.scr_h = (UWORD)smr->sm_DisplayHeight;
        app.prefs.scr_depth = (UWORD)smr->sm_DisplayDepth;
        ok = TRUE;
    }
    FreeAslRequest(smr);
    return ok;
}

BOOL screen_open(void)
{
    struct TextAttr *ta = open_user_font();
    ULONG id = app.prefs.display_id;
    ULONG rgb[NUM_PENS * 3 + 2];
    int depth = app.prefs.scr_depth, i;
    struct DimensionInfo dim;

    if (id == INVALID_ID || ModeNotAvailable(id)) {
        id = best_mode();
        app.prefs.display_id = id;
        if (GetDisplayInfoData(NULL, (UBYTE *)&dim, sizeof(dim), DTAG_DIMS, id)) {
            app.prefs.scr_w = (UWORD)(dim.Nominal.MaxX - dim.Nominal.MinX + 1);
            app.prefs.scr_h = (UWORD)(dim.Nominal.MaxY - dim.Nominal.MinY + 1);
        }
    }
    /* a 16/24-bit RTG mode: use the 8-bit (CLUT) mode of the same size; P96
     * numbers its depth variants within the same 0x...xx000 group */
    if (GetDisplayInfoData(NULL, (UBYTE *)&dim, sizeof(dim), DTAG_DIMS, id) && dim.MaxDepth > 8) {
        ULONG id8 = id & ~0xFFFUL;
        struct DimensionInfo d8;
        if (id8 != id && !ModeNotAvailable(id8) && GetDisplayInfoData(NULL, (UBYTE *)&d8, sizeof(d8), DTAG_DIMS, id8) && d8.MaxDepth == 8) {
            id = id8;
            app.prefs.display_id = id;
            dim = d8;
        }
    }
    if (GetDisplayInfoData(NULL, (UBYTE *)&dim, sizeof(dim), DTAG_DIMS, id) && depth > dim.MaxDepth)
        depth = dim.MaxDepth;
    ila_log("screen mode %08lx %ldx%ld depth %ld", (unsigned long)id, (long)app.prefs.scr_w, (long)app.prefs.scr_h, (long)depth);
    if (depth < 4) depth = 4;
    if (depth > 8) depth = 8;

    app.scr = OpenScreenTags(NULL,
            SA_DisplayID, id,
            SA_Width, app.prefs.scr_w,
            SA_Height, app.prefs.scr_h,
            SA_Depth, depth,
            SA_Title, (ULONG)"IlaMED " ILA_VERSION_STR,
            SA_PubName, (ULONG)"ILAMED",
            SA_Font, (ULONG)ta,
            SA_Pens, (ULONG)pens,
            SA_SharePens, TRUE,
            SA_ShowTitle, TRUE,
            SA_AutoScroll, TRUE,
            SA_Overscan, OSCAN_TEXT,
            SA_Type, CUSTOMSCREEN,
            TAG_END);
    if (!app.scr) {
        /* fall back to a safe native mode */
        app.scr = OpenScreenTags(NULL, SA_DisplayID, HIRES_KEY, SA_Width, 640, SA_Height, 256, SA_Depth, 4,
                SA_Title, (ULONG)"IlaMED " ILA_VERSION_STR, SA_PubName, (ULONG)"ILAMED",
                SA_Font, (ULONG)ta, SA_Pens, (ULONG)pens, SA_SharePens, TRUE, SA_Type, CUSTOMSCREEN, TAG_END);
        if (!app.scr) return FALSE;
    }
    PubScreenStatus(app.scr, 0);

    rgb[0] = (NUM_PENS << 16) | 0;
    for (i = 0; i < NUM_PENS; i++) {
        ULONG c = pal[i];
        rgb[1 + i * 3 + 0] = ((c >> 16) & 255) * 0x01010101UL;
        rgb[1 + i * 3 + 1] = ((c >> 8) & 255) * 0x01010101UL;
        rgb[1 + i * 3 + 2] = (c & 255) * 0x01010101UL;
    }
    rgb[1 + NUM_PENS * 3] = 0;
    LoadRGB32(&app.scr->ViewPort, rgb);

    app.ta = *ta;
    app.font = OpenFont(ta);          /* in memory already: a second reference */
    app.fw = app.font ? app.font->tf_XSize : 8;
    app.fh = app.font ? app.font->tf_YSize : 8;
    app.dri = GetScreenDrawInfo(app.scr);
    app.vi = GetVisualInfo(app.scr, TAG_END);
    return app.vi != NULL;
}

void screen_close(void)
{
    tracker_release();
    if (app.vi) { FreeVisualInfo(app.vi); app.vi = NULL; }
    if (app.dri) { FreeScreenDrawInfo(app.scr, app.dri); app.dri = NULL; }
    if (app.font) { CloseFont(app.font); app.font = NULL; }
    if (app.scr) {
        while (!CloseScreen(app.scr)) {
            /* a visitor window is still open: tell the user */
            req_message("IlaMED", "Please close all windows on the ILAMED screen.");
        }
        app.scr = NULL;
    }
    if (user_font) { CloseFont(user_font); user_font = NULL; }
}

/* ---------------- drawing helpers ---------------- */
void draw_bevel(struct RastPort *rp, WORD x, WORD y, WORD w, WORD h, BOOL recessed)
{
    SetAPen(rp, recessed ? PEN_BLACK : PEN_WHITE);
    Move(rp, x, y + h - 1); Draw(rp, x, y); Draw(rp, x + w - 1, y);
    SetAPen(rp, recessed ? PEN_WHITE : PEN_BLACK);
    Draw(rp, x + w - 1, y + h - 1); Draw(rp, x + 1, y + h - 1);
}

void draw_text(struct RastPort *rp, WORD x, WORD y, UBYTE fg, UBYTE bg, const char *s, int len)
{
    if (len < 0) len = (int)strlen(s);
    SetABPenDrMd(rp, fg, bg, JAM2);
    Move(rp, x, y + rp->TxBaseline);
    Text(rp, (CONST_STRPTR)s, (ULONG)len);
}
