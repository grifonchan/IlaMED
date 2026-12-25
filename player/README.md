# Player ILBK – musica IlaMED nei giochi

Un brano IlaMED (anche più brani con gli strumenti condivisi) si converte sul PC in un file **ILBK**: compatto, di sola lettura
(salvo i brani con 23Fy, sotto), senza niente da decomprimere. Il player lo suona com'è.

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
| `ilb_play000.s` | **player per 68000 (Amiga 500)**: fino a 8 tracce sui 4 canali Paula, mixa solo dove serve |
| `ilb000.h` | prototipi C del player 68000 (argomenti a registro, gcc di bebbo) |
| `ils.h` | **brani già mixati** (`.ilastream`, ILST): formato e API, sezione qui sotto |
| `ils.c` / `ils_play.s` | il loro player, in C e in assembler 68020 (identici) |
| `ils_read.c`, `ils_dos.c` | il lettore che riempie gli slot dal disco mentre il brano suona, il disco condiviso con il parlato e i caricamenti del gioco (`IlsDisk`); il back end AmigaOS (pacchetti DOS) |
| `example_stream.c` | esempio AmigaOS: un `.ilastream` dalla memoria o dal disco, con il parlato e un file caricato nel frattempo |
| `ilb000_ref.c/.h` | lo stesso player 68000 in C, come riferimento (`ilarender a500`); non è da usare nei giochi |

## Come si usa

```c
static Ilb p;                                   // circa 7 KB (in asm: ILB_CTX_SIZE, circa 28 KB; con la sola Paula ILB_CTX_PAULA, 3 KB)
ilb_open(&p, file, size);                       // file: il .ilb in memoria (a indirizzo pari). Ritorna i brani, 0 = non valido
ilb_start(&p, 0, 1 /*loop*/, 44100);            // brano 0, rate del mixer
...
ilb_mix(&p, buffer, frames);                    // frames di 16 bit stereo: da dare ad AHI/audio.device o alla scheda audio
ilb_set_master(&p, 32);                         // 0..64: dissolvenze
ilb_set_track_volume(&p, 3, 0);                 // 0..64 su una traccia sola (dopo ilb_start, che le rimette a 64)
```

