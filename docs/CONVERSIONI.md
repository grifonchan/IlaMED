# Convertire musica di chip in moduli: guida di lavoro

Quello che abbiamo imparato convertendo VGM e SID in moduli IlaMED, ILBK e MOD. È per chi lavora al codice o prepara le
musiche di un gioco; i comandi per l'utente sono in `MANUAL.md` (sezioni 10-12, 22). Ogni regola viene da un difetto vero, sentito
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
1b. **`python3 tools/premix/ponk.py build/host/ilarender brano.ilb SECONDI`** su ogni modulo, prima di ogni ascolto: deve uscire con 0
   ; "silent alone" dice quando un lato tace da solo. Poi `fidelity.py`
   con `--ref` sul modulo approvato (2f).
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
