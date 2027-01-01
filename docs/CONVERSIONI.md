# Convertire musica di chip in moduli: guida di lavoro

Quello che abbiamo imparato convertendo VGM e SID in moduli IlaMED, ILBK e MOD. È per chi lavora al codice o prepara le
musiche di un gioco; i comandi per l'utente sono in `MANUAL.md` (sezioni 10-12, 22, 22b). Ogni regola viene da un difetto vero, sentito
o misurato. Le lezioni nuove si aggiungono qui.

## 1. Prima di iniziare: quattro domande

1. **Su che macchina gira?** A500 (68000): 4 canali Paula, accordi premixati, 50-130 KB a brano. AGA: lo stesso
   modulo a 4 canali; le 5-7 tracce mixate dal player sono state provate e bocciate (sezione 2b). Mixare 8 tracce con un
   68000 costa l'84-107% della CPU; un modulo compatto a 4 canali il 4-5%.
2. **Quanta memoria c'è davvero?** Conta il *gruppo* di brani che il gioco tiene insieme (livello, inizio, fine, riepilogo), con
   l'arrotondamento e il margine del suo caricatore, non il singolo file.
3. **Il gioco usa un canale per gli effetti?** Su quello va la parte che torna più presto, spesso il basso.
4. **Che formato?** Per i giochi ILBK (più piccolo, ha tutti i volumi). Il MOD serve ad ascoltare o per altri programmi.

### Volume dell'intestazione (0x7C), dal 25-12-2026

Il byte 0x7C dei VGM 1.60 e successivi è il volume del file: 2^(n/32), n con segno (0xC1 = -63), 0,188 dB per unità. Chi
registra lo mette dove un chip esce basso (Gimmick!, 50 = +9,4 dB, per il Sunsoft 5B). IlaMED lo applica dal 25-12-2026
(`header_gain` in `vgmplay.c`), a ogni chip, nell'ascolto e nella conversione: prima no, per scelta, e i brani che lo
hanno suonavano fino a 12 dB lontani da `vgm2wav` (chiesto dall'utente). Lo hanno circa il 6% dei brani NES (quasi tutti
con un chip in più). **Saturazione**: su 60 brani presi fra quelli con il valore più alto, 6 toccano il massimo, e i due
che lo fanno davvero (Slam Dunk, YM2610, 0,11% dei campioni; Jim Power, YM2612 + YM3812, 0,007%) erano già più forti di
libvgm di 6 e 4,9 dB: è la taratura di quei chip, non il volume del file. Il modulo ha margine (Gimmick: picco -10 dB).

### Volumi dell'intestazione estesa e YM2203 (31-12-2026)