**Volume di una traccia** (`ilb_set_track_volume`, C e 68020, dopo la 0.66): 0..64 sopra il volume della traccia nel brano. Serve a un
gioco che presta a un effetto la voce di una traccia (la zittisce finché il brano non riparte) o che sfuma un gruppo di tracce con una
curva sua (Chequered Flag RTG: le voci FM e quelle PCM del brano svaniscono in modo diverso, come nel programma audio dell'arcade).
`ilb_start` rimette tutte le tracce a 64; una traccia che il brano non ha viene ignorata. `host/tests/ilb_asm_check.sh` la prova
(C e assembler identici anche con i cambi di volume).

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
Corretto dopo la 0.66: `ilb_open` non conservava `d2` e `d3`, e un programma in C poteva trovarsi variabili cambiate.

**CPU del mixer 68020**: `ilb_play.s` non moltiplica a ogni campione. Per ogni coppia di volumi (sinistra, destra) prepara una tabella
di 256 long con i due prodotti già impacchettati: una lettura e una somma fanno i due lati. Il risultato resta identico, campione per
campione, a quello di `ilb.c`. Le tabelle stanno nel contesto (16, 1 KB ciascuna: `-DILB_VTABS=32` ne tiene di più, sempre una
potenza di due) e si rifanno quando il volume di una voce cambia. Chi alloca il contesto deve usare `ILB_CTX_SIZE`, che ora è più
grande, e metterlo in fast RAM. Se suona solo Paula (`ilb_start` con rate 0, mai `ilb_mix`) bastano i 3 KB di `ILB_CTX_PAULA`. Le somme impacchettate bastano con il livello di mix normale; un mix molto più alto, l'eco e la
separazione stereo passano dalle somme a 32 bit e costano un po' di più. Misura su 15 brani convertiti da VGM (4-11 tracce),
uscita a 11374 Hz stereo, cicli contati da Musashi su un 68020 a 14,3 MHz senza attese di memoria (su una macchina vera costa un po'
di più):

| | Prima | Ora |
|---|---|---|
| 4 tracce | 42-43% | 15-18% |
| 7 tracce | 70-73% | 25-31% |
| 9-11 tracce | 91-108% | 29-44% |

**Interpolazione lineare** (a scelta, solo mixer software): `ilb_set_linear(&p, 1)` dopo `ilb_open` (che la spegne); resta per tutti i
brani, e si può cambiare mentre il brano suona. Invece del campione più vicino il mixer prende il punto sulla retta fra due campioni;
alla fine di un loop il campione dopo è l'inizio del loop. Toglie rumore (un seno di 32 byte: da -19 a -43 dB) ma **smorza gli acuti**:
su tre brani a 44100 Hz mancano 1 dB fra 6 e 11 kHz e 2,5-3 dB sopra, dove il mixer di serie è pari all'originale. Le moltiplicazioni
si fanno una volta per campione di partenza, poi solo somme; C e assembler danno lo stesso risultato. Costa comunque molto di più.
Cicli contati su un 68020 emulato senza attese (`host/tests/cyc020.py`), brani Pocket Gal completi a 44100 Hz stereo:

| | Di serie | Con interpolazione |
|---|---|---|
| Livello 1 (8 tracce) | 7,8 milioni al secondo | 65 |
| Livello 3 (8 tracce) | 8,9 | 58 |
| Finale (10 tracce) | 11,9 | 74 |

È per PiStorm e schede veloci, non per un 68020 o 68030 di serie.

## Cosa fa e non fa

- Note, strumenti, colonna volume, due colonne effetto (numeri OctaMED): 00 arpeggio, 01/02 slide, 03 portamento, 04/14 vibrato,
  05/06 con slide di volume, 07 tremolo, 08 hold/decay, 09 velocità, 0A/0D volume, 0B salto, 0C volume, 0F tempo/pausa/stop/voce spenta,
  0FFD cambio di altezza senza ripartire, 11/12 slide fini, 15 finetune della nota, 18 note cut, 19 sample offset,
  1A/1B volume fine, 1D salto a riga, 1Fxy ritardo della nota (x) e retrigger (y), 23xy glissando e forme d'onda di vibrato e tremolo (E3y, E4y, E7y di ProTracker), invert loop (23Fy, EFy), 0FF8/0FF9 filtro spento/acceso, 2B tempo da 240 BPM in su, 2C tempo fine, 2D tempo a 8 canali OctaMED, 2E pan. Gli altri vengono tolti dal convertitore, che li elenca.
- Ripetizione di un pezzo di blocco (16, E6x di ProTracker) e pausa (1E, EEx): le scrive per esteso il convertitore (due byte per
  ogni riga ripetuta), quindi funzionano anche con un player già dentro un gioco. Il ritardo della nota (1Fx0, EDx), 2B, 23xy e
  0FF8/0FF9 chiedono invece il player di IlaMED 0.62: uno più vecchio suona la nota subito e ignora gli altri.
- **Strumento senza nota** nei brani ProTracker (bit 0x20 della cella): il suono in corso, arrivato alla fine o alla fine del loop,
  lascia il posto al loop del nuovo strumento. Chiede il player di IlaMED 0.63: uno più vecchio ignora il bit e cambia solo il volume.
  I driver Paula scrivono solo AUDxLC e AUDxLEN, il cambio lo fa l'hardware; un driver proprio usa `ilb_take_swap` (`ilb.h`).
- **Altezze di ProTracker**: nei brani nati da un MOD ogni strumento ha la sua tabella di 36 periodi (byte 25-27 del record): il player la legge
  per le note e per l'arpeggio invece di calcolare. **E9y su una riga senza nota** (bit 0x40 della cella) fa ripartire il suono anche sul
  primo tick. Chiedono il player di IlaMED 0.64: uno più vecchio li ignora. Corretto nella 0.64: un taglio (18) oltre la fine della riga
  spegneva la nota della riga dopo.
- **Driver Paula in C e 68020** (`ilb_paula_update`): quando una nota parte aspettano circa 1,1 ms tra lo spegnimento e la riaccensione del
  canale. Fino alla 0.62, e nella prima 0.63, non aspettavano, e su un Amiga vero molte note non ripartivano (Paula guarda il bit del DMA solo
  quando ha finito una parola, e può volerne due: 4 x periodo, 0,97 ms a 856). Fino alla prima 0.64 tutti e tre aspettavano 0,8-0,9 ms e
  perdevano circa l'1% delle note dopo un suono lento. Fino alla prima 0.66 ne perdevano ancora qualcuna dopo un suono molto grave (periodo
  oltre 1000, per esempio in fondo a uno slide). Ora, con la stessa attesa, il canale spento riceve un periodo brevissimo (124) e quello
  vero solo alla riaccensione: il suono vecchio finisce prima, e basta fino a periodo 3400 circa. Chi chiama `ilb0_dmaon` da sé non
  cambia nulla. Controllo su una macchina vera:
  `test_paula.c` (lo compila `host/tests/paula_build.sh`) + `host/tests/paula_log.py`. Con il driver 68000 controlla anche i canali mixati.
  Le note perse si contano con `make_slow_mod.py` (1359 ripartenze lente) + `paula_restarts.py`.
  I byte cambiati da 23Fy si controllano con `inv_ticks.c` sullo stesso registro.
- **Invert loop** (23Fy, EFy di ProTracker): il player cambia i byte del loop **dentro il file**, un po' a ogni tick. Un brano che lo usa
  (parola lunga a 28 del record del brano diversa da 0) deve quindi stare in RAM scrivibile, e non può essere suonato da due player
  insieme; `ilb_start` e `ilb0_init` rimettono i loop com'erano. Chiede il player di IlaMED 0.66: uno più vecchio ignora il comando.
- **9xx di ProTracker** (byte 26 del record del brano = 1): l'offset sposta l'inizio del campione anche per le note senza strumento e i
  retrigger che seguono, fino al prossimo numero di strumento. Anche questo è del player 0.66.
- **Filtro** (0FF8/0FF9): `ilb_paula_update` e `ilb0_hw` scrivono il bit del LED (CIA-A, $BFE001 bit 1) solo quando il brano lo
  chiede, e non lo rimettono mai com'era: lo fa il gioco, se serve. Con il solo mixer software (`ilb_mix`) la richiesta resta in
  `p.filter` (1 spento, 2 acceso): la esegue chi manda il suono all'hardware, e poi la azzera.
