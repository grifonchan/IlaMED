# IlaMED – Chip supportati

File generato a ogni build da `tools/chipdoc.py`: non modificarlo a mano. I chip, le voci e il supporto
vengono dal codice; macchine, conversione e limiti da `tools/chipdoc.ini`.

- **VGM ascolto**: il VGM Editor suona il chip (anche due uguali sulla stessa scheda).
- **VGM conversione**: le parti del chip finiscono nel modulo (**To module...** / **Module...**).
- **Chip Lab**: *suona dal vivo* = patch da modificare e suonare; *solo codec* = dà a un sample il suono del chip.
- **Voci**: quelle dello strumento IlaMED, non sempre tutte quelle del chip vero.

## Yamaha FM

| Chip | Tipo | Voci | Macchine tipiche | VGM ascolto | VGM conversione | Chip Lab | Limiti |
|---|---|---|---|---|---|---|---|
| YM2413 | OPLL, FM 2-op | 9 | Sega Master System (Giappone), MSX | sì | sì: i suoi registri tradotti in quelli di uno YM3812, con gli strumenti fissi del chip (o del VRC7) | no | in conversione mancano il suo convertitore d'uscita a 9 bit e lo smorzamento prima di una nota ribattuta |
| YM2612 | OPN2 6ch 4-op FM + DAC | 6 | Sega Mega Drive, Sega System C2 | sì | sì, anche il DAC | suona dal vivo, 6 voci | modo speciale del canale 3 approssimato nel modulo |
| YM2151 | OPM 8ch 4-op FM | 8 | Capcom CPS1, Sega System 16, Sharp X68000, arcade Konami | sì | sì | suona dal vivo, 8 voci | — |
| YM2203 | OPN 3ch FM + 3ch SSG | 6 | molte schede arcade anni '80, NEC PC-88 | sì | sì, FM e SSG | suona dal vivo, 3 voci | modo speciale del canale 3 approssimato nel modulo |
| YM2608 | OPNA 6 canali FM + 3 SSG + batteria + ADPCM | 9 | NEC PC-8801 e PC-9801 | sì: FM, SSG e ADPCM; la batteria no | parziale: FM, SSG e ADPCM (un sample per suono, preso dal chip) | no | batteria interna né suonata né convertita (i suoi sei suoni stanno in una ROM di 8 KB dentro il chip, che nel VGM non c'è); la RAM dell'ADPCM riscritta durante il brano si converte com'è alla fine; l'ADPCM alimentato dalla CPU (registro 8 durante la riproduzione) non si converte |
| YM2610 | OPNB FM + SSG + ADPCM-A/B | 14 | SNK Neo Geo, arcade Taito | sì | sì: FM, SSG, ADPCM-A e B | suona dal vivo, 4 voci | YM2610B: 2 canali FM probabilmente persi (da verificare, vedi in fondo); modo speciale del canale 3 approssimato nel modulo |
| YM3812 | OPL2 9ch 2-op FM | 9 | arcade Toaplan, Data East; schede AdLib e Sound Blaster | sì | sì, anche la modalità ritmica | suona dal vivo, 9 voci | — |
| YM3526 | OPL 9 canali 2-op FM | 9 | arcade anni '80 (Bubble Bobble, Terra Cresta) | sì | sì, come YM3812 | no (c'è lo YM3812) | suonato con il core dello YM3812 |
| Y8950 | OPL con ADPCM | 9 | MSX-Audio | sì | sì: FM come YM3812, ADPCM come sample | no | l'ADPCM alimentato dalla CPU (senza ROM/RAM dei campioni) non si converte |
| YMF262 | OPL3, FM | 18 | Sound Blaster Pro 2 e 16 | sì | sì: i due banchi come due YM3812, con le 8 forme d'onda, i 4 operatori e lo stereo | no | un OPL3 insieme a un altro OPL nello stesso file: si converte solo l'altro (o solo l'OPL3, se l'altro è un YM2413) |
| YMF278B | OPL4, FM e 24 voci wavetable | 42 | MSX (MoonSound), arcade Psikyo (Strikers 1945, Gunbird 2), Fuuki FG-3 | sì | sì: le 24 voci wavetable (ogni wave è il suono del chip, con il suo inviluppo, alla prima nota che la usa) e la parte FM, convertita come un OPL3 | no | la parte FM di un secondo OPL4, o di un OPL4 accanto a un altro OPL, non si converte; i brani MSX che usano la ROM della MoonSound (yrw801), che nel VGM non c'è, suonano e si convertono senza quei campioni; la RAM riscritta durante il brano si converte com'è alla fine |

## PSG

