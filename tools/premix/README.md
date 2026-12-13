# Premix: prototipo

Brani VGM con voci OPL (Pocket Gal) in moduli a 4 canali per l'A500, con gli strumenti fusi nei sample.
Il metodo è in IlaMED dalla 0.61 ("Compatta modulo", `core/vgm/v2s_compact.c`); questi script restano per le misure. I dati di lavoro, ricavati dalla ROM, stanno in `build/premix/` (fuori da git).

Preparazione: `g++ -O3 -march=native -pthread -o build/premix/pmx/alloc tools/premix/alloc.cpp`; il programma
`mk` (da `mk.c`, testo -> .ilmd, collegato al core di IlaMED) va in `build/premix/pmx/`. Si lancia da `build/premix/pmx`:
`PYTHONPATH=../../../tools/premix python3 ../../../tools/premix/t6.py 75000 prova 24`

- `vgmn.py`: lettura del VGM. `pmx.py`: primo motore (**sostituisce i suoni rari: note sbagliate, non usare**).
- `mkp2.py` -> `pmx2.py`: solo sottoinsiemi delle note vere; colonne fisse (`t6.py`, ricerca `gs3.py`). Ha fatto il 4_4.
- `mkp3.py` + `alloc.cpp` -> `pmx3.py`: note in colonne libere, mix, sfumata prima dei tagli (`t9.py`).
- `cache.py`: stima dei mix preparati durante il brano. `hole.py`: misura dei buchi. `mkmod.py`: esportazione MOD.
- `ilb2mod.py`: MOD a 4 canali da un .ilb compatto, con tutti i suoni e i volumi (una riga per tick, campioni condivisi con 9xx).
- `cc.sh`: il comando `compact` in C su un brano, fino al WAV del simulatore A500. `chosen.py`: ricette dei cinque brani fatti col prototipo.
- `holes.py`: buchi di 25-150 ms, ogni canale di Paula contro le sue voci; `worst.py`: quarti di secondo peggiori (da solo non basta).
- Codici: 21-24 livelli 1-4, 31 finale. I file `mkpN.py` riscrivono il `pmxN.py` che sta nella cartella corrente.

## Lezioni (dicembre 2026, cinque brani di Pocket Gal approvati all'ascolto)

Ognuna viene da un difetto sentito dall'utente che le misure non vedevano.

Suono:
- Mai sostituire un accordo raro con uno simile: sono note sbagliate. Si può solo scendere a un suo sottoinsieme, o al silenzio.
- **Attacchi divisi ("bonk")**: il driver scrive le note di uno stesso istante una dopo l'altra, in circa 15 ms. Se ogni colonna
  arrotonda la sua partenza da sola, due colonne possono cadere su tick diversi: dopo un silenzio si sente un colpo secco e poi il resto.
  Quello che parte insieme (entro 16 ms) va sullo stesso tick; se una colonna non può anticipare, aspettano tutte (`start_ticks`).
- **Accordi stonati**: un loop corto arrotonda ogni voce a cicli interi (a 30-47 ms, fino a 62 centesimi). Si sceglie la lunghezza che
  chiude bene tutte le voci tenute, fino a 150 ms, sul ciclo vero di ogni voce. Il limite di dimensione non deve toccarla.
- **Piatti**: a 8 kHz resta una nota sola. Un suono corto e ripetuto tiene gli acuti (costa pochi byte) e si prende dall'altezza più
  suonata, se è vicina e se dura altrettanto: un piatto FM cambia timbro con l'altezza.
- Il campione si prende dalla nota che *suona* più a lungo, non da quella con più silenzio dopo (il loop verrebbe vuoto).
- Fuori dal loop di un mix: code di percussioni e note corte (ronzio metallico). Un timbro che si muove ("wan wan") resta intero, senza loop.
- Un loop fatto solo di rumore di arrotondamento, tenuto a volume 64, ronza: il suono va chiuso davvero a zero.
- Vibrato e tremolo con i comandi, mai dentro i campioni. Su Paula i bassi FM vanno abbassati (-4 / -7 dB).
- Un accordo subito prima del punto di ripetizione si perde dal secondo giro: controllare sempre il secondo giro contro il primo.
- Un limite di KB toglie qualità, non note; e conta il gruppo di brani che il gioco carica insieme, non il singolo file.

Metodo:
- **Il minuto detto dall'utente si prende alla lettera**: spettrogramma e livelli lì, originale contro modulo, tutti i canali insieme e poi
  per lato, prima di qualsiasi teoria. Se i canali da soli sembrano a posto, il difetto è fra i canali.
- Misurare quello che suona l'A500 (`ilarender a500`), non l'editor; brano intero, non il primo minuto; stesso volume e stessa durata.
- Le medie ingannano. Servono tutte: `worst.py` (quarti di secondo), `holes.py` (25 ms, per canale), centesimi degli accordi, attacchi
  divisi, secondo giro, quello che resta scoperto nelle pause. Nessuna da sola basta, e decide l'orecchio.
- Prima di credere a un confronto per canale, verificare che le colonne siano accoppiate bene (`compact` può cambiarne l'ordine).
- Una regola nuova si prova su tutti i brani: quella dei piatti da sola peggiorava i buchi del livello 1.

MOD: i moduli compatti hanno troppi suoni (fino a 105) e l'export normale ne scarta. `ilb2mod.py in.ilb out.mod BPM TPL "titolo"` li tiene
tutti: velocità 1, loop srotolati, più suoni per campione con 9xx, volume già nei dati perché la cella è occupata. openmpt123 mescola
un terzo di ogni lato nell'altro: toglierlo prima di confrontare.