- Come l'editor: tempo frazionario, livello del mix (mix gain, master, "halve"), pan lineare (16 ± pan), separazione stereo OctaMED,
  limite di nota (nota + transpose tra 1 e 96, 1 solo per i campioni) e di periodo (57 per i campioni).
- **Eco** (Normal, Cross, SNES con filtro): serve una delay line in RAM (8 byte a frame). `ilb_echo_frames(&p, song, rate)` dice quanti
  frame vuole il brano (0 = niente eco); si dà il buffer con `ilb_set_echo_buffer(&p, buf, frames)` **prima** di `ilb_start`. Senza buffer
  il brano suona asciutto. Solo con il mixer software (con Paula non c'è eco).
- Strumenti: campioni a 8 bit, loop; gli strumenti sintetici (synth/hybrid OctaMED) suonano solo la prima forma d'onda.
- **Loop mobili** (`ILB_F_WAVE`, per ora li scrive il remix): la nota parte con il loop sulla prima finestra del campione, che poi
  ogni tot tick avanza di un passo fino al loop di riposo, senza ripartire. Sono 8 byte in più per strumento (vedi `ilb.h`). Li
  suonano `ilb.c`, i due player assembler e i driver Paula (che danno al canale solo il nuovo puntatore). Un player vecchio suona
  le finestre una volta, di seguito, e resta sull'ultima. I file senza il flag suonano come prima. Costo sul 68000 (CF 83, 4
  tracce hardware, `cyc000.py`): media 4,1% -> 4,5%, tick peggiore 12,5% -> 13,2%. `host/tests/make_wave_ilb.py` rende mobili i
  loop di un `.ilb` qualunque, e `make test` confronta così C e assembler. La parte in `ilb_paula_update` (C e 68020) non è
  ancora stata provata su una macchina o emulatore.
