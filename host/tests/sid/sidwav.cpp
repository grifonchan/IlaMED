// reference render with libsidplayfp + reSIDfp: sidwav file song secs out.raw (mono s16 44100)
#include <sidplayfp/sidplayfp.h>
#include <sidplayfp/SidTune.h>
#include <sidplayfp/SidConfig.h>
#include <sidplayfp/builders/residfp.h>
#include <cstdio>
#include <cstdlib>
#include <vector>
int main(int c, char **v)
{
    sidplayfp eng; ReSIDfpBuilder rs("ref"); SidConfig cfg = eng.config();
    cfg.frequency = 44100; cfg.sidEmulation = &rs;
    cfg.samplingMethod = SidConfig::INTERPOLATE;
    if (!eng.config(cfg)) { fprintf(stderr, "cfg %s\n", eng.error()); return 1; }
    SidTune t(v[1]); if (!t.getStatus()) { fprintf(stderr, "tune\n"); return 1; }
    t.selectSong(atoi(v[2])); if (!eng.load(&t)) { fprintf(stderr, "load %s\n", eng.error()); return 1; }
    long want = atol(v[3]) * 44100L; FILE *f = fopen(v[4], "wb");
    eng.initMixer(false);
    std::vector<short> b(65536);
    while (want > 0) {
        int n = eng.play(5000); if (n < 0) { fprintf(stderr, "play %s\n", eng.error()); return 1; }
        unsigned m = eng.mix(b.data(), (unsigned)n);
        if ((long)m > want) m = (unsigned)want;
        fwrite(b.data(), 2, m, f); want -= m;
    }
    fclose(f);
    return 0;
}