- **Il volume 0x7C si legge a ogni versione**, come libvgm (basta che l'intestazione ci arrivi): 8238 file di VGMRips sotto la
  1.60 lo hanno. Ginga NinkyouDen (1.51, 80) era -15,2 dB contro `vgm2wav`, 3 Count Bout (18) -3,3: ora 0.
- **I volumi dell'intestazione estesa valgono per ogni chip** (`xhdr_factor`, come `GetChipVolume` di libvgm; prima solo il
  K007232): 10798 file su 74697. Il chip ha il numero di libvgm (l'ordine dei clock), bit 7 = la parte accoppiata, cioè l'SSG di
  YM2203 / YM2608 / YM2610; bit 15 del valore = relativo (0x100 = 1), altrimenti assoluto sulla scala di libvgm. **Contano anche
  nella stima del livello complessivo**: Slam Dunk (YM2610, SSG a 2,5x) passava 0x300 e libvgm dimezza tutto il brano. IlaMED no:
  +6,0 dB e saturazione fino al 2,2% su tutti i 15 brani, ora 0,0. Neo Turf Masters da +5,6 a -0,3, Diet Go Go da +5,7 a -0,3,
  Sorcerian (AY a 2x) da +6,0 a +0,5.
- **L'SSG degli OPN ha un guadagno suo** (`chip_set_part_gain`, parte 1): libvgm lo suona come un dispositivo a parte.
  Il volume della parte principale va solo all'FM.
- **YM2203: l'FM usciva 5,9 dB sotto libvgm** da sempre (la riga di mix era quella del primo commit), l'SSG esatto. Si vede
  togliendo dal file una parte: senza le scritture di volume dell'SSG (registri 8-10) resta l'FM, senza i key-on (0x28) l'SSG.
  Super Othello, Ark Area, Butasan, Witch, Extermination -5,9 -> +0,2; Terra Cresta, solo SSG, 0,0 prima e dopo. I moduli
  seguono (modulo contro chip entro ±0,8 dB; Super Othello +6 dB nel modulo).
- **OKIM6295 7,3 dB sotto** (1-1-2027), da solo e accanto all'FM: si vede togliendo dal file le scritture dell'FM (o dell'OKI)
  e misurando la parte che resta. `base` da 220 a 510: Aero Fighters, Nitro Ball, Seibu Cup Soccer, Bonk's Adventure, 11e
  Rallye, Midnight Resistance tutti a 0,0.
- **Banchi dell'OKIM6295**: registro 0x0F (base << 18) e NMK112 (0x0E acceso, 0x10-0x13 un banco da 64 KB per quarto, con bit
  7 anche la tabella delle frasi), `ila_oki_map`, nel chip e nel convertitore. B.Rap Boys ed Explosive Breaker erano muti, ora
  0,0. Nel convertitore un campione si riconosce da dove sta nella ROM (la stessa frase con altri banchi è un altro suono) e si
  ricava con i banchi di quel momento. **Campioni OKI fino a 30 s** (prima 10): B.Rap Boys suona la musica come frasi di 15-17 s;
  il suo modulo pesa 1,5 MB. Cresce solo chi ha campioni più lunghi di 10 s.
- **YM2149** (tipo 0x10 e oltre nell'intestazione: Atari ST): curva di volume sua, più bassa nei valori di mezzo (emu2149 modo 1,
  come libvgm), nel chip e nel convertitore (`ym_curve`). After Burner da -8,8 a 0,0, Jim Power da +2,0 a +0,3.
- **AY, periodo 0 o 1 = livello fisso** (`third_party/emu2149`, come l'emu2149 di libvgm): i driver dell'ST lasciano il tono acceso
  a periodo 0 e suonano i campioni col volume. A 44,1 kHz il tono si girava a ogni campione: un fischio a 22 kHz con il 95%
  dell'energia (Jim Power, Title Theme +4,6 -> +0,2; Burger Time +2,6 -> +0,2). Si trova guardando lo spettro per bande.
- **Namco C140 e ASIC 219** (1-1-2027, chip nuovo `VC_C140`, core `CHIP_CORE_C140`): 37 giochi di VGMRips (System 2, System 21,
  NA-1 / NA-2). Il tipo della scheda (0x96) va nei bit 30-31 del clock, perché il 219 scambia i byte della ROM a coppie e il
  tipo deve esserci prima dei blocchi 0x8D. Clock dei VGM vecchi (la frequenza scritta al posto del clock): come libvgm.
  Ascolto contro `vgm2wav`: 36 brani su 37 a 0,0 ±0,1 dB (Final Lap 2, un jingle di 3 s, +1,5).
  - **libvgm porta il volume del C140 a 2/3 dopo l'intestazione estesa** (come il K051649 a 8/5), e quel valore entra nella
    stima del livello complessivo: con il C140 a 0x80 (Valkyrie, Assault) la stima scende sotto 0x180 e libvgm raddoppia tutto
    il brano. Tarato su Valkyrie senza saperlo, i brani 1.61 uscivano 6 dB sopra. `lv_vol` 0xAB e `xhdr_factor` ne tiene conto.
  - **Nei moduli il volume della nota è la somma dei due lati** (come SegaPCM e K007232): `pan_settle` tiene la quota del pan a
    64. Senza, il volume contava due volte e l'errore seguiva il volume più alto del brano (Final Lap 3 -9 dB, Assault +3,7).
    Moduli contro chip, 37 brani: da -0,6 a +1,8 dB prima della taratura finale (db 5,8). Le note prendono il 64 dal volume
    più alto che il brano scrive (`c140_top`).
  - File d'ascolto: `build/ascolto-c140/` (0 riferimento, 1 chip, 2 modulo; i VGM in `vgm/`).
  - Il codice del chip segue MAME e libvgm (accettato dall'utente citando la fonte: `third_party/mame/LICENSE`).
- **NES, mixer del DMC** (31-12): il modulo è già al livello di `vgm2wav` (da -1,4 a +0,5 dB su otto brani); è il nostro chip, con
  la formula di nesdev, a stare 1,8-3,4 dB sotto nei brani con molto DMC. Non si cambia.

### Chip mono: tracce al centro (25-12-2026)

Un brano nuovo ha le tracce alternate come i canali dell'Amiga (sinistra, destra, destra, sinistra, a metà corsa), e la
conversione cambiava il pan solo per i chip che ne hanno uno. Un chip mono (NES, AY, SCC, WSG, SN76489 senza lo stereo del
Game Gear...) diventava stereo: Metroid FDS, con FDS, triangolo e rumore a sinistra e le quadre a destra, usciva +3,2 dB a
sinistra e -3,9 a destra, e l'utente lo sentiva «ancora un po' diverso» con ogni canale al livello giusto da solo. Ora un
brano in cui nessun chip sposta le voci ha tutte le tracce al centro (`vgm_to_song`); `no_pan` (il MOD dell'assistita)
tiene i lati dell'Amiga. **Controllo**: confrontare modulo e chip **su tutti e due i lati**, non su uno solo o sulla media
(`v2s_ab.py` fa la media: non lo vede). Prova sbagliata della stessa giornata: stimare la compressione del mixer del NES
(il chip intero contro la somma dei canali da soli in Metroid fa -0,1 dB: non è quella).

## 2. Modulo compatto: la ricetta

1. **Ascoltare e guardare il brano intero**, non il primo minuto, e capire le parti: basso, accordi, melodia, percussioni.
2. **Colonne per parte musicale, non per canale del chip.** Voci che si muovono insieme sulla stessa colonna; voci indipendenti su
   colonne diverse; tutte le percussioni insieme. Le colonne decidono la qualità più di ogni altra cosa: la ricerca automatica "per
   byte" faceva buchi. `auto` è un punto di partenza.
3. `ilarender compact brano.vgm out.ilmd "colonne" KB`. Il limite toglie qualità, mai note: si parte senza e si stringe.
4. Basso FM a -4 / -7 dB: su Paula al livello originale è troppo forte. Niente alti aggiunti: suonano metallici.
5. `*` (*whole*) per i timbri che si aprono e si chiudono ("wan wan"): un loop li congela. Non esiste un riconoscimento automatico
   affidabile: decide l'orecchio. Costa molti byte.
6. Se la riga trovata è sbagliata si fissa con `ILA_V2C_ROW`.

Ricette approvate, come esempio (Pocket Gal, YM3812):

| Brano | Colonne | KB | Risultato |
|---|---|---|---|
| Livello 1 | `3;8,7,6,1,4;5;2-7` | 127 | 124 KB, 102 s |
| Livello 2 | `2,3,7,8,6;1-4;4;5*` | 0 | 76 KB, 67 s |
| Livello 3 | `1,2,6;3-4;7,8;4,5` | 105 | 102 KB, 103 s |
| Livello 4 | `1,2,3;4,5;7-7;6,8` | 134 | 133 KB, 84 s |
| Finale | `1,2;9-7;3,4;5,7,8` | 0 | 87 KB, 54 s |

## 2b. Da 5 a 7 tracce, per macchine AGA

Stessa ricetta con più colonne: `ilarender compact` ne accetta fino a 8 e il player 68000 mixa quelle che cadono sullo stesso canale
(la 5 con la 1, la 6 con la 2, la 7 con la 3). **Sette è il massimo se il gioco usa il canale 4 per gli effetti**: un canale mixato
non si può prestare. Fatto per Pocket Gal (**BOCCIATO all'ascolto il 14-12-2026: usare il modulo a 4 canali anche su AGA**):

- **Perché suona peggio: frigge.** Il mixer (quello 68000; `ilb_mix` ora può interpolare, sezione 2c) prende il campione più vicino, senza interpolare: fondo di rumore fino a 14 dB sopra
  quello del modulo a 4 canali, dove ogni nota la suona Paula alla sua frequenza e con il suo volume. Con l'interpolazione (simulata
  sul PC) frigge meno, ma nei livelli 1 e 2 restano circa 8 dB in più (due voci in 8 bit): ancora peggio delle 4 tracce.
- **Le misure di spettro per bande e i buchi non vedono il fruscio** e davano le due versioni pari. Va misurato il fondo tra le
  armoniche, rispetto allo stesso modulo suonato pulito (`ilarender render`), prima di dare un file mixato.
- Con una voce per colonna spariscono i campioni degli accordi: il brano diventa **più piccolo** del modulo a 4 canali, senza ridurre
  i campioni (cinque brani: 399 KB contro 522). La conversione normale (`vgm2ilmd`) invece ne chiede da 2 a 7 volte tanti.
- Le voci da unire per scendere a 7: provare tutte le coppie e tenere la più piccola; di solito sono due che suonano sempre insieme.
- Sul canale 4 la stessa parte scelta per il modulo a 4 canali. Le altre in modo che sinistra (1, 4) e destra (2, 3) si equivalgano.
- **Cicli corti**: il mixer paga ogni ritorno a capo. Un ciclo di 8-22 campioni portava il tick peggiore al 54% di un 68020; il
  costruttore ora lo scrive per esteso fino a 256 campioni (`LOOPMIX`) e tutti i brani restano sotto il 20%, con il 3-7% di byte in più.
- **Livello**: con due voci per canale il player dimezza tutto. La musica esce più bassa anche di 5-6 dB e gli effetti del gioco
  no: pareggiare i brani fra loro con il volume del gioco, e gli ascolti di confronto sempre allo stesso volume.
- Frequenza di mixaggio: 11 kHz bastano, a 16 kHz lo spettro è lo stesso e costa il 25% in più.
- **Nel gioco**: anelli in chip (2 KB a canale) e 16 KB di tabella dei volumi; il tick va lasciato interrompere dal vblank in partita,
  ma non mentre si ridisegna una schermata nera (un frame di 70 ms lo fermerebbe a metà).
- **Banco di prova**: il timer B deve valere esattamente `latch x 5` cicli colore. Con lo 0,18% di errore il mixer scorre rispetto a
  Paula e sembra un difetto del gioco. E l'allineamento si controlla sulle note del file: una battuta ripetuta inganna.

## 2c. Giochi RTG / FamiOS: tutto mixato in fast RAM

Macchine PiStorm, con il suono mixato dal programma e centinaia di MB di RAM. Qui il modulo compatto **non** serve: si converte tutto.

```
ilarender gamehq CARTELLA_VGM CARTELLA_NUOVA
```

Converte ogni `.vgm`/`.vgz` della cartella in ordine alfabetico: qualità Faithful, campioni a 44100 Hz, niente accordi premiscelati, niente
limite di peso, una voce per traccia. Per ognuno scrive il progetto `.ilmd` e il file `.ilb` per il gioco, e stampa durata, tracce, KB,
**livello rispetto all'originale** e **picco**. La cartella d'uscita deve essere nuova, così i file già approvati non si toccano.

- **Livello**: se i brani stanno entro 3 dB fra loro basta un volume unico per tutta la musica (lo dice l'ultima riga). Pocket Gal:
  16 brani fra +0,9 e +2,2 dB, 5-10 tracce, 8,6 MB in tutto.
- **Picco**: quanto resta prima della distorsione; `CLIPPED` = il brano satura da solo, va abbassato il gain nel progetto.
- **NOTES LOST**: due note sulla stessa riga della stessa traccia, resta la seconda. Poche sono normali (livello 4: 3), molte no.
- I brani nascono separati: i campioni uguali fra brani si ripetono. Se pesa troppo, `vgmbatch` li mette in un solo progetto.
- **Interpolazione** (`ilb_set_linear`): non è più vicina all'originale in tutto. Toglie rumore, ma sopra gli 11 kHz perde 2,5-3 dB, dove il
  mixer di serie è pari. Costa 6-8 volte tanto. **All'ascolto (14-12-2026) l'interpolazione è migliore**: usarla dove la CPU c'è. `gamehq` misura il livello con l'interpolazione accesa.
- **Altezze**: a 44100 Hz i periodi sono piccoli e quelli interi spostano le note: 2 cent di solito, 7-10 al massimo (Pocket Gal). Basta a
  far perdere la fase fra le voci rispetto all'editor. Con periodi a frazione (provati il 14-12-2026, altro
  resto uguale) la differenza **si sente pochissimo**: formato e player restano come sono, anche per gli 8 bit usati per intero.
  Pocket Gal lo aggira nel suo mixer con periodi e orologio per 16: va bene solo per i brani nati da VGM, che non usano 01-04.
- **Code**: il rilascio di una voce FM si ferma a 0,6 s (`ILA_V2S_REL=ms` lo cambia, in `gamehq` e `vgm2ilmd`). Provati 3 s il 14-12-2026:
  **all'ascolto no**, sul brano 26 di Pocket Gal l'originale finisce prima e 0,6 s è la più vicina. La coda che le misure a banda intera
  davano all'arcade (fino a 7,5 s) è quasi solo sotto i 150 Hz e non si sente: **le code si misurano fra 150 Hz e 5 kHz**, e decide
  l'orecchio. `ILA_TAIL_DB` non c'entra.
- Un colpo isolato in fondo al render dell'editor può essere solo il brano che ricomincia (3 ms di troppo in fondo al file).
- **16 bit: non servono.** All'ascolto (14-12-2026, quattro brani) 16 bit e 8 bit usati per intero sono uguali; gli 8 bit pieni sono un po' meno
  rumorosi di quelli di oggi. Prima di cambiare formato guardare **quanti degli 8 bit si usano**. I campioni FM convertiti arrivano a ±16 su 127 (5 bit):
  il rumore è solo 23-27 dB sotto la musica. Gli stessi 8 bit usati per intero darebbero 43-44 dB (simulato), con lo stesso peso.
  Serve però più precisione nei volumi del mixer: il guadagno del brano scenderebbe a circa 20-60 su 256, e i volumi andrebbero a gradini.

## 2d. Konami K007232 (Chequered Flag, due chip accanto allo YM2151)

Si convertono i VGM originali, senza il travestimento da QSound. Misurato contro MAME (150 Hz - 5 kHz, tutti i suoni del gioco):
il player dà FM e PCM a guadagno 1,00; nei moduli il PCM è allineato con `channel_gain` +6,0 dB.

- Il byte con il bit 7 **si suona** per un passo, poi loop o stop; l'indirizzo di loop è quello nei registri di inizio *in quel
  momento* (il driver lo scrive subito dopo il key-on): il convertitore legge avanti le scritture fino alla fine del campione.
- Alcuni effetti scrivono il periodo un tick **dopo** il key-on: la nota prende l'ultimo periodo scritto entro 600 campioni.
  Prima, il motore e due effetti uscivano con altezza e spettro sbagliati (correlazione 0,6-0,9 invece di 0,99).
- Un loop di pochi byte (il bip 40 20 40 E0) nel campione è scritto per esteso fino ad almeno 64: stessa altezza.
- I VGM di VGMRips danno il key-on come **lettura** del registro 5 o 11 (scritta come registro 0x1F con valore 5 o 11): senza,
  interi giochi (Bottom of the Ninth, Fast Lane) non avevano una nota.
- Questi driver accorciano i suoni scrivendo volume 0 (50 ms dopo il key-on): è un cambio di volume, non il volume della nota.
- Volume dall'intestazione estesa: relativo = per chip, senza dimezzare quando sono due; senza, come libvgm (diviso fra i due).
- Provati i VGM di 8 giochi di VGMRips: tutti si leggono e si convertono; non hanno un riferimento arcade qui.
- **Volume 0 senza ritorno = la nota è finita** (solo voci senza loop). Lasciata aperta, il modulo compatto prendeva il campione
  da un colpo seguito dal silenzio e gli altri colpi avevano un buco: su Chequered Flag 83 (primi 10 s) l'utente lo ha sentito
  peggio di quello vecchio. Si vede solo nello spettrogramma colonna per colonna (righe nere nelle percussioni), non nelle medie.
- **Un "organo" o una "pianola" troppo forte** (CF 83, YM2151 canali 7 e 8): al key-off il chip tiene il tono basso (~140 Hz) e
  perde le armoniche; il sample, preso da una nota tenuta, le suonava tutte nelle pause e il livello a banda intera non se ne
  accorgeva (il volume non può togliere solo le armoniche). Ora quegli eventi (solo YM2151, note fino a 0,5 s) hanno sample propri,
  presi dal chip, uno per durata (`gated()` in `v2s_compact.c`). Dopo il key-off: da +27 a +16 dB rispetto al chip.
  Costa: su CF 83 circa 30 KB, su altri brani di CF fino a 90 (85, 8B). Approvata a orecchio il 20-12. Si misura sopra i 500 Hz con un filtro ripido: a banda intera non si vede.
- **Accordi FM ricostruiti e unisoni**: il campione in loop somma le note una per una, con fasi qualsiasi; nel chip le voci
  all'unisono si cancellano in parte. CF 83, canali 3 e 4 (algoritmo 6, timbro da organo): parziali a +4..+7 dB (fino a +10
  su singole frequenze) fra 36 e 56 s. Con `*` su quei canali l'accordo è preso dal chip e torna entro 2 dB; costa 114 KB.
  Resta una scelta di ricetta.
- Campione a voce PCM con `*` preso da un evento più corto di altri: quelli lunghi finivano in silenzio (CF 83, 62,4 e 67,4 s);
  ora la coda viene presa dall'evento più lungo.
- Bilanciamento del chip contro MAME: FM e PCM a 1,00 su tutte e due le bande; gli errori di volume di un modulo compatto nascono
  nel modulo. Restano circa 1 dB fra le colonne.
- Compatto, voce PCM da sola: il campione si ferma a 0,5 s anche se il chip continua (limite di prima, vale per tutti i chip a
  campioni). Con `*` sulla colonna (`K007232:2*`) resta intero: su 83 un po' più vicino all'arcade, 26 KB in più.

## 2e. Remix compatto (`ilarender remix`, `core/vgm/v2s_remix.c`)

Idea dell'utente: rifare la musica con onde semplici modellate dagli effetti, per stare in circa 50 KB. Prototipo del 14-12-2026.

**All'ascolto**: i **singoli strumenti** (cicli d'onda ed estratti) sono a posto; **tutti i mix con accordi sintetici bocciati**, sia
con l'arpeggio `00xy` sia con campioni di accordo costruiti sommando le onde. Tolti dal codice: non riproporli. Fra "una nota per
traccia" e "con accordi" (armonia mescolata dal chip da `v2s_compact`, `+`) l'utente ha scelto **con accordi** ("decisamente"), e
Pocket Gal 21 è "una buona approssimazione, vista la misura": è il riferimento da non peggiorare. Le regole qui sotto venute dopo
quell'ascolto (CF 82 e 83) **non sono ancora state ascoltate**.

- **Voci di campioni (PCM) né basso né melodia: sulla quarta traccia**, non fra i candidati dell'armonia. Un'onda non le rifà e un
  mix costa troppo: su CF 82 orchestra, rullata e due colpi grandi mancavano del tutto (traccia 4 a -25 dB dal chip), mentre la
  occupava un ping quasi muto. Due campioni che partono insieme diventano un solo estratto (se la coppia torna abbastanza spesso
  per i byte che costa), e un colpo molto più piano non taglia quello che suona.
- **Il taglio dei picchi** (1 campione su 200, al massimo 4 dB) alza il corpo dei colpi campionati: Paula si ferma a volume 64.
- **Armonia**: un passo dei campioni più ridotto si sceglie se porta molte più voci. Nella scelta delle voci il campione ridotto
  conta come un costo (se no una voce "entra" solo perché peggiora tutte le altre), e conta se porta note nuove (ottave no).
- **Se non entrano nemmeno due voci, niente mix**: un solo canale campionato dal chip costava 22 KB su CF 83 e la stessa parte come
  onda quasi niente; quei byte sono andati alla batteria (passo 4 -> 1). Le voci rimaste fuori riempiono i silenzi delle tracce
  (poche note: 6 su CF 83).
- Un estratto lungo tagliato al passo 2 (0,96 s) lascia buchi dove il chip tiene l'orchestra 1,8 s (CF 82, 2,3 e 7,2 s): è il
  difetto più grosso rimasto.
- **Il livello di un estratto si misura su tutto il colpo** (fino a 0,5 s), non sui primi 40 ms: un campione che parte piano dava
  un numero minuscolo, il guadagno del brano lo decideva lui e le altre tracce restavano a volume 1 su 64 (CF 82: melodia -10 dB).
  Era in tutte le versioni precedenti. **Controllare il bilanciamento**: livello di ogni traccia sola contro i suoi canali del chip,
  uguale per tutte entro pochi dB; guardare i volumi scritti.
- Controllare anche che il mix suonato sia la somma delle tracce sole (`ILA_SOLO` con `ilbplay`, maschera con `a500`).
- La parte presa da `v2s_compact` si riporta sulla griglia del remix tick per tick (note in ritardo con `1Fx0`, volumi simulati):
  compact divide le righe con `09`, che cambierebbe la velocità di tutte le tracce. `V2CReport` dice riga, inizio e guadagno.
- Gli accordi dal chip costano: con 50 KB entrano 4 voci in Pocket Gal 21, 3 in CF 82, nessuna coppia in CF 83 (servono circa
  170 KB per l'armonia intera).
- Lasciare **3 canali alla musica**; sul quarto solo ciò che si può perdere (`ilarender a500 ... 0 secondi 0 7` per provarlo).
- Un campione di chip a campioni **non è per forza batteria**: lungo (oltre 0,5 s) e forte o a più altezze = musica.
- Nei FM molte percussioni risultano "periodiche": nota corta (< 0,2 s) e periodicità bassa = colpo.
- Il ciclo d'onda è la somma delle armoniche misurate sul tono fermo; l'attacco viene diviso per il suo inviluppo.

### Onde mobili (`~`, 16-12-2026)

Idea da PreTracker: il loop avanza su un'onda più lunga di un ciclo. Nel remix le finestre sono cicli presi dal chip a tempi
successivi della nota modello (`follow_timbre`, `align`), tutti allo stesso RMS (il volume lo dà la colonna) e allineati in fase.

- Si muove solo dove lo spettro cambia (somiglianza con l'ultima finestra < 0,95); il canale va marcato, o `~` per tutti.
- CF 83: basso YM2151 ch7 e melodia ch2 cambiano molto. Sulla nota lunga del basso (13,7 s) lo spettro resta 0,99-1,00 con il
  chip contro 0,80-0,94 dell'onda ferma; sul ch2 (58,1 s) 0,95-1,00 contro 0,64-0,73. Traccia del ch2: somiglianza media
  0,887 -> 0,923.
- **Basso per durata** (CF 83, ch7: 487 note, mediana 83 ms; somiglianza per fotogramma onda ferma -> mobile): note sotto 0,2 s
  tenute 0,945 -> 0,938; tenute di 0,2 s e oltre 0,910 -> 0,962; **nei 60 ms dopo il key-off 0,842 -> 0,806**. Le finestre vanno
  bene sulle note tenute; al rilascio il chip perde le armoniche e
  servirebbe una finestra di rilascio, che il formato non ha.
- Il segno `~` vale per il **suono**: se due canali lo suonano, si muove per tutti e due (il modello è la nota più lunga, di
  qualunque canale). La scelta automatica non è dimostrata affidabile: la via da usare è il segno sul canale.
- Costo: 6 KB per 6 strumenti; per restare sotto 50 KB gli estratti scendono di un passo (da 1 a 2 su CF 83). Il confronto
  va fatto contro l'onda ferma **allo stesso passo**.
- CF 82 ha una sola onda mobile (ch1): l'effetto si prova su CF 83.
- Non fatto: eco come copia ritardata, accordi sommati, colpo di batteria dentro il canale del basso.

All'ascolto (16-12-2026): **le onde mobili suonano bene** (Chequered Flag 83, `CF83-4-loop-mobile`, 48,6 KB).

## 2f. Fedeltà contro il chip: che cosa è andato storto il 14-12-2026

Due "migliorie" date per buone con `ponk.py` e le medie sono state bocciate all'ascolto su Pocket Gal. Regole che ne vengono:

- **Passa-alto sui campioni solo per le voci PSG.** Sull'OPL (mezze sinusoidi, con una continua che cambia) spostava il punto in cui
  una nota "finisce": lead tagliato a 70,0 s, lasciando scoperta la cassa. L'orecchio: "c'è un ponk". Il difetto vero era il
  **silenzio**, non un colpo: cercare anche ciò che manca.
- **La continua PSG si toglie in modo esatto, semiperiodo per semiperiodo** (16-12-2026, proposta di Psychic 5). L'SSG di
  YM2203 / 2608 / 2610 esce fra 0 e il volume: un filtro o una media seguono in ritardo un volume che cala di colpo, e un loop
  preso lì tiene lo scalino finché dura la nota. Si toglie metà volume a ogni semionda; dove il chip sta fermo 20 ms, zero.
  AY8910 e SN76489 escono dal nostro chip **già senza continua** (`dc_block` in `core/chips/chip_psg.c`), e il K051649 va sotto
  lo zero: per loro resta il passa-alto a 20 Hz a fase nulla. `ponk.py` misura con una media di 25 ms e non vede da solo
  questo errore: la prova è in `make test` (`compact_psg_test`).
- **Raddoppio della voce sola (`both_sides`): spento di serie.** La versione che copiava anche a metà nota perdeva note (11 su
  Pocket Gal: la copia scriveva sopra la nota successiva, anticipata sulla riga prima), mandava volumi sul campione sbagliato e
  produceva scalini. Ora, se richiesto, copia solo note intere su una traccia che non ha niente da fare. I moduli approvati non ce
  l'hanno. Anche così un lato può restare solo: il controllo "silent alone: never" di `ponk.py` i file approvati non lo passano.
- **`tools/premix/fidelity.py`**: ogni canale di Paula contro le voci del chip della sua colonna (accoppiamento, ritardo e guadagno
  trovati da sé, tutti e due in alternata). Elenca tagli di colpo, colpi sotto i 200 Hz, scalini, livelli a ±6 dB, spettro.
  Anche i file approvati hanno tagli (casse che finiscono prima): si giudica **contro il modulo approvato**, `--ref`, ed esce con 1
  se c'è un taglio o un colpo che quello non ha. I moduli bocciati escono con 1 (21: 70,0 s).
- Una modifica al convertitore si confronta **byte per byte** con i moduli approvati; dove cambia, `fidelity.py --ref` e un WAV.
- Il riferimento per la continua è l'uscita in alternata: il chip emulato ha anch'esso i suoi scalini quando le voci si fermano.
- Vibrato: la fase di 04 parte verso il basso, quella del chip verso l'alto (approvato così all'ascolto su Psychic 5).
- Il tempo oltre 255 BPM va bene per i player ILBK (68000, C, assembler: provati a 384 BPM), non per un MOD: l'export si ferma a 255.
- Difetto noto, non corretto: una riga divisa con `09` (note in ritardo) fa uno slide in meno per ogni taglio; con 2 tick per riga
  una coda può non scendere più.

## 2g. SNES (.spc): problemi trovati su Super Robot Taisen 4 (16-12-2026)

Port di SRW4 (64 brani, driver del gioco, import `core/spc/spc2song.cpp` e poi un convertitore del progetto che riduce a
4 colonne, modulo compatto, o a 7, modulo mixato). Misure su: registrazione dell'audio di MAME nel gioco, un set di SPC
pubblicato indipendente (34 brani, abbinati per ARAM e spettrogramma), rendering di `snes_spc`, `ilarender render` e
`ilarender a500`. Le correzioni fatte stanno nel progetto; il prefiltro gaussiano nell'import e l'arrotondamento a 8 bit
sono entrati in IlaMED (commit 7b0a626).

### Prima nota mancante, brano che parte storto (b01 e altri)
- **Sintomo**: la prima nota (o il primo accordo) manca o suona tagliata, anche nel rendering "originale" dello SPC.
- **Causa misurata**: lo SPC era preso 2 fotogrammi dopo il comando di partenza. Il formato SPC salva RAM e registri, non lo
  stato interno delle voci (posizione nel campione, inviluppo, BRR in corso): le note già partite ripartono da capo o
  restano mute. Un SPC buono si prende **prima** del key-on (i set pubblicati hanno `KON` pendente nei registri) o
  all'istante del comando.
- **Come si riconosce**: inviluppo dei primi 5 s contro l'audio registrato nel gioco (b00 0,86, b01 0,87; dopo la correzione
  0,96 e 0,97). Contro il set indipendente: i brani che il driver fa partire subito (04-0A, 0E) avevano spettro 0,39-0,95 e
  inviluppo vicino a 0; dopo 0,98-1,00. I brani che partono dopo 0,5 s (gli altri) erano già giusti.
- **Correzione (progetto)**: lo script di presa in MAME scrive lo SPC nell'istante in cui la CPU del gioco scrive il comando
  di partenza nelle porte dell'APU, e lo tiene solo se il brano parte davvero. Le stesse porte che contengono il comando
  finiscono nello SPC: al caricamento il driver lo esegue come nel gioco.
- **Per IlaMED**: niente da cambiare nell'import; nella guida all'estrazione degli SPC: "presa al comando, mai dopo".
  Controllo utile in `spc2song`: se all'inizio ci sono voci già suonanti (`ENVX` > 0, nessun key-on), avvisare.

### Volumi delle voci (accompagnamento troppo alto, melodia bassa)
- **Sintomo**: b00 e b0F con un basso d'accompagnamento troppo forte; b0C melodia bassa; b0B mixato povero.
- **Causa misurata**: i volumi dell'import sono giusti: ogni voce da sola, contro la stessa voce del chip, sta entro 1-3 dB
  (uno scarto uguale per tutte). Due cause:
  1. la riduzione a 4 colonne (codice del progetto, non IlaMED) toglieva voci intere: b00 compatto voci 1, 2, 6 assenti
     (nel chip valgono -10, -13, -13 dB del totale), b0C voci 2, 5, 7. Il resto sembrava quindi più forte;
  2. Paula non interpola: il chip passa ogni campione nel filtro gaussiano a 4 prese (pesi 372, 1305, 372 su 2048 a frazione 0:
     -4 dB a fs/4, -11 dB a fs/2 del campione). Senza, le voci escono più brillanti: b00 voce 0 +2..+9 dB sopra 2 kHz,
     voce 5 (l'accompagnamento) +4..+8 dB sopra 200 Hz.
- **Come si riconosce**: rendering per voce sola (registro `KON` mascherato nell'emulatore) e confronto per bande; quota di
  ogni voce nel totale (originale meno la voce).
- **Correzione**: (progetto) prefiltro gaussiano sui campioni prima di ogni cambio di frequenza, sovracampionamento (sinc a
  finestra) degli strumenti gravi fino a 28 kHz per allontanare le immagini di Paula, riduzione rivista. (Proposta IlaMED)
  il prefiltro in `spc2song.cpp`, funzione `build`, prima di `instr_set_sample`: è un dato del chip, non del porto.
- **Limiti che restano** (non errori): rumore di quantizzazione a 8 bit (b0B voce 0 +17..+28 dB a 2-8 kHz: le alte del chip
  stanno 70 dB sotto il picco, il fondo degli 8 bit 35-40 dB), immagini del mixer a 11 kHz nel modulo mixato, pan solo
  sinistra/destra (una voce al centro esce 3 dB più bassa).

### Eco
- **Uso in SRW4**: 53 brani su 64; filtro FIR non banale in 11 (03 0C 0D 18 25 2A 2B 2D 2F 3A 3B). L'eco vale da -8 a -13,5 dB
  sotto il totale (b00 -8,4, b0C -13,3).
- **Cosa manca**: l'import la tiene (tipo 3, ritardo, livello, ritorno, filtro); `ilb_play000.s` la suona senza il filtro, con
  la sola prima presa. Coi filtri di SRW4 la prima presa è 127 e le altre piccole, ma non sempre: la somma delle 8 prese
  (il guadagno a frequenza 0) è quella che decide livello e coda.
- **Misure col player 68000** (modulo mixato, `ilarender a500`): l'eco sposta di un bit in più i canali che la portano, e il
  brano esce più basso (b0C -8,7 dB) col rumore degli 8 bit più vicino; b00 eco troppo forte (-1,8 dB sotto il totale invece
  di -8,4; anche `ilarender render` -5,3); correlazione degli spettrogrammi peggiore (b00 0,736 -> 0,675, b0C 0,703 -> 0,659).
  CPU: +9-10 punti sull'A1200 senza fast (misura del progetto: 41% -> 51%, 32% -> 41%).
- **Correzione (progetto)**: nel convertitore l'eco del brano si può tenere nel mixato (`ECO=1`), con prima presa = somma delle
  prese; resta spenta di serie finché non suona meglio.
- **Proposte per IlaMED**: (1) nel player la prima presa sostituita dalla somma delle 8 (in `echo_init`, `.snes`); (2) capire
  perché con ritorno alto (b00: 122) l'eco del rendering è 3 dB più forte del chip: candidato il livello d'ingresso della linea
  (nel chip entra la voce dopo il volume della voce, a 15 bit con saturazione) e il ritorno calcolato in 8 bit.

### Righe a 22-25 al secondo: vibrato, scivolate e inviluppi a gradini
- **Uso in SRW4**: solo ADSR (niente GAIN), niente modulazione di frequenza, niente rumore, niente volumi negativi o invertiti,
  niente tremolo. Vibrato in molti brani (sotto); scivolate quasi ovunque.
- **Cosa manca**: l'import scrive una riga per tick (SRW4: 22-25 righe/s) e a ogni riga tono e volume del momento: vibrato,
  scivolate e decadimenti dell'ADSR escono a gradini di 40-45 ms. Misura: il solo import, 8 tracce con l'eco, nel rendering
  dell'editor contro il chip vale 0,82 (b05, b0C); 0,07-0,08 si perdono poi nella riduzione a 7 colonne.
- Vibrato e «trillo»: vedi la sottosezione qui sotto.

### Trillo del driver SNES (SRW4): in realtà un vibrato a triangolo, a gradini di 10 ms

**Correzione di una misura precedente.** Una prima analisi aveva visto in 11, 22, 10, 16 un «trillo» di ~100 cent a 15 Hz.
Non esiste: i 100 cent vengono dalla fine delle note. Il driver scrive il registro PITCH della nota seguente 8-20 ms prima del
suo key-on, e quella misura prendeva quel salto come oscillazione. Tolti gli ultimi 30 ms di ogni nota, resta un vibrato
piccolo. La misura giusta, dal registro PITCH letto ogni 2 ms (`snes_spc`, SPC del set di riferimento), è sotto.

**1. Cosa fa il driver (misurato)**
- Il tono si aggiorna a ogni tick del driver: **ogni 10 ms** (i cambi del registro cadono a multipli di 10 ms dal key-on,
  con 2 ms di scarto per il passo della misura).
- La forma è un **triangolo**: il tono sale e scende a passi uguali, simmetrico attorno al tono della nota. Non è un'onda
  quadra fra due toni e non è una sinusoide.
- Lo stato del vibrato di ogni voce sta nell'ARAM, nella pagina zero, da `$00CB` + voce (voci 0-7: `$00CB`-`$00D2`).
  - È una fase che a ogni tick si sposta di ±32 e rimbalza agli estremi: in 0C, voce 0, 194, 227, 255, 223, 191, 159, 127...
  - Le voci senza vibrato restano a `$80`, il centro.
  - In `$00B7`-`$00C0` (un byte a voce) c'è `$20` = 32, il passo, uguale per tutte le voci in 0C. Probabilmente è la
    velocità; non è ancora verificato.
- **Il comando della sequenza che accende il vibrato, con i suoi argomenti (velocità, profondità, ritardo) non è ancora
  stato trovato.** Per trovarlo bisogna disassemblare il driver SPC700 nell'ARAM: cercare chi scrive `$CB,x` e `$B7,x`,
  poi risalire al lettore della sequenza. Finché non c'è, i parametri si ricavano dal registro PITCH, come qui sotto.
- **0C** (srt4-16), voce 0, nota con key-on a 1,460 s (PITCH `$0A8F`): ampiezza ±10 cent, periodo 160 ms (6,25 Hz).
  Parte subito dopo il key-on, senza ritardo.

  | ms dal key-on | 2 | 12 | 22 | 32 | 42 | 52 | 62 | 72 | 82 | 92 | 102 | 112 | 122 | 132 | 142 | 152 | 162 |
  |---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
  | cent | +1,9 | +4,5 | +7,0 | +8,9 | +7,0 | +3,8 | +1,9 | -1,3 | -3,2 | -5,8 | -8,3 | -10,3 | -8,3 | -5,1 | -3,2 | 0,0 | +1,9 |

  Picco-picco 19,2 cent; +8,9 / -10,3: quasi simmetrico (lo scarto viene dall'arrotondamento del registro, 1 unità ≈ 0,6 cent).
- **11** (srt4-20), voce 4, nota con key-on a 7,792 s (PITCH `$02F6`): periodo 60 ms (16,7 Hz), 6 tick. A 10 ms per passo un
  triangolo così veloce ha solo 4 valori.

  | ms dal key-on | 2-20 | 22-30 | 34-50 | 54-58 | 62-78 | 82-90 | 94-110 | 114-118 |
  |---|---|---|---|---|---|---|---|---|
  | cent | +11,4 | 0,0 | -18,4 | -4,6 | +11,4 | 0,0 | -18,4 | -4,6 |

  Picco-picco 30 cent, asimmetrico (+11 / -18). Un'altra nota di 11 (voce 1, 13,102 s) ha la stessa forma a ±4-5 cent:
  +3,6, 0, -5,0, -0,7. Nei brani 11, 22, 10, 16 vibrato a 15-17 Hz da 5 a 30 cent; in 0C, 24, 0E a 6 Hz da 5 a 20 cent.

**2. Perché oggi si perde**
- **Righe**: l'import scrive una riga per tick (SRW4: 22-25 righe al secondo) col tono del momento.
  - Un vibrato a 16,7 Hz sta sopra la metà della frequenza delle righe (11-12,5 Hz): esce in alias, a una frequenza sbagliata.
  - Quello a 6 Hz esce con 4 gradini per periodo.
- **Fine**: il tono si scrive come nota più fine in 1/8 di semitono (12,5 cent). Un vibrato di ±5-10 cent sta quasi tutto
  sotto un passo, quindi sparisce o diventa un salto di 12,5 cent ogni tanto.
- **Comando 04 di ProTracker**: la forma è sinusoidale, il triangolo del driver no; la fase parte da 0 a ogni nota (anche
  quella del driver, ma verso l'alto); la profondità è in unità di periodo, cioè dipende dalla nota (1 unità ≈ 8,6 cent a
  periodo 400). Il player di IlaMED ha sinusoide, rampa e quadra, non il triangolo.

**3. Come rappresentarlo**

| Strada | Pro | Contro |
|---|---|---|
| **a) Arpeggio 00xy** | c'è già, costa poco | Va scartata: il ciclo ha 3 fasi e passi da un semitono, il vibrato è di 5-30 cent; non c'è nessun trillo da rendere |
| **b) Più tick per riga e il tono per tick** (es. 4 tick a 25 righe/s = 100 Hz, il passo del driver) | Esatto nel tempo, nessun comando nuovo | Il fine resta di 12,5 cent; il tono per tick va scritto come comando a ogni tick, che i formati a righe non hanno (oggi una riga ha un solo tono) |
| **c) Comando nuovo «tono per tick da tabella»**: la nota punta a una tabella di scarti in cent / 16 (o in unità di 1/64 di semitono) letta un passo per tick, ciclica | Riproduce qualsiasi forma (triangolo, ritardo, salti); lo stesso meccanismo serve ad altri driver | Formato nuovo nell'ILBK, nel C e nei due player; tabelle per brano |
| **d) Riconoscere il comando del driver nell'import** | Parametri esatti (velocità, profondità, ritardo); niente rumore di misura | Dipende dal driver (questo non è N-SPC), il comando va prima trovato; serve comunque un modo di suonarlo (b, c o un 04 «triangolo fine») |

**Consigliato: c) più e)**, dove e) è un vibrato «alla SNES» nel player: forma triangolare, velocità come passo di fase per
tick, profondità in 1/64 di semitono, cioè indipendente dalla nota.
- Riempirlo: per ora dal registro PITCH nell'import; poi, trovato il comando del driver, da d).
- Campi da aggiungere o cambiare:
  - **core/spc (`spc2song.cpp`)**: nello stato per passo il tono c'è già (`State.pitch`). Per ogni nota:
    - riconoscere l'oscillazione, togliendo gli ultimi 30 ms della nota (il tono della nota dopo);
    - misurare periodo (in tick del driver, dai cambi a 10 ms), picco-picco in cent, ritardo dal key-on e centro;
    - scrivere il comando nuovo sulla riga del key-on;
    - smettere di scrivere i `0FFD` + `15` per quelle righe.
  - **Song / ILBK**: un comando, per esempio `1Exy`, con x = passo di fase e y = profondità in 1/64 di semitono, oppure un
    indice in una tabella di forme del brano; la forma triangolare va in una tabella fissa.
  - **Player** (`ilb.c`, `ilb_play.s`, `ilb_play000.s`): nel `tick_fx` uno scarto di periodo da tabella `periodo × (2^(c/768) - 1)`,
    precalcolato per la nota a ogni key-on, per non fare moltiplicazioni a ogni tick sul 68000.
  - **Righe**: con il vibrato nel player, le righe possono restare a 22-25 al secondo, purché ci siano almeno 4 tick per riga
    (100 Hz, il passo del driver).