- Il mixer di serie è "come Paula": un campione per passo (l'interpolazione si chiede, vedi sopra), periodi interi: l'altezza può differire dall'editor fino a
  circa 0,5% sulle note molto acute.
- Loop del brano: `loop = 1` ricomincia; `p.loops` conta le volte che è arrivato in fondo.
- Il formato è alla versione 2 (record strumento da 28 byte, record brano da 48): i file della versione 1 vanno rifatti con `bake`.

## Player 68000 (Amiga 500)

**Quale player usare in un gioco** (deciso con l'utente il 25-12-2026): per un brano **ProTracker a 4 canali su un
A500** conviene **ptplayer**, anche quando il brano è fatto o convertito con IlaMED (che allora serve a scrivere il MOD):
fa lo stesso lavoro a circa il 40% del costo di questo player (1,9% del frame contro circa 4,7%) e ha già quello che
serve a un gioco (effetti sui canali della musica, volume generale, restituzione della macchina). Questo player serve
per quello che ProTracker non sa suonare: più di 4 tracce (fino a 8, mixate sui canali Paula), eco, gli effetti di
IlaMED (ritardo della nota, volumi fini, tempi sopra 255 BPM, loop che si spostano), più brani con gli stessi strumenti
in un file solo. I brani convertiti da VGM usano spesso quegli effetti: il MOD esportato li perde o li approssima, quindi
va sentito **suonato da ptplayer** prima di cambiare. Su un A1200 con fast RAM la differenza è sotto un punto del frame
(1,30% contro 0,46%), su un PiStorm non si vede. LSP costa ancora meno (0,64% dal vertical blank) ma non ha effetti
sonori né volume generale. Misure e dettagli: `amiga-port-lessons.md` §4 (repository delle note comuni dei port).

`ilb_play000.s` suona i brani di **8 tracce o meno** su un 68000 a 7 MHz, sui 4 canali Paula:

- la traccia t va sul canale t & 3. Un canale con **una sola traccia** la suona in hardware (nessun costo di CPU); un canale con
  **due tracce** le mixa in un anello in chip RAM che Paula ripete al **periodo di mixing** del brano. Un brano di 4 tracce non
  mixa niente, ma costa più di un player ProTracker: misurato su Amiberry A500 cycle-exact (`rink-a-dink.mod`, 25-12-2026)
  il 5,1% del frame contro l'1,9% di ptplayer 6.4, il quadro peggiore 35 righe. È il costo fisso di un player più generale
  (8 tracce, eco, volume generale, canali prestati agli effetti, effetti di IlaMED); i cicli contati con `cyc000.py` sullo
  stesso brano: `ilb0_tick` 3272 di media (il sequencer: `do_row` e `tick_fx`), `ilb0_hw` 1681, più i due avvii del timer B e
  l'ingresso dei tre interrupt. Le due scorciatoie del 25-12-2026 (prima: 3585 e 1919): `ilb0_hw` non riscrive periodo e
  volume di un canale quando vengono dagli stessi valori del tick prima (su questo brano 3,3 canali su 4), e `tick_fx` fa
  in poche istruzioni il tick di una voce senza comandi, senza ritardo, taglio, retrigger, invert loop e hold (3 voci su
  4). Su 7 brani del corpus (4-8 tracce, con e senza eco) il risparmio è di 700-1000 cicli a tick;
- il periodo di mixing si sceglie nel bake: `ilarender bake brano.med brano.ilb 11000` (Hz, predefinito 11015 = periodo 322;
  arrotondato a un periodo pari tra 124 e 510). Il player lo legge dal brano, o da `ilb0_init` con il flag 8;
- **eco** (se il brano lo ha e non lo si toglie con il flag 4): le tracce mandate all'eco si mixano in due flussi, sinistro (canale 0:
  tracce 0, 3, 4, 7) e destro (canale 1); le altre vanno sui canali 3 e 2, in hardware se sono sole. Normal e Cross come l'editor;
  **SNES senza il suo filtro a 8 tap** (un'eco semplice con il suo ritardo, feedback e livello). Senza eco il codice dell'eco non gira;
  assemblato con `-DILB0_NOECHO=1` non c'è nemmeno;
- non fa il pan (2E), la separazione stereo e il guadagno del brano: ogni canale Paula è a sinistra o a destra. Il livello dei
  canali mixati è dimezzato rispetto all'hardware, e i canali hardware dello stesso brano si abbassano allo stesso modo, così
  l'equilibrio fra le tracce resta quello dell'editor;
- gli effetti e il sequencer sono quelli di `ilb.c` (lo stesso risultato tick per tick).

```c
#include "ilb000.h"
static long ctx[ILB0_CTX_SIZE / 4];
if (ilb0_init(ctx, file, size, 0 /*brano*/, ILB0_LOOP, 0)) {    // file in chip RAM se una traccia suona in hardware
    unsigned long chip, other;
    ilb0_mem(ctx, &chip, &other);                               // 0, 0 se nessun canale è mixato
    ilb0_buffers(ctx, AllocMem(chip, MEMF_CHIP), AllocMem(other, 0));
    ilb0_install(ctx, 0 /*VBR*/, 0);                            // il gioco ha preso la macchina
    ...
    ilb0_master(ctx, 32);                                       // dissolvenze, 0..64
    ilb0_remove(ctx);
}
```

`ilb0_install` usa il timer A della CIA-B (il tick del brano, livello 6), il timer B (gli avvii dei campioni, come ptplayer) e
l'interrupt software di livello 1 (il mixing di un tick, a priorità bassa; il vecchio vettore resta in catena). Senza `ilb0_install`
si chiamano da sé `ilb0_hw` e `ilb0_tick` al timer, `ilb0_dmaon` dopo circa 800 tick dell'E-clock e `ilb0_setloop` dopo altri 576: vedi
l'intestazione di `ilb_play000.s`. Le chiamate prendono gli argomenti nei registri (d0-d1/a0-a1 si perdono).

Effetti del gioco su un canale della musica: `ilb0_lend(ctx, maschera)` presta i canali hardware indicati (bit 0-3), e il player
non li tocca più finché non si richiama con il bit a zero; da lì il canale torna alla musica alla sua prossima nota. Va chiamata
dallo stesso livello di interrupt di `ilb0_hw`, o con gli interrupt fermi.

Memoria: codice 8,4 KB (7,8 KB senza eco `-DILB0_NOECHO=1`, 7,2 KB senza eco né driver `-DILB0_NODRIVER=1`), contesto 1648 byte; con canali mixati, un anello di circa 2 KB in chip RAM per canale (a 11 kHz)
e 16 KB di tabella dei volumi; con l'eco, la linea di ritardo (8 bit, 2 × ritardo × frequenza di mixing).

CPU di un 68000 a 7,09 MHz con il mixing a 11 kHz, misurata con `host/tests/cyc000.py` su un quarto del corpus (Musashi,
**senza la contesa della chip RAM**: su un A500 vero, con lo schermo acceso, costa di più; manca ancora la misura su Amiberry A500):

| Brano | Media (mediana dei brani) | Media, brano più pesante | Tick peggiore (mediana) |
|---|---|---|---|
| 4 tracce, senza eco | 3% | 4% | 9% |
| 5-6 tracce | 13% | 25% | 29% |
| 7 tracce | 21% | 31% | 33% |
| 8 tracce | 31% | 57% | 48% |
| 4-6 tracce con eco | 39% | 58% | 56% |
| 7-8 tracce con eco | 43% | 69% | 70% |

Un canale con due tracce che suonano sempre costa circa il 13% (82 cicli a campione) a 11 kHz, e scende con la frequenza: a 8 kHz
(`bake ... 8000`) circa il 9%, a 7 kHz l'8%. Una voce a volume 0 non viene mixata: va solo avanti (se la riga 0 della tabella dei
volumi è tutta zero, come in quella del player). Il ciclo di mixing aggiunge la frazione del passo con `add.w` da un registro
indirizzi (4 cicli; il vecchio `add.l Dn,Dn` ne chiede 8, ma Musashi ne conta 6: rispetto a una macchina vera il guadagno del player
nuovo, misurato con Musashi, è per difetto). Il tick peggiore conta perché il mixing di un tick deve finire prima del tick dopo: se non ci riesce (il brano più il lavoro
del gioco agli interrupt superano il 100% in quel tick), Paula rilegge un pezzo vecchio dell'anello e i canali hardware ricevono lo
stato un tick prima: si sente un difetto. Il player non lo ripara: un brano così va mixato a una frequenza più bassa o alleggerito.

`ilarender a500 brano.ilb out.wav [brano] [secondi] [periodo] [canali]` fa sentire sul PC cosa suona un Amiga 500: il riferimento C
più una simulazione di Paula (DMA, ricariche, avvii col timer B).

## Verifiche

`sh host/tests/run.sh`: il file suonato dal player C contro il render dell'editor (correlazione dell'inviluppo),
`ilb_test` (formato, dedup di campioni e blocchi, file troncati rifiutati) e, se ci sono vamos e il toolchain Amiga, il player
assembler contro quello C su 20 secondi di un brano vero (uscite **identiche**, campione per campione).

