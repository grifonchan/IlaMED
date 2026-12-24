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
- **Livello**: 102 nella tabella di `vgmplay.c`, misurato con libvgm su quattro raccolte arcade. IlaMED non applica il
  volume dell'intestazione (0x7C), per nessun chip: contro `vgm2wav` la differenza è 0,188 dB per unità di quel valore.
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
