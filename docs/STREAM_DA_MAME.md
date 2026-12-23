# Brani già mixati letti dal disco mentre suonano (dal port di Chequered Flag)

Consegna per chi lavora su IlaMED: la procedura è nata e gira nel port di Chequered Flag (repository `ChessFlag`,
dicembre 2026) e Griffon la vuole in IlaMED per riusarla con altri giochi. Qui c'è tutto quello che serve per
rifarla; il codice di partenza è indicato file per file. **Integrata in IlaMED il 23-12-2026**: formato `.ilastream` e player in
`player/ils.h` (`ils.c`, `ils_play.s`, `ils_read.c`, `ils_dos.c`), convertitore in `core/fmt_stream.c`, export dai tre front end e
`ilarender stream`; uso in `docs/MANUAL.md` 22b e `player/README.md`, metodo e lezioni in `docs/CONVERSIONI.md` 2h.

## A cosa serve
Un brano che come modulo costerebbe troppo (o che non si riesce a rifare bene come modulo) diventa **due canali già
pronti, sinistro e destro**, il suono dell'arcade così com'è. Sull'Amiga non si mixa niente: il player copia i
campioni in due anelli in chip RAM che Paula suona. In 4 bit occupa poco più di metà degli 8 bit; diviso in pezzi
di 16 KB si legge dal disco mentre suona, così in memoria restano solo 4 pezzi (64 KB) per quanto lungo sia il brano.
In Chequered Flag: tutti i brani di gara (83 84 / 85-89 / 8B 8C), per stare sotto i 4 MB di fast. Griffon li ha
ascoltati e approvati (2026-12-21 e 2026-12-22): il rumore dei 4 bit si sente appena, il motore lo copre.

## La catena, passo per passo

### 1. Cattura da MAME, un comando per volta (`snd/capture.sh`, `snd/cmdlog.lua`)
- MAME con la scheda ferma, `-video none -sound none -wavwrite mame.wav -nothrottle`, uno script Lua che manda **un
  solo comando sonoro** e sostituisce quelli della CPU principale con una voce vuota della tabella (in Chequered Flag
  $94), così si sente solo quel brano.
- Lo script scrive ogni scrittura ai chip con il tempo esatto (attosecondi) e trova il **punto di loop esatto**: a
  ogni tick del driver (NMI, timer B dello YM2151) confronta lo stato del brano nella RAM della CPU audio con quelli
  già visti; il primo che si ripete è il loop. Il tempo 0 è la scrittura del comando (`$3001`).
- In un altro gioco cambiano: indirizzi dei chip, il byte del comando, dove sta lo stato del brano, come si riconosce
  il tick. Il metodo resta.

### 2. Due canali alla frequenza di Paula (`snd/stereo.py` -> `tXX.st2`)
- Dal WAV di MAME, dal tempo 0 alla fine del loop. Filtro passa-basso FIR (1023 prese, taglio a 0,46 della frequenza
  di arrivo), poi ricampionamento con interpolazione cubica alla frequenza di Paula: periodo 323 in PAL
  (3546895 / 323 = 10981 Hz; NTSC 326).
- Il loop: gli ultimi 200 campioni sfumano in quelli prima dell'inizio del loop, così il salto non scatta.
- Normalizzato sul picco a 8 bit (il picco va nel file, serve al volume). File "ST2 ": campioni per lato, inizio del
  loop (-1 = nessuno), picco x 65536, poi lato sinistro e destro.
- Provato e scartato (2026-12-20): cercare tratti che si ripetono per accorciare. L'arcade non suona mai una battuta
  due volte uguale (LFO, voci stonate a caso): sotto -20 dB d'errore si risparmia l'1-9 %, non vale il rumore.

### 3. Quattro bit (`snd/st4.py` -> `tXX.st4`)
- Blocchi di 16 campioni, 9 byte: `filtro << 4 | passo`, poi 16 nibble con segno (alto per primo).
- Con p = ultimo campione e v = ultima differenza: filtro 0 predice p, 1 p + v, 2 p + v / 2 (shift aritmetico).
  Campione = predizione + nibble x STEP[passo], STEP = 1 2 3 4 5 6 8 10 12 14 16 20 24 28 32 40.
- **L'encoder garantisce che il campione resti in -128..127**: il player non controlla, niente clamp. Per ogni blocco
  prova i 3 filtri x 16 passi e tiene quello con l'errore minore.
- Il loop: inizio e lunghezza portati a multipli di 16 (un periodo stirato di meno di 8 campioni); nel file c'è lo
  stato del decoder (p, v) all'inizio del loop per ciascun lato, così il salto riparte esatto.
- `decode()` nello stesso file fa quello che fa il player: serve per i controlli (SNR stampato per ogni lato).