Player 68000: `host/tests/ilb000_check.sh brano.ilb [brano] [tick] [periodo] [flag]` lo esegue su un 68000 sotto vamos contro il
riferimento C a ogni tick: voci, anelli, linee dell'eco e registri Paula scritti devono essere **identici**. `host/tests/cyc000.py`
conta i cicli (Musashi). Il driver `ilb0_install` e la temporizzazione dei DMA non sono ancora stati provati su Amiberry o su un A500.

## Brani già mixati letti dal disco (ILST, `.ilastream`)

Un brano già mixato in due canali alla frequenza di Paula (periodo 323 PAL / 326 NTSC, 10981 Hz), a 8 bit o a 4 bit (9 byte ogni 16
campioni). Il player non mixa: copia (8 bit) o decodifica (4 bit) i due lati in due anelli di `ILS_RING` byte in chip RAM, e due
canali di Paula li suonano da soli. Il file è in pezzi di 16 KB al massimo: dalla memoria, o letti dal disco in 4 slot mentre suona.
Si fa con IlaMED (**Export stream for games**, `ilarender stream`: `docs/MANUAL.md` 22b). Formato: `ils.h`. Viene dal port di
Chequered Flag (`docs/STREAM_DA_MAME.md`).

```c
static Ils s;                                                  // 144 byte, RAM qualunque
int8_t  *rings = AllocMem(2 * ILS_RING, MEMF_CHIP | MEMF_CLEAR);
int32_t *tab   = AllocMem(ILS_TAB_BYTES, 0);                   // 16 KB, solo per i file a 4 bit
ils_init(&s, rings, 0, 1, (volatile uint16_t *)0xdff000, tab); // sinistra sul canale 0, destra sull'1 (o 3 e 2)
ils_rate(&s, 71051 * 4, 0);                                    // cicli colore x 4 fra due ils_fill: vblank PAL; NTSC 239330, 1
                                                               // (o il tempo vero, prima di ogni ils_fill: s.cck4 = E-clock x 20)
ils_start(&s, file, file + body);                              // tutto in memoria (body = u32 a 36 del file)
...  ils_fill(&s);                                             // a ritmo fisso, da un interrupt; la prima almeno 1,1 ms dopo ils_start
ils_volume(&s, 40);  ils_stop(&s);
```

- **`ils_fill`** al primo giro scrive l'inizio negli anelli e accende Paula (che deve aver avuto i canali spenti per almeno 1,1 ms:
  li spegne `ils_start`); poi conta quanto Paula ha suonato dal giro prima (`cck4`, con il resto) e riempie gli anelli fino a un
  giro e 80 byte davanti a lei. Va chiamata a ritmo **fisso e noto**: con il vblank, almeno 20 volte al secondo (gli anelli sono di
  1 KB). Se `ils_rate` non corrisponde al ritmo vero, la scrittura scivola rispetto a Paula e prima o poi la raggiunge.
- **Il vblank non è sempre a 50 Hz**, anche quando `SysBase->VBlankFrequency` dice 50: sull'A1200 con PiStorm/Emu68, FamiOS e
  la scheda VideoCore il VERTB è arrivato a circa 57 e anche 70 volte al secondo (misurato il 23-12-2026). Con `cck4` fisso il
  player credeva che Paula avesse suonato più del vero e il brano andava avanti di corsa (sembrava a doppia velocità). Un gioco che
  ha in mano lo schermo PAL è a posto con il valore fisso; un programma che gira con il sistema deve passare il **tempo vero** fra
  due chiamate: prima di ogni `ils_fill`, `s.cck4 = (E-clock trascorso) x 20` (un tick di E-clock vale 5 cicli colore, in PAL e
  in NTSC). `ReadEClock` si può chiamare da un interrupt: lo fa `example_stream.c`. PAL o NTSC si legge dalla frequenza
  dell'E-clock (709379 / 715909 Hz), cioè l'orologio di Paula, non dal vblank. `ils_rate` resta il frame PAL: dice quanto avanti
  scrivere.