**4. Come verificarlo**
- Brani: 11, 22, 10, 16 (vibrato veloce, 15-17 Hz, 5-30 cent); 0C, 24, 0E (lento, 6 Hz, 5-20 cent). Riferimento: gli SPC del
  set pubblicato o le prese al comando.
- Misura giusta, **per nota**: il tono nel tempo della voce sola, dall'originale (registro PITCH ogni 2 ms, oppure
  `snes_spc` con le altre voci mute) e dal rendering del modulo (picco spettrale cercato a ±150 cent dal tono originale,
  finestre di 4096 campioni ogni 10 ms). Confrontare periodo, picco-picco e forma, nota per nota.
- Gli spettrogrammi interi (finestre di 93 ms) **non bastano**: con il vibrato a 04 corretto la differenza è sotto 0,01
  (11 compatto 0,805 -> 0,806; 0C mixato 0,739 -> 0,727), cioè sotto il rumore della misura.
- Le prove fatte nel progetto stanno nel suo convertitore (`VIBRATO=1`: 04 sinusoidale e portamento 03, spento di serie);
  i wav per l'ascolto stanno nella sua cartella d'ascolto (varianti «vibrato»).

### Arrotondamento a 8 bit
- `core/fmt_bake.c` tronca (`v >> 8`): mezzo passo verso il basso su tutti i campioni. La patch arrotonda. Effetto piccolo
  (una continua di -0,5 LSB), ma gratuito.

### Modulo compatto da SPC (`ilarender compact brano.spc`, 16-12-2026)

La riduzione del progetto SRW4 (8 tracce importate, poi le note rubate fino a 4) è stata bocciata: **perdeva voci intere** (nel
brano 3c tre voci al 25-41%); la versione mixata a 7 tracce friggeva (fondo a -20 dB contro -24/-30 dell'originale).
Ora l'SPC passa dallo stesso motore dei VGM (`v2s_compact_src`): note e voci una per una da `spc_compact_open`, nessuna nota
persa, accordi presi dal chip.

- **Stem con l'eco** (predefinito; `ILA_SPC_DRY=1` la toglie). Senza eco il modulo ha buchi e attacchi dal silenzio dove
  il chip ha la coda (il "PONK" a 0:41 nel brano 3c), e nelle code il piano sta 10 dB sotto (con l'eco: 0,7 dB di errore
  mediano; `strict.py`: 552 difetti senza, 16 con, a 12 kHz).
- **Senza limite di dimensione i suoni sono a 24 kHz**: a 12 kHz le immagini di Paula sopra 6 kHz coprono un chip che lì
  non ha quasi niente (colonna del piano, 8-16 kHz: errore mediano 22 dB a 12 kHz, 8 dB a 24).
- **File d'ascolto tutti con lo stesso filtro**: "l'eco fa fruscio e brilla" era un confronto fra un file col filtro
  dell'A500 (`ilarender a500`) e uno a cui era stato tolto: 7 dB di differenza a 8-16 kHz, nessuna nei campioni.
- **Un suono più corto del suo evento più lungo** ne prende la coda, o quell'evento ammutisce a metà.
- **Un lato 10 dB sotto l'altro** conta come muto: la voce dell'altro lato viene doppiata su una traccia libera.
- **Periodo dello strumento** cercato nel loop BRR (cicli interi); un loop lungo senza ciclo (coro, rumore) e un campione senza
  loop si prendono come il chip li suona, interi (fino a 3,5 s, meno quando si stringe).
- **Vibrato**: negli stem il tono è congelato (`ila_freeze_pitch`), l'effetto lo rifà 04.
- **Ripetizione** cercata sulle note; il ritorno sta 2 s oltre l'ultima differenza, per non tagliare le code dell'introduzione.
- Controllo che ha funzionato: ogni colonna sola contro la somma dei suoi stem, allineata sulla prima nota (livello a 50 ms:
  0,5-1 dB quando è giusta; 4-10 dB quando c'è un campione troncato).
- Unire nello stesso campione note appena partite e note che continuano (per risparmiare) **non va**: un campione con l'attacco
  lento usato su note tenute chiede un volume enorme e tutto il modulo esce 10 dB più piano.
- Pesi senza limite: brano 3b (12 s di giro, 8 voci) 335 KB; brano 3c (89 s, circa 90 accordi) 484 KB.
- Restano (`strict.py`): attacchi ripidi di pochi ms dopo il calo al riavvio di un canale di Paula, click e tonfi di
  1-2 ms, quattro cali di 10 ms nel 3b.

**Stare in 150-200 KB (SRW4, 16-12-2026).** Ricette in `build/tmp/srw4/srw4-compatto.sh`. Il 3b-7 (335.000 byte, 24 kHz,
tutto il resto predefinito) è approvato a orecchio: non va sovrascritto. Che cosa costa ogni leva, rispetto a 24 kHz
(errore = scarto spettrale medio dal chip in dB, a orecchio non verificato):

| Leva | 3b (335 KB) | 3c (484 KB) |
|---|---|---|
| 16 / 12 / 9 kHz | -110 / -165 / -206 KB, errore +0,05 / +0,12 / +0,12 | -152 / -227 / -284 KB, errore +0,04 / +0,13 / +0,29 |
| attacco 50 ms | -19 KB | -165 KB, ma loop falliti (buchi) con le zone |
| suoni senza loop 0,8 s | -158 KB, taglia le code lunghe | -32 KB |
| senza eco | -78 KB, 22 buchi e un lato muto: no | -14 KB, 200 buchi: no |
| zone di 6 semitoni | +18 KB | +66 KB |
| ogni nota il suo campione | +100 KB | +394 KB |

### SRW4, moduli compatti dagli SPC: a che punto siamo (16-12-2026, sera)

All'ascolto (limite dell'utente: circa 200 KB a brano, meglio 150):

| Brano | Esito | Ricetta |
|---|---|---|
| b3b, 150 KB (`b3b-8-150k`) | **va bene** (147.896 byte) | `ILA_V2C_ORDER=1 ILA_V2C_RATE=10400`, colonne `1,3;6;2,7,8;4,5` |
| b3b, 327 KB (`b3b-7`) | approvato (335.000 byte) | come sopra senza `ILA_V2C_RATE` |
| b3c (`b3c-8`, 150 e 200 KB) | **disastro** | `RATE=7500/10800 ZONE=6 ZONE_COLS=2 KEEP=500 ATTACK=120` |
| b3c-7 (473 KB) | orrendo: il piano (con eco) con un solo campione | |

- b3c non è risolto. Il piano è ricco di eco e vuole **più campioni per suono**; a 150-200 KB la ricetta provata (frequenza bassa,
  zone solo sulla colonna 2) non regge.
- Scartati all'ascolto: eco stampata nei campioni così com'era (`-6`: peggiore di `-4`, più energia sopra 8 kHz), modulo senza eco.
- **PONK**: buco di una riga, poi la nota che entra di colpo da un lato solo (stem presi senza eco). `tools/premix/strict.py`
  (`make strict`) **non è ancora affidabile**: boccia i Pocket Gal approvati, lascia passare click netti. Da tarare sull'orecchio.
- Ricette riproducibili: `build/srw4-approvati/srw4-compatto.sh`, moduli nella stessa cartella. Codice non committato.

### OPL in modo ritmico: batteria persa (19-12-2026, trovato dal port di Rally Bike)

Rullante, tom, piatto e charleston dello YM3812 (canali 10-13) non hanno altezza: `v2s_notes` li passava come silenzio e
`compact` e `remix` li scartavano senza avviso (restava la cassa: su Rally Bike area 1, 1046 note invece di 1728). Ora hanno
una nota fissa. **Controllo**: nell'elenco delle colonne e nel numero di note ci devono essere tutti i colpi del chip. I moduli
compatti OPL fatti prima con il modo ritmico vanno rifatti. Prova: `host/tests/make_opl_drums_vgm.py`.

### Famiglia OPL: YM3526, Y8950, YMF262 (19-12-2026)

Le conversioni vedono un solo OPL, lo YM3812: `vgm_opl_view` (`core/vgm/vgm_opl.c`) riscrive gli eventi (banchi OPL3 = due chip,
`VgmFile.opl3`), i programmi di ascolto suonano i chip veri. Regole imparate:

- Nell'OPL3 la profondità di vibrato e tremolo (`BD` bit 6-7) e `08` sono del chip: vanno ripetute sul secondo banco.
- OPL e Y8950 non hanno le forme d'onda: le scritture `E0` si scartano.
- Con un secondo OPL accanto, l'ADPCM dello Y8950 va al livello dei suoi FM (`opl_half`), altrimenti esce 6 dB sopra.
- L'OPL3 in modo OPL2 suona da tutti e due i lati anche con `C0` mai scritto.
- **Controllo**: `ILA_VGM_VIEW=1 ilarender vgm` contro `ilarender vgm` sullo stesso file deve dare correlazione 1,0000
  (`host/tests/opl_view.py`). `ILA_VGM_ONLY=chip,inst,canale` usa la numerazione della vista.

### YM2413 (OPLL)

- Tradotto in scritture OPL2 (`vgm_opl.c`): strumenti fissi presi da ymfm; bit KSL scambiati; al rilascio i suoni percussivi vanno
  a 7 e quelli con il bit sustain a 5 senza la correzione per l'altezza dell'OPL2 (si toglie dal valore scritto; l'OPL2 va a passi
  di 4, il resto resta); vibrato e tremolo profondi.
- I driver fanno gli inviluppi **con il volume durante la nota**: per il solo YM2413 il convertitore segue le scritture di livello
  (per lo YM3812 vero no, per non cambiare i moduli già fatti). Senza, la conversione fedele esce piatta (0,60 contro 0,73).
- Una nota ribattuta sul chip ha una **componente continua** diversa: un confronto di livello o di inviluppo va fatto togliendo la
  media di ogni finestra, altrimenti sembrano mancare 6 dB che non si sentono.
- Nei VGM precedenti alla 1.10 il clock vale anche per YM2612 e YM2151: restano i chip che il file scrive.

- `strict.py` su questi chip: le colonne vanno date con la numerazione della **vista** (tutto YM3812, `#2` il secondo; ADPCM
  `Y8950:10`), non con i nomi YMF262/YM2413. Un riferimento muto ora fa fallire il controllo (prima dava PASS a vuoto). Al 19-12
  i compatti non passano; non è ancora calibrato su un modulo approvato, quindi i conteggi non dicono quanto si sente.

**Note FM lunghe (fedele)**: un campione FM era al massimo di 4 s e per gli OPL non ripartiva: oltre restava muto. Ora per gli
strumenti che hanno note più lunghe il campione arriva a 16 s e, se l'inviluppo è fermo, `instr_render_chip` lo mette in loop
(`ila_find_steady_loop`, sopra `FM_LOOP_MS`). Gli altri strumenti restano byte per byte quelli di prima.

**Due YMF262**: il secondo prende nella vista il posto dello YM3526 (`opl3` bit 1); i punti che parlano di YM3812 valgono per
tutti e due (`IS_OPL`). I **volumi** di una vista vengono dai chip del file (`orig`, `src_chip`): prima l'OPL3 usciva a -6 dB.

**OPL3, livello**: ymfm lo suona al doppio dell'OPL2; il bilanciamento della conversione fedele aggiunge 6 dB.

**OPL3 a 4 operatori** (19-12, «non è fedele»): `ymfm` dà gli operatori 3 e 4 alla voce solo al campione dopo; un attacco
scritto subito (i campioni, certi VGM) li lasciava muti. Quando cambia 0x104 i due nuclei OPL3 calcolano un campione e rimettono lo stato
(avanzare e basta sfasava il secondo chip). I campioni
resi sul nucleo OPL3 (4 operatori, forme 4-7, percussioni) escono al doppio dell'OPL2: si dimezzano, una scala sola.

Per confrontare canale per canale un modulo fedele: `ILA_V2S_KEEP=1` (una traccia per canale; il compattamento delle tracce
sposta le frasi e il suono resta identico).

**YM2413, pause a frequenza zero** (19-12, Passing Breeze «non è fedele»): il driver fa le pause mandando l'F-number a 0
(anche a tasto giù); convertite, suonavano una nota a 258 Hz. Sotto 1 Hz il canale è muto e la coda si ferma lì (VolEv
`stop`, che il passaggio delle code di rilascio rispetta). Solo YM2413: sull'OPL2 di Pocket Gal peggiorava un poco.
Il segnale c'era già nel confronto per canale (inviluppo 0,37-0,71): guardare l'inviluppo, non solo il livello.

**Volume del compatto** (19 e 20-12, «metà volume», poi «sempre molto cupi»): il livello lo decideva la nota più forte.
Alzare il modulo al livello del chip (`CHIP_LEVEL` = 1,414/254) e lasciare al 64 chi ne chiede di più **rompe l'equilibrio**:
le percussioni, già al massimo, restavano 6 dB sotto (Phantasy Star) e il brano suonava cupo e poco somigliante. Ora chi
chiede più di 64 ha il campione spinto in un ginocchio morbido (6 dB al più) e il guadagno è limitato dal 98° percentile
(Phantasy Star: scarto tra colonne da 6,7 a 0,7 dB). Rialzare gli acuti dei campioni è stato provato e scartato a orecchio il 20-12: meglio solo col filtro dell'A500, peggio senza («gli acuti sono già potenti di suo»). L'utente preferisce i render senza filtro (`ilbplay`), che però sono un mixaggio software e non simulano Paula: come suonano sull'A1200 è da verificare sulla macchina. In IlaMED i compatti si ascoltano con **Quality: Nearest**: con Sinc (predefinito sul desktop) perdono da 14 a 38 dB oltre i 4 kHz. Il resto del «cupo» è il filtro dell'A500 (4,4 kHz), che `ilarender
a500` applica e l'A1200 non ha (`ilbplay`), e le frequenze di campionamento basse dei 50 KB. Per misurare l'equilibrio va
prima abbinato ogni canale Paula alla sua colonna (per inviluppo): l'ordine non è quello delle colonne.

**Volume del fedele**: `mix_gain` si ferma a 800; l'eccesso si recupera dai volumi delle tracce (top limitato a 8), prima
andava perso (6 dB sullo YM2413 con batteria). Per traccia il fedele YM2413 è a 0,94-1,07 del chip (somma mono); il totale stereo
risulta 1,2-1,35 perché ogni traccia sta su un lato. La grancassa resta a 0,50 (le servirebbe un guadagno di 16).

**AY, rumore con tono ultrasonico** (periodo 0 o 1, tono acceso): è rumore a metà volume; prima la voce veniva scartata.

**strict.py**: per questi chip le colonne si danno con la numerazione della vista.

### YMF278B (OPL4), 23-12-2026

Psikyo (Strikers 1945, Gunbird 2, Tetris TGM2), Fuuki FG-3, MSX con la MoonSound. Si ascolta con il core di ymfm; si
convertono le 24 voci wavetable e, dal 24-12, l'FM (nelle 19 raccolte di VGMRips la suonano solo i due giochi Fuuki FG-3,
Asura Blade e Asura Buster).

