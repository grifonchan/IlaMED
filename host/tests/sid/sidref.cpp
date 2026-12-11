// reference: SID register state every STEP cycles from libsidplayfp (reSIDfp), for comparison
#include <sidplayfp/sidplayfp.h>
#include <sidplayfp/SidTune.h>
#include <sidplayfp/SidConfig.h>
#include <sidplayfp/SidInfo.h>
#include <sidplayfp/builders/residfp.h>
#include <cstdio>
#include <cstdlib>
int main(int argc, char **argv)
{
    if (argc < 6) { fprintf(stderr, "sidref file song seconds step out\n"); return 1; }
    SidTune tune(argv[1]);
    if (!tune.getStatus()) { fprintf(stderr, "tune: %s\n", tune.statusString()); return 1; }
    tune.selectSong(atoi(argv[2]));
    sidplayfp eng;
    ReSIDfpBuilder rs("ref");
    SidConfig cfg;
    cfg.frequency = 44100;
    cfg.sidEmulation = &rs;
    if (!eng.config(cfg)) { fprintf(stderr, "cfg: %s\n", eng.error()); return 1; }
    if (!eng.load(&tune)) { fprintf(stderr, "load: %s\n", eng.error()); return 1; }
    unsigned step = (unsigned)atoi(argv[4]);
    double clk = tune.getInfo()->clockSpeed() == SidTuneInfo::CLOCK_NTSC ? 1022727.0 : 985248.0;
    unsigned long long total = (unsigned long long)(atof(argv[3]) * clk), done = 0;
    FILE *f = fopen(argv[5], "wb");
    unsigned n = eng.installedSIDs();
    while (done < total) {
        if (eng.play(step) < 0) { fprintf(stderr, "play: %s\n", eng.error()); break; }
        done += step;
        for (unsigned k = 0; k < 2; k++) {
            uint8_t r[32] = {0};
            if (k < n) eng.getSidStatus(k, r);
            fwrite(r, 1, 25, f);
        }
    }
    fclose(f);
    printf("%.3f\n", eng.timeMs() * clk / 1000.0 / (done / step));
    return 0;
}