- **Un brano senza loop** finisce in silenzio; quando gli anelli sono tutti zero i canali si spengono e `s.state` diventa 3.
- **Dal disco**: `ils_start(&s, header, NULL)`; in memoria basta l'intestazione con la tabella dei pezzi (48 + 12 x pezzi byte).
  Il programma principale, una volta per frame, chiama `ils_poll(&r)` (`ils_read.c`), che tiene pieni i 4 slot del brano che suona
  (ognuno di `u32 a 44 del file` byte, 16 KB al massimo, in RAM qualunque):

  ```c
  IlsDos *d = ils_dos_open("musica.ilastream");               // ils_dos.c: un handle tutto suo
  IlsReader r;
  ils_reader_init(&r, &s, slots, slot_bytes, d);              // r.base: dove comincia il .ilastream, se è dentro un file più grande
  ...una volta per frame: ils_poll(&r);   ...alla fine, a suono fermo: ils_dos_close(d);
  ```

  Un pacchetto DOS alla volta (SendPkt, ACTION_SEEK solo quando serve, ACTION_READ), la risposta cercata con GetMsg nei frame dopo,
  senza mai aspettare. Se un pezzo non è arrivato in tempo il brano **aspetta in silenzio** (non salta) e `s.waits` lo conta; ogni
  `ils_start` è una generazione nuova, e gli slot del brano di prima non si suonano. Un'altra fonte (un file system proprio, una
  RAM disk) si collega scrivendo `ils_io_send` / `ils_io_done` al posto di `ils_dos.c`.
- **Il sistema deve girare accanto al gioco** mentre legge, e questo è compito del gioco: niente Forbid/Disable, l'interrupt dei
  dischi (livello 2: IDE, CIA-A; per alcuni controller il 6) lasciato al sistema, il task del gioco a una priorità che lascia tempo
  al file system. Chequered Flag lo fa così (`int/strm.i` di quel port): Permit, livello 2 restituito al sistema, la tastiera della
  CIA-A spenta (il gioco legge i tasti da sé), un input handler a priorità 100 che mangia gli eventi, il task a priorità 1, il livello
  3 tenuto dal gioco; all'uscita si aspetta il pacchetto in volo (`ils_dos_close`). Lì costava circa 2 fps su 47 (un pezzo da 16 KB,
  2-3 vblank, da un'immagine RDB sull'IDE di un A1200 in FS-UAE), e un brano aspettava 0,1-0,25 s il primo pezzo.
- **Trappola** (da Chequered Flag, codice in assembler): `Seek` e `Read` di dos.library non conservano a0-a1; un puntatore tenuto lì
  fra le chiamate faceva perdere i pezzi a tutti i brani tranne il primo. In C il compilatore ne tiene conto.
- **Assembler**: `ils_play.s` ha le stesse chiamate (argomenti sullo stack, C-callable), e lavora sulla stessa struttura `Ils`, così
  `ils_read.c` va bene con tutti e due. `vasmm68k_mot -Fhunk -m68020 -o ils_play.o ils_play.s`. Il decoder a 4 bit legge `tab`
  (per ogni passo, i due nibble di un byte già moltiplicati), che `ils_init` costruisce.
- **CPU e memoria**: codice 1,3 KB (asm); contesto 144 byte; 2 KB di chip RAM; 16 KB di tabella per i 4 bit; dal disco 4 slot (64 KB).
  Non c'è mixaggio: a 8 bit una copia di 220 byte per lato a frame, a 4 bit la decodifica degli stessi (2 somme e una lettura di
  tabella ogni 2 campioni). Cicli non ancora misurati.

### Caricare altro e far parlare mentre la musica suona

Dopo la 0.68 il gioco può **caricare i suoi file** (livelli, grafica) mentre il brano arriva dal disco, e **far parlare** una voce
sui due canali liberi mentre la musica suona. Le letture sono tutte del disco condiviso **`IlsDisk`** (`ils_read.c`): **una sola
lettura alla volta** per tutto il disco, perché il disco fa comunque una cosa alla volta, e una scelta fatta a ogni risposta:

1. un lettore di stream (musica o parlato) che ha uno **slot libero** passa per primo; se ce l'hanno tutti e due, passa
   quello con meno pezzi già letti;
2. se nessuno stream ha bisogno, il primo caricamento della coda legge il suo **pezzo** successivo (`chunk`, 16 KB di serie).

Uno stream chiede solo quando ha uno slot libero, cioè uno ogni 1,3 s per la musica a 4 bit: non può prendersi tutto il disco, e
il gioco prende il resto. La musica, con tre pezzi letti davanti (circa 4 s a 4 bit), aspetta al massimo un pezzo del gioco;
il pezzo va quindi scelto in modo che il disco lo legga in molto meno di 4 s (16 KB: 40 ms su un disco rigido, quasi 1 s su un
floppy).

```c
IlsDisk disk;
IlsLoad lv;                                                    // un caricamento: il gioco lo tiene finché state non è 1
ils_disk_init(&disk, &r_musica, &r_voce, 16384);               // i lettori di ils_reader_init (NULL se non c'è), chunk
...una volta per frame, al posto di ogni ils_poll:   ils_disk_poll(&disk);
ils_load_begin(&disk, &lv, io, offset, buffer, byte);          // in coda; io: ils_dos_open del file del gioco
if (lv.state == 0) ...arrivato   (1 in corso, -1 fallito: lv.got byte arrivati)
while (!ils_load_cancel(&disk, &lv)) ils_disk_poll(&disk);     // annullare: 0 = un pezzo sta ancora arrivando nel buffer
```

- **Più caricamenti** si mettono in coda (uno dopo l'altro, nell'ordine). Un `IlsLoad` non si riusa finché `state` è 1.
- **Un file solo o tanti**: ogni caricamento ha il suo `io`. Può essere lo stesso handle di uno stream (un unico file che contiene
  tutto, con `r.base` per lo stream): con una lettura alla volta `ils_dos.c` sa sempre dov'è rimasto, e fa un seek solo quando serve.