| Chip | Tipo | Voci | Macchine tipiche | VGM ascolto | VGM conversione | Chip Lab | Limiti |
|---|---|---|---|---|---|---|---|
| SN76489 | DCSG 3 tone + noise | 4 | Sega Master System e Game Gear, BBC Micro, arcade Sega | sì | sì, con lo stereo del Game Gear | suona dal vivo, 3 voci | — |
| AY-3-8910 | PSG 3 tone + noise + env | 3 | MSX, ZX Spectrum 128, Amstrad CPC, molte schede arcade | sì | sì | suona dal vivo, 3 voci | inviluppi hardware ripetuti molto velocemente: nel modulo resta il volume medio |
| NES | APU (2A03): 2 impulsi, triangolo, rumore, DMC; e il canale d'onda del Famicom Disk System | 6 | Nintendo NES / Famicom, Famicom Disk System | sì | sì: impulsi, triangolo e onda FDS come onde di 32 passi (strumenti K051649) con inviluppi e sweep come volumi e altezze; rumore e DMC come campioni presi dal chip | no | i campioni scritti direttamente in $4011 (voci, batteria PCM) si sentono ma non si convertono; la modulazione FDS veloce (a frequenza audio) diventa solo vibrato; il mixer non lineare del NES non passa nel modulo (livelli fissi per canale: con molto DMC il modulo esce fino a 3 dB più forte); il passa-basso dell'FDS non c'è nel modulo (più acuto); dei chip delle cartucce il VGM ha solo il VRC7 e il Sunsoft 5B, come YM2413 e AY8910 (VRC6, MMC5 e N163 non li prevede); un secondo APU non è stato provato |
| GameBoy | APU: 2 onde quadre (la prima con lo sweep), 1 canale d'onda a 32 passi di 4 bit, rumore | 4 | Nintendo Game Boy, Game Boy Color | sì | sì: le quadre e il canale d'onda come voci d'onda dello SCC (K051649), una forma nuova a ogni RAM d'onda nuova; inviluppi e volumi come volumi, sweep e vibrati come altezze, NR51 come pan; il rumore come campioni presi dal chip, uno per impostazione di NR43; la RAM d'onda riscritta ogni pochi ms (campioni suonati dal driver) come campioni presi dal chip, uno per pezzo | no | i colpi della componente continua (DAC acceso e spento, NR51 che sposta un DAC fermo) non passano nel modulo; il rumore molto acuto (NR43 0x00-0x08) è 3-6 dB sotto libvgm, che non filtra quello che sta sopra i 22 kHz; stranezze del DMG (RAM d'onda corrotta al retrigger, lettura della RAM d'onda mentre suona) non riprodotte |

## Wavetable

| Chip | Tipo | Voci | Macchine tipiche | VGM ascolto | VGM conversione | Chip Lab | Limiti |
|---|---|---|---|---|---|---|---|
| K051649 | Konami SCC 5-voice wavetable | 5 | cartucce MSX e arcade Konami | sì | sì | suona dal vivo, 5 voci | — |
| HuC6280 | PSG a onde di 32 passi (5 bit), DDA, rumore, LFO | 6 | NEC PC Engine / TurboGrafx-16, SuperGrafx, la parte PSG dei giochi CD-ROM² | sì | sì: ogni onda scritta dal driver è uno strumento a onda (come lo SCC); volume e bilanciamento seguiti con volume e pan; i suoni in DDA (batteria e voci campionate scritte dalla CPU, anche con i DAC stream del VGM) e il rumore dei canali 5-6 sono campioni presi dal chip | no | l'LFO (canale 2 che modula il canale 1) si converte come vibrato solo se lento; l'ADPCM e il CD audio dei giochi CD-ROM² non sono nei VGM PSG e non si sentono |
| NamcoWSG | Namco 8-voice wavetable | 8 | arcade Namco (Pac-Man, Galaga, Dig Dug, Bosconian; con il 15XX: Mappy, Grobda, Super Pac-Man) | sì, da registrazioni di MAME (tools/wsg/capture.sh: comando 0xD8 di IlaMED, il chip non è nei VGM) | sì, una traccia per voce; la voce di Grobda (scritture di fase) in campioni PCM, uno per frase | suona dal vivo, 8 voci | le onde vengono dalla PROM del gioco (Chip Lab: «ROM waves...» dallo zip di MAME); i rumori del 54XX e la voce del 52XX sono chip a parte (sotto) |

## PCM / ADPCM

