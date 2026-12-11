// direct: psid_run writes fed to reSID at their exact cycle; mono s16 44100 raw
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <vector>
#include "sid.h"
extern "C" {
#include "sid/psid.h"
}
struct W { uint64_t c; int r, v; };
static std::vector<W> ws;
static int mode; static uint32_t gclk; static int last[32]; static int seen[32];
static void cb(void *, uint64_t c, int s, int r, int v) {
  if (s) return;
  if (mode >= 1) { if (seen[r] && last[r] == v) return; seen[r] = 1; last[r] = v; }
  if (mode == 3) c &= ~(uint64_t)1;
  else if (mode >= 2) { uint64_t smp = c * 44100 / gclk; c = (smp * gclk + 44099) / 44100; }
  ws.push_back({c, r, v}); }
int main(int argc, char **argv) {
  FILE *f = fopen(argv[1], "rb"); static uint8_t d[70000]; size_t n = fread(d, 1, sizeof d, f); fclose(f);
  int secs = atoi(argv[2]); PsidHeader h; char e[96]; PsidStats st;
  if (!psid_header(d, n, &h, e, 96)) { puts(e); return 1; }
  mode = argc > 4 ? atoi(argv[4]) : 0; gclk = psid_clock(&h);
  if (!psid_run(d, n, 0, secs, cb, 0, &st, e, 96)) { puts(e); return 1; }
  uint32_t clk = psid_clock(&h);
  reSID::Filter::build_model(h.model[0] == 8580);
  reSID::SID s; s.set_chip_model(h.model[0] == 8580 ? reSID::MOS8580 : reSID::MOS6581);
  s.set_sampling_parameters(clk, reSID::SAMPLE_INTERPOLATE, 44100); s.reset();
  FILE *o = fopen(argv[3], "wb"); static short buf[1 << 16]; uint64_t now = 0; uint64_t end = (uint64_t)secs * clk; size_t k = 0;
  while (now < end) {
    uint64_t next = k < ws.size() ? ws[k].c : end; if (next > end) next = end;
    while (now < next) { reSID::cycle_count dt = (reSID::cycle_count)(next - now > 60000 ? 60000 : next - now); reSID::cycle_count dt0 = dt;
      int got = s.clock(dt, buf, 1 << 16); fwrite(buf, 2, got, o); now += dt0 - dt; }
    while (k < ws.size() && ws[k].c <= now) { s.write(ws[k].r, ws[k].v); k++; }
  }
  fclose(o); return 0; }