- **Le letture del gioco passano tutte di qui.** Un `Read()` di dos.library fatto dal gioco sullo stesso disco non aspetta il suo
  turno: blocca il task finché finisce, e intanto nessuno fa `ils_disk_poll`.
- **Una volta per frame** basta per gli stream; un caricamento ne risente, perché la risposta si vede solo al giro dopo (sotto,
  266 KB/s da un disco da 400). Con una schermata di caricamento si può chiamare `ils_disk_poll` più spesso, o usare pezzi più grandi.

**Il parlato** è un `.ilastream` **mono** (`ilarender speech voce.wav voce.ilastream [4|8] [Hz] [byte del pezzo]`: un WAV a 16
bit, mono o stereo, a qualunque frequenza; di serie 4 bit, 8007 Hz (periodo 443), pezzi di 4 KB). Un lato solo, la frequenza
scritta nell'intestazione (periodo PAL e NTSC), suonato una volta. È la versione 2 del formato con il flag `ILS_F_MONO`: i player
fino alla 0.68 lo rifiutano invece di suonarlo come due lati. Lo suona un **secondo contesto** `Ils`, con lo stesso server di
vertical blank della musica:

```c
static Ils voce;                                               // 144 byte
int8_t *ring = AllocMem(ILS_RING, MEMF_CHIP | MEMF_CLEAR);     // mono: un anello solo, 1 KB
ils_init(&voce, ring, 3, 2, custom, tab);                      // canali 3 (sinistra) e 2 (destra) sullo stesso anello: al centro
                                                               // (3, 3: un canale solo, e la voce esce da un lato)
...nel server:   ils_fill(&musica); ils_fill(&voce);           // (cck4 vero a tutti e due)
...per dire una frase:
Disable(); ils_rate(&voce, 71051 * 4, ntsc); ils_start(&voce, intestazione, NULL); Enable();
...finisce da sola: voce.state == 3, i suoi canali spenti.     ils_volume(&musica, 40) per abbassare la musica intanto
```

- Paula manda i canali 0 e 3 a sinistra, 1 e 2 a destra: un canale solo è tutto da un lato. Due canali sullo stesso anello, accesi
  insieme, danno la voce al centro senza costare niente in più (il player scrive un anello solo); restano però senza canali gli
  effetti del gioco.
- `tab` (16 KB) è la stessa per i due contesti. `ils_init` la riscrive uguale: meglio chiamarla per tutti e due prima di accendere il server.
- **`ils_start` a brano acceso**: con gli interrupt fermi (Disable/Enable: `ils_start` scrive solo qualche campo), o dal livello del fill, così il
  fill non vede una partenza a metà; e dopo `ils_rate`, che dice quanto scrivere avanti (un server che mette in `cck4` il tempo vero
  lo cambia a ogni frame). Il pezzo che manca all'inizio è silenzio, come per la musica.
- **Novità per tutti i brani**: `ils_start` lascia spenti i canali per **un fill intero** (stato 4, poi 1), il tempo che serve a
  Paula per vederli spenti (1,1 ms; `amiga-port-lessons.md`, il riavvio di Paula). Prima toccava al chiamante non chiamare `ils_fill`
  subito dopo: una frase che parte in un momento qualunque del frame sarebbe caduta meno di 1,1 ms prima del fill circa una volta su
  18 (calcolato, con il fill a 50 Hz; non osservato). Costa un frame di ritardo all'avvio. Un lettore proprio del gioco (al posto di
  `ils_read.c`) deve leggere anche nello stato 4, oltre che nell'1 e nel 2.
- Una frase dalla memoria (body non NULL) va bene lo stesso; il disco serve solo se è lunga.

**Quanto chiede al disco** (calcolato; fill a 50 Hz):

| Stream | Byte al secondo | Un pezzo | Quanto suona un pezzo |
|---|---|---|---|
| Musica, 4 bit (10981 Hz, due lati) | 12354 | 16380 byte | 1,33 s |
| Musica, 8 bit | 21962 | 16384 | 0,75 s |
| Parlato, 4 bit, 8007 Hz | 4504 | 4095 | 0,91 s |
| Parlato, 8 bit, 8007 Hz | 8007 | 4096 | 0,51 s |
| Parlato, 4 bit, 5499 Hz (`ilarender speech ... 4 5500`) | 3093 | 4095 | 1,32 s |

Anello: 1 KB per lato, 93 ms a 10981 Hz (128 ms a 8 kHz), riscritto a ogni fill. Slot: 4 pezzi per stream; uno è quello che
suona, quindi davanti ce ne sono 3: circa 4 s alla musica a 4 bit, 2,2 s a quella a 8 bit, 2,7 s al parlato a 4 bit.
Memoria del parlato: contesto 144 byte, anello 1 KB in chip RAM, 4 slot da 4 KB (16 KB), l'intestazione della frase.