| Chip | Tipo | Voci | Macchine tipiche | VGM ascolto | VGM conversione | Chip Lab | Limiti |
|---|---|---|---|---|---|---|---|
| SegaPCM | Sega 16-voice 8-bit PCM | 16 | arcade Sega (Out Run, X e Y Board) | sì | sì, campioni dal VGM | solo codec | — |
| MSM6295 | OKI 4-voice ADPCM | 4 | Capcom CPS1 e molte schede arcade | sì | sì, campioni dal VGM | solo codec | — |
| QSound | Capcom QSound 16-voice PCM | 16 | Capcom CPS2 | sì | sì, campioni dal VGM | solo codec | per il suono fedele serve la ROM DSP (opzionale); l'eco del DSP non passa nel modulo |
| K007232 | Konami 2-voice 7-bit PCM | 2 | arcade Konami (Chequered Flag) | sì | sì, una traccia per voce; la voce di Grobda (scritture di fase) in campioni PCM, uno per frase | solo codec | serve un VGM 1.72 con i campioni dentro |
| OKIM6258 | OKI MSM6258, una voce ADPCM a 4 bit | 1 | Sharp X68000 (accanto allo YM2151) | i dati arrivano quasi sempre dai flussi DAC (comandi 0x90-0x95), che IlaMED trasforma nelle scritture al chip mentre il brano suona | sì: ogni frase (dal play allo stop, o da un nuovo inizio del flusso) è un campione decodificato dai dati, uno solo per le frasi uguali, con il pan e i cambi di frequenza come altezza | no | il decodificatore è quello della scheda tecnica, senza il ritorno verso lo zero di XM6 e libvgm (sotto i 150 Hz i due differiscono); l'ADPCM a 3 bit non c'è (come in libvgm) |
| Namco52XX | Namco 52XX, campioni a 4 bit (voce) | 1 | arcade Namco: Bosconian, Pole Position | sì, da registrazioni di MAME (tools/wsg/capture.sh: comando 0xD9 di IlaMED e la ROM dei campioni del gioco, blocco 0xBE); i campioni li decodifica IlaMED | sì, un campione per numero di campione | no | il programma interno del chip (un MCU Fujitsu) non è emulato: si suona quello che fa (tabella, nibble basso prima, 4000 Hz, filtro della scheda), trovato confrontando MAME con la ROM |
| Namco54XX | Namco 54XX, rumori (esplosioni, spari) | 3 | arcade Namco: Galaga, Bosconian, Xevious | sì: i suoi suoni sono registrati da MAME (tools/wsg/capture.sh, un suono per comando, blocco 0xBF) e risuonati ai suoi comandi (comando 0xDA) | sì, un campione per suono registrato | no | non è un'emulazione: un MCU con filtri analogici, niente da leggere da una ROM; i parametri cambiati mentre un suono suona (Pole Position, freni e motore) non si seguono |
| C140 | Namco C140, 24 voci di campioni a 8 bit lineari o mu-law; e l'ASIC 219 (16 voci, anche rumore) | 24 | arcade Namco System 2 e System 21 (accanto allo YM2151); NA-1 e NA-2 (ASIC 219) | sì, come libvgm e MAME: i tre tipi di banco della scheda (intestazione 0x96) | sì: ogni campione (banco, inizio, fine, loop, lineare o mu-law) diventa uno strumento sample; volume sinistro e destro come volume e pan, la frequenza come altezza | no | il rumore dell'ASIC 219 si sente ma non diventa uno strumento del modulo |

## Commodore 64

| Chip | Tipo | Voci | Macchine tipiche | VGM ascolto | VGM conversione | Chip Lab | Limiti |
|---|---|---|---|---|---|---|---|
| SID | MOS 6581/8580 3 voices + filter | 3 | Commodore 64 | sì, da file .sid | sì | suona dal vivo, 3 voci | solo PSID (no RSID, no MUS); il terzo SID non si sente; nel Chip Lab i parametri non hanno un editor |

## Riconosciuti ma non supportati

Questi chip non si sentono e non vengono convertiti: i loro comandi restano nel file VGM e il messaggio
della conversione li elenca. I chip che non compaiono in questa pagina non vengono nemmeno nominati.

| Chip | Tipo | Macchine tipiche | Note |
|---|---|---|---|
| RF5C68 | PCM | Sega System 18 e 32, FM Towns | — |
| YMF271 | OPX, FM e PCM | arcade Seibu e Jaleco | — |
| YMZ280B | PCM / ADPCM | arcade Cave | — |
| RF5C164 | PCM | Sega Mega-CD | — |
| PWM | PWM | Sega 32X | — |
| MultiPCM | PCM | Sega Model 1, System Multi 32 | — |
| uPD7759 | ADPCM | Sega System 16B, arcade Konami | — |
| K054539 | PCM | arcade Konami (Mystic Warriors, Konami GX) | — |
| K053260 | PCM / ADPCM | arcade Konami (The Simpsons) | — |
| Pokey | PSG | computer Atari a 8 bit, arcade Atari | — |
| WonderSwan | wavetable | Bandai WonderSwan | — |
| SAA1099 | PSG | SAM Coupé, Creative Music System | — |
| C352 | PCM | Namco System 22 | — |
| GA20 | PCM | arcade Irem (M92) | — |

## Da verificare e formati non letti

- **YM2610B (da verificare)**: i VGM di questa variante (6 canali FM) probabilmente perdono 2 canali FM
  all'ascolto. `core/vgm/vgm.c` salva il flag (`flags2610b`) ma nessuno lo legge, e
  `core/chips/chip_ymfm.cpp` crea solo il core `ymfm::ym2610`, che ha 4 canali FM.
- **NSF** (musica del NES) non è supportato: non viene aperto. L'APU del NES si ascolta e si converte dai VGM.
