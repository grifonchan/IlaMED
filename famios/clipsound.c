/* IlaMED (FamiOS) - samples on the one clipboard every Amiga program shares (core_clip, core_clipdata).
 *
 * A copy carries the sound in two forms at once: AIFF, 16 bits, which FamiOS's programs (FamiSoundDesign) take whole, and
 * 8SVX, 8 bits, which every older Amiga sound program reads. A paste takes the richest sound it finds: AIFF, then 8SVX,
 * then the first sound file copied in FamiFiles (FAMF); anything else is refused with a word. The SDK's audio_file reads
 * and writes those forms in memory (into 16-bit stereo); IlaMED takes left and right together, at the file's rate.
 * License: GPL-2.0-or-later
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include "core/core_clip.h"
#include "core/core_clipdata.h"
#include "core/core_text.h"
#include "audio/audio_file.h"
#include "ilamed.h"
#include "clipsound.h"
#include "ila_libc.h"

/* What the SDK's audio code asks of the program: its memory (from IlaMED's one pool, as the core's) and a progress
 * hook, never stopped (the sounds here are a copy's, read at once). */
void *audio_alloc(ULONG bytes) { return ila_alloc(bytes); }
void audio_free(void *memory) { ila_free(memory); }
int audio_progress(ULONG done, ULONG total) { (void)done, (void)total; return 1; }

/* The status line: three pieces of words. */
static void tell3(const char *first, const char *second, const char *third)
{
    static char words[200];
    if (text_length(first) + text_length(second) + text_length(third) >= sizeof words) { say(first); return; }
    add_text(add_text(add_text(words, first), second), third);
    say(words);
}

int clipsound_put(const Sample *s, ULONG a, ULONG b)
{
    struct ClipPart parts[2];
    const ULONG frames = b > a ? b - a : 0, rate = s->base_rate ? s->base_rate : 22050;
    ULONG aiff_size, svx_size, i;
    WORD *stereo;
    UBYTE *aiff, *svx;
    int ok = 0;
    if (!s->data || !frames || b > s->length) return 0;
    aiff_size = audio_file_size(AUDIO_AIFF, frames);
    svx_size = audio_file_size(AUDIO_8SVX, frames);
    stereo = (WORD *)AllocVec(frames * 4, MEMF_ANY);
    aiff = (UBYTE *)AllocVec(aiff_size, MEMF_ANY);
    svx = (UBYTE *)AllocVec(svx_size, MEMF_ANY);
    if (stereo && aiff && svx) {
        for (i = 0; i < frames; ++i) stereo[2 * i] = stereo[2 * i + 1] = s->data[a + i];
        audio_write(AUDIO_AIFF, stereo, frames, rate, aiff);
        audio_write(AUDIO_8SVX, stereo, frames, rate, svx);
        parts[0].bytes = aiff; parts[0].size = aiff_size;
        parts[1].bytes = svx; parts[1].size = svx_size;
        ok = clip_put_parts(parts, 2);
    }
    if (stereo) FreeVec(stereo);
    if (aiff) FreeVec(aiff);
    if (svx) FreeVec(svx);
    return ok;
}

/* A sound file's bytes (AIFF, 8SVX, WAV) as mono frames (ila_alloc), or NULL with why set: left and right together,
 * and the file's own rate, which becomes the sample's rate at C-2 as an 8SVX's does (a copy pasted back is the same). */
static int16_t *as_mono(const UBYTE *bytes, ULONG size, ULONG *frames, ULONG *rate, const char **why)
{
    struct AudioTrack track = {NULL, 0, 0};
    int16_t *out;
    ULONG i;
    *rate = 0;
    if (!audio_read(bytes, size, &track, rate, why)) return NULL;
    if (!track.frames) { *why = "the sound is empty"; track_free(&track); return NULL; }
    if ((out = (int16_t *)ila_alloc(track.frames * sizeof(int16_t))) != NULL) {
        for (i = 0; i < track.frames; ++i) out[i] = (int16_t)(((LONG)track.data[2 * i] + track.data[2 * i + 1]) >> 1);
        *frames = track.frames;
        if (!*rate) *rate = 8287;
    } else *why = "memory is short";
    track_free(&track);
    return out;
}

int16_t *clipsound_take(ULONG *frames, ULONG *rate)
{
    static const ULONG forms[2] = {CLIP_AIFF, CLIP_8SVX};
    static char name[PATH_BYTES];
    const char *why = NULL;
    UBYTE *form;
    int16_t *got;
    ULONG size = 0, i;
    char *list;
    int cut = 0;
    for (i = 0; i < 2; ++i) {
        if (!(form = clip_take(forms[i], &size))) continue;
        got = as_mono(form, size, frames, rate, &why);
        FreeVec(form);
        if (!got) tell3("The clipboard's sound could not be read: ", why ? why : "it is damaged", ".");
        return got;
    }
    if ((list = clip_get_files(&cut)) != NULL) {         /* files copied in FamiFiles: the first one, if it is a sound */
        UBYTE *d;
        LONG k;
        copy_text(name, list, sizeof name);   /* the paths, one to a line */
        FreeVec(list);
        for (k = 0; name[k] && name[k] != '\n' && name[k] != '\r'; ++k) ;
        name[k] = 0;
        if (!(d = read_file(name, &size))) return NULL;
        got = as_mono(d, size, frames, rate, &why);
        FreeVec(d);
        if (!got) tell3("The file on the clipboard is not a sound IlaMED can read (WAV, AIFF, 8SVX): ", (const char *)FilePart((CONST_STRPTR)name), ".");
        return got;
    }
    say("The clipboard holds no sound: copy a sample here, a sound in another program, or a sound file in FamiFiles.");
    return NULL;
}