**Prova sul PC** (`ils_test -mix`, in `make test`): la musica a 4 bit dal disco, una frase di 2,5 s ridetta 0,2 s dopo la fine
(parlato quasi continuo, molto più di un gioco), e due caricamenti di seguito (360 KB l'uno sul disco rigido, 200 sul disco lento, 30
sul floppy; uno non multiplo del pezzo), uno annullato in coda e uno annullato mentre un suo pezzo arriva.
Il disco è **simulato**: i KB/s, i ms per comando e per seek sono ipotesi, non misure (il disco rigido è più o meno quello di
Chequered Flag, 16 KB in 2-3 frame).

| Disco simulato | Pezzo del gioco | Caricamento | Attese della musica dopo l'avvio | Frasi in ritardo | Partenza di una frase (media / max) |
|---|---|---|---|---|---|
| 400 KB/s, seek 12 ms: il gioco da solo | 16 KB | 266 KB/s | – | – | – |
| ... con la musica | 16 KB | 255 KB/s | 0 | – | – |
| ... musica e parlato | 4 KB | 176 KB/s | 0 | 0 su 9 | 3,0 / 3 frame |
| ... musica e parlato | 16 KB | 248 KB/s | 0 | 0 su 9 | 3,2 / 5 frame |
| ... musica e parlato | 64 KB | 328 KB/s | 0 | 0 su 9 | 3,7 / 8 frame |
| ... musica a 8 bit e parlato | 16 KB | 237 KB/s | 0 | 0 su 9 | 3,2 / 5 frame |
| 100 KB/s, seek 20 ms: il gioco da solo | 16 KB | 88 KB/s | – | – | – |
| ... con la musica | 16 KB | 72 KB/s | 0 | – | – |
| ... musica e parlato | 16 KB | 67 KB/s | 0 | 0 su 9 | 6,1 / 13 frame |
| ... musica a 8 bit e parlato | 16 KB | 56 KB/s | 0 | 0 su 9 | 8,3 / 13 frame |
| 20 KB/s, seek 120 ms (come un floppy): il gioco da solo | 16 KB | 18 KB/s | – | – | – |
| ... con la musica | 16 KB | 4 KB/s | 0 | – | – |
| ... musica e parlato | 16 KB | circa 1 KB/s, non finisce | 0 | 0 su 8 | 27,6 / 42 frame |
| ... musica a 8 bit e parlato | 16 KB | 0 | 518 | 6 su 6 | – |

Da un disco rigido la musica e la voce non aspettano mai, e il gioco carica a 250 KB/s circa: più di metà del disco simulato.
Il costo maggiore viene dal leggere solo una volta per frame. Un pezzo più grande carica più in fretta ma ritarda la partenza di una
frase (fino a 8 frame con 64 KB). Da un floppy la musica a 4 bit da sola prende già due terzi del disco; con il parlato non
resta niente per il gioco, e la musica a 8 bit non ci sta. Lì musica e voce vanno in memoria, o si carica a musica ferma.

**Verifiche**: `host/tests/ils_test.c` (in `make test`) scrive un brano inventato a 4 e 8 bit, lo rilegge e lo fa suonare al player
C con una Paula simulata (dalla memoria, dal disco con letture subito o lente, un brano nuovo avviato a slot pieni); quello che Paula
suona deve essere il brano, con al più dei silenzi dove un pezzo era in ritardo. `host/tests/ils_asm_check.sh` confronta sotto vamos
il player 68020 con quello C, fill per fill (anelli, registri di Paula, contesto), anche sui file mono del parlato (4 e 8 bit,
dalla memoria, dal disco, NTSC, ripartito mentre parla), e compila `example_stream.c` con tutti e due. `ils_test` prova anche il
parlato da solo (scritto, riletto, suonato dalla memoria e dal disco: il player mono non tocca il secondo anello) e il disco condiviso
(sopra: byte caricati identici, nessuna scrittura oltre il buffer, l'annullamento). `example_stream tune.ilastream speech=voce.ilastream
load=file` fa lo stesso su AmigaOS: la musica dal disco, una frase ogni volta che finisce la precedente (1 s dopo) e il file
caricato di continuo; alla fine dice le attese e i KB/s dei caricamenti. **Sull'A1200 vero** (PiStorm/Emu68, 23-12-2026), il
brano 00 di SRW4 a 4 bit dal disco con una frase a 4 bit e 8 kHz ripetuta sui canali 3 e 2, sentita al centro: in 21 s (player
68020) e in 36 s (player C, con un file da 1,5 MB ricaricato di continuo) nessuna lettura fallita; la musica ha aspettato 1-2
volte (l'avvio), la voce 3 vblank all'inizio di ogni frase; i caricamenti sono andati a 2274 KB/s accanto ai due stream.
**Sull'A1200 vero** (PiStorm/Emu68, FamiOS, 23-12-2026) `example_stream` ha suonato il brano 00 di SRW4 (68,7 s, 830 KB a 4 bit,
1475 KB a 8) dal disco, con tutti e due i player, alla velocità giusta all'ascolto: nessuna lettura fallita; le sole attese sono le
2-3 dell'avvio (40-60 ms di silenzio prima del primo pezzo). Anche un brano senza loop, dalla memoria e dal disco, finisce da
solo. Le prove hanno fatto correggere l'esempio: il tempo vero dall'E-clock (sopra) e il Ctrl-C, che restava acceso e faceva uscire
la `printf` di libnix prima delle `FreeMem`. Non provati: Amiberry e un Amiga senza acceleratore (i cicli non sono misurati).