### 4. Pezzi da leggere dal disco (`snd/mksound.py`, funzione `st5`)
- "ST5 ": intestazione (campioni, loop, picco, stato al loop, offset dei pezzi nel file, indirizzo in memoria o 0 =
  sul disco, byte, numero di pezzi, primo pezzo del loop) e la tabella dei pezzi.
- Un pezzo = fino a 910 blocchi del lato sinistro e poi gli stessi del destro: 16380 byte, 1,33 s. **I pezzi
  dell'intro finiscono all'inizio del loop**, così il loop torna all'inizio di un pezzo (una sola seek).
- Le intestazioni stanno nel gruppo del brano; i pezzi in fondo al file del suono, letti solo se c'è memoria per
  tutto.

### 5. Il player sull'Amiga (`snd/proto/snd.s`: `stream0`, `stfill`, `st5next`, `st4dec`, `st4mk`, `st4tab`)
- Livello 1 (interrupt audio): tiene ogni anello pieno fino a due tick e qualcosa davanti a Paula, decodificando i 4 bit
  mentre copia. `st4tab` (16 x 256 long, 16 KB) dà per ogni passo e ogni byte i due nibble già moltiplicati.
- `st5next`: finito un pezzo prende il successivo, dalla memoria o da uno dei 4 slot riempiti dal gioco. Se non c'è
  ancora: silenzio e il brano **aspetta** (non salta), contato nel registro. Ogni nuovo avvio del brano è una
  generazione nuova: gli slot vecchi non si usano.

### 6. La lettura dal disco mentre il gioco gira (`int/strm.i` di ChessFlag)
- Una volta per frame: un pacchetto DOS alla volta (SendPkt alla porta del file system, ACTION_SEEK / ACTION_READ su
  un handle proprio), la risposta cercata con GetMsg nei frame dopo, senza aspettare.
- Il sistema deve girare accanto al gioco: Permit, l'interrupt di livello 2 (IDE, CIA-A) torna al sistema, la
  tastiera della CIA-A spenta (il gioco legge i tasti come prima), un input handler a priorità 100 mangia gli eventi,
  il task del gioco a priorità 1. Il livello 3 resta del gioco. All'uscita si aspetta il pacchetto in volo.
- È la parte più legata al gioco: in IlaMED conviene darla come esempio documentato, con il player che chiede "il
  prossimo pezzo" a una funzione del chiamante.

## Volume
- In Chequered Flag: a 64 una voce piena del K007232 vale 2,35 volte il suo livello MAME su un canale; il file è il
  suono di MAME / picco x 127, quindi volume = 150 x picco (85 e 8B alzati di 3,5 dB come i loro moduli). In un altro
  gioco il fattore si rifà confrontando con MAME: è il controllo di livello di CONVERSIONI.md.

## Misure (Chequered Flag, FS-UAE A1200 020, PAL)
- Senza streaming 47,1 fps; sistema accanto senza letture 46,8; letture da cartella dell'host 45,7; da immagine RDB
  sull'IDE dell'A1200 44,7-44,9 (un pezzo da 16 KB costa 2-3 vblank).
- Un brano aspetta 0,1-0,25 s il primo pezzo; nessun'altra attesa in una partita intera (583 pezzi).
- Sull'A1200 reale di Griffon (PiStorm) con tutto in memoria: nessuna lettura, brani giusti dopo i pit stop (dopo la
  correzione del 2026-12-22, vedi sotto).

## Trappole già incontrate
- `Seek` e `Read` non conservano a0-a1: un puntatore tenuto lì attraverso le chiamate perdeva i pezzi di tutti i brani
  tranne il primo di ogni gruppo (in Chequered Flag: silenzio dopo un pit stop). Trovato rifacendo il chq.rec di
  Griffon sul PC.
- I dati ottenuti dalle ROM (WAV, .st2, .st4, i file del suono) non si committano mai.
- Rumore dei 4 bit: si giudica all'ascolto sul brano intero, sopra il resto del gioco (in Chequered Flag il motore lo
  copre); per brani soli, o giochi più quieti, valutare 8 bit (lo stesso formato senza `st4.py`) prima di decidere.

## Da fare in IlaMED (proposta)
1. Encoder: `st2` e `st4` come strumenti (tools/ o core/), con il controllo `decode()` e l'SNR.
2. Player: lo stream a due canali in 4 bit dentro `player/` accanto a `ilb_play`, con l'aggancio "prossimo pezzo" dato
   dal gioco; un esempio di lettura asincrona come quello di `strm.i`.
3. Cattura: il metodo di `cmdlog.lua` scritto in generale (cosa cambia da un gioco all'altro) in CONVERSIONI.md.
4. Manuale (docs/MANUAL.md) e test.
