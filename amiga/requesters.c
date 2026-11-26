/* IlaMED - ASL file requester and message boxes. License: GPL-2.0-or-later */
#include "ila_amiga.h"
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/asl.h>
#include <proto/dos.h>
#include <libraries/asl.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>

static struct Window *ref_window(void)
{
    if (win_main.win) return win_main.win;
    if (win_tracker.win) return win_tracker.win;
    return NULL;
}

BOOL req_file(const char *title, char *path, int pathlen, const char *pattern, BOOL save, char *dir)
{
    struct FileRequester *fr;
    BOOL ok = FALSE;
    char file[108] = "";
    const char *fp = (const char *)FilePart((STRPTR)path);
    if (!AslBase) { req_message("IlaMED", "asl.library not found"); return FALSE; }
    if (path[0] && fp) strncpy(file, fp, sizeof(file) - 1);
    fr = (struct FileRequester *)AllocAslRequestTags(ASL_FileRequest,
            ASLFR_TitleText, (ULONG)title,
            ASLFR_Screen, (ULONG)app.scr,
            ASLFR_Window, (ULONG)ref_window(),
            ASLFR_InitialDrawer, (ULONG)(dir && dir[0] ? dir : ""),
            ASLFR_InitialFile, (ULONG)file,
            ASLFR_InitialPattern, (ULONG)(pattern ? pattern : "#?"),
            ASLFR_DoPatterns, pattern != NULL,
            ASLFR_DoSaveMode, save,
            ASLFR_RejectIcons, TRUE,
            TAG_END);
    if (!fr) return FALSE;
    if (AslRequest(fr, NULL)) {
        strncpy(path, (const char *)fr->fr_Drawer, (size_t)pathlen - 1);
        path[pathlen - 1] = 0;
        if (dir) { strncpy(dir, (const char *)fr->fr_Drawer, 255); dir[255] = 0; }
        AddPart((STRPTR)path, fr->fr_File, (ULONG)pathlen);
        ok = fr->fr_File[0] != 0;
    }
    FreeAslRequest(fr);
    return ok;
}

static LONG easy(const char *title, const char *gadgets, const char *body)
{
    struct EasyStruct es;
    es.es_StructSize = sizeof(es);
    es.es_Flags = 0;
    es.es_Title = (UBYTE *)title;
    es.es_TextFormat = (UBYTE *)"%s";
    es.es_GadgetFormat = (UBYTE *)gadgets;
    return EasyRequest(ref_window(), &es, NULL, (ULONG)body);
}

void req_message(const char *title, const char *fmt, ...)
{
    char body[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);
    easy(title, "OK", body);
}

BOOL req_confirm(const char *title, const char *fmt, ...)
{
    char body[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);
    return easy(title, "Yes|No", body) == 1;
}
