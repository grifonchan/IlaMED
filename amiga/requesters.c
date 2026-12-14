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
#include <stdlib.h>

static struct Window *ref_window(void)
{
    if (win_main.win) return win_main.win;
    if (win_tracker.win) return win_tracker.win;
    return NULL;
}

/* a saved drawer that is gone would make a save requester ask to create it: give "" then, and no "insert volume" either */
static const char *usable_drawer(const char *dir)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old = me->pr_WindowPtr;
    struct FileInfoBlock *fib;
    BPTR lock;
    BOOL ok = FALSE;
    if (!dir || !dir[0]) return "";
    me->pr_WindowPtr = (APTR)-1;
    lock = Lock((CONST_STRPTR)dir, ACCESS_READ);
    if (lock) {
        fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
        if (fib) {
            ok = Examine(lock, fib) && fib->fib_DirEntryType > 0;
            FreeDosObject(DOS_FIB, fib);
        }
        UnLock(lock);
    }
    me->pr_WindowPtr = old;
    return ok ? dir : "";
}

/* the drawer to remember (256 bytes), as a full path: a relative one means nothing at the next start */
static void keep_drawer(char *dir, const char *drawer)
{
    char full[256];
    BPTR lock = Lock((CONST_STRPTR)drawer, ACCESS_READ);
    if (lock) {
        if (NameFromLock(lock, (STRPTR)full, sizeof(full))) drawer = full;
        UnLock(lock);
    }
    strncpy(dir, drawer, 255);
    dir[255] = 0;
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
            ASLFR_InitialDrawer, (ULONG)usable_drawer(dir),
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
        if (dir) keep_drawer(dir, (const char *)fr->fr_Drawer);
        AddPart((STRPTR)path, fr->fr_File, (ULONG)pathlen);
        ok = fr->fr_File[0] != 0;
    }
    FreeAslRequest(fr);
    return ok;
}

/* several files of one drawer (Shift-click in the requester): full paths, malloc()ed, in out[]; returns how many */
int req_files(const char *title, char **out, int max, const char *pattern, char *dir)
{
    struct FileRequester *fr;
    int n = 0, i;
    if (!AslBase) { req_message("IlaMED", "asl.library not found"); return 0; }
    fr = (struct FileRequester *)AllocAslRequestTags(ASL_FileRequest,
            ASLFR_TitleText, (ULONG)title,
            ASLFR_Screen, (ULONG)app.scr,
            ASLFR_Window, (ULONG)ref_window(),
            ASLFR_InitialDrawer, (ULONG)usable_drawer(dir),
            ASLFR_InitialPattern, (ULONG)(pattern ? pattern : "#?"),
            ASLFR_DoPatterns, pattern != NULL,
            ASLFR_DoMultiSelect, TRUE,
            ASLFR_RejectIcons, TRUE,
            TAG_END);
    if (!fr) return 0;
    if (AslRequest(fr, NULL)) {
        if (dir) keep_drawer(dir, (const char *)fr->fr_Drawer);
        if (fr->fr_NumArgs > 0) {
            for (i = 0; i < fr->fr_NumArgs && n < max; i++) {
                char *p = (char *)malloc(512);
                if (!p) break;
                strncpy(p, (const char *)fr->fr_Drawer, 511); p[511] = 0;
                AddPart((STRPTR)p, fr->fr_ArgList[i].wa_Name, 512);
                out[n++] = p;
            }
        } else if (fr->fr_File[0] && max > 0) {      /* typed in, or a single file */
            char *p = (char *)malloc(512);
            if (p) {
                strncpy(p, (const char *)fr->fr_Drawer, 511); p[511] = 0;
                AddPart((STRPTR)p, fr->fr_File, 512);
                out[n++] = p;
            }
        }
    }
    FreeAslRequest(fr);
    return n;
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

/* the gadget chosen: 1.. from the left, 0 = the rightmost (cancel) */
LONG req_choice(const char *title, const char *gadgets, const char *body)
{
    return easy(title, gadgets, body);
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