- **Memoria**: ROM da 0, RAM da 2 MB (dalla fine di una ROM più grande), come sulla MoonSound. I file MSX mettono le
  intestazioni delle wave nel banco 4 (registro 2 = 0x10, cioè a 2 MB) e i campioni a 0x200000 e oltre. **libvgm (`vgm2wav`)
  senza la ROM `yrw801` mette la RAM a 0 e suona male questi file: sui brani MSX non è un riferimento.** Sui brani arcade sì
  (correlazione 0,97-0,98).
- Le wave sotto la 384 dei brani MSX stanno nella ROM della MoonSound, che nel VGM non c'è: mute nell'ascolto e nella conversione.
- **Altezza**: 22050 Hz × 2^ottava × (1024 + F-number) / 1024 (ottava 0, F-number 0 = metà della frequenza del chip).
- **Livello**: 102 nella tabella di `vgmplay.c`, misurato con libvgm su quattro raccolte arcade. Il volume
  dell'intestazione (0x7C, 0,188 dB per unità) dal 25-12-2026 IlaMED lo applica, come libvgm (vedi sotto, «Volume
  dell'intestazione»): le tarature dei chip sono state misurate sui brani con 0x7C = 0 e restano valide.
- **Il suono di una wave si prende dal chip** (`opl4_sample`): una voce suonata con l'ottava e l'F-number della prima nota
  che la usa (la velocità dell'inviluppo ne dipende), con l'inviluppo e l'LFO dell'intestazione, fino al silenzio o a 6 s. Il
  campione crudo con il loop teneva le note ferme dove il chip le fa decadere (inviluppo 0,70 contro 0,95).
- **La voce del render va accesa con il bit "level direct"** (registro 0x50 bit 0): senza, il livello scivola dal massimo
  dell'attenuazione e ogni attacco esce smorzato (Gunbird 2: inviluppo da 0,95 a -0,08).
- Va acceso NEW2 (porta 1, registro 5 = 3), altrimenti la parte wavetable tace.
- Risultati al 23-12 (inviluppo / spettrogramma, contro il chip): Strikers 1945 0,97 / 0,81, Gunbird 2 0,95 / 0,65, Tetris
  TGM2 0,73 / 0,68, Metal Dragon (MSX) 0,66 / 0,63, Bombaman (MSX) 0,52 / 0,66 e 6 dB sotto (non ancora visto perché).
  Un riferimento: Last Wave (Out Run) dà 0,94 / 0,75. All'ascolto (23-12) Strikers 1945, Gunbird 2 e Metal Dragon «paiono buoni».
- Prova: `host/tests/make_opl_ext_vgm.py opl4` (una wave nella RAM, otto note).
- **Il rilascio** (24-12-2026). Al key-off il chip non taglia la voce: la sfuma con il suo rilascio, e le note staccate suonano
  legate. Il modulo invece la tagliava: «i legati dell'originale» mancavano (Asura Blade «20 Underground Prison Stage»:
  120 ms suonati e 120 ms di coda, e nel modulo 100 ms di silenzio ogni 240 ms). Ora al key-off il convertitore misura sul
  chip come quella voce sfuma (i suoi registri di rilascio, l'ottava, il pseudo-riverbero e il damp, su una wave costante), e
  dalla riga del key-off il modulo segue quella curva con la colonna del volume, fino al silenzio (poi lo stop) o alla nota
  dopo (`opl4_release`, `relrow`).
- **I registri d'inviluppo vengono dall'intestazione della wave**: quando riceve il numero della wave il chip carica dalla sua
  intestazione LFO, attacco, decadimenti, rilascio e AM (registri 0x80, 0x98, 0xB0, 0xC8, 0xE0). I driver Psikyo non li
  scrivono mai: leggendo solo i registri scritti il rilascio era 0, «non si spegne mai», e le note restavano 4 s (Strikers 1945
  01 da 0,93 a 0,37). Il convertitore ora fa come il chip.
- Risultati del rilascio (inviluppo, 60 s, contro il chip): Asura Blade 20 da 0,59 a 0,89, 01 da 0,93 a 0,98, 02 da 0,97 a
  0,99; Gunbird 2 02 da 0,84 a 0,97; Tetris TGM2 02 da 0,86 a 0,90; gli altri uguali. Prova: `make_opl_ext_vgm.py opl4rel` e
  `host/tests/gaps.py` (le finestre dove il chip suona e il modulo è 9 dB sotto: 46% prima, 0 ora).

**La parte FM** (porte 0 e 1, 24-12-2026) è un OPL3: `vgm_opl_view` la fa vedere come i due banchi di uno YMF262, e le onde
wavetable (porta 2) restano allo YMF278B. Regole imparate, con il controllo della vista (`ILA_VGM_VIEW=1`, `opl_view.py`):

- **Frequenza**: l'FM dell'OPL4 va a clock / 684 (49515 Hz, ymfm), non a clock / 768 come l'uscita (44100 Hz): con 768 le note
  calavano e la correlazione era 0. Il clock dello YM3812 della vista è clock × 72 / 684.
- **Livello**: il chip mescola l'FM con il registro 0xF8 della porta 2 (bit 0-2 il sinistro, passi di 3 dB, 7 spento; la scala di
  ymfm su 2048). I Fuuki scrivono 0x1B: -9 dB. La vista lo porta come `fm4_gain` nel guadagno (`vgmplay.c`).
