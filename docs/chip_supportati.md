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
| YM2608 | OPNA 6 canali FM + 3 SSG + batteria + ADPCM | 9 | NEC PC-8801 e PC-9801 | sì | parziale: FM e SSG | no | batteria interna (serve una ROM del chip) e canale ADPCM né suonati né convertiti |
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

## Wavetable

| Chip | Tipo | Voci | Macchine tipiche | VGM ascolto | VGM conversione | Chip Lab | Limiti |
|---|---|---|---|---|---|---|---|
| K051649 | Konami SCC 5-voice wavetable | 5 | cartucce MSX e arcade Konami | sì | sì | suona dal vivo, 5 voci | — |
| NamcoWSG | Namco 8-voice wavetable | 8 | arcade Namco (Pac-Man, Galaga) | no | no | suona dal vivo, 8 voci | non è un chip dei file VGM: solo Chip Lab |

## PCM / ADPCM

| Chip | Tipo | Voci | Macchine tipiche | VGM ascolto | VGM conversione | Chip Lab | Limiti |
|---|---|---|---|---|---|---|---|
| SegaPCM | Sega 16-voice 8-bit PCM | 16 | arcade Sega (Out Run, X e Y Board) | sì | sì, campioni dal VGM | solo codec | — |
| MSM6295 | OKI 4-voice ADPCM | 4 | Capcom CPS1 e molte schede arcade | sì | sì, campioni dal VGM | solo codec | — |
| QSound | Capcom QSound 16-voice PCM | 16 | Capcom CPS2 | sì | sì, campioni dal VGM | solo codec | per il suono fedele serve la ROM DSP (opzionale); l'eco del DSP non passa nel modulo |
| K007232 | Konami 2-voice 7-bit PCM | 2 | arcade Konami (Chequered Flag) | sì | sì, una traccia per voce | solo codec | serve un VGM 1.72 con i campioni dentro |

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
| Game Boy | PSG e wavetable | Nintendo Game Boy | — |
| NES | APU (2A03) | Nintendo NES / Famicom | — |
| MultiPCM | PCM | Sega Model 1, System Multi 32 | — |
| uPD7759 | ADPCM | Sega System 16B, arcade Konami | — |
| OKIM6258 | ADPCM | Sharp X68000 | — |
| K054539 | PCM | arcade Konami (Mystic Warriors, Konami GX) | — |
| HuC6280 | wavetable | NEC PC Engine / TurboGrafx-16 | — |
| C140 | PCM | Namco System 2 e 21 | — |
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
- **NSF** (musica del NES) non è supportato: non viene aperto, e l'APU del NES non è emulata.
