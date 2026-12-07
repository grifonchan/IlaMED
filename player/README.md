# Player ILBK – musica IlaMED nei giochi

Un brano IlaMED (anche più brani con gli strumenti condivisi) si converte sul PC in un file **ILBK**: compatto, di sola lettura,
senza niente da decomprimere. Il player lo suona com'è.

```
ilarender bake brano.ilmd brano.ilb        # o .mod, .med...: ogni formato che IlaMED legge
```

| File | Cosa è |
|---|---|
| `ilb.h` | formato del file e API (leggere questo per primo) |
| `ilb.c` | player in C: sequencer + mixer software (qualunque CPU, `make host` lo prova sul PC) |
| `ilb_paula.c` | uscita Paula in C (canali hardware, brani di 4 tracce o meno) |
| `ilb_play.s` | **lo stesso player in assembler 68020+** (vasm/Devpac, sintassi Motorola), chiamabile da C o da asm |
| `ilb_cia.c` | AmigaOS: timer CIA-B che pilota Paula al tempo del brano |
| `example_paula.c` | esempio Amiga: un brano su Paula con il timer CIA |
| `test_asm.c` | prova del player asm contro quello C (`host/tests/ilb_asm_check.sh`) |

## Come si usa

```c
static Ilb p;                                   // 6.4 KB (in asm: ILB_CTX_SIZE)
ilb_open(&p, file, size);                       // file: il .ilb in memoria (a indirizzo pari). Ritorna i brani, 0 = non valido
ilb_start(&p, 0, 1 /*loop*/, 44100);            // brano 0, rate del mixer
...
ilb_mix(&p, buffer, frames);                    // frames di 16 bit stereo: da dare ad AHI/audio.device o alla scheda audio
ilb_set_master(&p, 32);                         // 0..64: dissolvenze
```

**Paula** (solo brani di 4 tracce o meno: `file[5] & ILB_F_PAULA`): il file deve stare in **chip RAM**.
`ilb_start(&p, n, 1, 0)` (rate 0), `ilb_paula_init()`, poi `ilb_cia_start(&p)` (`ilb_cia.c`, AmigaOS): un timer CIA-B chiama tick e
`ilb_paula_update` al tempo del brano, **qualunque sia il BPM**, e segue i cambi di tempo dentro il brano. `ilb_cia_stop()` e
`ilb_paula_off()` a fine brano. Senza AmigaOS: chiamare `ilb_tick(&p); ilb_paula_update(&p);` da un proprio timer a `ilb_tick_hz100(&p) / 100` Hz.

**Nota per l'assembler**: il timer CIA c'è solo in C (`ilb_cia.c`); `ilb_play.s` ha `ilb_paula_update` ma non ha un equivalente di
`ilb_cia_start`. Chi usa l'asm per Paula deve fare da sé l'interrupt CIA-B (timer A, E-clock: PAL 709379 Hz, NTSC 715909 Hz;
periodo = E-clock × 100 / `ilb_tick_hz100`) e richiamarlo a ogni tick con `ilb_tick` + `ilb_paula_update`, rileggendo
`ilb_tick_hz100` ogni volta perché il tempo può cambiare. Si può anche linkare `ilb_cia.c` e chiamarlo da asm: la sua
interfaccia è C (argomenti sullo stack). Inoltre `ilb_paula_update` in asm è assemblata ma non è mai stata eseguita (la
versione C sì, su Amiberry).

In assembler le chiamate sono le stesse (argomenti sullo stack, come in C; `d0` ritorna): vedi l'intestazione di `ilb_play.s`.
Assemblare: `vasmm68k_mot -Fhunk -m68020 -opt-branch -o ilb_play.o ilb_play.s`.

## Cosa fa e non fa

- Note, strumenti, colonna volume, due colonne effetto (numeri OctaMED): 00 arpeggio, 01/02 slide, 03 portamento, 04/14 vibrato,
  05/06 con slide di volume, 08 hold/decay, 09 velocità, 0A/0D volume, 0B salto, 0C volume, 0F tempo/pausa/stop/voce spenta,
  0FFD cambio di altezza senza ripartire, 11/12 slide fini, 15 finetune della nota, 18 note cut, 19 sample offset,
  1A/1B volume fine, 1D salto a riga, 1F0y retrigger, 2C tempo fine, 2D tempo a 8 canali OctaMED, 2E pan. Gli altri vengono tolti dal convertitore, che li elenca.
- Come l'editor: tempo frazionario, livello del mix (mix gain, master, "halve"), pan lineare (16 ± pan), separazione stereo OctaMED,
  limite di nota (nota + transpose tra 1 e 96, 1 solo per i campioni) e di periodo (57 per i campioni).
- **Eco** (Normal, Cross, SNES con filtro): serve una delay line in RAM (8 byte a frame). `ilb_echo_frames(&p, song, rate)` dice quanti
  frame vuole il brano (0 = niente eco); si dà il buffer con `ilb_set_echo_buffer(&p, buf, frames)` **prima** di `ilb_start`. Senza buffer
  il brano suona asciutto. Solo con il mixer software (con Paula non c'è eco).
- Strumenti: campioni a 8 bit, loop; gli strumenti sintetici (synth/hybrid OctaMED) suonano solo la prima forma d'onda.
- Il mixer è "come Paula": niente interpolazione, un campione per passo, periodi interi: l'altezza può differire dall'editor fino a
  circa 0,5% sulle note molto acute.
- Loop del brano: `loop = 1` ricomincia; `p.loops` conta le volte che è arrivato in fondo.
- Il formato è alla versione 2 (record strumento da 28 byte, record brano da 48): i file della versione 1 vanno rifatti con `bake`.

## Verifiche

`sh host/tests/run.sh`: il file suonato dal player C contro il render dell'editor (correlazione dell'inviluppo),
`ilb_test` (formato, dedup di campioni e blocchi, file troncati rifiutati) e, se ci sono vamos e il toolchain Amiga, il player
assembler contro quello C su 20 secondi di un brano vero (uscite **identiche**, campione per campione).