- **Uscite**: l'OPL4 manda al mix solo le uscite A e B dell'FM (DO2); C e D vanno su un'uscita a parte che non si sente.
- **Voci senza uscita**: una voce con C0 né su A né su B in modo OPL3 tace. Asura Blade tiene così le prime voci del banco 1, a
  4 operatori, e ci suona note per tutto il brano. Il banco OPL3 della vista (`Opl3Bank`) mandava su tutti e due i lati una voce
  senza A e B: ora solo una voce senza nessuna uscita (C0 mai scritto); la vista manda quelle voci sull'uscita C e trattiene i
  loro key-on (li rimanda se la voce riceve un'uscita mentre il tasto è giù), così la conversione non ne fa note. Senza, il
  modulo usciva 4,6 dB sopra.
- NEW2 (porta 1, registro 5, bit 1) è della parte wavetable: la vista lo lascia anche allo YMF278B, altrimenti nella vista le
  onde tacciono.
- **Controllo della vista** su Asura Blade «19 Chinese Stage»: 0,9994 con le onde, 0,9934 con le sole note FM (il resto è un
  campione di ritardo: l'OPL4 ricampiona il suo FM a 44100 Hz). Il banco 1 da solo: muto come nel chip.
- **Conversione, la sola parte FM** (inviluppo / spettrogramma, contro il chip, livello): «19 Chinese Stage» 0,988 / 0,796,
  +0,3 dB; «20 Underground Prison Stage» 0,975 / 0,795, +0,45 dB. Brani interi: 0,90 / 0,72 e 0,59 / 0,68 (il secondo è
  basso per le onde, non per l'FM). Non ancora ascoltati.
- Un secondo OPL4 (raro) o un OPL4 accanto a un altro OPL: la sua parte FM non si converte e lo dice il messaggio finale.
- Prova: `host/tests/make_opl_ext_vgm.py opl4fm` (quattro note FM, il mix a -9 dB): la vista suona come il chip, quattro note.

### YM2608 (OPNA): la voce ADPCM e la batteria, 24-12-2026

NEC PC-8801 / PC-9801 e qualche arcade (Tecmo World Cup '90, Mechanized Attack, Hatris, Tail to Nose). Prima si sentivano e si
convertivano solo FM e SSG. Ora si sente e si converte anche la voce ADPCM; la batteria interna no.

- **Batteria: serve una ROM che non c'è.** I sei suoni (cassa, rullante, piatto, charleston, tom, rimshot) sono campioni ADPCM-A
  in una ROM di 8 KB dentro il chip (in ymfm `set_start_end` in `ym2608::reset`, letti come `ACCESS_ADPCM_A`). Nel VGM non c'è e
  IlaMED non la ha: i key-on del registro 0x10 restano scartati (con una ROM vuota il decoder non resterebbe muto). libvgm
  (`vgm2wav`) ha la ROM dentro e la suona: **il riferimento per l'ascolto è `vgm2wav` sul VGM senza i key-on della batteria**.
  Per farla servirebbe la ROM dell'utente (`ym2608_adpcm_rom.bin`, 8 KB, il nome che usa l'esempio di ymfm), cercata come quella
  del QSound in `roms/`; non fatto.
- **ADPCM = quella dello Y8950 con un registro in meno davanti**: porta 1, 0x00 controllo, 0x01 tipo di memoria e panning,
  0x02-05 inizio e fine, 0x08 dati, 0x09-0A delta-N, 0x0B livello. Indirizzi in unità di 32 byte con ROM o DRAM a 8 bit (bit 0-1
  del registro 1), di **4 byte con la DRAM a 1 bit** (Hole Chaser scrive 0x00 e 0xC0 nel registro 1: unità di 4). Lo YM2610 invece
  ha uno spostamento fisso di 8: il suo percorso non si poteva riusare così com'è.
- **La memoria** si carica con il blocco 0x81 (tutti i brani di VGMRips trovati) o attraverso i registri: 0x00 = 0x60 (record +
  external), poi un byte alla volta nel registro 8, dall'indirizzo d'inizio al primo byte. Tutte e due le strade si sentono
  (`ymfm_external_write` per `ACCESS_ADPCM_B`) e si convertono (`opna_adpcm_write`). La memoria riscritta durante il brano si
  converte com'è alla fine, come per l'OPL4.
- **Il suono si prende dal chip**: `CHIP_CORE_YM2608` va a clock / 48 e l'ADPCM avanza a clock / 144 (con il prescaler a /6):
  si rende tre volte più lungo e si fa la media a gruppi di 3, come l'ADPCM-A dello YM2610. Con la lunghezza calcolata come per
  lo YM2610 il campione usciva lungo un terzo. Il prescaler (0x2D-0x2F) entra nell'altezza delle note, ma nessun brano provato
  lo scrive: non verificato.
- **Key-on**: registro 0 con execute + external, senza reset. I driver PC-98 scrivono `21` (reset) poi `A0`; Mechanized Attack
  `A0 A1 20 00 30 A0` (il primo `A0` riparte con i registri vecchi per pochi campioni) e chiude con `80`: execute **senza**
  external = la CPU alimenta la voce, che senza dati scivola su una **continua** fino al massimo. È così anche in libvgm e non si
  sente (uscita accoppiata in alternata), ma falsa i confronti per inviluppo (-0,04 e 9 dB invece di 0,98): **misurare con un
  passa-alto a 20 Hz**. La voce alimentata dalla CPU non si converte.
- **Livello**: nell'ascolto nessuna correzione, l'ADPCM esce come in libvgm entro 0,1 dB (Tecmo -0,6). Nel modulo
  `channel_gain` 6,1 dB (6,8 come lo YM2610 era 0,6-0,8 dB troppo forte su sei brani; ora fra -0,06 e +0,13).
- Risultati (24-12, 120 s, passa-alto a 20 Hz; inviluppo / livello / spettrogramma). Ascolto contro `vgm2wav` senza batteria,
  prima / dopo: Burning Point 0,888 / 0,997, Hole Chaser 0,788 / 1,000, Mechanized Attack 0,780 / 1,000, Metal Force
  0,501 / 0,999, Misty Blue 0,868 / 0,996, Tecmo World Cup '90 0,122 / 1,000; brani senza ADPCM (Hatris, Tail to Nose) uguali.
  Conversione contro l'ascolto di IlaMED, prima / dopo: 0,719 / 0,874, 0,778 / 0,920, 0,679 / 0,880, 0,485 / 0,944,
  0,859 / 0,981, 0,097 / 0,981. La sola voce ADPCM convertita contro il chip: 0,93-0,999 (spettrogramma 0,84-0,97). Il resto
  sono gli attacchi spostati dalla griglia delle righe: su Metal Force (0,933) le note escono 10-18 ms prima del key-on, con
  righe di 14,3 ms (guardato riga per riga). Non ancora ascoltati.
- Prova: `host/tests/make_opna_vgm.py adpcm` e `adpcmram` (otto note da un blocco 0x81 e dalla RAM scritta con i registri).
### Game Boy e Game Boy Color (24-12-2026)

3966 brani in 258 raccolte VGMRips. Core nostro (`core/chips/chip_gb.c`, da Pan Docs e gbdev), VGM 1.61, comando 0xB3
(registro = indirizzo - 0xFF10, RAM d'onda a 0x20-0x2F), clock 4194304 a 0x80 (bit 30 secondo chip, bit 31 Game Boy Color).

- **Riferimento d'ascolto**: `/usr/bin/vgm2wav` usa il core di SameBoy. Livello: 192 nella tabella di `vgmplay.c` (0 dB
  contro vgm2wav su 11 raccolte). Il volume dell'intestazione si applica dal 25-12 (Mega Man II, 0x7C = 243: da +2,1 a
  -0,3 dB contro vgm2wav; Pokémon 252: da +0,9 a +0,1). Una differenza voluta: il rumore molto acuto (NR43 0x00, 0x01, 0x08)
  è 3-6 dB sotto, perché il core integra il segnale su ogni campione invece di prenderne un punto: sopra i 22 kHz non
  ripiega niente (lo spettro del rumore di Super Mario Land e Mega Man II ne risente).
- **Il bit 31 (GBC) è raro**: quasi tutti i brani del Game Boy Color sono registrati senza (lo hanno Bob the Builder,
  DuckTales, Pocket Music, Stuart Little, Tom and Jerry Mousehunt, Colin McRae Rally, Hamtaro). Senza, la RAM d'onda
  scritta mentre la voce suona si perde, come su un DMG.
- **Il pulse diventa un'onda SCC a media zero**: alto = -(1-d)·144, basso = +d·144 (d = duty), l'onda della voce 3 come
  (15-2s)·4,8 meno la sua media. Il patch sta al clock dell'SCC (1789773): con 14318180 il periodo a 12 bit non scende
  sotto i 218 Hz e le note basse della voce 3 uscivano mezza ottava sopra (Castlevania II).
- **Riscritture di pochi campioni = una nota**: i driver scrivono NRx2 e poi il trigger a 1-4 campioni di distanza; fra le
  due scritture la voce suona già, e nascevano due note sulla stessa riga (una buttata, e con essa lo stop di quella dopo).
  Una nota partita da meno di 64 campioni viene sostituita da quella del trigger (`GB_BURST`). Castlevania II canale 1: da
  0,13 a 0,96 di inviluppo.
- **Retrigger per l'inviluppo** (CONVERSIONI §4): un trigger entro 1470 campioni dal precedente, stessa altezza (3%), stessa
  onda, non più forte, è un volume (`GB_RETRIG`).
- **Il rumore**: un secondo del chip per ogni NR43, a volume 15 su tutti e due i lati, in loop; l'inviluppo con la colonna
  del volume. Guadagno di canale 5,9 dB (le onde 10,9), misurato sul test sintetico.
- **RAM d'onda in streaming** (Little Nicky, Colin McRae Rally, Pocket Music, MusyX): il driver spegne il DAC, riscrive la
  RAM, riaccende e fa il trigger ogni 4 ms. Come voci d'onda erano 3868 note e più di 255 strumenti. Ora un tratto di
  riscritture (almeno 8, a meno di 50 ms l'una dall'altra) si prende dal chip come un campione a 22050 Hz (solo la voce 3,
  su tutti e due i lati, NR50 al massimo: pan e volume stanno nella nota); lo stesso tratto ripetuto (stessi byte d'onda,
  stessa altezza e livello, durata entro il 3%) è lo stesso campione. Sewer Rat: 203 tratti, 51 campioni. Little Nicky
  «Metal Head» suona tutto il brano così: un campione di 50 s (1,1 MB).
- **Il trigger che apre un tratto va tolto**: era una nota d'onda di 4 ms sulla stessa riga del campione, e il suo stop
  tagliava il campione (Sewer Rat voce 3 muta per il 79% del tempo, ora 0%).
- **Colpi di DC**: un DAC acceso su una voce spenta dà un livello costante; NR51 che lo sposta, o il DAC che si accende,
  fanno un gradino che il condensatore d'uscita scarica in ~6 ms. SameBoy li fa uguali. Nel modulo non ci sono (onde a media
  zero): Mario Tennis non fa mai partire la voce 3 con il DAC acceso, e quello che se ne sente sono solo questi colpi
  (v2s_ab la dà «MISSING»).
- **Misurare per canale con `ILA_V2S_KEEP=1`**: senza, il convertitore sposta le note di un canale su un'altra traccia
  libera e `v2s_ab.py` (che isola una traccia) le conta come silenzio (Little Nicky voce 1 «silent» 0,27, falso).
- Risultati al 24-12 (4 brani per raccolta, 30 s, per canale con `v2s_ab.py` e `ILA_V2S_KEEP=1`; spettro / inviluppo /
  |livello|): Super Mario Land 0,93 / 0,91 / 0,8 dB, Pokémon Rosso 0,96 / 0,92 / 0,1, Gargoyle's Quest (Capcom) 0,95 /
  0,96 / 0,0, Mega Man II 0,94 / 0,97 / 0,4, Castlevania II (Konami) 0,96 / 0,68 / 0,2 (voci a livello costante: la
  correlazione dell'inviluppo non dice niente), Mario Tennis (GBC) 0,91 / 0,98 / 0,2, Pokémon Pinball 0,93 / 0,98 / 0,4,
  Beatmania GB 0,94 / 0,96 / 0,2, Bob the Builder (bit GBC) 0,94 / 0,93 / 0,6, Little Nicky (streaming) 0,91 / 0,94 / 0,7,
  Colin McRae Rally (streaming) 0,95 / 0,98 / 0,4. I file per l'ascolto in `build/ascolto-gameboy/`.
- Prova: `host/tests/make_gb_vgm.py` (inviluppo, durata, sweep fuori scala, retrigger, RAM d'onda, rumore a 15 e 7 bit,
  NR51) con `gb_check.py`, per DMG e GBC.

### APU del NES (2A03) e Famicom Disk System, 24-12-2026

Il chip che serve a più brani di VGMRips ancora muti (7218 brani, 547 raccolte). Core nostro (`core/chips/chip_nes.c`):
contatori di lunghezza, inviluppi, sweep, sequenziatore a 4/5 passi, contatore lineare del triangolo, LFSR del rumore nei due
modi, DMC con il contatore delta e la lettura dalla memoria, mixer non lineare di nesdev; canale d'onda FDS (64 passi,
modulazione, inviluppi). Il riferimento è `vgm2wav` (libvgm, che usa il core di NSFPlay).

- **Formato**: clock a 0x84 (bit 31 = FDS, bit 30 = due chip), VGM 1.61 e oltre. Comando 0xB4 aa dd: aa 0x00-0x1F = $4000-$401F,
  0x20-0x3E = $4080-$409E, 0x3F = $4023, 0x40-0x7F = la RAM d'onda dell'FDS; bit 7 di aa = secondo chip. I campioni DMC stanno
  nei blocchi 0xC2 (scrittura in RAM, indirizzo a 16 bit, quello della CPU: $C000 e oltre). **Vanno applicati nell'ordine del
  flusso**: Gimmick riscrive i banchi 33 volte durante il brano.
- **Filtri d'uscita**: libvgm non applica i passa-alto a 90 e 440 Hz di nesdev (con i filtri il triangolo esce 5-11 dB sotto
  nei bassi). Spenti di default, con un solo blocco della continua; `ILA_NES_FILTERS=1` li accende.
- **Il triangolo parte da 0** (il passo 16 della sua sequenza), come in libvgm: tenuto a 15 dal reset comprimeva il DMC di 2,4 dB.
- **Mixer**: la formula esatta di nesdev per il gruppo triangolo/rumore/DMC, con una tabella indicizzata dalla somma pesata
  (l'approssimazione lineare dava il triangolo +0,8 dB). Livello base 248 nella tabella di `vgmplay.c`.
- **Il DMC di libvgm è diverso**: NSFPlay divide la tensione del gruppo fra i tre canali in proporzione e poi *inverte* il DMC.
  Con il DMC a un livello alto il triangolo e il rumore in libvgm suonano più forte (fino a 4 dB) che con la formula di nesdev,
  che invece li comprime. Sui brani con molto DMC IlaMED esce 1,5-3,5 dB sotto `vgm2wav` (Super Mario Bros. 3, Castlevania III,
  Journey to Silius); da soli i canali coincidono (±0,5 dB). Non ho trovato prove sull'hardware dell'inversione: si è tenuto
  nesdev. Il modulo, che somma i canali, finisce vicino a libvgm (SMB3: modulo +3,1 dB sopra il nostro ascolto).
- **FDS**: il suo livello rispetto all'APU è 2,4 volte l'onda quadra al volume massimo (misurato su libvgm: +0,0 dB); passa-basso
  proprio a circa 2 kHz. Nel modulo il passa-basso sta nello strumento (`WavePatch.lp_hz` = 2000, un polo, applicato a ogni
  registrazione dello strumento, salvato nel file): senza, il giro d'onda a 44,1 kHz era più acuto del chip (24-12-2026: spettro
  del canale FDS da solo 0,927 -> 0,970 in Dracula II, 0,963 -> 0,979 in Metroid; livello FDS alzato da +1,8 a +3,0 dB, ora
  -0,2 dB in tutti e due). Il taglio è giusto alla nota registrata, e si sposta con la nota dentro l'intervallo di uno strumento. libvgm non toglie la continua dell'FDS: a ogni attacco ha un tonfo a 50 Hz che IlaMED non ha.
- **Volume dell'intestazione** (0x7C) applicato dal 25-12-2026: Gimmick (valore 50, +9,4 dB) da -11,7 a -2,3 dB contro
  `vgm2wav`; il resto è il mixer del DMC (sopra). L'utente l'aveva sentito «più basso di volume».
- **I livelli contro `vgm2wav` si misurano dopo un passa-alto a 40 Hz**: libvgm lascia la continua del NES e i gradini di
  $4011, IlaMED li toglie. Senza il filtro sembra che tutto il NES sia 8 dB sotto (successo il 25-12).
- **Il rumore di libvgm parte a caso** (LFSR casuale al reset): il rumore si confronta solo per livello e spettro.

Conversione (`vgm2song.c`):

- Onde quadre e triangolo: voci WavePatch del `CHIP_K051649` (32 passi: duty 4/8/16/24 passi alti; il triangolo a 4 bit esatti).
  Volume a 4 bit e inviluppo nella colonna del volume; il triangolo a livello fisso. Un cambio di duty è uno strumento nuovo.
- **Nota nuova solo quando il periodo è stato scritto**: se l'altezza cambia senza scritture (lo sweep, la modulazione dell'FDS)
  è uno scivolamento. Prima lo sweep della prova faceva 12 note invece di una, la modulazione FDS 16 note invece di 4.
- **Il triangolo**: $400B ricarica i contatori ma non riparte mai l'onda, e i driver Sunsoft lo scrivono a ogni frame spostando
  l'altezza di un semitono alla volta (il basso di Journey to Silius e Gimmick!: 155, 146, 138 Hz in tre frame). Nota nuova solo
  se era muto; un triangolo che suona e cambia altezza è un cambio d'altezza della stessa nota. Prima (nota nuova a ogni mezzo
  semitono) ogni frame ripartiva l'onda: un clic ogni 16 ms, sentito come rumore dall'utente il 24-12 («strumento di fondo
  trasformato in rumore»). Altezza del triangolo contro il chip (`v2s_ab`, colonna pitch): Silius 0,14 → 0,58, Gimmick 03
  0,08 → 0,36, 05 0,17 → 0,39, 07 0,08 → 0,29; nessun canale peggiora oltre 0,03.
- **Il volume scritto un campione prima del periodo** (il log del VGM separa di un campione le scritture dello stesso frame):
  faceva una nota di un campione con l'altezza vecchia e poi quella giusta, sulla stessa riga; il modulo ne teneva una sola e
  restava muto (Dracula II, onda quadra 1: 2 dB sotto; DuckTales, rumore: 202 note perse). Una nota NES di meno di 2 ms che è
  ancora l'ultima viene sostituita dalla nuova (`nes_glitch`).
- **DMC**: un campione per indirizzo, lunghezza, loop e contenuto (l'hash dei byte: i banchi cambiano), decodificato dal livello
  da cui parte la prima nota, tolta la media. Un campione parte solo con una scrittura in $4015 a DMC fermo (ancora da
  leggere zero byte): il buffer pieno non conta, altrimenti Journey to Silius dava 5 note invece di 403.
- **La nota parte alla scrittura, non al quarto di frame dopo**: dopo $4003/$400F l'inviluppo vale ancora il livello vecchio
  fino al quarto di frame seguente (fino a 4 ms), e il triangolo dopo $400B tace finché il contatore lineare non si ricarica.
  Il convertitore guarda ogni 10 ms e vedeva la nota tardi, sulla riga della nota dopo: Silius perdeva 178 note (triangolo e
  rumore), Gimmick 87. `ila_nes_voice` ora dà il livello che il chip avrà (15 a inviluppo ripartito, il carico del contatore
  lineare se va ricaricato).
- **Rumore**: un campione registrato dal LFSR per ogni periodo e modo (lungo: fino a 0,5 s; corto: cicli interi di 93 passi).
- **Il riparto delle note in strumenti** (comune a tutti i chip) poteva tagliare oltre la nota più alta e rifare all'infinito lo
  stesso intervallo vuoto: 255 strumenti uguali in Mega Man 2. Ora il taglio resta dentro l'intervallo.
- Livelli per canale (`nes_db`, dB: onde quadre -3,2, triangolo +0,75, rumore -4,5, DMC +4,8, FDS +3,0 col suo passa-basso), dai canali da soli
  contro il nostro ascolto su sei raccolte (FDS su un solo brano, Dracula II: il modulo non ha il suo passa-basso ed è più
  acuto, +2,6 dB a 4-12 kHz). Nei canali da soli `solo.py` azzera $4011: nel brano intero il DMC alto comprime triangolo e
  rumore nel chip ma non nel modulo, che per questo esce più forte nei brani con molto DMC (SMB3 +3,2 dB).
- Non convertiti: i campioni scritti direttamente nel DAC ($4011, voci e batterie di alcuni giochi); il secondo APU non è stato
  provato.

Risultati al 24-12 (60 s; ascolto contro `vgm2wav`, modulo contro il nostro ascolto: livello, inviluppo, spettrogramma). File in
`build/ascolto-nes/` (`.0-riferimento-vgm2wav`, `.1-ascolto-chip`, `.2-modulo`, `.ilmd`):

| Brano | ascolto: livello / forma d'onda | modulo: livello / inviluppo / spettro |
| :--- | :--- | :--- |
| Mega Man 2 «Title» (Capcom) | -0,05 dB / 0,32 | +0,25 dB / 0,66 / 0,71 |
| DuckTales «The Amazon» (Capcom) | -0,01 dB / 0,13 | +0,23 dB / 0,88 / 0,68 |
| Castlevania III «Beginning» (Konami, DMC) | -2,3 dB / -0,07 | +1,5 dB / 0,68 / 0,73 |
| Super Mario Bros. 3 «Overworld» (Nintendo, DMC) | -3,4 dB / 0,04 | +3,2 dB / 0,94 / 0,80 |
| Journey to Silius «Stage 1» (Sunsoft, basso DMC) | -2,0 dB / 0,02 | +0,6 dB / 0,43 / 0,74 |
| Gimmick! «Happy Birthday» (Sunsoft, DMC e 5B) | -11,8 dB (vol. 50) | +1,6 dB / 0,84 / 0,72 |
| Metroid FDS «Title» (Nintendo, FDS) | +0,01 dB | -0,12 dB / 0,90 / 0,80 |
| Dracula II «Bloody Tears» (Konami, FDS) | -1,7 dB | +1,2 dB / 0,90 / 0,76 |

L'inviluppo dell'ascolto contro libvgm è basso per il rumore casuale; i canali da soli coincidono entro 0,5 dB, tranne il DMC
con il mixer diverso. L'inviluppo basso di Silius (0,43; il DMC da solo 0,59 con i livelli uguali entro 0,5 dB ogni 0,25 s)
viene dal basso DMC continuo, che non ha quasi inviluppo da confrontare. Note perse: Silius 1, gli altri 0. Il modulo
compatto (`ilarender compact`) su Mega Man 2, SMB3 (DMC) e Metroid (FDS): inviluppo 0,64 / 0,95 / 0,90. Non ancora ascoltati. Prova: `host/tests/make_nes_vgm.py apu` e `fds`.

### Strumenti a onda: un giro a 44,1 kHz (24-12-2026)

Vale per tutte le voci fatte con una patch `CHIP_K051649` o `CHIP_NAMCO_WSG` senza macro (SCC, NES, Game Boy, HuC6280, WSG).
L'utente sentiva il timbro dell'HuC6280 «sbagliato»: canale per canale lo spettro coincideva (0,97), ma sopra i 12 kHz il
modulo aveva 15-25 dB meno del chip. Lo strumento era reso a 22 kHz (il controllo `smp_needs_more` chiede il 10% dell'energia
sopra i 10 kHz, che un'onda a gradini non ha mai) e i gradini dell'onda, il «taglio» del PC Engine, sparivano. Ora:

- una voce a onda senza macro è lo stesso giro ripetuto: resa per 160 ms (`WAVE_HOLD_MS`) con il loop trovato, a 44,1 kHz;
  se il loop non si trova si torna alla durata di prima;
- 12-22 kHz contro il chip: Gradius 0,35% (chip 0,31%, prima 0,01%), Soldier Blade 0,14% (0,18%), Ys 0,86% (0,98%);
- i moduli sono più piccoli di un terzo (Gradius 469 → 310 KB, Ys 453 → 303 KB): prima ogni strumento teneva fino a 4 s;
- sul NES la media dello spettro per canale sale da 0,925 a 0,935. Peggiora l'FDS di Dracula II (0,95 → 0,93): il chip ha il
  suo passa-basso a 2 kHz, il modulo no, e il rendering a 22 kHz lo imitava per caso.
- La prova del Game Boy (`gb_check.py`) non conta più le finestre a cavallo di un inizio o di una fine di nota (10 dB dalla
  vicina): la fine a 2,80 s cade 8 ms dentro la finestra, e uno spostamento di pochi ms sulla griglia delle righe la faceva fallire.

### HuC6280 (PC Engine), 24-12-2026

TurboGrafx-16, PC Engine, SuperGrafx e la parte PSG dei CD-ROM² (4210 brani in 247 raccolte di VGMRips). Core nostro
(`core/chips/chip_huc6280.c`, scritto dal comportamento descritto per MAME e mednafen), stream DAC del VGM
(`core/vgm/vgm_stream.c`), conversione in `vgm2song.c` (`hu_*`, `dda_*`).

- **Che cosa usano i brani** (censimento su 4210 file): rumore in 2068, DDA scritto dalla CPU in 879, stream DAC (0x90-0x95,
  tipo chip 0x1B) in circa 105 (Fighting Run, Metal Stoker, Cyber Dodge...), l'LFO solo in 11 (Hana Taaka Daka, Hany), nessun
  secondo chip. 72 file v1.72 di giochi CD (Alnam no Kiba, Cyber City Oedo, Star Parodier...) hanno un comando 0x32 dd non
  documentato: ignorato.
- **`vgm2wav` (libvgm) non è un riferimento per la forma d'onda**: usa il core di Ootake, con la polarità rovesciata, il
  periodo contato come frequenza - 1, passi di volume di 1,09 dB e lo zero del DDA spostato (un DC). La correlazione d'onda
  esce negativa senza che niente sia sbagliato: si giudica con inviluppo e spettrogramma, dopo un passa-alto a 20 Hz (senza, il
  DC del riferimento falsa l'inviluppo: Fighting Run -14 contro -18 dB). Il volume dell'intestazione (0x7C, 0,188 dB per
  unità) dal 25-12 lo applica anche IlaMED: prima Street Fighter II' (22) e Hana Taaka Daka (19) suonavano 4 dB sotto.
- **Livello** (`chip_lvl` 256 in `vgmplay.c`): contro `vgm2wav`, sui dieci brani misurati con 0x7C = 0, fra -2,2
  (Parodius 07) e +0,9 dB (Splatterhouse 02); Ys -1,2. Perché Parodius e Ys stiano sotto non l'ho visto.
- **Il volume**: 1,5 dB a passo; il volume della voce (5 bit) e i due bilanciamenti (generale, registro 1, e della voce,
  registro 5, 4 bit a lato, n → 2n + 1) si sommano in attenuazione, e da 31 passi in su il lato tace. **Nel modulo la parte
  comune ai due lati va nel volume della nota (`hu_vol`), il pan riceve solo la differenza** (`pan_levels`). Prima il
  bilanciamento stava tutto nel pan: nei brani che non spostano niente il pan non si usa, e il bilanciamento generale (Detana
  TwinBee lo tiene basso) andava perso: +6 dB, inviluppo 0,44; ora 0,86 e +0,8 dB (Detana non sposta niente: le tracce
  restano alternate a sinistra e a destra, ±2,7 dB per lato, come vuole la regola generale del pan). Molti driver fanno gli inviluppi con il
  bilanciamento (Hana Taaka Daka scende 0xCC, 0xBB, 0xAA... a ogni nota): anche quello diventa colonna del volume.
- **Le onde** sono strumenti dello SCC (`CHIP_K051649`), 32 passi da 5 a 8 bit: lo SCC al suo clock di sempre ha gli stessi
  periodi (periodo - 1), quindi la patch non porta un clock. Un'onda nuova scritta su una voce che suona è una nota nuova.
- **Il DDA**: la CPU scrive i campioni uno a uno (Bonk circa 3,5 kHz, Street Fighter II' circa 7 kHz). Un suono comincia
  alla prima scrittura e finisce dove: le scritture si fermano per più di 25 ms; la voce tiene lo stesso valore per 30 ms
  (Bonk scrive 16 di continuo fra un colpo e l'altro); la voce si spegne o si riaccende (Bonk e Parodius riaccendono a ogni
  colpo); il DDA si spegne. I valori uguali in coda si tagliano. Lo stesso suono, o l'inizio di uno già sentito, con la stessa
  velocità (±2,5%) è lo stesso sample; uno più lungo prende il suo posto. **Il volume all'inizio va preso quando il suono
  comincia a sentirsi**: Hana Taaka Daka accende il DDA a bilanciamento 0 e lo alza dopo la prima scrittura, e la grancassa
  usciva a volume 0 (la voce 6, -10,7 dB). **Un bilanciamento cambiato durante un suono DDA** è un cambio di volume con
  la sua parte di pan (`vp`) di quel momento, non di quando il suono finisce: con quella della fine Street Fighter II', che
  porta la voce 5 da 0xDD a 0xF0 e 0x0F a metà suono, usciva 0,76 e +0,6 dB; ora 0,79 e +0,15.
- **Gli stream DAC** diventano scritture mentre il brano scorre (`vgm_stream.c`, lo stesso motore dell'OKIM6258, sotto): per il
  convertitore sono scritture al DDA come le altre (porta 0x10 + voce). Anche il player le usa (`vgmplay.c`, anche nel seek).
- **Il rumore** (voci 5 e 6): un sample del chip, mezzo secondo in loop, per ogni frequenza (31 - n) × 64 clock.
- **L'LFO** (la voce 2 modula la frequenza della voce 1; la voce 2 tace): seguito come cambi d'altezza ogni 10 ms. Basta per
  i vibrati lenti dei brani (Hana Taaka Daka: 8,7 Hz, ±1 semitono); una modulazione veloce (un timbro) non si rende.
  **Con l'LFO acceso un salto d'altezza non è una nota nuova**: la regola dei PSG (più di mezzo semitono, nota nuova)
  rifaceva l'attacco a ogni passo del vibrato, e due note sulla stessa riga ne perdevano una (Hana Taaka Daka 18: 58 note
  perse; ora nessuna, la voce 1 è una nota con i 0FFD).
- **Il mute del core segue i canali del convertitore**: bit 0-5 le onde, 6-11 il DDA, 12-13 il rumore delle voci 5 e 6, così
  `compact`, `remix` e `ILA_VGM_ONLY` sentono un canale da solo. Una maschera di sole voci (quella dell'editor, bit 0-5)
  ammutolisce tutta la voce.
- **Livelli nel modulo** (`HU_WAVE_DB` 2,8, `HU_DDA_DB` -3,4, `HU_NOISE_DB` -1,5), misurati voce per voce contro il chip
  (una traccia per canale, `ILA_V2S_KEEP=1`; Gradius, Street Fighter II', Bonk, Splatterhouse, Ys, Hana Taaka Daka): 35
  canali su 38 entro ±0,25 dB; il rumore +0,4 (Splatterhouse) e -0,6 (Ys). Fuori: un'onda con armoniche alte, Splatterhouse 02 voce 6 a 828 Hz
  con la sedicesima armonica a 13 kHz, +1,8 dB (il chip ne media la parte alta, il sample no).
- **Risultati** (60 s, inviluppo / spettrogramma, livello; ascolto contro `vgm2wav`, poi modulo contro l'ascolto):
  Bonk 02 0,97 / 0,88 +0,3 dB, 0,97 / 0,81 +0,3; Soldier Blade 03 0,75 / 0,80, 0,77 / 0,76 +0,15; Ys I-II (CD) 01 0,70 / 0,72,
  0,73 / 0,73 +0,7; Street Fighter II' 02 0,80 / 0,84 (-4,7 dB: 0x7C), 0,79 / 0,80 +0,15; Gradius 03 0,80 / 0,85, 0,78 / 0,82
  0,0; Parodius 07 0,80 / 0,82, 0,79 / 0,81 +0,1; Detana TwinBee 17 (voce DDA) 0,89 / 0,78, 0,86 / 0,79 +0,8; Splatterhouse
  02 0,90 / 0,66, 0,93 / 0,70 +0,2; Metal Stoker 01 (stream) 0,92 / 0,86, 0,92 / 0,77 0,0; Fighting Run 02 (stream) 0,70 /
  0,85, 0,70 / 0,82 +0,1; Daimakaimura 03 (SuperGrafx) 0,91 / 0,84, 0,93 / 0,85 0,0; Hana Taaka Daka 18 (LFO, 30 s) 0,88 /
  0,75, 0,87 / 0,76 -0,1. Voce per voce (una traccia per canale) il modulo sta fra 0,89 e 1,00 d'inviluppo: il brano intero
  scende per i battimenti fra le voci, non per una voce. Non ancora ascoltati.
- Prova: `host/tests/make_huc6280_vgm.py` (onde, DDA dalla CPU, stream DAC, rumore): note, sample e livello.

- **DDA a gradini (24-12-2026)**: «Fighting Run 02 e Detana TwinBee sono cupi». I campioni DDA sono a circa 6,8 kHz: sul chip ogni
  valore resta fermo fino al successivo e i gradini sono gli acuti (sopra 4 kHz: l'1% dell'energia del canale); il mixer con
  l'interpolazione li lisciava e sopra 4 kHz non restava niente. Ora lo strumento ha `steps` = 1 (chunk `ISTP` nel `.ilmd`) e il
  mixer suona quella voce senza interpolazione. Spettro del canale DDA da solo contro il chip: Fighting Run 0,935 -> 0,982,
  Detana 0,897 -> 0,992; nessun byte in più. Scartato: ripetere ogni valore 3 o 6 volte (Fighting Run da 1,1 a 2,1 / 3,5 MB).
- **Un cambio d'altezza non è una nota nuova (25-12-2026)**: «Detana TwinBee è meno frizzantino dell'originale» (Fighting
  Run approvato). Spettro del brano intero uguale entro 1 dB in ogni banda: il difetto era nel tempo. La voce 5 è un glissato
  che scende di circa un semitono ogni 17 ms; la regola dei PSG (più di mezzo semitono = nota nuova) ne faceva una nota a ogni
  passo, con l'onda ripartita da capo e lo strumento cambiato a metà (intonazione 0,29). L'onda dell'HuC6280 non riparte mai
  per una frequenza nuova: ora una voce a onda è una nota nuova solo quando si accende (bit 7 del registro 4) o dopo un
  silenzio, gli altri salti sono 0FFD. Detana voce 5: intonazione 0,29 -> 0,94, spettro 0,925 -> 0,982, 52 -> 19 strumenti;
  intonazione meglio o uguale in tutti i 12 brani. In Gradius 03 le «riprese» della voce 5 (una nota sola che si gonfia di
  volume) prima erano note inventate, ora sono cambi di volume, come sul chip: l'inviluppo scende da 0,988 a 0,955, perché un
  volume cade a inizio riga e una nota anche a metà.
- **Il rumore a gradini (25-12-2026; HuC6280, NES, Game Boy)**: «gli acuti di TwinBee sono ancora tarpati rispetto al vgm2wav».
  Banda per banda contro il riferimento il modulo era uguale fino a 16 kHz e sotto di 2,6 dB in media sopra (fino a -18 a
  17,5 s). Voce per voce: i piatti, il rumore della voce 5, hanno sul chip il 25% dell'energia sopra i 16 kHz, nel modulo il 4%
  (-9 dB). Il sample del rumore è registrato alla sua velocità, ma la nota più vicina e il fine-tune non la danno mai giusta, e
  il mixer interpolava fra i valori: su un rumore bianco l'interpolazione lineare toglie la cima. Ora anche i rumori hanno
  `steps` = 1, come il DDA: sopra i 16 kHz Detana -9,0 -> +0,2 dB, Game Boy Beatmania -8,1 -> +0,7, NES SMB3 -10,2 -> -0,7,
  Mega Man 2 -11,1 -> -2,9; sotto non cambia niente. Le voci a onda perdono ancora 1-2,6 dB sopra i 16 kHz (interpolate, per
  non avere aliasing alle note lontane da quella registrata). **Controllo**: un difetto negli acuti si cerca voce per voce,
  per bande; il brano intero lo diluisce (Detana: -0,6 dB sopra i 16 kHz nel mix contro -9 nel rumore da solo).
- **La trasposizione segue anche le altezze a cui scivolano le note** (tutti i chip): la gamma di uno strumento si prendeva solo
  dalle note d'attacco, e un cambio d'altezza sotto il C-1 del tracker si buttava (`note < 1`). Splatterhouse 02, voce 1: una
  nota sola il cui basso scende di 14 semitoni restava ferma sulla nota più bassa (intonazione 0,69); ora 0,95.
- **`v2s_ab.py` con le tracce unite**: suona da sola la traccia in cui comincia un canale, ma il convertitore può spostare un
  pezzo del canale su un'altra traccia libera. Detana voce 1 dava 0,68 di spettro e il 26% di silenzio, con il brano intero
  identico campione per campione a quello con una traccia per canale (`ILA_V2S_KEEP=1`). Un canale che sembra rotto si
  riguarda con `ILA_V2S_KEEP=1` prima di cercare il difetto.

### OKI MSM6258 (Sharp X68000) e flussi DAC, 24-12-2026

Una voce ADPCM a 4 bit accanto allo YM2151 (3062 brani in 161 raccolte di VGMRips, cartella Computers/Sharp). Core nostro in
`chip_pcm.c` (decodificatore OKI comune con l'OKIM6295: `ila_oki_diff`), conversione in `vgm2song.c` (`m58_*`).

- **I dati arrivano dai flussi DAC** (comandi 0x90-0x95), quasi mai con 0xB7 registro 1: blocco di tipo 0x04, 0x95 (inizia il
  blocco n), 0x94 (stop), 0x92 a vclk/2 (7813, 5208, 3906). I flussi si fanno in `core/vgm/vgm_stream.c` **mentre il brano
  suona**: un "runner" legge da solo i comandi 0x9x della lista e dà la scrittura dopo. Niente lista delle scritture: Galaga '88
  «20» ne fa 976 mila in 136 s (11 MB a 12 byte l'una), il runner tiene solo i blocchi dati (44 KB). Usato da `vgmplay.c`
  (anche nel seek e al loop: `vgm_streams_seek` riparte dall'inizio e conta i dati saltati) e da `collect()` in `vgm2song.c`.
  Dopo un seek le scritture dei flussi sono le stesse di un ascolto dall'inizio (611 mila su 611 mila, Bosconian). Il DAC
  tiene il livello dell'ultimo dato: nel seek si riscrive l'ultimo saltato (`vgm_streams_held`), tranne all'MSM6258, che lo
  metterebbe in coda; senza, una pausa di Smash TV restava su un altro livello di continua.
- Come libvgm: i comandi di un istante vengono prima delle scritture di quell'istante; il dato k parte a t0 + k·44100/freq;
  la lunghezza in "ms" (modo 2 di 0x93) è 1000·len/freq (così la conta libvgm); oltre la fine del banco non si scrive ma il
  tempo va avanti; un cambio di frequenza mentre suona tiene il tempo del dato dopo. Blocchi compressi (0x40-0x7E, tabella
  0x7F) letti: Black Knight 2000 e Total Carnage ne hanno.
- **Intestazione**: clock a 0x90 (8 MHz sui file X68000), flag a 0x94: bit 0-1 il divisore (1024, 768, 512, 512), bit 2
  l'ADPCM a 4 bit (i file hanno 4 o 6), bit 3 l'uscita a 12 bit (senza: 10). Registri privati di libvgm: 8-0x0B il clock (preso
  a 0x0B), 0x0C il divisore; i driver lo cambiano durante il brano. Asuka 120% e Garou Densetsu 2 scrivono anche 0x10-0x17:
  nessun registro, ignorati come in libvgm.
- **Pan**: registro 2, bit 1 = sinistra spenta, bit 0 = destra spenta. Garou Densetsu 2 «Title» lo scrive 12697 volte.
- **Il ritorno verso lo zero non c'è**: libvgm (da XM6) fa `segnale·245/256` a ogni nibble, la scheda tecnica no. Senza, il
  livello vaga e a uno stop resta un gradino: c'è un passa-alto a 10 Hz all'uscita (il condensatore della scheda), con lo
  stato in 1/256 (arrotondato a ogni campione lasciava -310 di continua). Differenza con libvgm: sotto i 150 Hz (+1,3 dB a
  banda intera su Bosconian), il confronto si fa a 150 Hz - 5 kHz.
- **Ascolto contro `vgm2wav`**, l'MSM6258 da solo (lo YM2151 tolto dal file), inviluppo / spettrogramma / livello:
  Akumajo Dracula 14 0,975 / 0,997 / -0,4 dB; Asuka 120% 10 0,999 / 0,986 / +0,9; Bosconian 10 0,998 / 0,987 / +0,3;
  TwinBee 09 0,967 / 0,994 / -0,3; Fantasy Zone 30 1,000 / 0,976; Final Fight 13 0,998 / 0,999 / +0,9; Galaga '88 20
  0,998 / 0,998 / +0,9; Garou Densetsu 2 12 0,998 / 0,975 / -0,8; Genocide 2 54 0,998 / 0,984; Gradius II 12 0,986 / 1,000.
  Fantasy Zone -6,1, Genocide 2 +6,9 e Gradius II +4,0 dB erano il volume dell'intestazione (0x7C = 32, -32, -19), che IlaMED
  applica dal 25-12-2026 (questi numeri sono di prima). Brani interi con lo YM2151: da 0,959 / 0,982 a 0,999 / 1,000 (Fantasy Zone 0,886 / 0,919, il suo volume).
  I driver (MXDRV, ZMUSIC, MCDRV...) non sono scritti nei txt delle raccolte e non sono stati verificati: le dieci sono
  giochi di case diverse.
- **Conversione**: una frase va dal play allo stop; la chiudono anche un altro play (il decodificatore riparte), un nuovo
  0x93 / 0x95 sul flusso che porta i dati (un altro suono) e 50 ms senza dati. I byte di ogni frase vanno in un buffer
  (`Ctx.cap`); il campione si decodifica da fermo con lo stesso codice e lo stesso passa-alto del core (`ila_m58_decode`).
  **Uno solo per i byte uguali, anche quando una frase è l'inizio di un'altra** (si tiene la più lunga); i byte di una frase
  già nota si tolgono dal buffer. La nota si apre al primo byte e il campione si sceglie alla chiusura (`cap_note`,
  `cap_note_end`); i cambi di divisore e clock sono cambi di altezza; il pan dal registro 2. Livello: +11,2 dB in
  `channel_gain`, misurato su dieci raccolte (scarto da -0,7 a +0,2 dB).
- Conversione contro l'ascolto di IlaMED, l'MSM6258 da solo: da 0,876 / 0,979 (Galaga '88) a 0,970 / 0,985 (Akumajo
  Dracula), in media 0,93 / 0,95. Gli attacchi del modulo arrivano 10-20 ms prima: è la griglia delle righe (13 ms), non il
  chip. Campioni: da 10 (Fantasy Zone, Galaga '88) a 139 (TwinBee, 902 KB a 16 bit, voci lunghe). Brani interi: da 0,74 a 0,93.
  Non ancora ascoltati.
- **Lo YM2612 portato dai flussi** (registro 0x2A): nella cartella MegaDrive di VGMRips non ce n'è nessuno (solo il PWM del
  32X, che IlaMED non ha); ci sono in IBM PC (Jim Power, 4D Sports), Midway (Smash TV, NBA Jam, Mortal Kombat, Total
  Carnage) e Williams (Black Knight 2000). Ascolto contro `vgm2wav`, prima / dopo (inviluppo / spettrogramma): Jim Power 01
  0,981 / 0,927 → 0,989 / 0,979; 4D Sports Tennis 01 0,460 / 0,631 → 0,706 / 0,738; Total Carnage 03 0,692 / 0,777 → 0,850 /
  0,961; Smash TV 02 0,810 / 0,884 → 0,854 / 0,917. Lo YM2612 da solo (YM2151 tolto): 1,000 / 1,000 (Smash TV 02) e
  1,000 / 0,996 (Black Knight 2000 03, blocco compresso), ma 6,8 e 4,7 dB sotto `vgm2wav`: 6,0 dB vengono dal clock dello
  YM2151 rimasto nell'intestazione (IlaMED abbassa il mix quando i chip sono due, anche se uno tace; libvgm no: tolto il clock,
  -0,7 dB), il resto dal volume dell'intestazione. È la regola di prima, non i flussi; i brani interi hanno i loro scarti. Nella conversione i byte
  del flusso vanno nella traccia `YM2612 DAC` come i 0x8n (`sdac_*`, campioni dal buffer, uno per i byte uguali): Total
  Carnage 03 0,915 / 0,904 → 0,938 / 0,924, 4D Sports Tennis 02 0,951 / 0,833 → 0,962 / 0,886.
- Anche gli altri chip prendono i flussi: i PC-98 usano il volume dell'SSG (registro 0x0A) come DAC: Totsugeki! Mix «04»
  0,489 / 0,336 → 0,992 / 0,968, Rusty «01» 0,268 → 0,954. Nella conversione quelle scritture non diventano note (il modulo
  resta com'era). Fuori: SN76489, OKIM6295, QSound (un dato sono più scritture), PWM, e i chip senza core.
- I file senza flussi suonano e si convertono identici byte per byte (13 brani in WAV, 3 conversioni in .ilmd).
- Prova: `host/tests/make_dac_stream_vgm.py` (un tono ADPCM a /512, poi lo stesso a /768 solo a sinistra: due note, un
  campione; il DAC dello YM2612 con 0x8n e con un flusso: stesso suono, stesso modulo).

## 2h. Brani già mixati (stream, `.ilastream`): da MAME, da un VGM o da un brano (23-12-2026)

Dal port di Chequered Flag (`docs/STREAM_DA_MAME.md`, repository `ChessFlag`): quando un brano non sta come modulo o non si rifà bene,
il gioco riceve il suono già mixato in due canali, letto dal disco mentre suona. Comandi e player: `MANUAL.md` 22b, `player/README.md`.

**Che cosa si converte.** `ilarender stream` prende un brano IlaMED (il render dell'editor), un VGM (il suono dei chip, con il suo
loop), un SPC (il chip SNES, fino al punto in cui la musica ricomincia, trovato come fa `compact`) o un WAV. Dall'arcade il suono più
vicino è **MAME stesso**: il WAV di una registrazione di un comando sonoro alla volta.

**Catturare da MAME un comando alla volta** (in Chequered Flag: `snd/capture.sh` e `snd/cmdlog.lua` di quel repository):
- MAME senza video né audio, veloce: `-video none -sound none -wavwrite mame.wav -nothrottle`, con uno script Lua (`-autoboot_script`).
- A scheda ferma (qualche secondo dopo l'avvio) lo script scrive **un solo comando** nel latch del suono; quelli che manda la CPU
  principale li sostituisce con una voce vuota della tabella dei comandi del driver (in CF $94), così si sente solo quel brano.
- Ogni scrittura ai chip va nel registro con il tempo esatto (`manager.machine.time`, attosecondi); il **tempo 0 è la scrittura del
  comando**. Dal WAV si prende da lì.
- **Il punto di loop esatto**: a ogni tick del driver (in CF l'NMI della CPU audio, cioè il timer B dello YM2151) lo script copia lo
  stato del brano dalla RAM della CPU audio e lo confronta con quelli già visti; il primo che si ripete è il loop (inizio = la prima
  volta che si era visto, fine = adesso). Un brano che finisce: tutti i canali del driver liberi.
- Da un gioco all'altro cambiano: gli indirizzi dei chip e del latch, il byte del comando, dove sta lo stato del brano (escludere
  contatori e casualità, o il loop non si trova mai), come si riconosce il tick. Il metodo resta.
- Poi: `ilarender stream mame.wav brano.ilastream 4 inizio loop fine` (secondi, dal registro). La fine è il punto di loop trovato.

**Che cosa fa il convertitore** (`core/fmt_stream.c`, lo stesso approvato in CF): ricampiona con un filtro che taglia sotto metà della
frequenza di Paula (`core/resample.c`; il filtro continua nel loop), fa sfumare gli ultimi 200 campioni in quelli prima dell'inizio del
loop (il salto non scatta), stira il brano sugli 8 bit dal suo picco, porta inizio e lunghezza del loop a blocchi di 16 (un periodo
stirato di meno di 8 campioni), e a 4 bit sceglie per ogni blocco il migliore fra 3 predittori x 16 passi. I blocchi a 4 bit sono
**identici byte per byte** a quelli di `snd/st4.py` di CF (provato su un VGM e su un brano col loop).

**Lezioni**:
- **Rumore dei 4 bit**: si giudica all'ascolto, sul brano intero e sopra il resto del gioco (in CF il motore lo copre: approvati il
  21 e 22-12-2026). Per un brano che si ascolta da solo, o un gioco quieto, provare gli 8 bit prima di decidere. Il report dà il
  rapporto 4 bit / 8 bit (28-37 dB sui file provati), che non sostituisce l'orecchio.
- **Livello**: il file è il suono / picco x 127; il report dà il volume di Paula che rende il livello della sorgente (64 x picco). Il
  livello contro gli effetti del gioco si rifà confrontando con MAME (CF: a 64 una voce piena del K007232 vale 2,35 volte il suo
  livello MAME su un canale, volume = 150 x picco), come per i moduli (sezione 5).
- **Una predizione troppo lontana** (più di 8 passi oltre gli 8 bit) non si può riportare dentro: l'encoder di CF scriveva allora un
  nibble sbagliato senza accorgersene (mai successo sui brani di CF; sì su un'onda quadra al massimo). Ora quel predittore viene
  scartato (il predittore 0 va sempre bene) e il controllo `stream_decode` rifiuta un file con un campione fuori dagli 8 bit.
- Provato e scartato in CF (2026-12-20): cercare tratti che si ripetono per accorciare. L'arcade non suona mai una battuta due volte
  uguale (LFO, voci stonate a caso): sotto -20 dB d'errore si risparmia l'1-9 %, non vale il rumore.
- I WAV di MAME, i `.ilastream` e ogni file fatto dalle ROM stanno in `build/`: non si committano.

## 2i. Namco WSG, registrato da MAME (24-12-2026)

Il chip di Pac-Man, Galaga, Dig Dug, Bosconian (3 voci, 96 kHz) e del 15XX di Mappy, Grobda, Super Pac-Man (8 voci, 24 kHz)
non ha un comando VGM: nei 74.697 brani di VGMRips non c'è. Si registra da MAME (`tools/wsg/`, `MANUAL.md` sezione 10).

**La cattura** (`capture.sh` + `wsglog.lua` + `wsglog2vgm.py`, sul modello di `snd/cmdlog.lua` di ChessFlag):
- MAME senza video né audio, `-nothrottle`, un processo proprio; il Lua mette moneta e start ai frame dati e scrive ogni
  scrittura ai registri con il tempo in attosecondi, il latch del suono e la PROM delle onde (regione `:namco`, i primi 256 byte).
- **Dove sono i registri**: Pac-Man 0x5040-0x505F della CPU principale (enable: bit 0 di 0x5001); Galaga, Dig Dug, Bosconian,
  Xevious 0x6800-0x681F, scritti da una delle tre Z80 (`galaga.cpp`): il tap va su tutte e tre, nessun enable; 15XX: i primi
  0x40 byte della RAM condivisa (0x0000 della CPU del suono `:sub`, 0x4000 della principale), enable = uscita Q3 del latch
  (0x5006/0x5007 e 0x2006/0x2007, il bit è A0).
- **Registri a nibble (schede a 3 voci)**: voce v onda a 5+5v, volume a 0x15+5v, frequenza nei nibble 0x11+5v..0x14+5v (bit
  4-19) e, solo per la voce 0, 0x10 (bit 0-3). Il tap vede il byte intero: si tiene solo il nibble basso.
- **15XX**: +3 volume, +4/+5 frequenza bit 0-15, +6 bit 16-19 e onda (bit 4-6), +2 scrive i 5 bit alti del contatore: è
  così che Grobda **parla** (frequenza 0, fase scritta dalla CPU). Nel VGM è il registro v*8+5.
- Il **comando sonoro** non c'è: questi giochi non hanno un latch; il "comando" sono flag nella RAM. Si registra dall'inizio
  partita (`CMDTAP=cpu:da-a` scrive anche le scritture della CPU in quel tratto come righe `C`, per cercarli). Il VGM parte dal
  primo suono dopo lo start e il registro dice da che secondo: lo stesso del WAV di MAME.
- I registri nel VGM sono **normalizzati** (quelli del nostro core, come nel Chip Lab), la traduzione per scheda la fa
  `wsglog2vgm.py`: lo stesso file per tutte le schede. Comando 0xD8 (porta 0 voci, 1 RAM delle onde, 2 enable),
  intestazione di 0x110 byte con `IWSG` a 0x100 e il clock a 0x104 (bit 31 = 15XX a 8 voci): da 0xE8 a 0xFC
  l'intestazione 1.72 ha i clock di altri chip (K007232, K005289, MSM5205...), lì non va messo niente.

**Il chip contro MAME** (stessa corsa, `-wavwrite`, 45 s dall'inizio partita): Pac-Man inviluppo 0,976, spettrogramma 0,984,
forma d'onda 0,876; Mappy 0,993 / 0,996 / 0,882; Grobda (con la voce) 0,973 / 0,995 / 0,487; Dig Dug 0,999 / 0,989 / 0,780.
Galaga 0,597 / 0,981 in partita (senza il 54XX; con il 54XX vedi sotto), 1,000 / 0,993 sulla musica d'inizio.
Bosconian: in tutto 0,04 con il solo WSG, perché nel WAV di MAME ci sono anche voce (52XX) ed esplosioni (54XX); con loro
0,993 (sotto). Tenendo solo i secondi in cui
il livello è quello del WSG (25 su 44; negli altri MAME ha qualcosa in più o IlaMED tace), inviluppo 0,984 e +5,2 dB come le
altre schede di `galaga.cpp` (Galaga, stessi secondi: 0,970); la forma d'onda però non torna (-0,15, Galaga 0,38, Dig Dug
0,78): forse un filtro all'uscita di quella scheda in MAME, non verificato.
- Come il chip: il contatore di una voce a volume 0 sta fermo (MAME fa lo stesso), l'uscita è (campione - 8) x volume.
- **Livello**: Pac-Man e Mappy escono in MAME allo stesso livello (8 voci a 1/8, 3 a 1/3: nel VGM il bit 31 del clock);
  `vgmplay.c` 226 = MAME su Pac-Man (-0,06 dB) e Mappy (-0,16). Le schede di `galaga.cpp` MAME le mette 5-6 dB più in basso
  (Dig Dug +5,1 dB qui): resta il livello del chip, uguale per tutte.
- Il core prende il campione senza filtro all'uscita: spettrogramma 0,98-0,996 con MAME, non serve di più.

**La conversione**: una voce = una WavePatch di `CHIP_NAMCO_WSG` (l'onda dalla RAM delle onde, x16 - 128), frequenza = clock
x f / 2^20, volume x 64 / 15. Niente key-on: la nota parte quando la voce diventa udibile (volume e frequenza non zero, enable),
cambia nota oltre mezzo semitono o con un'altra onda; i gradini di volume dentro la nota sono volumi. Livello
(`channel_gain` 12,3 dB): sulle sei registrazioni da 45 s fra -0,5 e +1,4 dB (+0,5 in media; le schede 15XX +1,3 / +1,4), su
quattro più corte (20-30 s) fra -2,0 e +0,2. Moduli contro l'ascolto del chip
(inviluppo / spettrogramma): Pac-Man 0,89 / 0,97, Galaga 0,98 / 0,98, Dig Dug 0,96 / 0,97, Bosconian 0,99 / 0,98,
Mappy 0,94 / 0,99, Grobda 0,91 / 0,89 (senza la voce; con la voce sotto). Non ancora ascoltati.
- **Modulo compatto**: funziona come per gli altri PSG (passa-alto a 20 Hz come lo SCC). Mappy, 45 s, `auto`: 44,7 KB, sul
  player 68000 (`a500`) inviluppo 0,947 / spettrogramma 0,988 contro il chip, -1,9 dB.
- Le sirene e gli effetti a scivolata (Pac-Man, Bosconian) diventano tante note corte: Bosconian ne perde 758 (due sulla
  stessa riga). Da guardare se servono in un modulo.
- Prova: `host/tests/make_wsg_vgm.py` (un'onda inventata, 3 e 8 voci) con `wsg_check.py`; `make_wsg_zip.py` per «ROM waves...».

### 52XX, 54XX e la voce di Grobda (24-12-2026)

Quello che il WSG da solo non fa. Corse da 45 s con `CHECK=1 FIRE=10` (Bosconian, Galaga, Xevious), Pole Position dall'accensione.

**Dove sono**: il 52XX e il 54XX stanno dietro un 06XX (bus seriale delle schede Namco). Bosconian: 06XX n. 0 sulla
`:maincpu` a 0x7000 (dati) / 0x7100 (controllo), 54XX = bit 3 del controllo; 06XX n. 1 sulla `:sub` a 0x9000 / 0x9100,
52XX = bit 1. Galaga, Xevious: un 06XX a 0x7000, 54XX = bit 3. Pole Position: un 06XX a 0x9000-0x9FFF (controllo quando
c'è il bit 8 dell'indirizzo), 52XX = bit 2, 54XX = bit 3. Bit 4 del controllo = lettura (non è un comando).
- **Zittire un chip da Lua**: 52XX e 54XX escono nello stesso dispositivo `:discrete`, il volume per dispositivo non basta.
  Funziona il tap: in MAME 0.289 `install_write_tap` **sostituisce il dato scritto con il valore restituito** dalla funzione.
  WSG zittito = volume 0 (il nibble alto si lascia), 52XX / 54XX zittiti = byte 0 (un no-op per tutti e due). Le corse sono
  deterministiche: gli stessi comandi agli stessi tempi (al più qualche microsecondo, `wsglog2vgm.py --same`).

**52XX**: formato trovato leggendo il dispositivo di MAME e verificato contro l'emulazione LLE del suo MCU (correlazione
della forma d'onda 0,90). All'inizio della ROM dei campioni una tabella: voce k = byte k | byte k+16 << 8 (**non k+15**: con
15 il primo campione durava 6 s, tutta la ROM). Il campione n va dalla voce n-1 alla voce n; se la fine non è dopo
l'inizio, fino alla fine della ROM. Nibble basso prima, 4000 al secondo (clock 1536000 / 384) su tutte e due le schede.
Il comando 0 non fa niente (un campione non si interrompe). Uscita (nibble x 2 - 15) e i filtri della scheda (MAME):
Bosconian passa-alto 80 Hz Q 0,3 e passa-basso 2400 Hz Q 0,9, Pole Position 100 Hz Q 0,3 e 1200 Hz Q 0,8, con segno
opposto (nel VGM il bit 31 del clock a 0x108). Bosconian usa i campioni 1-3; 4-6 esistono (provati con `MAP52`).
- Ascolto contro MAME con il solo 52XX (Bosconian): inviluppo 1,000, spettrogramma 0,976, forma d'onda 0,900; livello
  bilanciato sul WSG come in MAME (`vgmplay.c` 272: a 256 era 0,5 dB sotto). Pole Position: 0,973 / 0,566 sul tratto con
  la voce, misurato con WSG e motore non zittiti (non sono registrati); livello +5,0 dB su MAME (tolto il fondo), come le
  schede di `galaga.cpp`.

**54XX**: niente da leggere (filtri analogici). Si registrano tre corse in più, ognuna con WSG e 52XX zittiti e solo un
tipo del 54XX: i byte "suona" degli altri due tipi diventano 0 (`KEEP54`; il Lua conta i byte dei parametri per non
toccarli). La somma delle tre corse è l'uscita del 54XX da solo: inviluppo 0,985, spettrogramma 0,990, -0,17 dB.
Comandi: 1x suona A, 2x suona B, 5x suona C, 3x / 4x + 4 byte parametri di A / B, 6x + 5 byte parametri di C, 7x volume
di C, il resto no-op. Un suono = (tipo, byte, parametri in quel momento, volume di C): stessi = stesso suono. Ritaglio
dal primo campione dopo il comando alla prossima partenza dello stesso tipo (o 6 s), finito quando restano 50 ms quieti;
di più istanze si tiene la più lunga finita. Bosconian: 272 partenze, 3 suoni; Galaga 12 partenze, 2 suoni; Xevious 2 suoni
(una partenza sola dopo l'inizio: poco provato).
- Ascolto contro la somma delle corse: Bosconian inviluppo 0,998 / spettrogramma 0,979, Galaga 0,970 / 0,988.
  Livello 237 (a 256 0,7 dB sopra il WSG). Il rumore è ogni volta diverso sulla scheda e qui sempre lo stesso.
- **Non coperto**: Pole Position manda i parametri di C di continuo (60 06 ... 70 ..., il motore): un suono fisso a ogni
  partenza non lo rende. Parametri cambiati mentre un suono suona: si sente come è partito.

**Tutta la scheda contro MAME** (`build/ascolto-namco-voci/`, chip = WSG + 52XX + 54XX): Bosconian inviluppo 0,993,
spettrogramma 0,871 (prima 0,04), +5,1 dB (il livello delle schede `galaga.cpp`, come sopra); Galaga 0,957 / 0,897 (prima
0,597); Xevious 0,993 / 0,899; Grobda 0,973 / 0,985. 52XX e 54XX sono fuori dalla stima del volume di libvgm (colonna 0
in `chip_lvl`): il WSG suona allo stesso livello con o senza.

**Voce di Grobda (15XX)**: durante la frase le voci 0, 2, 4, 6 hanno frequenza 0, volume 15 e la fase riscritta agli stessi
valori ogni 10 campioni circa (4,4 kHz); 1, 3, 5, 7 una scrittura sola. Conversione come il wave RAM del Game Boy
(`wsg_runs`): scritture di fase a meno di 50 ms l'una dall'altra = una frase; le sue voci sono quelle con almeno 8
scritture; la frase si prende dal chip (solo quelle voci, con lo stato che il brano aveva prima) come un campione PCM a
22050 Hz sulla traccia della voce più bassa, le altre tacciono. Stessa frase = stesse scritture e stesso stato delle sue
voci (un hash, non i tempi) e durata entro il 3 %. Grobda, 45 s: due frasi (9,9 e 18,6 s), **un campione**; modulo contro
ascolto sulle frasi inviluppo 0,990 e 0,972, +0,2 / +0,3 dB (prima: silenzio). Brano intero 0,926 / 0,888 (prima 0,894 / 0,819).

**Conversione contro l'ascolto di IlaMED** (`ILA_V2S_KEEP=1 v2s_ab.py`, spettrogramma / inviluppo / livello): Bosconian
52XX 0,995 / 0,996 / -0,7 dB, 54XX (A, B, C) 0,997-0,999 / 0,997-0,999 / da -0,4 a +0,2; Galaga 54XX 0,999 / 0,998-0,999 /
-0,7 e 0,0; Pole Position 52XX 0,985 / 0,997 / +0,2, 54XX 0,999 / 0,999 / +0,2; WSG delle quattro 0,951 / 0,978
(`channel_gain`: 52XX 6,6 dB, 54XX 12,2 dB). Non ancora ascoltati.
- **Modulo compatto: per ora non va.** Bosconian `auto` 84 KB, sul player 68000 inviluppo 0,496 / spettrogramma 0,733,
  -7,2 dB contro il chip. Separando: il solo WSG 0,983 / 0,922 / +0,35 dB (40 KB), il solo 54XX 0,806 / 0,761 / -3,5 dB, il
  solo 52XX 0,671 / 0,636 / -6,7 dB (allineati a mano: il compatto toglie il silenzio iniziale). Il compatto tiene di ogni
  suono l'attacco (al più 0,15 s, tabella `lims` di `v2s_compact.c`) e un giro: una frase di 0,5 s e un'esplosione di 1-2 s
  non ci stanno. Servirebbe un'eccezione per i campioni da suonare interi (come quelli dell'OKIM6295); non fatta.
- Formato: comando 0xD9 (porta 0, registro 0, valore = numero del campione) e 0xDA (porta 0, registro = tipo 0 A / 1 B /
  2 C, valore 0 = stop, n = suono n-1 del banco); blocco 0xBE = ROM del 52XX, 0xBF = banco del 54XX (u16 quanti, u16
  frequenza, per ognuno u32 primo campione e u32 lunghezza, poi int16). Intestazione: `IWSG` a 0x100, WSG a 0x104 (0 se
  la scheda non lo ha), 52XX a 0x108 (bit 31 = Pole Position), 54XX a 0x10C.
- Prova: `host/tests/make_namco_vgm.py` (ROM del 52XX, banco del 54XX e frase inventati) con `namco_check.py`: senza queste
  modifiche 52XX e 54XX tacciono e la frase manca nel modulo (-5,8 dB).

## 3. Cosa si sente e da cosa viene

| Si sente | Causa | Cura |
|---|---|---|
| Mancano parti intere di un accordo, con "0 note perse" (giochi con campioni PCM) | nel premix il loop chiudeva ogni voce non in loop dopo l'attacco (0,12 s), e un campione già iniziato veniva ricostruito dall'inizio della nota: silenzio | una voce di chip a campioni si prende da quello che il chip suona in quel momento, e un accordo con un campione lungo non va in loop (14-12-2026, Chequered Flag 82; Pocket Gal invariato, byte per byte) |
| Un PONK a ogni inizio o taglio di nota (voci PSG) | il campione porta una componente continua: onde PSG da 0 in su | si toglie la continua **solo sulle voci PSG** (`psg_centre()`, vedi 2f) |
| Il lead si azzittisce di colpo e resta un PONK di cassa (Pocket Gal 21, 70 s) | passa-alto anche sulle voci OPL: senza la continua il rilascio sembrava finito e la nota veniva tagliata | niente passa-alto fuori dal PSG (2f) |
| La musica è tutta da un lato per un tratto | su Paula ogni traccia sta tutta da un lato | colonne scelte bene; a richiesta (`ILA_V2C_BOTH=1`) la nota rimasta sola si raddoppia (2f) |
| La nota legata resta all'altezza di prima, il brano è "povero" | il vibrato del driver non sta mai fermo 45 ms: il cambio di nota sotto non si vedeva, e il vibrato veniva buttato | `make_notes` cerca prima i vibrati e li toglie dai campioni; il modulo li rifà con 04 / 06 / 14 |
| Un colpo isolato 7-8 dB troppo forte | due note della stessa colonna accavallate di pochi ms diventavano un accordo | una nota che continua meno di 20 ms nel tempo dell'altra è finita |
| Slide e vibrato non lavorano (righe di 26-40 ms) | 1-2 tick per riga | sotto i 40 ms per riga quanti tick dà un tempo di 400 BPM |
| Una nota fino a 6 dB troppo forte | nota anticipata: il volume risultava impostato senza essere mai scritto | `cur` cambia solo dove si scrive una cella |
| Un "bonk" isolato dopo un silenzio, poi il resto | attacchi divisi: due colonne partono a un tick (20 ms) di distanza, perché il driver scrive le note di uno stesso istante in circa 15 ms | quello che parte entro 16 ms va sullo stesso tick (`start_ticks`) |
| Strumento che "distorce", accordo stonato | loop di 30-47 ms: ogni voce arrotondata a cicli interi, fino a 62 centesimi | loop che chiude tutte le voci, fino a 150 ms; il limite di KB non lo accorcia |
| Piatto che diventa un "ponk" | campione a 8 kHz, o preso da un'altezza rara | fino a 16,8 kHz se è corto e ripetuto; altezza più suonata, se vicina e altrettanto lunga |
| Buco, nota che sparisce | campione preso dalla nota col silenzio più lungo dopo; un solo campione per casi in cui una voce è corta e casi in cui è lunga; rilascio mancante | nota che suona più a lungo; due campioni; rilascio |
| Ronzio dopo la fine di una nota | loop di solo rumore di arrotondamento a volume alto | chiudere a volume 0 |
| Suono metallico, campanella | code di percussioni o note corte dentro il loop; alti aggiunti; campioni a 1-5 kHz | tenerle fuori dal loop |
| Note sbagliate | accordi rari sostituiti con simili | mai: solo un sottoinsieme delle note vere, o silenzio |
| Attacco mancante dal secondo giro | nota appena prima del punto di ripetizione | ripeterla nell'ultima riga |
| Fischi stonati negli acuti | campione abbassato di frequenza senza filtro | `core/resample.c`, sempre |
| Tutto il brano troppo piano | un frammento di nota di 0-7 ms con un livello assurdo: la normalizzazione si regola su quello | un frammento non supera la sua ampiezza (corretto in `make_levels`) |
| Scatti di volume | tremolo scritto come 07xy con 3 tick per riga | colonna del volume e slide 0D |
| Pausa tra le note riempita | stop della nota perso | rispettare lo stop al tick |

## 4. Regole generali (tutti i chip)

- **Vibrato, tremolo e simili si fanno con i comandi**, mai dentro i campioni.
- **Non trasporre lontano un campione FM**: uno per ottava (due ottave solo nei moduli compatti o *Compact*).
- Rendere la nota con il **blocco/key code usato dal gioco**: cambia la velocità degli inviluppi.
- Seguire livelli e rilasci con il modello dell'inviluppo, non rileggendoli dal campione (i livelli salivano del doppio).
- Una riscrittura di key-on su un canale già acceso non è una nota nuova (OPN/OPM).
- La griglia sul tempo musicale vale più di ogni altra compressione. Se il driver oscilla, righe più corte.
- Un cambio di volume sulla stessa riga della nota non va perso; il player tronca `vol*trackvol/64`.
- SID: il ritardo dell'ADSR (circa 33 ms) decide quando parte la nota; gli stop corti sono tagli netti.
- Tracce: prima si tagliano le code, solo dopo si allarga il blocco.
- Nel MOD c'è un solo effetto per cella e 31 campioni: un modulo compatto si esporta con **One row per tick** (`ilarender tomod brano.ilmd out.mod tick`, `core/fmt_modtick.c`), che tiene tutto. L'export normale scarta i suoni che non ci stanno.
- Controlli su un MOD scritto da noi, che OpenMPT e IlaMED non fanno notare: sigla `M!K!` oltre i 64 pattern, al massimo 100 pattern, prima parola a zero nei campioni senza loop (Paula la ripete a fine suono).
- Verso il player dei giochi (ILBK): le ripetizioni di pattern (E6x) e le pause (EEx) le scrive per esteso il convertitore, la nota ritardata (EDx) e i tempi oltre 240 BPM, il filtro, il glissando e le forme d'onda (E0, E3, E4, E7) chiedono il player di IlaMED 0.62. Lo strumento senza nota dei MOD (cambio di suono a fine loop) chiede quello di IlaMED 0.63. Leggere sempre il report. Un MOD con più canzoni dentro (B00) va confrontato con `openmpt123 --subsong 0`, altrimenti OpenMPT passa alla canzone dopo e sembra un difetto. MOD veri per le prove: `testdata/mod` (fuori da git); con OpenMPT il confronto per inviluppo inganna se il tempo non è 125 (il suo tick è arrotondato: 50-80 ms al minuto) e nel tremolo (smussa i volumi). I driver Paula si provano su un Amiga vero (`player/test_paula.c`, `host/tests/paula_log.py`): l'emulazione e il confronto dei registri non vedono i tempi del DMA. Dopo ogni modifica a `core/fmt_bake.c` o a `player/`: `ptcmd_test` (brani a caso, editor contro player a ogni tick), `ilb_asm_check.sh`, `ilb000_check.sh`, e i brani già approvati devono dare file e suono identici.
- Altezze dei MOD: usare la tabella di ProTracker (`pt_periods`, `core/song.c`), mai il temperamento arrotondato. Un solo periodo di scarto sposta la fase fra due canali chip e cambia il livello di quello che si sente; i canali da soli sembrano giusti. Si scopre confrontando i canali prima da soli, poi insieme. Un confronto lungo con OpenMPT va allineato a pezzi: a certi BPM scorre di circa lo 0,1%.
- OpenMPT non è il riferimento per le altezze dei MOD con un finetune: ricava le ottave alte dimezzando la bassa e suona periodi frazionari (378,5 dove ProTracker ha 379), che Paula non può suonare. Due canali insieme battono allora in un altro modo e la correlazione può scendere fino a 0,83 senza che ci sia un difetto nostro (verificato su dieci brani: con i suoi periodi tornano tutti a 0,98 o più, allineando i pezzi). A finetune 0 è identico, salvo la nota 36.
- OpenMPT si discosta da ProTracker anche qui, e non va inseguito: nei loop che partono da 0 spesso salta la coda del campione (ProTracker lo suona tutto, poi ripete); a certi tempi arrotonda il tick a campioni interi e scorre (renderizzarlo a una frequenza dove il tick è intero: `2 x BPM x k`). Se i canali da soli coincidono e la somma no, misurare lo spostamento in campioni di ogni canale: 10 campioni bastano a far scendere la correlazione a 0,8.
- EFx (invert loop) avanza a ogni tick tranne il primo di una riga nuova: così il clone di ProTracker 2 e OpenMPT, mentre `ptplayer` avanza anche lì (a velocità 6 va 6/5 più in fretta). Sulle ripetizioni di EEx avanza anche sul primo. Cambia i campioni in memoria: due player sullo stesso file si disturbano (nelle prove `player/test_inv.h` li tiene separati), e chi legge i campioni dopo aver suonato un `.ilb` li trova cambiati.
- Il 9xx di ProTracker si somma (prima della nota e di nuovo dopo) e resta per le note senza strumento, E9x ed EDx. Solo nei MOD a 4 canali: in quelli a 6 e 8 canali OpenMPT riparte dall'inizio, come i tracker che li scrivono.
- Loop dei MOD che non entrano nel campione: l'inizio è in byte (vecchi Soundtracker) oppure sfora di poco; l'importatore li aggiusta, buttarli spegne la nota.
- Codice per il 68k: un `double` non si converte direttamente a 8 bit (`(int8_t)v`), si passa da `int`. E vamos sbaglia il segno e i confronti con lo zero (`-0.0 - 3.5` dà `+3.5`): una differenza fra PC e 68k si guarda prima con una prova piccola.
- **Compilatore Amiga (bebbo, GCC 6.5): il passo `z` di `-fbbb` va tenuto spento** (16-12-2026, `AMIGA_BBB` nel Makefile).
  Fondeva `clr.w d0; move.l d0,-(sp)` in `clr.l -(sp)` e un argomento `(uint64_t)x << 16` arrivava a zero: nelle
  conversioni sull'Amiga a 22050 Hz ogni strumento FM era una costante (si sentivano solo batteria e campioni), e così
  Resample e l'anteprima nell'editor dei campioni. Il PC era a posto: una conversione si confronta anche sul 68k
  (`ilarender` sotto vamos, picco di ogni campione). Vale anche per chi compila `player/` con quel compilatore.
  Sotto vamos: le variabili `ILA_*` si passano con `--set-var ILA_V2S_RATE=44100` (quelle della shell non arrivano), e i
  brani grandi chiedono `-m 64000 -H disable`. Le righe `0FFD` in più rispetto al PC sono il suo difetto sugli zeri.

## 5. Controlli prima di dare un file da ascoltare

Nessuno basta da solo. Vanno rifatti su **tutti** i brani dopo ogni modifica alle regole.

1. Suonare quello che suona la macchina: `ilarender a500` (68000) o `ilbplay`, non il render dell'editor, che nasconde i difetti.
1b. **`make strict SRC=brano.vgm ILB=brano.ilb COLS="..."`** (`tools/premix/strict.py`; per un SPC anche `SEC=` durata del brano intero) su ogni modulo, prima di ogni
   ascolto: contro il chip, al millisecondo, su ogni lato e canale, senza esclusioni per la batteria. **Qualsiasi voce è un
   difetto**: un file che non passa non si chiama "pulito" né "senza PONK", e si consegna dicendo che cosa resta e a che
   secondo. Le soglie non si toccano per far passare un brano. Non vede note sbagliate, intonazione, timbro, rumore: decide
   l'orecchio. Anche i cinque moduli di Pocket Gal approvati **non passano** (da 25 a 146 buchi l'uno; la causa non è stata verificata).
   `ponk.py` da solo non basta: non contava i lati muti e saltava il canale della batteria.
   Poi `fidelity.py` con `--ref` sul modulo approvato (2f).
2. `tools/premix/check.py starts`: attacchi divisi, 0 o quanti ne ha l'originale.
3. `tools/premix/check.py loop`: secondo giro uguale al primo (WAV lungo due giri).
4. `holes.py` (buchi da 25 ms, ogni canale contro le sue voci; attenzione all'ordine dei canali) e `worst.py` (quarti di secondo).
   Le medie ingannano: un buco di -17 dB a 3 secondi spariva nella media.
5. Centesimi degli accordi: buchi e livelli non vedono una stonatura.
6. Le pause: ascoltare che cosa resta scoperto.
7. `host/tests/ilb000_check.sh`: player 68000 identico al riferimento. `make test` e le quattro build.
8. Memoria del gruppo di brani.

Confronti validi: stesso volume, stessa durata, allineamento verificato. Se un punteggio cala, prima si controlla l'allineamento.

## 6. Quando chi ascolta segnala un difetto

- **Il minuto che dice è quello giusto.** Prima di ogni teoria: `check.py look originale.wav modulo.wav 79.9 figura.png`.
- Ogni parola è un dato: una teoria che non le spiega tutte è sbagliata. "Si azzera tutto e c'è solo quel ponk" descriveva
  esattamente un attacco diviso dopo un silenzio; abbiamo perso tre tentativi a cercare altrove.
- "I canali da soli sono a posto" vuol dire che il difetto è **fra** i canali: guardare quando partono.
- Un altro difetto trovato per strada si corregge, ma non si spaccia per quello segnalato.
- Dare un file e il secondo esatto da ascoltare; i file approvati non si toccano, le versioni nuove hanno nomi nuovi.
- Trovata la causa, controllare se i brani già approvati hanno lo stesso difetto.

## 7. Strade già provate e scartate

Ricerca delle colonne solo per byte; riconoscimento automatico dei timbri mobili; pesare gli unisoni e cercare frequenze sui passi di
Paula; soglia più bassa per "il suono finisce qui" (il basso ronza); mix preparati dall'Amiga durante il brano (non servono più);
melodia raddoppiata presa dal chip. I battimenti fra melodia e accordo quasi all'unisono non sono un difetto che si sente.

## 8. Da fare

OPL: un key-off che azzera anche il blocco abbassa l'altezza del rilascio sul chip e
non nel modulo; RSID.
