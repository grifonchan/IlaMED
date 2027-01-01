# IlaMED – Manuale d'uso

IlaMED è un tracker per AmigaOS 3.x nello stile di OctaMED SoundStudio. Gira su uno schermo proprio, preferibilmente RTG, ed è pensato per PiStorm + Emu68. In più trasforma i chip sonori delle schede arcade e delle console classiche in strumenti, e legge, suona, modifica e converte i file VGM.

Questo manuale viene aggiornato insieme al programma: ogni nuova funzione o comando viene descritto qui.

---

## Indice

1. [Requisiti e installazione](#1-requisiti-e-installazione)
2. [Avvio e opzioni da riga di comando](#2-avvio-e-opzioni-da-riga-di-comando)
3. [Schermo, finestre e preferenze](#3-schermo-finestre-e-preferenze)
4. [Concetti di base](#4-concetti-di-base)
5. [Pannello principale](#5-pannello-principale)
6. [Block Editor](#6-block-editor)
7. [Comandi effetto](#7-comandi-effetto)
8. [Strumenti](#8-strumenti)
9. [Chip Sample Lab](#9-chip-sample-lab)
10. [VGM Editor](#10-vgm-editor)
11. [Conversione VGM → modulo](#11-conversione-vgm--modulo)
12. [Export ProTracker (MOD)](#12-export-protracker-mod)
13. [Import OctaMED (MED)](#13-import-octamed-med)
    - [13b. Export OctaMED (MMD3, MMD2, MMD1)](#13b-export-octamed-mmd3-mmd2-mmd1)
14. [Formati di file](#14-formati-di-file)
15. [Menu e scorciatoie](#15-menu-e-scorciatoie)
16. [Plugin](#16-plugin)
17. [MIDI](#17-midi)
18. [Limiti noti](#18-limiti-noti)
19. [Versione Linux e Windows](#19-versione-linux-e-windows)
20. [Versione FamiOS](#20-versione-famios)
21. [Più brani in un progetto](#21-più-brani-in-un-progetto)
22. [Musica per giochi (ILBK)](#22-musica-per-giochi-ilbk)
    - [22b. Brani già mixati letti dal disco (.ilastream)](#22b-brani-già-mixati-letti-dal-disco-ilastream)

---

## 1. Requisiti e installazione

**Hardware consigliato**: Amiga con PiStorm + Emu68. IlaMED usa la FPU 68881/882, che Emu68 emula interamente. Gira anche su 68030/68040 con FPU, ma l'emulazione dei chip dal vivo è pesante.

**Sistema**: AmigaOS 3.1 o superiore; consigliato 3.2.

**Opzionali**:

| Componente | A cosa serve |
|---|---|
| **Picasso96** o CyberGraphX (schermo RTG) | Schermo ad alta risoluzione. Senza RTG IlaMED usa uno schermo AGA/ECS nativo. |
| **AHI** | Uscita audio a 16 bit, 44,1 kHz. Senza AHI IlaMED usa Paula, a 8 bit e circa 28,6 kHz. |
| **asl.library** | Requester di file e modo schermo. È in ROM/LIBS: su ogni 3.x. |
| **ROM DSP QSound** (`qsound.zip` di MAME) | Riproduzione fedele del QSound Capcom: vedi sotto. |

### Installazione

1. Copia l'eseguibile `IlaMED` in un cassetto qualunque, per esempio `Work:IlaMED/`.
2. Se vuoi il QSound fedele, crea il cassetto `roms` accanto all'eseguibile e copiaci la ROM (vedi sotto).
3. Lancia IlaMED da Shell o da Workbench.

### ROM del DSP QSound (opzionale)

Il **QSound** è il chip audio delle schede Capcom CPS2, per esempio Super Street Fighter II. Le sue tabelle di pan e i filtri "3D" stanno in una ROM interna del chip, `dl-1425.bin`, contenuta nel `qsound.zip` di MAME. La ROM è materiale Capcom protetto: **non è inclusa in IlaMED e non va distribuita**, la devi procurare tu.

- **Con la ROM**, il QSound suona quasi identico al riferimento.
- **Senza la ROM**, IlaMED usa un'approssimazione, con stereo più stretto e senza filtro 3D.

All'avvio IlaMED cerca la ROM in quest'ordine. `PROGDIR:` è il cassetto dell'eseguibile, e lo zip va bene così com'è.

1. `PROGDIR:roms/qsound.zip`
2. `PROGDIR:roms/dl-1425.bin`
3. `PROGDIR:qsound.zip`
4. `PROGDIR:dl-1425.bin`

Il box **Project ▸ About...** indica se la ROM è stata trovata.

---

## 2. Avvio e opzioni da riga di comando

```
IlaMED [file] [ASKMODE] [PAULA] [NOAUDIO] [LOG=file] [SNAPSHOT=file.ppm] [QUIT]
```

| Argomento | Effetto |
|---|---|
| `file` | Carica un progetto `.ilmd`, un modulo `.mod`, oppure un `.vgm`/`.vgz`, che si apre nel VGM Editor. |
| `ASKMODE` | Mostra il requester del modo schermo anche se ce n'è uno salvato. |
| `PAULA` | Usa Paula invece di AHI. |
| `NOAUDIO` | Nessuna uscita audio. |
| `LOG=file` | Scrive un registro diagnostico. |
| `SNAPSHOT=file.ppm` | Salva un'immagine dello schermo appena la GUI è pronta (usato nei test). |
| `QUIT` | Esce subito dopo l'avvio (usato nei test). |

---

## 3. Schermo, finestre e preferenze

- **Primo avvio**: IlaMED chiede il modo schermo con il requester ASL e propone un modo RTG a 256 colori, se disponibile. Per cambiarlo in seguito c'è **Project ▸ Screen mode...**
- **Schermo pubblico**: IlaMED apre uno schermo chiamato `ILAMED`, con una palette in stile OctaMED.
- **Font**: **Settings ▸ Screen font...** apre il requester dei font e permette di scegliere il font di tutto lo schermo: titoli, gadget, Block Editor. Su schermi grandi (per esempio 1920x1080) conviene un font più alto del topaz 8 di partenza: vanno bene `topaz` 11, `courier` 13/15/18/24, `XEN` e simili.
  - Il requester mostra **solo font a larghezza fissa**, perché l'interfaccia è disegnata su una griglia di caratteri. Un font proporzionale, o un font che non si riesce a caricare, viene sostituito dal topaz 8.
  - Dopo la scelta lo schermo si riapre con il nuovo font. Le finestre restano dov'erano, ma tornano alla loro **dimensione di partenza**, riscalata sul nuovo font.
  - La scelta viene salvata subito nelle preferenze.
- **Finestre**: si spostano e si ridimensionano tutte, pannello principale compreso; non si possono rimpicciolire sotto la dimensione che serve ai loro gadget. **Posizione e dimensione vengono ricordate**, insieme all'elenco delle finestre aperte.
  - **Calamita**: una finestra spostata o ridimensionata vicino a un'altra (o al bordo dello schermo), a meno di un carattere e mezzo, vi si attacca in modo ordinato: affiancata, oppure allineata a quella sopra o sotto. Tenendo premuto **Maiuscole** mentre la si lascia resta dove la si mette.
  - **Finestre attaccate**: quando due finestre sono attaccate, allargandone una dal suo gadget di ridimensionamento (bordo destro o inferiore) quella attaccata a quel lato si stringe, e restringendola si allarga, senza scendere sotto la sua misura minima. Su Linux e Windows si può prendere anche il bordo sinistro o superiore, e la finestra attaccata lì segue allo stesso modo.
  - **Windows ▸ Fit to screen**: **This window** allarga la finestra attiva quanto più può, in orizzontale e in verticale, senza coprire le altre; **All windows** fa lo stesso con tutte, a partire da quella più in alto a sinistra.
  - Se all'uscita (o con **Save settings**, o chiudendo una finestra) il gadget di ridimensionamento di una finestra è fuori dallo schermo, IlaMED lo dice e chiede se salvarne comunque posto e dimensione: con **Don't save it** la volta dopo la finestra si riapre dove era all'avvio.
- **Brano modificato**: Nuovo, Carica ed Esci chiedono «This song has been modified and has not been saved since. Do you want to save it?» con **Save** (salva col suo nome, o lo chiede se non ne ha uno), **Save as...**, **Don't save** (si va avanti senza salvare) e **Cancel** (non si fa niente).
- **Preferenze**: sono salvate in `ENVARC:IlaMED.prefs` all'uscita, oppure con **Settings ▸ Save settings**. Contengono:
  - modo schermo e font;
  - unità AHI, frequenza di mix e dimensione del buffer;
  - qualità del mix (Mixer ▸ Quality);
  - opzioni del menu MIDI;
  - posizioni delle finestre;
  - cartelle usate di recente.
- **Finestre disponibili**, con le scorciatoie del menu *Windows*:

| Finestra | Scorciatoia |
|---|---|
| Pannello principale | Amiga-1 |
| Block Editor | Amiga-2 |
| Strumenti | Amiga-3 |
| Chip Sample Lab | Amiga-4 |
| VGM Editor | Amiga-5 |
| Sequence & Blocks | Amiga-6 |
| Mixer | Amiga-7 |
| Sample Editor | Amiga-8 |
| Synth Editor | Amiga-9 |
| MIDI (menu *MIDI*) | Amiga-0 |

---

## 4. Concetti di base

IlaMED segue la terminologia di OctaMED:

- **Blocco**: un pattern da 1 a 256 righe, con fino a 64 tracce (come OctaMED SoundStudio). **Trks** nel pannello è il numero di tracce del brano: cambiandolo si allargano o si stringono tutti i blocchi, e le tracce tolte vanno perse. Ogni blocco può però usarne di meno, come in OctaMED: le **tracce del blocco** (le prime, dalla 1) si cambiano nel pannello (Amiga: **Trks** nella riga del blocco; Linux e Windows: **BTrk**; FamiOS: Song > Block rows and tracks...). L'editor mostra solo quelle, il player tratta le altre come vuote e il file non le salva; togliendo tracce a un blocco le loro note vanno perse. Un blocco con tutte le tracce del brano segue il brano quando **Trks** cresce, uno più stretto resta com'è.
- **Sequenza**: l'ordine in cui i blocchi vengono suonati, fino a 999 posizioni.
- **Strumento**: fino a **255**, numerati da 01 a FF. Uno strumento può essere:
  - **sample**: un campione caricato (WAV, IFF 8SVX o RAW) oppure estratto da un VGM;
  - **chip**: una "patch" per un chip sonoro (FM, PSG, wavetable), che viene suonata dal vivo nel Chip Sample Lab e "congelata" in un sample per il brano.
- **Tempo**: **BPM** e **TPL** (tick per riga). La durata di una riga è `2,5 × TPL / BPM` secondi. **LPB** (righe per battuta) serve solo per evidenziare le battute nell'editor.
- **Note**: da C-1 a B-8. La nota C-2 suona il sample alla sua frequenza base.

---

## 5. Pannello principale

I cinque tasti del trasporto (**Play Song**, **Cont Song**, **Stop**, **Play Block**, **Cont Block**) sono un quarto più grandi degli altri, per trovarli a colpo d'occhio.

| Elemento | Funzione |
|---|---|
| **Play Song** | Suona la sequenza sempre dalla prima posizione (F6). Per riprendere da dove si è fermata usare **Cont Song**. |
| **Play Block** | Suona in loop il blocco corrente (F7), con il **tempo iniziale** del brano (vedi sotto), salvo comandi di tempo nel blocco. |
| **Cont Block** | Suona in loop il blocco corrente partendo dalla riga del cursore (come Cont Block di OctaMED). |
| **Cont Song** | Riprende da dove si è fatto **Stop**: stessa riga, stesso modo (brano o blocco) e stesso tempo (BPM e TPL) in quel momento, anche se impostato da comandi suonati prima. Solo un nuovo comando di tempo lo cambia. Se non è stato fermato nulla, parte dal cursore con il tempo del brano (F8). Mentre suona non fa niente. |
| **Stop** | Ferma la riproduzione (F9 o Space). |
| **Edit** | Indica se la modalità inserimento è attiva (Space quando non si sta suonando). |
| **Oct / Step** | Ottava della tastiera e passo di avanzamento dopo ogni inserimento. |
| **Filter** | Solo Amiga: accende o spegne il filtro passa-basso dell'audio (quello legato al LED di alimentazione: LED pieno = filtro acceso). Agisce sull'uscita di Paula, con AHI come con il driver Paula; non ha effetto su un audio che non passa da Paula. La casella mostra lo stato vero del filtro. Alcuni driver AHI lo spengono all'apertura dell'audio: finché non tocchi il tasto, IlaMED lo lascia così; dopo, applica la tua scelta (ricordata anche al prossimo avvio). All'uscita rimette il filtro com'era all'avvio. Un brano può comandarlo da sé (0FF8 / 0FF9, E01 / E00 dei MOD): vale mentre suona, e con **Stop** torna com'era. |
| **Song / Trks / BPM / TPL / LPB** | Nome del brano, numero di tracce (1-64) e tempo (BPM 32-999). |
| Riga **blocco** | `<` `>` scelgono il blocco; **New** e **Del** creano e cancellano; **Rows** è la lunghezza; **Trks** le tracce del blocco (da 1 a quelle del brano, sezione 4); **Name** il nome. |
| Riga **sequenza** | `<` `>` spostano la posizione; **Blk** è il blocco a quella posizione; **Ins** e **Del** inseriscono e tolgono una posizione. |
| Riga **strumento** | `<` `>` scelgono lo strumento corrente; poi il nome e il bottone **Instruments...** |
| **Load / Save / Save As** | Progetti `.ilmd`, moduli `.mod`, VGM. |
| **Export MOD** | Export ProTracker (sezione 12). |
| **Block Editor / Chip Lab / VGM** | Aprono le rispettive finestre. |
| Barra di stato | Messaggi e uscita audio in uso. |

**Tempo iniziale**: sono BPM e TPL del brano, sostituiti dagli eventuali comandi di tempo (09, 0F, 2B, 2C) sulla prima riga del primo blocco della sequenza. Vale da qualunque punto si faccia partire la riproduzione; un comando di tempo incontrato suonando lo cambia.

---

## 6. Block Editor

L'editor mostra il blocco corrente. La riga del cursore resta al centro, le battute sono evidenziate e c'è un VU meter per ogni traccia. **Clic sull'intestazione di una traccia** la mette in mute o la riattiva.

Ogni traccia ha le colonne: nota, strumento (2 cifre esadecimali), comando + argomento. Con **Settings ▸ Show 2nd effect + volume columns** si aggiungono un secondo comando e la colonna volume (00-40).

### Movimento

| Tasto | Azione |
|---|---|
| ↑ / ↓ | Riga precedente/successiva (Shift = 16 righe; Alt = inizio/fine blocco). |
| ← / → | Colonna precedente/successiva. |
| Shift + ← / → | Traccia precedente/successiva. |
| Tab / Shift+Tab | Traccia successiva/precedente. |
| Ctrl + ↑ / ↓ | Blocco precedente/successivo. |
| Ctrl + ← / → | Strumento corrente precedente/successivo. |

### Inserimento

La tastiera funziona come un pianoforte, come in OctaMED:

- **riga Z–M** (con le nere su S, D, G, H, J): ottava corrente;
- **riga Q–P** (con le nere sui numeri): ottava successiva.

| Tasto | Azione |
|---|---|
| Space | Attiva/disattiva la modalità inserimento; durante la riproduzione ferma. |
| Tasti nota | In modalità inserimento scrivono la nota con lo strumento corrente; altrimenti la suonano soltanto (jam). |
| ` (backtick) o tasto 1 della riga numeri | Nota di stop (`===`). |
| 0-9, A-F | Nelle colonne strumento, comando e volume scrivono la cifra esadecimale. |
| F1–F5 | Ottava 1–5 (Shift + F1–F3 = ottave 6–8). |
| Del | Cancella la colonna sotto il cursore (Shift = tutta la riga della traccia). |
| Backspace | Cancella la riga e tira su le successive (Shift = tutte le tracce). |
| Return | Inserisce una riga vuota (Shift = tutte le tracce). |

### Riproduzione

| Tasto | Azione |
|---|---|
| F6 | Play Song |
| F7 o Enter del tastierino | Play Block |
| F8 | Riprende da dove si è fatto Stop (come **Cont**) |
| F9 | Stop |

### Appunti

| Tasto | Azione |
|---|---|
| Amiga-C | Copia la traccia (Shift = tutto il blocco). |
| Amiga-X | Taglia la traccia (Shift = tutto il blocco). |
| Amiga-V | Incolla dalla posizione del cursore. |

### Finestra Sequence & Blocks (Amiga-6)

A sinistra c'è la **sequenza** (posizione: blocco e nome), a destra la **lista dei blocchi** (numero, nome, righe).

**Sequenza**

| Comando | Azione |
|---|---|
| Clic su una posizione | Va a quella posizione e apre il suo blocco nell'editor. |
| **Ins** | Inserisce dopo la posizione corrente il blocco scelto a destra. |
| **Del** | Toglie la posizione. |
| **Up** / **Down** | Sposta la posizione. |
| **Play** | Suona il brano da quella posizione. |

**Blocchi**

| Comando | Azione |
|---|---|
| Clic su un blocco | Lo apre nell'editor. |
| **New** | Crea un blocco vuoto da 64 righe. |
| **Clone** | Crea una copia del blocco in fondo alla lista. |
| **Del** | Cancella il blocco, chiedendo conferma; la sequenza viene corretta. |
| **Name** / **Rows** | Nome e numero di righe (1-256) del blocco corrente. |

### Mixer (Amiga-7)

Ogni traccia ha:

- **VU meter**: verde, rosso vicino al massimo;
- **slider verticale del volume** della traccia (0-64);
- **slider del pan** (sinistra … destra);
- **M** (mute) e **S** (solo);
- **E**: se è attivo la traccia va all'eco del brano; spento, la traccia suona "asciutta". Si salva con il brano.

Con molte tracce la finestra ne mostra una pagina, quante ce ne stanno in larghezza (al massimo 16). I bottoni **<** e **>** in basso a destra passano alla pagina precedente o successiva; allargando la finestra si vedono più tracce insieme.

Il **solo** serve solo per ascoltare: se almeno una traccia è in solo, le altre tacciono, ma lo stato non viene salvato nel brano. Il **mute** invece fa parte del brano.

In basso ci sono **Master**, il volume generale del brano, e **Stereo**, la separazione stereo da 0 (mono) a 16 (tracce completamente a sinistra o a destra). Parte da 16: ogni traccia suona esattamente dove la mette il suo pan, come in OctaMED. Se lo stereo "duro" dei moduli ProTracker (due canali tutti a sinistra, due tutti a destra) stanca in cuffia, abbassalo, per esempio a 10-12.

Sopra a questi c'è la riga dell'**eco**, la stessa di OctaMED SoundStudio. Vale per tutto il brano e viene salvata con esso:

| Controllo | Funzione |
|---|---|
| **Echo** | **Off**, **Normal** (ogni ripetizione resta sul suo lato) o **Cross** (le ripetizioni passano a ogni giro da sinistra a destra e viceversa). **SNES** imita l'eco del Super Nintendo: al posto di Depth ci sono **Level** (volume dell'eco, 128 = suono diretto) e **Fb** (quanto si ripete, da -120 a 120). |
| **Depth** | 1-6: ogni ripetizione ha 1/2^depth del volume della precedente (1 = metà, 2 = un quarto…). |
| **ms** | Distanza tra le ripetizioni, da 1 a 2000 millisecondi. |
| **Sep** | Separazione stereo di OctaMED, da -4 a +4 (0 = nessuna). Con valori positivi una parte del canale opposto viene sottratta in controfase (1/16, 1/8, 1/4, 1/2), allargando l'immagine stereo; con valori negativi viene aggiunta, restringendola. Si cambia anche durante il brano con il comando 2F Dx. È diversa dallo slider **Stereo**, che riduce il pan delle tracce. |
| **Gain %** | Guadagno di tutto il mix, in percentuale (100 = normale, fino a 800). Corrisponde al "volume adjust" di OctaMED. Se il suono distorce, abbassalo. |

Sopra l'eco c'è la riga della **qualità**:

| Controllo | Funzione |
|---|---|
| **Quality** | Come vengono ricampionati i sample quando suonano a un'altezza diversa da quella originale. **Sinc** (il default) è un filtro a 16 punti a banda limitata: le note basse restano pulite e quelle alte non producono aliasing (le frequenze "fantasma" che rendono metallico il suono). **Cubic** e **Linear** sono più leggere per la CPU, **Nearest** non interpola affatto, come il Mix mode di OctaMED. È un'impostazione del programma, non del brano: sull'Amiga si conserva con **Settings ▸ Save settings**. I sample non vengono mai modificati: cambia solo il modo di suonarli. |
| **OctaMED mix** | Il brano suona come nel Mix mode di OctaMED SoundStudio, misurato sul programma originale: slide 01/02, 11/12 e 21/22, portamento 03/05 e vibrato 04/06/14 lavorano sulla frequenza come fa OctaMED, tremolo 07 e arpeggio 00 seguono le sue regole, e 2F E1-E6 usa la scala del programma (E1 = 1/64 … E6 = 1/2) invece di quella del manuale. L'import lo accende da solo per i moduli OctaMED in Mix mode; spento, valgono le regole ProTracker e del manuale. Salvato con il brano. |
| **Halve 5-8ch** | Emula il "dimezzamento" di OctaMED: quando si passava un brano al modo a 5-8 canali, OctaMED dimezzava il volume dei sample (i dati stessi) per non distorcere mixando due tracce sullo stesso canale Paula. Qui il dimezzamento avviene nel mix, esatto, e i dati del sample restano intatti. È un'opzione del brano, salvata con esso, e normalmente è spenta. |

**Nota sui moduli vecchi**: verificato su OctaMED SoundStudio 1.03c, i sample caricati in modo 5-8 canali finiscono nel file **già dimezzati**. Per ascoltare un modulo vecchio come lo sentiva l'autore quindi non serve accendere Halve: farlo li porterebbe a un quarto. Halve serve per emulare la conversione di un brano a 4 canali (o di sample caricati in 4 canali) al modo a 5-8 canali. Il report d'import segnala i moduli in quel modo.

---

## 7. Comandi effetto

Numerazione OctaMED, da 00 a 1F più alcuni comandi di OctaMED SoundStudio (20-2F). L'argomento è esadecimale. Il riferimento è l'appendice A del manuale di OctaMED SoundStudio.

| Cmd | Effetto |
|---|---|
| 00 xy | Arpeggio: nota, +x, +y semitoni (nei brani "OctaMED mix": +x, +y, nota, come OctaMED). |
| 01 xx / 02 xx | Portamento su / giù. Nei brani OctaMED in Mix mode si comporta come in OctaMED: il passo è calcolato su un periodo ricavato dalla frequenza reale della nota (3579545 / frequenza), quindi a parità di valore sale più lentamente delle slide ProTracker. |
| 03 xx | Portamento verso la nota (xx = velocità, 00 = continua). |
| 04 xy | Vibrato (x = velocità, y = profondità). |
| 05 xy | Portamento verso la nota + slide del volume. |
| 06 xy | Vibrato + slide del volume. |
| 07 xy | Tremolo. |
| 08 xy | Hold e decay della nota (y = hold in tick, x = decay), solo su una riga con nota e strumento. |
| 09 xx | Imposta il TPL (tick per riga). |
| 0A xy / 0D xy | Slide del volume (x = su, y = giù). |
| 0B xx | Salta alla posizione xx della sequenza. |
| 0C xx | Imposta il volume (00-40). |
| 0F xx | 00 = fine blocco; 20-F0 = BPM; F1 = suona due volte: la nota riparte una volta al tick 3 (con TPL 6 è come 1F03; con TPL più alti OctaMED non la ripete ancora, e IlaMED fa lo stesso); F2 = ritarda di 3 tick, mezza riga con TPL 6 (come 1F30); F3 = suona tre volte (come 1F02); F4 / F5 = ritarda la nota al tick TPL/3 / 2×(TPL/3), con la divisione intera come OctaMED (un terzo e due terzi di riga quando il TPL è multiplo di 3, per le terzine); F8 / F9 = spegne / accende il **filtro** dell'Amiga (E01 / E00 di ProTracker; vedi **Filter**, sezione 5); FD = cambia il pitch della nota che sta suonando nella nuova nota, senza farla ripartire (niente «clic» su sample lunghi o in loop); FE = fine brano; FF = ferma la nota. |
| 11 xx / 12 xx | Portamento fine su / giù (solo al tick 0; nei brani Mix come 01/02). |
| 14 xy | Vibrato "alla ProTracker". |
| 15 xx | Finetune di questa nota, da F8 (-8) a 07. |
| 16 xx | Loop: 00 = inizio del loop, xx = ripeti xx volte. |
| 18 xx | Taglia la nota al tick xx. |
| 19 xx | Fa partire il sample dall'offset xx×256. Nei MOD di ProTracker a 4 canali sposta anche l'inizio per le note dopo: vedi sezione 22. |
| 1A xx / 1B xx | Volume fine su / giù. |
| 1D xx | Va alla riga xx del blocco successivo. |
| 1E xx | Ripete la riga xx volte. |
| 1F xy | Ritarda la nota di x tick; y = retrigger ogni y tick. |
| 20 00 | Suona la nota **al contrario**, dalla fine del sample (con il loop, gira all'indietro dentro il loop). Vale solo sulla riga con la nota. |
| 20 xx | Sposta la posizione del sample che sta suonando di xx×256 byte, in avanti (01-7F) o indietro (80-FF = da -128 a -1). A differenza di 19, è relativo alla posizione corrente: si usa sulle righe dopo la nota. Se la nuova posizione cadrebbe prima dell'inizio o dopo la fine del sample, il comando viene ignorato (come in OctaMED). |
| 21 xx / 22 xx | Slide di pitch su / giù "a velocità fissa": a ogni tick, anche il primo, la frequenza viene moltiplicata per (1 ± xx/2048), quindi la velocità in semitoni è la stessa a qualsiasi altezza. 00 non fa niente (nessuna memoria). |
| 23 xy | I comandi E3, E4 ed E7 di ProTracker, con le stesse cifre; valgono per la traccia finché non cambiano. **2331** = glissando: il portamento (03, 05) si sente a semitoni interi, **2330** = di nuovo continuo. **234y** = forma d'onda del vibrato, **237y** = del tremolo: 0 sinusoide, 1 rampa, 2 (e 3) quadra; con 4 in più (4, 5, 6) una nota nuova non la fa ripartire da capo. **23Fy** = **invert loop** (EFy): il loop dello strumento cambia timbro mentre suona, un byte alla volta, tanto più in fretta quanto più y è alto (F = un byte per tick); **23F0** = si ferma, e il loop resta com'è arrivato. Il cambiamento vale per tutte le tracce che usano lo strumento e dura fino allo stop: IlaMED lavora su una copia, il campione del brano non cambia. Se aggiungi il comando mentre il brano suona, si sente dalla prossima volta che lo fai partire; lo stesso se intanto modifichi lo strumento. |
| 2B xx | Tempo sopra i 240 BPM: BPM = 240 + xx (fino a 495). |
| 2C xx | Tempo "SPD" di OctaMED: BPM = xx / 0,264 (xx da 08 in su), con i decimali. Lo scrive l'import MED. |
| 2D xx | Tempo della modalità a 8 canali di OctaMED, xx da 01 a 0A: BPM = 1953,125 / (10 + xx), con i decimali (01 = 177,6 … 0A = 97,7; un tick dura 1,28 ms × (10 + xx), misurato su OctaMED). Lo scrive l'import dei MED a 8 canali; l'export OctaMED lo riscrive come tempo 1-10 nella modalità a 8 canali, altrimenti come BPM. |
| 2E xx | Pan della traccia: F0 = tutto a sinistra, 00 = centro, 10 = tutto a destra (valori con segno, da -16 a +16). Resta valido finché non cambia. |
| 2F xx | E1-E6 = profondità dell'eco del mix, senza azzerare l'eco in corso: il manuale di OctaMED dice E1 = 50%, E2 = 25% … E6 = 1,56%, ma il programma, registrato, fa il contrario: E1 = 1/64, E2 = 1/32 … E6 = 1/2. Nei brani importati da OctaMED in Mix mode IlaMED segue il programma (così suonano come li sentiva l'autore); nei brani nuovi e negli altri formati segue il manuale. La scelta è l'interruttore **OctaMED mix** del Mixer (sezione 6). Ha effetto solo se l'eco è attiva (Mixer, sezione 6). D0-D4 / DC-DF = separazione stereo di OctaMED da 0 a +4 / da -4 a -1 (il campo **Sep** del Mixer). |

La **colonna volume** (00-40), se visibile, imposta il volume della traccia su quella riga, anche senza nota.

**Tracce MIDI**: su una traccia che suona uno strumento MIDI (con un canale MIDI, sezione 8) molti numeri hanno il significato MIDI di OctaMED: 00/05 controller, 01/02/03/13 pitchbender, 04 modulazione, 0A/0D aftertouch, 0E pan, 10 messaggi, 17 volume, 1C preset, 0FFA/0FFB pedale, 31-3F controller definiti. La tabella è nella sezione 17.

**Slide alla OctaMED**: nei brani importati da OctaMED senza l'opzione "ST/NT/PT compatible slides", i comandi 01, 02, 03, 05, 06, 0A e 0D agiscono anche sul primo tick della riga, come in OctaMED. Nei brani nuovi e nei MOD si comportano come in ProTracker (dal secondo tick). L'impostazione è salvata nel brano.

**Volume, come in ProTracker e OctaMED**: ogni nota con il numero dello strumento parte dal **volume dello strumento**. La colonna volume e il comando `0C` impostano un volume **assoluto** (00-40), che resta valido fino alla nota successiva con numero di strumento.

---

## 8. Strumenti

Finestra **Instruments** (Amiga-3 oppure **Instruments...**):

| Elemento | Funzione |
|---|---|
| Lista | Strumenti 01-FF. `S` = sample, `C` = chip, `M Cxx` = strumento MIDI sul canale xx (come in OctaMED). Un clic sceglie lo strumento corrente. |
| **Name** | Nome. |
| **Type** | Tipo e informazioni (lunghezza, bit, chip). |
| **Volume** | 0-64. |
| **Transp** | Trasposizione in semitoni (±48). |
| **Fine** | Intonazione fine (−8…+7 ottavi di semitono). |
| **C-2 Hz** | Frequenza di campionamento a cui il sample suona sulla nota C-2. |
| **Loop / Len** | Inizio e lunghezza del loop in frame (Len 0 = niente loop). |
| **MIDICh** | Canale MIDI 1-16: lo strumento diventa uno **strumento MIDI**, le sue note vanno all'uscita MIDI invece di suonare il sample (0 = strumento normale). Sezione 17. |
| **Preset** | Preset (programma) MIDI 1-128, inviato prima della nota quando il canale ne ha un altro; 0 = il preset del dispositivo. Con **Ext** fino a 2800. |
| **NoOff** | "Suppress NoteOff" di OctaMED: le note di questo strumento non ricevono mai il note-off (per le percussioni). |
| **Ext** | "Extended Preset": i preset sopra 100 vengono inviati come due program change, centinaia e resto (1156 = 11, poi 56). |
| **Load...** | Carica un sample WAV (8/16/24 bit), IFF 8SVX o RAW. |
| **Save...** | Salva il sample come IFF 8SVX. |
| **Clear** | Svuota lo strumento. |
| **Resample** e **Hz** | Rifà il sample dello strumento alla frequenza scritta in **Hz** (4000-96000; parte da quella attuale dello strumento). Uno strumento chip viene renderizzato di nuovo dalla sua patch; un sample convertito da un VGM viene ripreso **dal VGM originale** (sezione 11, *VGM collegato*), così si può anche risalire di frequenza senza perdere nulla; un altro sample viene solo ricampionato (abbassare va bene, rialzare non recupera quello che si è perso). La barra di stato dice da dove è stato rifatto. Su FamiOS è il bottone **Resample...**, che chiede la frequenza. |
| **Edit...** | Apre il Sample Editor sullo strumento corrente. |
| Forma d'onda | Anteprima del sample, con i marcatori del loop. |

### Sample Editor (Amiga-8)

Modifica il sample dello strumento corrente. Se modifichi uno strumento chip, diventa un normale strumento sample: la patch resta, ma il sample non verrà più rigenerato.

**Selezione e vista**

- **Trascina** nella forma d'onda per selezionare un intervallo; **Shift+clic** estende la selezione.
- Senza selezione, le operazioni valgono su tutto il sample.
- **In / Out / All / Range** ingrandiscono, rimpiccioliscono, mostrano tutto o mostrano la selezione. La barra sotto la forma d'onda scorre la vista.
- La riga informazioni mostra lunghezza, frequenza, bit, selezione e loop.
- Il loop è indicato da due linee gialle.

**Comandi**

| Bottone | Azione |
|---|---|
| **Play / Play rng / Stop** | Ascolta il sample (con il loop) o solo la selezione; Space ferma. |
| **Cut / Copy / Paste** | Appunti dei sample. Paste inserisce alla selezione, sostituendola se c'è. Nella versione FamiOS sono gli appunti di tutto l'Amiga: la selezione va come AIFF a 16 bit e 8SVX a 8 bit insieme, e Paste prende un suono copiato in qualunque programma (o un file di suono copiato in FamiFiles), ricampionato alla frequenza del sample. |
| **Delete** | Toglie la selezione. |
| **Crop** | Tiene solo la selezione. |
| **Reverse** | Inverte. |
| **Normalize** | Porta il picco al massimo. |
| **Fade in / Fade out** | Dissolvenza lineare. |
| **Silence** | Azzera la selezione. |
| **DC fix** | Toglie l'offset continuo. |
| **%** + **Gain** | Amplifica o attenua (0–400 %). |
| **Loop=rng / Loop off** | Imposta il loop sulla selezione / lo toglie. |
| **Hz** + **Resample** | Cambia la frequenza di campionamento: la lunghezza cambia, l'intonazione resta. |
| **To 8-bit** | Riduce a 8 bit con dither, per sentire come suonerà in ProTracker. |
| **Undo / Redo** | Annulla l'ultima operazione; premuto di nuovo la ripete. |

I loop vengono spostati o accorciati automaticamente quando tagli o inserisci.

### Synth Editor (Amiga-9)

Crea e modifica gli strumenti **synth** e **hybrid** di OctaMED. Si apre dal menu Windows, con Amiga-9, o con **Synth...** nella finestra Instruments, e lavora sullo strumento corrente.

- **Synth**: uno strumento fatto di forme d'onda brevi (da 2 a 128 byte, 8 bit), suonate e trasformate da uno *script*.
- **Hybrid**: un sample normale guidato dallo stesso script. Il sample è la forma d'onda 0.

In alto ci sono lo strumento (**<** **>**), il tipo e le due velocità:
- **Type**: **Sample**, **Synth** o **Hybrid**. Passando a Synth il sample viene sostituito da una forma d'onda sinusoidale di 32 byte (IlaMED chiede conferma). Passando a Hybrid serve un sample già caricato. Tornando a Sample, tabelle e forme d'onda vengono tolte.
- **Vol spd / Wave spd**: ogni quanti tick avanza ciascuna sequenza (1 = a ogni tick).

**Forme d'onda (a sinistra)**

- Si disegnano col mouse sul riquadro.
- **<** **>** scelgono la forma d'onda; il numero è in esadecimale, come nello script.
- **Len**: la lunghezza, un numero pari da 2 a 128 byte. Più corta vuol dire più acuta; per restare intonati con gli altri strumenti conviene 2, 4, 8, 16, 32, 64 o 128.
- **Add** aggiunge una forma d'onda vuota, **Copy** una copia di quella corrente, **Del** toglie quella corrente (non la 0). Al massimo 64. I numeri delle forme d'onda successive scendono di uno, ma lo script non viene corretto da solo.
- **Sine, Saw, Ramp, Square, Tri, Noise, Clear**: forme già pronte.

**Script (a destra)**

Due colonne, come in OctaMED: **Vol** (la sequenza del volume) e **Wave** (la sequenza della forma d'onda e del pitch). Ogni riga è un byte. I comandi a tre lettere che vogliono un valore lo hanno sulla riga successiva. **END** chiude ogni sequenza, che può avere al massimo 127 righe. Tutti i valori sono **esadecimali**. Un valore da solo, senza comando, imposta il volume (00–40) nella colonna Vol, e fa suonare quella forma d'onda nella colonna Wave.

Con **Edit** attivo la tastiera modifica lo script; con Edit spento i tasti delle note suonano lo strumento, script compreso.

| Tasto | Azione |
|---|---|
| Frecce | Muovono il cursore. Ogni colonna ha tre posizioni: il comando e le due cifre del valore. **Tab** passa all'altra colonna. |
| **Return** | Inserisce una riga 00 prima del cursore. |
| **Del**, **Backspace** | Toglie la riga (un comando se ne va insieme al suo valore). END non si può togliere. |
| 0–9, A–F | Sulle cifre: cambiano il valore. |
| Lettere | Sulla posizione del comando: inseriscono un comando (A, D ed E qui sono comandi, non cifre). |

| Comando | Tasto | Colonna | Effetto |
|---|---|---|---|
| **HLT** | H | entrambe | Ferma la sequenza (si può continuare con un salto). |
| **JMP** xx | J | entrambe | Salta alla riga xx della stessa sequenza. |
| **WAI** xx | W | entrambe | Aspetta xx passi. |
| **SPD** xx | S | entrambe | Cambia la velocità della sequenza. |
| **CHD** xx / **CHU** xx | D / U | entrambe | Nel volume: abbassa / alza il volume di xx a ogni passo. Nella Wave: abbassa / alza il pitch. 00 ferma. |
| **JWS** xx | Shift+J | Vol | Fa saltare la sequenza Wave alla riga xx. |
| **EN1** xx / **EN2** xx | E / Shift+E | Vol | Inviluppo di volume preso dalla forma d'onda xx, una volta / ripetuto. |
| **JVS** xx | Shift+J | Wave | Fa saltare la sequenza Vol alla riga xx. |
| **RES** | R | Wave | Riporta il pitch al valore della nota. |
| **ARP** … **ARE** | A … E | Wave | Arpeggio: i valori tra i due comandi sono i semitoni sopra la nota. |
| **VBD** xx / **VBS** xx | V / Shift+V | Wave | Profondità / velocità del vibrato. |
| **VWF** xx | Shift+W | Wave | Forma del vibrato presa dalla forma d'onda xx. |

Quando inserisci o togli righe, i salti (JMP, e JWS / JVS dall'altra colonna) che puntano dopo quel punto vengono spostati con le righe, così continuano a puntare alla stessa riga. I comandi **0E** (synth jump) nei blocchi del brano invece non vengono corretti. Le regole dello script sono state misurate su OctaMED SoundStudio 1.03c, facendo costruire gli strumenti di prova a OctaMED stesso e registrandoli. Coincidono tick per tick: slide di volume e di pitch (CHU/CHD) a varie velocità, RES, vibrato (VBD/VBS), WAI, SPD, salti, ARP e cambio di forma d'onda. Una sola particolarità: nei brani con **OctaMED mix** acceso il volume dello script ha 32 livelli e viene arrotondato per eccesso al numero pari, anche quando è impostato direttamente (15 suona come 16), come fa OctaMED. Misurati anche gli inviluppi **EN1/EN2**: il volume è (campione + 128) / 4, parte dal passo successivo al comando (tick 1 a velocità 1, tick 3 a velocità 3) e EN2 si ripete ogni 128 passi; oltre la fine della forma d'onda vale 32. Misurato anche **VWF**. Una nota synth parte dal volume che lo script synth aveva sulla stessa traccia finché il suo script non ne imposta uno: la prima nota synth della traccia parte da 0, quindi uno script senza volume (per esempio solo EN1) è muto finché l'inviluppo non comincia. Una nota interrotta (0FFF o nota di stop) ferma anche lo script, e il volume resta quello raggiunto.

---

## 9. Chip Sample Lab

Il Lab (Amiga-4 oppure **Chip Lab**) crea suoni con i chip sonori classici. Le patch si modificano mentre le **suoni dal vivo con la tastiera** e poi si "congelano" in uno strumento.

**Chip disponibili**:

| Famiglia | Chip |
|---|---|
| Yamaha FM | YM2151 (OPM), YM2612 (OPN2), YM2203 (OPN), YM2610 (OPNB), YM3812 (OPL2) |
| PSG | AY-3-8910, SN76489 |
| Wavetable | Namco WSG, Konami SCC (K051649) |
| PCM | OKI MSM6295, SegaPCM, QSound, Konami K007232 (solo codec: vedi sotto) |
| Commodore 64 | SID 6581 / 8580 (si suona, ma i parametri non hanno ancora un editor) |

L'elenco completo dei chip, con macchine tipiche, ascolto, conversione e limiti di ciascuno, è in [Chip supportati](chip_supportati.md).

### Controlli superiori

| Elemento | Funzione |
|---|---|
| **Chip** | Sceglie il chip. Passando da un chip FM a 4 operatori a un altro, la patch viene mantenuta. |
| **Name** | Nome della patch. |
| **Clock** | Frequenza del chip in Hz; quella tipica arcade viene proposta da sola. |
| **Note** `<` `>` | Nota a cui viene renderizzato il sample. |
| **Hold ms / Rel ms** | Durata del tasto premuto e del rilascio nel render. |
| **Rate** | Frequenza di campionamento del render (4000-48000 Hz). **Render > Instr** la salva nello strumento, che la tiene per ogni nuovo render; **Get instr** la riprende. |
| **Get instr** | Carica la patch dello strumento corrente (se è uno strumento chip). |
| **Default** | Torna alla patch predefinita del chip. |
| **Render > Instr** | Congela la patch nello strumento corrente, come strumento chip con sample. Per PSG e wavetable il loop viene trovato da solo. |
| **Codec** | Solo per i chip PCM: fa passare il sample dello strumento corrente attraverso il codec del chip (ADPCM OKI, PCM a 8 bit, PCM a 7 bit del K007232) per dargli il "colore" di quell'hardware. |
| **Load... / Save...** | Patch in formato `.ilpatch` (nativo) oppure **TFI** (patch OPN a 4 operatori, come TFM Music Maker, Furnace e vgm2tfi). Il formato si sceglie dall'estensione del nome. |
| **ROM waves...** | Le onde del **Namco WSG** di un gioco, dal suo zip di MAME (vedi sotto). |

### Onde del Namco WSG dallo zip della ROM

Il Namco WSG (Pac-Man, Galaga, Dig Dug, Bosconian, Xevious; con il 15XX a 8 voci Mappy, Grobda, Super Pac-Man, Pac & Pal,
Motos, Phozon, Tower of Druaga, Gaplus) suona onde di 32 passi a 4 bit, scritte in una piccola PROM del gioco: 8 onde.
**ROM waves...** chiede lo zip di MAME del gioco (per esempio `mappy.zip`), oppure il file della PROM da solo (256 byte).

- IlaMED trova la PROM del suono fra i file dello zip dal suo checksum (CRC), fra quelli delle schede che MAME conosce;
  se non c'è (un set diverso), prende il file da 256 byte di valori a 4 bit che somiglia di più a delle onde, e lo
  dice con «(guessed)» nella riga di stato. Alcuni cloni non hanno la PROM nel loro zip: è in quello del gioco
  principale (per esempio `puckman.zip` per `pacman`).
- Le 8 onde diventano **8 strumenti chip** Namco WSG, chiamati `<gioco> wave 0` ... `wave 7`, renderizzati con
  **Note**, **Hold ms**, **Rel ms** e **Rate** del Lab. Vanno negli strumenti **vuoti** dallo strumento corrente in
  avanti: quelli già usati non vengono toccati (se non ce n'è nessuno libero, lo dice e non fa niente).
- L'onda 0 resta nel Lab, da suonare con la tastiera e da modificare; **Get instr** riprende nel Lab uno qualsiasi
  degli altri.
- Il clock proposto è quello di Pac-Man (96000 Hz); per le schede 15XX MAME usa 24000 Hz (la nota cambia solo
  l'intonazione del render: il Lab calcola la frequenza dal clock).
- Lo zip si legge solo: niente viene copiato nel progetto se non le onde negli strumenti.
- Da riga di comando: `ilarender wsgrom mappy.zip [uscita.ilmd]` stampa la PROM trovata e le 8 onde, e con il
  secondo nome scrive un progetto con le onde negli strumenti 01-08.

### Editor dei parametri

- **Parametri globali**: Alg, FB, AMS, PMS, LFO, Detune per l'FM; Volume, Tone, Noise, Envelope per i PSG; e così via.
- **Tabella degli operatori** (chip FM): righe AR, DR, SR, RR, SL, TL, KS, MUL, DT, … e colonne OP1–OP4. Accanto compare lo schema dell'algoritmo, per esempio `Alg 4: (1>2)+(3>4)`.
- **Forma d'onda** (SCC e WSG): 32 passi da disegnare con il mouse.
- **Macro di volume e di arpeggio** (PSG e wavetable): una barra per ogni tick a 60 Hz. Disegnando oltre la fine la macro si allunga; **MacLen** e **MacLp** impostano lunghezza e punto di loop.

**Come si modifica un valore**: clicca la cella e trascina su/giù, oppure usa i cursori ↑/↓ (Shift = passi da 8). ←/→ passano alla cella precedente o successiva.

**Anteprima**: i tasti nota (sezione 6) suonano la patch in polifonia. Le ottave si scelgono con F1–F5, come nell'editor.

---

## 10. VGM Editor

Il VGM Editor (Amiga-5, oppure **VGM** dal pannello principale) apre file **.vgm e .vgz** (versioni 1.00–1.72) e la musica del Commodore 64 (**.sid**, vedi [File SID](#file-sid-commodore-64)), e li suona con i core dei chip di IlaMED. Un VGM o un SID caricato con **Load** dal pannello principale si apre direttamente qui.

**Chip riprodotti**: SN76489, YM2612 (con DAC), YM2151, YM2203, YM2608 (FM, SSG e ADPCM, senza la batteria interna), YM2610 (FM, SSG, ADPCM-A/B), YM3812, YM3526, Y8950 (MSX-Audio, con l'ADPCM), YMF262 (OPL3), YM2413 (e VRC7), AY-3-8910, OKI MSM6295, SegaPCM, QSound, Konami SCC, Konami K007232, YMF278B (OPL4: FM e 24 voci wavetable), Namco WSG con i suoi 52XX (voce) e 54XX (esplosioni) (registrati da MAME, vedi sotto), Game Boy e Game Boy Color, APU del NES (2A03, con il canale d'onda del Famicom Disk System), HuC6280 (PC Engine), OKI MSM6258 (Sharp X68000), anche in coppia, quando la scheda ha due chip uguali. I comandi degli altri chip vengono conservati nel file ma non si sentono. La tabella completa è in [Chip supportati](chip_supportati.md).

**Volume del file**: molti VGM hanno nell'intestazione un volume proprio, scelto da chi li ha registrati quando un chip esce basso (per esempio Gimmick!, +9,4 dB). IlaMED lo applica, nell'ascolto e nella conversione, come gli altri player VGM: i brani suonano allo stesso livello che in libvgm / VGMPlay. Lo legge anche nei VGM più vecchi della versione 1.60, se l'intestazione arriva fin lì (Ginga NinkyouDen, 3 Count Bout).

**Volumi dei chip**: un VGM 1.70 può dare nell'intestazione estesa un volume a ciascun chip, e uno a parte all'SSG di YM2203, YM2608 e YM2610 (succede in un brano su sette di VGMRips, soprattutto PC-98, PC-88 e arcade). IlaMED li applica come libvgm, compreso l'effetto sul livello complessivo del brano: Slam Dunk e Neo Turf Masters prima uscivano 6 dB più forti e saturavano.

**OKIM6295 con i banchi**: i giochi Kaneko e NMK che cambiano banco dei campioni (NMK112, per esempio B.Rap Boys ed Explosive Breaker) ora si sentono, nell'ascolto e nei moduli. Nella conversione un campione OKI può durare fino a 30 secondi: qualche gioco suona tutta la musica come frasi lunghe, e il modulo diventa grande (B.Rap Boys 1,5 MB).

**YM2149**: se l'intestazione dice YM2149 (Atari ST), IlaMED usa la curva di volume di quel chip, diversa dall'AY-3-8910.

**Namco C140** (arcade Namco System 2 e System 21, come Valkyrie no Densetsu, Final Lap, Starblade) e la sua variante **ASIC 219** (schede NA-1 e NA-2, come Emeraldia e Knuckle Heads): 24 voci di campioni a 8 bit, lineari o mu-law (16 nel 219, che ha anche il rumore). Servono un VGM 1.61 o successivo. Si sentono come in libvgm, con i banchi della scheda scritti nell'intestazione. Nel modulo ogni voce del chip è una traccia e ogni campione uno strumento sample, col volume dei due lati come volume e pan e la frequenza come altezza. Il rumore del 219 non diventa uno strumento. Nel VGM Editor il chip si chiama `C140`; i registri si leggono come `v5 vol L`, `v5 freq hi`, `v5 KEY ON loop`.

**Konami K007232** (2 voci PCM a 7 bit; per esempio Chequered Flag, che ne ha due accanto allo YM2151): servono un VGM 1.72, con i campioni dentro. Volume sinistro e destro, banchi, loop e cambi di altezza sono riprodotti. IlaMED legge il volume del chip dall'intestazione estesa del file. Un volume relativo vale per ciascun chip così com'è (0,4 è il livello della scheda di Chequered Flag, lo stesso di MAME): altri player VGM, quando i chip sono due, possono suonare il PCM più piano. Nel modulo ogni voce del chip è una traccia e i campioni diventano strumenti sample, compresi l'attacco seguito dal loop di un altro punto della ROM.

**HuC6280** (PC Engine, TurboGrafx-16, SuperGrafx e i giochi CD-ROM², di cui il VGM ha solo la parte PSG): sei voci con un'onda di 32 passi a 5 bit, il modo **DDA** (il programma scrive i campioni uno a uno: batterie e voci campionate), il rumore delle voci 5 e 6, l'LFO (la voce 2 che modula la voce 1) e il bilanciamento sinistro e destro, generale e di ogni voce, a passi di 1,5 dB. Si sentono anche i suoni mandati dagli **stream DAC** del VGM (comandi 0x90-0x95, per esempio Metal Stoker e Fighting Run). Nella conversione ogni onda diventa uno strumento chip a onda (lo stesso tipo dello SCC: un'onda nuova scritta dal brano è uno strumento nuovo), volume e bilanciamento diventano volumi e pan, il vibrato dell'LFO diventa cambi di altezza; una voce che cambia frequenza mentre suona resta la stessa nota che si sposta (`0FFD`), perché sul chip l'onda non riparte: solo una voce che si accende, o che riprende dopo un silenzio, è una nota nuova (i glissati veloci restano lisci); il rumore diventa un sample del chip per ogni frequenza (tracce `HuC6280 noise 5` e `noise 6`); i suoni DDA diventano sample registrati dai valori scritti, uno per suono, tagliati dove la scrittura comincia e finisce (tracce `HuC6280 DDA 1`..`DDA 6`): lo stesso suono ripetuto è un solo strumento. Questi sample, e quelli del rumore, si suonano **a gradini**, senza interpolazione, come il DAC del chip: ogni valore resta fermo fino al successivo, ed è quello che dà il suono tagliente delle batterie e delle voci del PC Engine (lisciati, a circa 7 kHz, suonavano cupi). Il segno sta nello strumento e si salva nel file `.ilmd`; la riproduzione dei moduli convertiti lo rispetta qualunque sia l'interpolazione scelta nelle preferenze. Altri player VGM (libvgm, che usa un core diverso) suonano i brani con un timbro un poco diverso.

**YMF278B (OPL4)** (arcade Psikyo come Strikers 1945 e Gunbird 2, Fuuki FG-3, MSX con la MoonSound): si sentono l'FM e le 24 voci wavetable, con i campioni della ROM (blocco 0x84) e della RAM (blocco 0x87, e quello che il programma ci scrive durante il brano). La RAM sta a 2 MB, come sulla MoonSound. I brani MSX che usano i suoni della ROM della MoonSound (che nel VGM non c'è) suonano senza di quelli. Nella conversione ogni voce wavetable diventa una traccia; ogni wave diventa uno strumento sample registrato dal chip stesso, alla prima altezza con cui il brano la suona, con il suo inviluppo; dopo il key-off la voce sfuma come nel chip (il rilascio, con la colonna del volume). Anche la parte FM si converte: diventa le voci di un OPL3 (tracce `YMF278B FM ch1`..`ch18`), al livello che le dà il chip. 

**Game Boy** (e Game Boy Color: il suono è lo stesso chip): due voci a onda quadra (la prima con lo sweep), la voce a onda di 32 passi a 4 bit, il rumore. Servono un VGM 1.61 o più recente. Si sentono gli inviluppi, lo sweep (anche quando va fuori scala e spegne la voce), i contatori di durata, la RAM d'onda riscritta durante il brano, il rumore a 15 e a 7 bit, il volume generale e la posizione destra/sinistra di ogni voce (NR50, NR51), e il condensatore d'uscita che toglie la componente continua. Il file dice se il brano è stato registrato su un Game Boy Color (bit 31 del clock): allora la RAM d'onda si può scrivere anche mentre la voce suona, come sul GBC; senza quel bit si comporta come il Game Boy classico. Nel VGM Editor ogni scrittura ha il nome del registro (NR10…NR52, «wave RAM»), e i trigger sono segnati.

Nella conversione le due voci quadre e la voce a onda diventano onde dell'SCC (32 passi: il duty 12,5/25/50/75% è fatto di 4/8/16/24 passi alti, l'onda della voce 3 è copiata passo per passo; una RAM d'onda nuova è uno strumento nuovo); inviluppi e livelli diventano la colonna del volume, sweep e vibrati cambi d'altezza, NR51 il pan della nota. Il rumore diventa un campione registrato dal chip, uno per ogni impostazione di NR43. Quando un driver riaccende la stessa nota per fare il suo inviluppo (poco dopo, stessa altezza, stessa onda, non più forte), è un cambio di volume, non una nota nuova. Quando un driver usa la RAM d'onda per suonare un campione (la riscrive ogni pochi millesimi di secondo, come in Little Nicky, Colin McRae Rally, Pocket Music), quel pezzo della voce 3 si prende dal chip così com'è e diventa un campione, a 22050 Hz; lo stesso pezzo sentito di nuovo usa lo stesso campione.

**APU del NES (Ricoh 2A03)** e **Famicom Disk System** (VGM 1.61 e successivi): due onde quadre, triangolo, rumore e DMC (i campioni a 1 bit, presi dalla memoria che il VGM riempie con i blocchi 0xC2, anche quando il programma cambia banco durante il brano), mescolati con il mixer non lineare del NES. Se l'intestazione segna il Disk System si sente anche il suo canale d'onda (64 passi, con la modulazione e l'inviluppo del volume). Nell'editor i canali si chiamano `NES pulse 1`, `NES pulse 2`, `NES triangle`, `NES noise`, `NES DMC` e `NES FDS`. I filtri d'uscita della console (passa-alto a 90 e 440 Hz, passa-basso a 14 kHz) sono spenti, come negli altri player VGM: da riga di comando si accendono con `ILA_NES_FILTERS=1 ilarender vgm ...` (il triangolo perde parecchio dei bassi).

Nella conversione ogni canale diventa una traccia. Onde quadre e triangolo diventano voci a 32 passi del Konami SCC (il duty 12,5/25/50/75% e il triangolo a 4 bit esatti), con l'inviluppo e il volume nella colonna del volume e sweep e vibrati come cambi d'altezza; il triangolo, che sul NES non ha volume, ha un livello fisso. Il rumore diventa un campione registrato dal chip per ogni periodo e modo, suonato a gradini come sul chip (lisciato perdeva gli acuti dei piatti; lo stesso vale per il rumore del Game Boy e del PC Engine); ogni campione DMC diventa uno strumento sample, decodificato dai suoi dati. Il canale FDS diventa una voce a 32 passi della sua onda, con il passa-basso a circa 2 kHz del Disk System dentro lo strumento (resta anche quando il modulo si salva e si riapre). Funziona anche il modulo compatto (`ilarender compact`). Non si convertono i campioni che il programma scrive da sé nel DAC (registro $4011, voci e batterie di alcuni giochi).

**OKI MSM6258** (Sharp X68000, accanto allo YM2151; anche altri computer e arcade con lo stesso chip): una voce ADPCM a 4 bit. Si sentono il play e lo stop, il pan (sinistra, destra, tutte e due: sullo X68000 lo comanda la porta PPI, nel VGM è il registro 2) e i cambi del divisore e del clock durante il brano, che cambiano la velocità. La frequenza del chip è il clock diviso 1024, 768 o 512 (dall'intestazione del file e dal registro 0x0C). L'uscita ha un filtro passa-alto a 10 Hz, come il condensatore della scheda. Il decodificatore segue la scheda tecnica OKI: rispetto a libvgm (che imita l'emulatore XM6 e fa tornare il segnale verso lo zero) cambia solo sotto i 150 Hz circa. Nel VGM Editor il chip si chiama `OKIM6258`; i registri si leggono come `STOP`, `PLAY`, `data`, `pan L R`, `clock byte`, `divider`.

**Flussi DAC** (comandi 0x90-0x95 del VGM: *DAC Stream Control*). Molti VGM non scrivono il suono campione per campione: dicono al player «manda questi dati a quel registro, tante volte al secondo». Li usano quasi tutti i brani dello X68000 (per l'MSM6258), alcuni giochi Midway, Williams, IBM PC (per il DAC dello YM2612), i PC-98 (il volume dell'SSG usato come DAC) e il PC Engine. IlaMED fa queste scritture mentre il brano suona, al momento giusto: l'ascolto e la conversione vedono scritture normali al chip. Servono solo i blocchi dati del file (anche quelli compressi), non una lista di tutte le scritture, che su un brano X68000 di due minuti sarebbe di circa un milione. Nella lista del VGM Editor restano i comandi dei flussi (`DAC stream setup`, `data bank`, `frequency`, `START`, `STOP`, `START block`), non le singole scritture che fanno; silenziare un comando di flusso (`M`) lo toglie dall'ascolto e dalla conversione. Non si fanno i flussi verso l'SN76489, l'OKIM6295 e il QSound (ogni dato è più di una scrittura); il 32X (PWM) non è un chip di IlaMED.

### Controlli

| Elemento | Funzione |
|---|---|
| **Load... / Save...** | Apre un VGM/VGZ; salva come `.vgm` non compresso. Se non hai modificato niente, il file salvato è identico all'originale. |
| **Play** | Suona dall'inizio (segue il loop del file). |
| **From cur** | Suona dall'evento sotto il cursore. |
| **Loop A-B** | Suona in loop l'intervallo marcato. |
| **Stop** | Ferma. |
| **Follow** | La lista segue la riproduzione. |
| Ciclo **chip** | Mostra solo gli eventi di un chip (con 2 chip uguali: #1 / #2). |
| Ciclo **canale** | Con un chip scelto, mostra solo un canale. |
| **Hide waits** | Nasconde le attese (vista "tutti i chip"). |
| **Value** | Valore dell'evento sotto il cursore: valore del registro, oppure lunghezza dell'attesa in campioni a 44,1 kHz. |
| **Module...** | Apre la conversione in modulo (sezione 11). |
| **Export...** | Il suono dei chip fino alla fine del VGM: un **WAV** (16 bit, 44100 Hz) o uno **stream** per i giochi a 4 o 8 bit (`.ilastream`, sezione 22b), con il loop del VGM. Chiede che cosa: **WAV**, **Stream, 4 bits** o **Stream, 8 bits**. Vale anche per un file SID. Mentre lavora mostra una barra di avanzamento: su Amiga in fondo alla finestra, sul desktop al centro, su FamiOS nella finestra di avanzamento di sistema, il cui **Stop** interrompe l'export senza scrivere il file. |
| Griglia **Mute** | Con un chip scelto, un clic su un numero mette in mute quel canale (rosso) o lo riattiva (verde), anche mentre suona. |
| Lista | Indice, tempo (mm:ss.mmm), chip, porta, registro, valore, canale e significato ("KEY ON", "KC (note)", "TL op2", …). Le note accese sono in verde; `L` segna il punto di loop. |

### Tasti nella lista

| Tasto | Azione |
|---|---|
| ↑ / ↓ | Evento precedente/successivo (Shift = pagina, Alt = inizio/fine). |
| ← / → | Valore −1 / +1 (Shift = ±16). |
| Del | Cancella l'evento, oppure l'intervallo A-B se è marcato. |
| Return | Duplica l'evento (non i blocchi dati). |
| M | Mette in mute o riattiva il singolo evento: non viene suonato, ma resta nel file. |
| A / S | Marca l'inizio / la fine dell'intervallo. |
| C | Cancella i marcatori. |
| L | Sposta il punto di loop del file all'evento corrente. |
| Space | Suona dal cursore / ferma. |

**Nel progetto**: il VGM caricato viene salvato dentro il file `.ilmd` (chunk VGMD) e riaperto quando ricarichi il progetto.

### Namco WSG registrato da MAME

Il **Namco WSG** (le schede di Pac-Man, Galaga, Dig Dug, Bosconian e quelle con il 15XX di Mappy e Grobda) non esiste
nel formato VGM, e VGMRips non ha brani per lui. IlaMED li prende da **MAME**: `tools/wsg/capture.sh` fa girare il gioco
senza finestra né audio, registra ogni scrittura nei registri del chip con il tempo esatto, e scrive un `.vgm` con un
comando proprio di IlaMED (**0xD8**). Il file si apre nel VGM Editor come gli altri: si ascolta, si modifica (mute dei
canali, valori) e si converte in modulo (sezione 11). Come per il SID, lo rileggono solo IlaMED e i programmi che
conoscono quel comando.

- **Canali**: 3 sulle schede di Pac-Man e Galaga, 8 sul 15XX. La lista mostra *waveform*, *volume*, *freq lo / mid /
  hi*, *phase* (il trucco del 15XX con cui Grobda parla), *wave RAM* (le 8 onde della PROM, scritte all'inizio) e
  *sound on/off*.
- **Registrare un brano** (sul PC, con MAME installato; le ROM restano dove sono):

  ```
  ROMPATH=/cartella/delle/rom tools/wsg/capture.sh mappy build/wsg/mappy 45 1200
  ```

  argomenti: il gioco (il nome di MAME), la cartella d'uscita (dentro `build/`), i secondi da registrare dopo il tasto
  start (60 se manca), il frame in cui mettere la moneta (1200 se manca: 20 secondi, dopo il test di avvio
  delle schede Namco; con 600 Galaga e Mappy non la prendono) e quello del tasto start (la moneta + 60). Escono `wsg.log` (il registro), `mame.wav` (il suono di
  MAME, a 44100 Hz) e `mappy.vgm`, che parte dal primo suono dopo il tasto start: di solito la musica d'inizio partita.
  `ROMPATH` (obbligatorio) è la cartella degli zip di MAME. Un tratto preciso: `python3 tools/wsg/wsglog2vgm.py wsg.log brano.vgm
  --from 31.5 --to 75` (secondi dall'accensione, gli stessi del WAV di MAME).
- **Livello**: quello della scheda di Pac-Man in MAME; MAME mette le schede di Galaga 6 dB più in basso.
- Nel modulo ogni voce è una traccia e ogni onda suonata uno strumento chip Namco WSG. La **voce di Grobda** (le scritture
  di fase) diventa un campione PCM per ogni frase, preso dal chip: la stessa frase ripetuta è lo stesso campione, sulla
  traccia della prima voce che la dice (le altre tacciono in quel tratto).

### Namco 52XX e 54XX: voci ed esplosioni delle schede Namco

Sulle schede di Bosconian, Galaga, Xevious e Pole Position, accanto al WSG, ci sono due microcontrollori che fanno suoni
propri, e `capture.sh` registra anche quelli (nel VGM due chip in più, con comandi propri di IlaMED):

- **Namco 52XX** (comando **0xD9**, 1 canale): la voce campionata, "Blast off!", "Alert! Alert!", "Condition red!" di
  Bosconian, "Prepare to qualify" di Pole Position. Il gioco gli chiede un campione per numero; i campioni (4 bit, 4000 al
  secondo) sono nelle ROM del gioco, e il VGM le porta dentro (blocco dati 0xBE). IlaMED li suona come la scheda, filtri
  d'uscita compresi. Nella lista eventi: *play sample n*.
- **Namco 54XX** (comando **0xDA**, 3 canali: *type A*, *type B*, *type C*): esplosioni, spari e rumori di Galaga,
  Bosconian, Xevious. Sulla scheda sono filtri analogici, che non si possono leggere dalla ROM: `capture.sh` fa girare
  il gioco altre tre volte, ogni volta con un solo tipo di suono udibile (WSG e 52XX zittiti), e ritaglia dal WAV di MAME
  un suono per ogni comando diverso. I suoni stanno nel VGM (blocco dati 0xBF) e IlaMED li suona al comando. Nella
  lista eventi: *type A: sound n* / *stop*.
- Si ascoltano nel VGM Editor (mute per canale come gli altri chip) e si convertono: ogni campione del 52XX e ogni suono
  del 54XX diventa uno strumento PCM, sulla traccia del suo canale.
- Opzioni di `capture.sh` (variabili d'ambiente):
  - `FIRE=10`: preme il tasto di fuoco ogni 10 frame dopo lo start (le esplosioni arrivano solo se si spara).
  - `CHECK=1`: due corse in più, con solo il 52XX (`mame52.wav`) e con solo il WSG (`mamewsg.wav`), per confrontare
    l'ascolto di IlaMED con MAME chip per chip.
  - `MUTE=wsg,52,54`, `KEEP54=1|2|5`, `MAP52=a=b` (per `wsglog.lua`, li usa `capture.sh` da sé): zittiscono un chip,
    tengono un solo tipo del 54XX, fanno dire al 52XX un altro campione (per ascoltare quelli che il gioco non usa).
  - Le corse di MAME sono identiche fra loro: `capture.sh` lo controlla, e se non lo sono lo dice.
- **Limiti**: Pole Position manda al 54XX i parametri di continuo (il motore): lì un suono ritagliato non basta, si sente
  solo l'avvio. Il WSG di Pole Position (il motore e la musica) non è registrato. Un suono del 54XX cambiato dal gioco
  mentre suona si sente come quando è partito.

### File SID (Commodore 64)

Il VGM Editor apre i file **.sid** nel formato **PSID** (quasi tutti quelli della raccolta HVSC). IlaMED fa girare il programma musicale del file su un piccolo Commodore 64 emulato (processore 6510, timer CIA, gestione della memoria) e registra quello che il programma scrive nel chip sonoro **SID**. La lista degli eventi mostra queste scritture, e il chip SID emulato da **reSID** (filtri compresi, 6581 e 8580) le suona.

- **SID song**: molti file contengono più brani, che qui sono chiamati *song*. Si apre il brano di partenza indicato nel file; **<** e **>** (sul desktop), il campo **SID song** (Amiga) oppure **SID song...** (FamiOS) suonano un altro brano del file.
- **Length (s)**: per quanti secondi il programma viene fatto girare; all'apertura sono 180, al massimo 600 (10 minuti). I file SID non dicono quanto dura un brano e quasi tutti ricominciano da capo: scegli la durata che ti serve.
- Cambiando brano o durata, il file viene fatto girare di nuovo. Le modifiche fatte agli eventi si perdono.
- La riga accanto riporta il sistema (PAL o NTSC), il modello del SID (6581 o 8580) e l'autore.
- **Lista**: la colonna della porta mostra **c00**–**c23**, cioè il ciclo del chip in cui avviene la scrittura, dentro il suo campione a 44,1 kHz. IlaMED tiene la temporizzazione esatta al ciclo, perché alcuni suoni (per esempio il riavvio di una nota a gate spento e riacceso pochi cicli dopo) cambiano se le scritture cadono nello stesso istante. I GATE accesi sono in verde.
- **Nel progetto**: finché non modifichi gli eventi, il progetto salva il file SID originale con il brano e la durata scelti, pochi KB invece delle centinaia di KB della registrazione. Quando li modifichi, salva la registrazione.
- **Save...** scrive sempre un `.vgm`, con un comando proprio di IlaMED per il SID: lo rileggono solo IlaMED e i programmi che conoscono quel comando, non gli altri lettori VGM.
- **Conversione in modulo**: **To module...** (desktop e FamiOS) o **Module...** (Amiga) converte il brano come un VGM (sezione 11, e [SID → modulo](#sid--modulo) per quello che cambia).
- **Loop**: i file SID non dicono dove il brano ricomincia. Se la durata scelta contiene almeno una ripetizione intera, IlaMED trova il punto in cui le note ricominciano, tiene un solo giro e da lì il brano si ripete, sia nell'ascolto sia nel modulo convertito. Molti brani durano più di 3 minuti: per avere il loop scegli una durata più lunga del brano (fino a 600 s).
- **Non supportati per ora**:
  - i file **RSID**, che richiedono un Commodore 64 completo: IlaMED lo dice e non li apre;
  - il formato **MUS** (Sidplayer);
  - il **terzo SID** dei file a tre chip. Il secondo SID dei file a due chip si sente.
- **Memoria**: reSID costruisce per ogni modello di chip tabelle da circa **8,5 MB**, in un blocco unico, la prima volta che serve quel modello. Sull'Amiga servono quindi almeno 9 MB di Fast RAM liberi in un pezzo solo (con PiStorm non è un problema). Se mancano, il SID non si sente (*"the player could not start (memory?)"*).
- **Velocità**: emulare il SID con i filtri è un lavoro pesante. Sul PC va molte volte più veloce del tempo reale; sull'Amiga la velocità non è ancora stata misurata su una macchina vera.

---

## 11. Conversione VGM → modulo

**Module...** nel VGM Editor apre la finestra **VGM to module**, che trasforma il VGM in un brano modificabile. La conversione è **con perdita**: serve come punto di partenza.

### Come funziona

1. IlaMED analizza il VGM: segue accensioni, spegnimenti, frequenza e volume di ogni canale.
2. Trova la **griglia ritmica** e la divide in parti uguali, in modo che una riga duri circa 20 ms o meno: così restano gli inviluppi di volume e le figure veloci. Se il ritmo trovato sposterebbe più di una nota su dieci di oltre 5 ms (driver il cui tempo oscilla, come quelli che dipendono dalla CPU principale: Pocket Gal), sceglie invece una riga più corta, che tiene tutte le note entro 5 ms. Poi quantizza le note. Per avere un brano con meno righe, più comodo da modificare ma meno fedele, scrivi un valore più grande in **Row (0.1ms)**. Anche i pattern di un MOD esportato diminuiscono: nei brani di prova (YM2151), con righe di circa 37 ms invece di 18 i pattern sono meno della metà, ma inviluppi e vibrato vengono seguiti peggio.

Le note più basse del C-1 (tamburi e bassi di molti arcade) suonano alla loro altezza: gli strumenti chip scendono sotto il C-1, i sample no. Nello YM2203, YM2610 e YM2612 viene seguito anche il **modo speciale del canale 3** (operatori con frequenze proprie), approssimato con i moltiplicatori degli operatori.

Lo **YM3526** (OPL) viene convertito come lo YM3812. Dello **Y8950** (MSX-Audio) le voci FM sono quelle di uno YM3812 e la voce ADPCM diventa un sample (non si converte quando i dati li manda la CPU, senza memoria dei campioni). Lo **YMF262** (OPL3) viene convertito come due YM3812, uno per banco, con le 8 forme d'onda, le voci a 4 operatori e lo stereo; i nomi dei canali restano `YMF262 ch1`..`ch18`, la batteria `YMF262 bass drum` ecc. Due YMF262 si convertono tutti e due (voci `YMF262#1` e `#2`). Nel Chip Lab la voce OPL ha **4op** e **Conn2**: con 4op acceso compaiono i quattro operatori dell'OPL3 (i due nuovi partono come copia dei primi); **WS** va da 0 a 7 (4-7 sono dell'OPL3). Un suono FM con **Hold** oltre 4000 ms che resta fermo esce con un loop sulla parte tenuta, senza la coda di rilascio (come i chip PSG e wave). Dello **YM2413** (Sega Master System giapponese, MSX) le voci diventano quelle di uno YM3812 con gli strumenti fissi del chip (nomi `YM2413 ch1`..), la batteria compresa; il suono è molto vicino, ma le code di alcune note rilasciate possono durare fino a 1,4 volte di più o di meno. Se il file usa chip che IlaMED non gestisce (per esempio C140, K053260, YMF271), il messaggio finale li elenca: le loro parti **mancano** nel modulo.

Una nota tenuta a lungo, su cui il programma suona la melodia cambiando solo la frequenza, riparte quando il sample dello strumento finisce.

Lo **YM2608** (OPNA, NEC PC-8801 e PC-9801, alcuni arcade come Tecmo World Cup '90) è gestito per le sei voci FM, le tre SSG e la voce **ADPCM** (nella conversione la traccia `YM2608 ADPCM`). L'ADPCM suona i campioni che il VGM carica nella memoria del chip (blocco dati 0x81, o scritti attraverso i registri): nella conversione ogni suono diventa uno strumento sample preso dal chip stesso, con altezza, volume e panning seguiti nota per nota. Non si convertono le parti che il programma del computer manda al chip byte per byte durante la riproduzione, e una memoria riscritta durante il brano si converte com'è alla fine.

La **batteria interna** dello YM2608 (sei suoni: cassa, rullante, piatto, charleston, tom, rimshot) non si sente e non si converte: i suoi campioni stanno in una ROM di 8 KB dentro il chip, che nei file VGM non c'è. Il messaggio finale della conversione lo dice («YM2608 rhythm is not converted») quando il brano la usa.

**Pan**: se il brano sposta almeno una voce a sinistra o a destra, il modulo mette ogni voce dove la mette il chip.

- Vale per YM2612 (DAC compreso), YM2151, YM2608, YM2610 (FM e ADPCM), SegaPCM, QSound, K007232, HuC6280, Game Boy (NR51), OKIM6258 e lo stereo del Game Gear. I chip mono (AY, SSG, YM2203, SCC, OKI...) vanno al centro.
- Ogni traccia prende come pan quello che la sua voce usa più a lungo; i cambi, anche a metà nota, diventano comandi **2E**.
- Una voce su un lato solo ha il volume dimezzato: il mixer di IlaMED fa suonare una traccia tutta a sinistra o a destra al doppio su quel lato, il chip no.
- Se il brano non sposta niente (tutti i chip mono: NES, AY, SCC, WSG...), tutte le tracce stanno al centro, come le voci del chip. Prima restavano alternate a sinistra e a destra come sull'Amiga, e un brano mono diventava stereo.
- La conversione assistita in MOD non segue il pan e lascia le tracce alternate: ProTracker ha i lati fissi e un solo effetto per cella.

Se il VGM ha un **punto di loop**, il modulo ricomincia da lì: un blocco inizia su quella riga e alla fine del brano c'è il salto **0B**.
3. Ricava gli **strumenti**:
   - **chip di sintesi** (FM, PSG, SCC): ogni timbro diverso diventa uno strumento chip, con la patch estratta dai registri, renderizzato in sample. Un timbro suonato su più di un'ottava diventa **uno strumento per ottava**, ognuno renderizzato vicino al centro della sua ottava: un sample FM trasposto più di mezza ottava cambia timbro e durata dell'inviluppo (fino a 255 strumenti);
   - **inviluppo FM**: IlaMED segue il livello di ogni voce FM con l'inviluppo del suo strumento, misurato con un render di prova in cui suona solo il portante più forte. Una nota fermata prima che il suo attacco sia finito sfuma dal livello a cui era arrivata; una nota che arriva mentre la precedente sfuma ancora riparte, come nel chip, da quel livello (sample offset **19xx**). Il modello usa i tempi veri delle note, non le righe: così le note brevissime ripetute (Pocket Gal, Finale) restano al livello dell'originale. Un key-on riscritto su un canale già acceso non fa ripartire la nota;
   - **block dell'originale**: la stessa nota si scrive nel chip con più coppie block/F-number, e la key code che ne risulta cambia la velocità dell'inviluppo (key scale). Lo strumento ricorda il block che il brano usava e viene renderizzato con quello;
   - **SSG** di YM2203 e YM2610: tre canali in più, come quelli di un AY. Lo strumento è renderizzato al volume più alto che il brano usa su quel chip, così anche i brani che stanno nei volumi bassi hanno abbastanza gradini per le dissolvenze;
   - **batteria OPL** (modalità ritmica dell'YM3812): cassa, rullante, tom, piatto e charleston diventano cinque tracce. La cassa è uno strumento chip (i due operatori del canale 7) e, come nell'originale, dura finché il brano tiene il suo tasto e poi sfuma; gli altri quattro sono sample, uno per ogni impostazione;
   - **chip PCM**: i campioni vengono estratti dalle ROM e dai blocchi dati del VGM (DAC del Mega Drive, OKI, SegaPCM, QSound, K007232, ADPCM-A/B del Neo Geo, le wave dello YMF278B, il DMC e il rumore del NES, il DDA e il rumore dello HuC6280) e diventano strumenti sample. L'intonazione di ogni nota viene dalla velocità di riproduzione.
   - **OKIM6258 (X68000)**: ogni *frase* è un campione, decodificato dai byte che il chip ha ricevuto. Una frase va dal play allo stop; finisce anche a un nuovo play, a un nuovo inizio del flusso che porta i dati (un altro suono) o dopo 50 ms senza dati. Le frasi uguali sono un solo campione; anche una frase che è l'inizio di un'altra prende il campione più lungo. Tutto va su una traccia `OKIM6258`, con il pan del chip; un cambio del divisore o del clock mentre la frase suona diventa un cambio di altezza. Gli strumenti nati così (e quelli del DAC dello YM2612 portato da un flusso) non si possono rifare dal VGM con *Resample*: si ricampiona il sample che hanno.
4. Scrive i blocchi da 64 righe, con le note, i volumi e le note di stop. Il volume più frequente di ogni strumento diventa il suo **volume base**, e nella colonna volume compaiono solo i valori diversi. Per i chip PCM, i volumi alzati subito dopo l'attacco valgono come volume della nota. Per tutti i chip, se il volume cambia sulla stessa riga in cui parte la nota, un aumento diventa il volume della nota e un calo va sulla riga dopo.
5. **Condensa le tracce**: invece di lasciare una traccia per ogni canale del chip, divide ogni canale in frasi e le ridistribuisce, perché ogni blocco usi meno tracce possibile. Una frase comincia con una nota con il suo strumento e dura finché il suono è finito: lo stop, il volume a 0 (i chip PSG tacciono così), oppure la fine del sample se nessuno lo ferma; i valori di volume, gli stop, i cambi di altezza (0FFD) e le note senza strumento restano con la frase del loro canale. Ogni frase va sulla traccia **più bassa** che a quel punto è libera; se non ce n'è una libera, o se quella libera allargherebbe il blocco, IlaMED cerca prima una traccia su cui resta solo una **coda** sotto la soglia di udibilità (-54 dB: la coda di un sample che si spegne, la fine di una dissolvenza) e la taglia con la nota nuova; solo se non la trova usa una traccia in più. Una frase va solo su tracce che suonano come quella del suo canale: stesso volume, stesso **pan** (lato sinistro o destro), mute ed eco. Un suono che alla fine del brano prosegue dopo il salto al loop ritrova la sua traccia; se non si può, il brano resta con una traccia per canale. Alla fine ogni blocco prende come **tracce del blocco** (sezione 4) la sua ultima traccia usata: le tracce vuote dopo di essa non vengono salvate. Sui 208 brani di prova le tracce-blocco salvate scendono del 10,5% (da 95061 a 85119), e nei 178 brani cambiati il suono è identico, campione per campione, su entrambi i canali. Le code da tagliare sono rarissime: il numero di tracce del brano resta quello dei canali che suonano insieme nel punto più denso, ma molti blocchi diventano più stretti.

### La finestra

| Elemento | Funzione |
|---|---|
| Lista dei canali | Canali trovati con il numero di note. `[x]` = diventa una traccia. Un clic include o esclude un canale; il massimo è 64. All'apertura sono scelti tutti i canali che suonano almeno una nota. |
| **Row (0.1ms)** | Durata di una riga in decimi di millisecondo. Viene rilevata da sola; puoi correggerla se il ritmo risulta sbagliato. |
| **Detect** | Rileva di nuovo la griglia. |
| **A-B only** | Converte solo l'intervallo marcato nel VGM Editor. |
| **Sample Hz** | Frequenza di render degli strumenti chip (con **Balanced** e **Compact**, la più alta). |
| **Quality** | Quanto pesano gli strumenti chip (vedi sotto): **Faithful**, **Balanced**, **Compact**. Su desktop è un bottone che passa da una all'altra; sull'Amiga un ciclo; su FamiOS il campo **Quality** delle opzioni. |
| **Convert** | Sostituisce il brano corrente con la conversione. Il VGM resta allegato al progetto. |

**Qualità degli strumenti chip** (**Quality**):

| Livello | Frequenza dei sample | Strumenti per timbro |
|---|---|---|
| **Faithful** (predefinito) | tutti a **Sample Hz** | uno per ottava |
| **Balanced** | per ogni strumento la più bassa fra 8000, 11025, 16000 e 22050 Hz che contiene il **99% dell'energia** del suono (misurata sul suo primo secondo), mai più di Sample Hz | uno per ottava |
| **Compact** | come Balanced, ma al massimo 16000 Hz | uno ogni **due ottave** |

Le percussioni e i bassi scendono di solito a 8000 Hz, i suoni brillanti restano alti. Su tutti i 306 strumenti dei 42 brani di Pocket Gal, Balanced ne porta 143 a 8000 Hz e la memoria dei sample al 64%. 

**Suoni brillanti**: charleston, piatti e rumori hanno spesso la parte più forte sopra gli 11 kHz, che un sample a 22050 Hz non può contenere. Con **Faithful** e **Balanced**, se **Sample Hz** è fra 22050 e 44099, un suono che a quella frequenza perderebbe più di un decimo della sua energia viene renderizzato a **44100 Hz**; gli altri restano come nella tabella. Nella musica del livello 1 di Pocket Gal succede a 9 strumenti su 38 e il progetto cresce del 5-7%. Non succede con **Compact** né nella conversione assistita in MOD. Nell'export **ILBK** per brani fino a 4 tracce questi sample sono salvati a metà frequenza, perché Paula non arriva a 44100 Hz.

Quando un sample viene portato a una frequenza più bassa (render degli strumenti chip, bottone **Resample**, export MOD) un filtro toglie prima quello che non ci sta: senza, le frequenze alte tornerebbero ripiegate più in basso, come fischi stonati.

Uno strumento ricorda la sua frequenza (anche nel file `.ilmd`): un nuovo render, l'export MOD e il Chip Lab la usano. Nel Chip Lab, **Render > Instr** salva nello strumento il **Rate** scelto.

**Instrument fine tune** (bottone nella finestra VGM to module, accanto a Convert): prima di far entrare qualcosa nel brano, mostra uno per uno gli strumenti che la conversione ha deciso di creare.

1. Il bottone converte il VGM come **Convert**, con le stesse scelte (canali, A-B only, Sample Hz, qualità), e mostra la barra di avanzamento. Il VGM resta copiato nella conversione finché non si sceglie **Commit** o **Cancel**: così **Resample** lo trova sempre.
2. Si apre la finestra **Instrument fine tune**. In alto c'è lo strumento (numero, nome, frame, frequenza, loop), sotto la sua forma d'onda con il loop (due righe con i quadratini in alto).
3. Per ogni strumento:
   - **Play** / **Stop**: suona lo strumento alla sua frequenza. Con **Over again** acceso la nota va avanti senza fermarsi, come il loop play di Audacity: il loop, o tutto il sample se non ne ha uno. Una riga rossa segue il punto che suona;
   - le due righe del loop si **trascinano col mouse** mentre suona, e il suono segue subito il loop nuovo; lo stesso con i campi **Loop** (inizio e lunghezza in frame). Il **clic sinistro** sull'onda mette lì l'inizio del loop, il **clic destro** la fine. Da tastiera: **←** / **→** spostano l'inizio di un frame, **Maiuscole + ←** / **→** la fine; con **Ctrl** il punto salta al passaggio per lo zero verso l'alto precedente o successivo, così il giro non fa clic. **↑** / **↓** passano allo strumento prima o dopo, **Spazio** è Play / Stop. Un sample senza loop ne prende uno dal primo punto messo;
   - **zoom**: **Zoom +** / **Zoom -** ingrandiscono o rimpiccioliscono attorno al centro, la **rotella** del mouse attorno al puntatore, **Zoom all** (desktop: **All**) mostra tutto; la barra sotto l'onda sposta la parte vista (clic o trascinamento);
   - **Find loop** cerca da solo un loop per un suono tenuto: la fine sull'ultimo passaggio per lo zero verso l'alto vicino alla fine del sample, l'inizio sul passaggio che fa combaciare meglio l'onda di prima, almeno un quarto del sample più indietro, così il giro non fa clic. **No loop** lo toglie;
   - **Rate Hz** e **Resample**: rifà lo strumento dal VGM alla frequenza scritta (uno strumento chip viene ricalcolato dalla sua patch); il loop segue la frequenza nuova;
   - **Delete**: lo strumento non verrà importato (con il modulo intero, le sue note restano mute);
   - **< Previous** / **Next >**: lo strumento prima o dopo; la mano passa da uno all'altro senza perdere le modifiche.
4. **Import instruments only**: con la casella accesa, **Commit** mette solo gli strumenti negli strumenti **vuoti** del brano aperto, nell'ordine, senza toccare blocchi, sequenza e strumenti che ci sono già, e senza chiedere di sostituire il brano. Ogni sample resta collegato al suo VGM, quindi Resample funziona anche dopo. Se gli strumenti vuoti non bastano, quelli in più non entrano e IlaMED lo dice. Con la casella spenta, **Commit** sostituisce il brano con il modulo intero (chiede conferma se il brano non è salvato).
5. **Cancel**, o la chiusura della finestra, butta via la conversione: il brano non cambia. All'uscita dalla finestra la copia del VGM resta nel progetto solo con **Keep VGM** (o con un SID, o con un VGM modificato); altrimenti diventa un collegamento al file.

**Loop play nella finestra Sample**: anche la finestra del sample ha **Loop play** (desktop e Amiga: interruttore accanto a Play; FamiOS: bottone), **Find loop**, i campi del loop e le righe del loop da trascinare col mouse. Con Loop play acceso, **Play** suona il sample senza fermarsi e ogni cambio del loop si sente subito. Lì il trascinamento col tasto sinistro resta la selezione: l'inizio del loop si mette con **Ctrl + clic sinistro**, la fine con il **clic destro**; i tasti **←** / **→** (con **Maiuscole** per la fine, con **Ctrl** per il passaggio per lo zero) e lo zoom (**Zoom +**, **Zoom -**, la rotella, la barra sotto l'onda) funzionano come nella finestra fine tune.

**Tasti delle note**: un tasto che suona una nota (tastiera del computer o MIDI) la fa suonare **tutta**, o senza fermarsi nel suo loop, anche dopo che il tasto è stato lasciato. La fermano **Stop** (bottone o tasto) e il **clic destro** del mouse: sul desktop ovunque fuori dall'onda e dai menu; su FamiOS in ogni finestra mentre la nota suona (a silenzio il tasto destro apre di nuovo i menu); sull'Amiga, dove il tasto destro apre i menu, al suo posto c'è **Esc**, che ferma le note dei tasti e l'ascolto ma non il brano. Con **Settings > Keys play like a synth** acceso torna il comportamento di prima: la nota si ferma quando si lascia il tasto. La scelta si salva con **Save settings**.

**OKI 10 s**: un OKIM6295 suona frasi di campioni, e ogni frase diventa un sample. Di norma una frase può durare fino a **30 secondi**, perché alcuni giochi (B.Rap Boys) suonano la musica come frasi di 15-17 secondi; il modulo però pesa molto (B.Rap Boys: 1,5 MB). Con l'opzione accesa le frasi si fermano a **10 secondi**: modulo più piccolo, ma le frasi lunghe si interrompono. Desktop e Amiga: casella **OKI 10 s** nella finestra VGM to module; FamiOS: campo **OKI phrases** (*30 s* o *10 s*) nelle opzioni. Il modulo compatto, la qualità *Compact* e la conversione assistita in MOD usano sempre 10 secondi.

**VGM collegato**: dopo la conversione (anche quella assistita e quella di più file) ogni sample preso da un VGM ricorda da quale file è venuto e dove sta il sample nel file; il progetto conserva il **percorso** del VGM con la sua dimensione e il suo CRC. Così il bottone **Resample** della finestra Instruments (sezione 8) rifà il sample dal VGM originale, alla frequenza che si vuole. Con l'opzione **Keep VGM** (desktop: bottone nella finestra VGM to module; Amiga: casella **Keep VGM**; FamiOS: campo **Keep VGM**, *Linked* o *Copied*, nelle opzioni; nell'import di più file viene chiesto) il progetto tiene invece una **copia** del VGM: il file `.ilmd` è più grande, ma Resample lo trova sempre. Un VGM modificato nel VGM Editor non è più il file originale, quindi la sua copia viene sempre tenuta.

Dove Resample cerca il VGM: la copia nel progetto; poi il percorso salvato; poi un file con lo **stesso nome nella cartella del progetto**. Se non lo trova chiede di indicarlo (un file con dimensione o CRC diversi viene rifiutato), altrimenti ricampiona il sample che lo strumento ha già.

> **Attenzione**: il percorso vale solo sul computer dove è stata fatta la conversione: un percorso Linux non esiste su Windows né su `Dati:` dell'Amiga. **Quando copi un progetto su un altro PC o sull'Amiga, copia i VGM nella stessa cartella del progetto**, oppure converti con **Keep VGM**.

Gli strumenti chip non hanno bisogno del VGM: la patch è nello strumento.

**Slide, vibrato e legato**: quando l'altezza di una nota tenuta cambia, le righe successive ripetono la nota con **0FFD** (cambia l'altezza senza ripartire) e **15xx** (finetune): un'intonazione assoluta, a passi di 1/8 di semitono, aggiornata a ogni riga. Le cadute molto rapide (decine di semitoni al secondo) risultano a gradini.

**Inviluppo hardware di AY e SSG**: il volume segue la forma programmata nel chip, con un valore di volume per riga; la scrittura della forma fa ripartire la nota.

**Coda delle note FM**: dopo il rilascio del tasto il chip sfuma il suono. La conversione scrive per questo una serie di valori di volume che seguono la sfumatura, e poi lo stop (al massimo 0,6 secondi).

**Barra di avanzamento**: la conversione richiede un po' di tempo, soprattutto per il render degli strumenti; la percentuale compare sopra la riga delle informazioni (sull'Amiga) o in un riquadro al centro (desktop). Gli strumenti FM durano quanto la nota più lunga (al massimo 4 secondi).

**Volumi**: ogni traccia riceve un volume (finestra Mixer) che riproduce il rapporto tra i chip dell'originale, e il guadagno del brano viene alzato di conseguenza.

**Tempo risultante**: BPM e TPL vengono scelti in modo che la durata di riga sia il più possibile esatta.

### SID → modulo

Un file SID (sezione 10, [File SID](#file-sid-commodore-64)) si converte come un VGM, con queste differenze:

- **Strumenti**: una nota va dall'accensione allo spegnimento del gate della voce. Lo strumento è il suo **programma**: i primi frame (fino a 24) con forma d'onda, test bit, ring e sync, arpeggio, la **larghezza d'impulso** (fissa o che si muove, avanti e indietro o in giro) e il **filtro** (modo, risonanza, cutoff e il suo movimento), con l'inviluppo ADSR della voce. reSID lo suona e ne fa il sample. Un programma che alla fine si ripete continua a ripetersi nel sample; uno che si ferma tiene l'ultimo frame. Le note che salgono o scendono lentamente (slide, vibrato) restano cambi d'altezza nel pattern (**0FFD** + **15xx**), non entrano nello strumento.
- **Righe e tick**: la musica SID cambia a ogni chiamata del suo programma (50 volte al secondo in PAL, 60 in NTSC). Una riga è un numero intero di chiamate (fino a 8): il più grande con cui nove note su dieci cominciano su una riga e quasi mai due note della stessa voce cadono nella stessa riga. Un tick è una chiamata. Nella finestra **To module** il campo **Row** propone questa riga; se scrivi un multiplo di una chiamata (per esempio 39,9 ms = 2 chiamate in PAL) la conversione tiene la griglia per chiamate, altrimenti usa la riga scritta come per un VGM.
- **Hard restart**: molti player spengono la voce poco prima della nota successiva, e l'inviluppo del chip riparte solo dopo un'attesa (circa 33 ms, il *ritardo ADSR*). IlaMED fa girare gli inviluppi del SID insieme alla musica e misura quell'attesa: la nota parte dove si sente davvero, con un ritardo in tick (**1Fx0**) se cade dentro una riga, e il sample comincia nel punto del programma in cui l'inviluppo si apre.
- **Fine delle note**: una nota che il player ammutolisce (test bit o nessuna forma d'onda) o il cui rilascio dura meno di una riga si ferma sul tick giusto (**18xx**); le altre hanno lo stop e il rilascio del chip come le voci FM. Una nota che riparte mentre la precedente sfuma riparte dal livello vero dell'inviluppo (**19xx**).
- **Qualità**: **Faithful**, **Balanced** e **Compact** quantizzano in modo più o meno fine la larghezza d'impulso (in proporzione alla distanza dal bordo: vicino al 50% conta poco, vicino a 0 molto) e il filtro. Gli strumenti SID coprono due ottave ciascuno.
- **Quanti strumenti**: su 112 brani HVSC di prova (3 minuti ciascuno) la mediana è 74 strumenti, uno su dieci ne ha più di 240. Oltre 255, una nota prende lo strumento più simile che c'è.
- **Righe**: una riga dura quanto il numero di chiamate che tiene le note di una voce su righe diverse; nei brani di prova di solito è una chiamata sola (circa 9.000 righe per 3 minuti) e le note perse sono lo 0,05%.
- **ProTracker**: un MOD ha 31 sample, una colonna di effetti e al massimo 100 pattern. Un SID convertito con una riga per chiamata di solito non ci sta: per un MOD usa la **conversione assistita**. Tiene 31 strumenti (vedi sotto) e, se i pattern sono troppi, allunga le righe di chiamate intere (BPM 125 in PAL, 150 in NTSC, con speed 2, 3...), così le note restano sul tempo del C64. Commando: 71 pattern a speed 2, 249 KB. Il formato IlaMED (e MED) non ha questi limiti.
- **Sull'Amiga**: la conversione usa reSID come l'ascolto (servono gli stessi 9 MB di Fast RAM); il risultato è identico a quello del PC.
- **Chip Lab**: il SID compare nella lista dei chip e i suoi strumenti si suonano, ma i parametri di un programma SID non hanno ancora un editor.

### Più file VGM in una volta

**Project → Import VGM files as songs...** (Amiga e desktop; su FamiOS **File → Import VGM files as songs...**, fino a 64 file per volta) sceglie più file VGM/VGZ (sull'Amiga: **Shift**-clic nel requester), chiede la **qualità** degli strumenti chip (**Faithful**, **Balanced**, **Compact**, come sopra; su FamiOS vale quella scelta nelle opzioni della finestra VGM) e li converte tutti, ognuno come un **brano del progetto** (sezione 21), con le impostazioni di partenza della finestra VGM to module. I brani vengono aggiunti al progetto aperto; se il progetto è nuovo e vuoto, il suo brano vuoto viene tolto. I file sono convertiti in ordine alfabetico, il nome del brano è il titolo del VGM (o il nome del file). Alla fine un riepilogo dice quanti file sono stati convertiti, quali no e perché, e quanti strumenti sono condivisi.

**Strumenti condivisi**: due conversioni della stessa voce non sono mai identiche (cambiano la durata del sample, il volume base e la trasposizione scelti per ogni file), quindi IlaMED confronta il **suono**: la patch del chip e la nota a cui è renderizzata, oppure i dati del sample. Se coincidono, il nuovo brano usa lo strumento che il progetto ha già: le note vengono spostate della differenza di trasposizione, e dove una nota usava il volume base viene scritto il volume di prima. Se il nuovo brano tiene le note più a lungo, il sample dello strumento viene renderizzato più lungo. Non si condivide una voce renderizzata a un'altra nota (una voce FM a un'altra ottava suona diversa) né una voce le cui note uscirebbero dall'estensione del tracker. Nei brani di prova: Out Run, 6 brani, 31 strumenti invece di 81; 1942, 15 brani, 30 invece di 38. I brani con soli sample suonano identici alla conversione singola; con voci FM condivise la differenza è di pochi punti percentuali, dovuta alla durata diversa del sample.

Limiti: 64 brani e 255 strumenti per progetto. Un file che non ci sta, o che non si converte, viene saltato e indicato nel riepilogo.

**Da riga di comando**: `ilarender vgmbatch progetto.ilmd a.vgz b.vgz ...`; con `ILA_V2S_KEEP=1` (anche per `vgm2ilmd`) le tracce non vengono condensate, una per canale come prima; `ILA_V2S_QUALITY=0`, `1` o `2` sceglie la qualità (Faithful, Balanced, Compact); `ILA_V2S_KEEPVGM=1` tiene una copia dei VGM nel progetto; `ILA_V2S_SMALL=75` (per `vgm2ilmd`) fa un modulo piccolo per i giochi, che come ILBK sta in circa 75 KB (un altro numero = un altro limite, `0` = nessuno): le voci FM tengono l'attacco e un breve loop, vibrati, tremoli e dissolvenze li fanno i comandi 04/14, 07 e 0D, e se il brano è troppo grande si accorciano prima gli strumenti che pesano di più e si sentono di meno (i sample PCM non vengono ridotti); `ILA_V2S_MAXINSTR=31` (per `vgm2ilmd`) unisce i suoni meno usati fino a 31 strumenti, come la conversione assistita. `ilarender resample in.ilmd strumento(hex) Hz out.ilmd` è il bottone Resample (il VGM viene cercato come sopra).

### Assisted conversion (conversione assistita)

Accanto a **Convert** c'è **Assisted conversion**. IlaMED fa prima una conversione di prova (con i canali, la riga e l'intervallo scelti) e apre una finestra che dice che cosa userebbe: **BPM**, **speed** (TPL), numero di **pattern**, numero di **canali** (le voci del brano) e **dimensione** del MOD. I campi sono già compilati con quei valori: si accettano o si correggono.

| Campo | Effetto |
|---|---|
| **BPM** (32-255), **Speed** (1-31) | Il brano viene riconvertito con righe che durano 2,5 × speed / BPM secondi: la durata del brano non cambia, cambiano il numero di righe e di pattern. |
| **Max patterns** (1-100) | Il massimo di pattern da 64 righe. Cambiandolo, BPM (e se serve speed) si adeguano da soli nei loro campi quando il brano non ci starebbe (BPM più basso, speed più alta). Alzando il limite non cambiano. |
| **Max KB** (0 = nessun limite) | La dimensione massima del file MOD. Per starci l'export abbassa di ottave la frequenza dei sample più grandi e poi, se serve, accorcia i sample senza loop. |
| **Channels** (1-32) | Quanti canali ha il MOD. Parte da **4**, un MOD di ProTracker (M.K.), anche quando il brano ha più voci; più di 4 fa un MOD multicanale (6CHN, 8CHN...), che ProTracker non suona. Con meno canali delle voci del brano, le voci vengono messe insieme come fa il limite di tracce di **Convert**: due voci dividono un canale, la nota che arriva dopo taglia quella prima, gli accordi diventano un suono solo e le note che non ci stanno si perdono. La finestra lo avverte in rosso prima di convertire (su FamiOS chiede conferma). |

**31 strumenti**: la conversione assistita fa al massimo 31 strumenti, quanti sample ha un MOD. Se il brano ne chiede di più, i suoni usati meno volte prendono il posto del suono più simile dello stesso chip che resta (per il SID: stesso ADSR, forma d'onda, filtro, larghezza d'impulso vicina): le note restano tutte, cambia il loro timbro. I sample PCM contano nei 31 ma non vengono uniti. Nei brani SID di prova il MOD è venuto simile al modulo IlaMED completo (mopi 0,65 contro 0,63, Teen Spirit 0,57 contro 0,58, Commando 0,63; 1 = identico all'originale).

La riga **With these values** mostra quanti pattern verrebbero e quanto dura ciascuno. **Convert + save MOD** converte, carica il brano nell'editor e chiede dove salvare il MOD. Se i limiti non si possono rispettare non viene fatto nulla e il messaggio dice perché. Righe più lunghe significano meno precisione: il messaggio finale dice quante note non hanno trovato posto. Il MOD salvato è quello che rispetta il limite di dimensione; il brano nell'editor ha i sample interi, quindi un successivo **Export MOD** non applica il limite.

### Compact module (modulo compatto per i giochi)

Il bottone **Compact...** (nella finestra VGM to module) trasforma il VGM in un modulo da **4 canali** piccolo e leggero, pensato per i giochi: le voci del chip che stanno sulla stessa **colonna** diventano **accordi già mescolati dentro i sample**, quindi Paula suona tutto da sola, senza mixare mentre il gioco gira (su un A500 il player usa in media il 4-5% della CPU).

Il modulo contiene solo note che la musica suona davvero: un accordo che torna, anche trasposto (fino a un'ottava), usa lo stesso sample; un accordo diverso ne ha uno suo. Ogni sample è l'attacco e un breve loop; vibrato e tremolo dell'OPL2 vengono tolti, e le variazioni di volume le fa la colonna del volume.

| Elemento | Funzione |
|---|---|
| Lista dei canali | Ogni canale del chip con la sua colonna `[1]`-`[4]` (`[ ]` = escluso), il numero di note, i dB e la scritta `whole`. Un clic sceglie il canale. |
| **Paula 1-4**, **Out** | La colonna del canale scelto, o fuori dal modulo. **Paula 4 è il canale che un gioco presta agli effetti sonori**: mettici la parte che si può interrompere e che torna presto (spesso il basso). |
| **dB** | Alza o abbassa il canale (da -24 a +12). I bassi FM su Paula risultano spesso forti: -4 / -7 dB sono valori tipici. |
| **Whole** | Tiene il suono come lo fa il chip, senza loop. Serve per i timbri che continuano a cambiare mentre la nota è tenuta (il loop li congelerebbe). Occupa molto di più: sul livello 4 di Pocket Gal il file raddoppia. |
| **Max size KB** | Il limite del file ILBK (0 = nessuno). Per starci i campioni diventano per gradi più scuri e più corti; **le note non vengono mai tolte**. Se non basta, il messaggio dice *over the limit* e il modulo è il più piccolo possibile. |
| **Keep order** | Lascia le colonne sui canali Paula come le hai scritte. Altrimenti le prime tre vengono disposte in modo che sinistra (1 e 4) e destra (2 e 3) abbiano un volume simile. |
| **Propose** | Propone le colonne: quelle con meno accordi diversi, e su Paula 4 quella le cui note tornano più spesso. |
| **Make compact module** | Crea il modulo e lo carica nell'editor al posto del brano corrente. |

Su FamiOS: **Channel...** (o Invio) apre colonna, livello e suono del canale scelto; **Size...** il limite e l'ordine.

**Come scegliere le colonne**: la proposta è un punto di partenza, non l'ultima parola; decide l'orecchio.
- Voci che si muovono **insieme** (gli accordi di un accompagnamento, una melodia raddoppiata) vanno sulla stessa colonna: fanno pochi accordi diversi.
- Voci **indipendenti** (melodia e basso) vanno su colonne diverse: insieme farebbero un sample per ogni combinazione.
- Due canali all'unisono su colonne diverse possono attenuarsi a vicenda: prova a metterli insieme.
- Le percussioni stanno bene tutte insieme su una colonna: poche combinazioni, corte e ripetute.
- Ascolta il risultato fino in fondo e almeno fino al secondo giro, con attenzione alle pause, dove un suono resta scoperto. La guida completa, con le cause dei difetti più comuni, è in `docs/CONVERSIONI.md`.
- Un canale che raddoppia un altro si può escludere (**Out**): il file cala e spesso non si sente.

**Limiti**: 255 suoni. Un brano troppo fitto (arrangiamenti con 8 voci indipendenti) dà il messaggio *Too many different chords*: escludi un canale o cambia le colonne. La riga del brano viene scelta da sola (terzine comprese); se ne scrivi una tua nel campo **Row** di VGM to module viene usata quella. Il punto di ripetizione del VGM viene mantenuto. Gli strumenti del modulo sono accordi, quindi **Resample** non può rifarli dal VGM: per cambiarli rifai il modulo. Sull'Amiga la conversione richiede molta Fast RAM (circa 5 MB al minuto per ogni canale scelto).

Per metterlo in un gioco: **Export ILBK** (sezione 22).

**Chip a campioni** (K007232, QSound, OKI, SegaPCM): conviene mettere `*` (*whole*) sulle loro voci. Senza, un suono da solo si ferma a mezzo secondo anche se il chip continua. Costa qualche decina di KB.

**YM2151, note corte**: quando una voce lasciata andare tiene il tono basso ma perde le armoniche, il modulo compatto la prende dal chip così com'è, con un sample per ogni durata (altrimenti fra una nota e l'altra restava un suono tipo organo).

**Vibrato e legati**: il vibrato che il driver suona riscrivendo la frequenza viene riconosciuto, tolto dai campioni e rifatto con i comandi **04**, **06** (con lo slide di volume) o **14** (se è piccolo); le note legate sotto il vibrato suonano alla loro altezza. Se due note della stessa colonna si accavallano per meno di 20 ms, la prima finisce lì invece di formare un accordo.

**Righe corte e tempo**: con righe di 40 ms o meno il modulo usa più tick per riga, fino a un tempo di 400 BPM. I player dei giochi e l'editor lo suonano; l'export in **MOD si ferma a 255 BPM**, quindi un modulo così non va esportato in MOD.

**Voce sola su un lato**: su Paula ogni traccia sta da un lato. Con `ILA_V2C_BOTH=1` (solo da riga di comando) una nota che suona mentre l'altro lato tace viene raddoppiata su una traccia libera di quel lato, a metà volume per parte; solo note intere e solo dove la traccia non ha altro da fare. Di serie è spento.

**Da riga di comando**: `ilarender compact brano.vgm uscita.ilmd "3;8,7,6;5;2-7" 130`. Le colonne sono divise da `;`, i canali da `,` e contati da 1; `-7` dopo un canale sono i dB, `*` vuol dire *whole*; `YM2203:1` indica il canale di un altro chip (senza nome vale il chip con più note); con due chip uguali `K007232#2:1` indica il primo canale del secondo. L'ultimo numero è il limite in KB. Con `auto` al posto delle colonne usa la proposta. `ILA_V2C_ORDER=1` equivale a Keep order, `ILA_V2C_ROW=1974` fissa la riga in campioni a 44100 Hz.

**Da 5 a 8 colonne (solo da riga di comando)**: il brano ha altrettante tracce e il player dei giochi le mixa mentre suona. È per
i giochi su macchine più veloci di un A500, per esempio un A1200. La colonna 5 suona sullo stesso canale Paula della 1, la 6 della
2, la 7 della 3, la 8 della 4. Con **7 colonne al massimo** la quarta resta sola sul suo canale, e il gioco può prestarlo agli
effetti. Esempio: `ilarender compact brano.vgm uscita.ilmd "3;7,8;4;2-7;6;1;5" 0`. Qui le colonne restano nell'ordine dato. Attenzione: le tracce
mixate hanno un fruscio di fondo che le 4 colonne normali non hanno; per Pocket Gal sono state provate e scartate.

**Da un file SPC (SNES), solo da riga di comando**: `ilarender compact brano.spc uscita.ilmd "1,3;6;2,7,8;4,5" 50`. I canali
sono le **otto voci** del chip, da 1 a 8. Ogni voce è registrata da sola dal chip emulato (con la sua eco; `ILA_SPC_DRY=1` la toglie) e gli accordi sono quello
che il chip suona; vibrato e scivolate diventano comandi. Il punto in cui il brano si ripete viene cercato nelle note (fino a 4
minuti) e il modulo ci ritorna da solo. Con `ILA_V2C_ORDER=1` le colonne restano sui canali Paula nell'ordine dato: serve
quando un lato tace da solo. Conviene scrivere le colonne a mano, per parte musicale; `auto` è un punto di partenza. I brani
con molte voci e molti accordi diversi non stanno in 50 KB: il limite toglie qualità, mai note.
Con limite 0 i suoni sono a 24 kHz (alcune centinaia di KB) e un lato molto più debole dell'altro riceve una copia della
voce dell'altro lato.

**Più campioni per suono e dimensione (solo da riga di comando).** Di norma un suono (le stesse note o lo stesso accordo di
una colonna) ha **un solo campione**, preso dalla nota che dura di più e trasposto sulle altre fino a 14 semitoni (12 per gli
accordi). Queste variabili d'ambiente cambiano la ricetta; senza, il risultato non cambia:

| Variabile | Effetto |
|---|---|
| `ILA_V2C_ZONE=n` | un campione ogni `n` semitoni (1 = ogni altezza il suo); 0 = come sempre |
| `ILA_V2C_ZONE_COLS=2,3` | le zone solo per queste colonne (contate da 1); senza, tutte |
| `ILA_V2C_LEN=1` | campioni diversi per note corte (< 0,15 s), medie (< 0,4 s) e lunghe |
| `ILA_V2C_RATE=hz` | tutti i suoni a questa frequenza. È la leva che pesa di più; sotto i 12 kHz crescono le immagini sopra 7 kHz |
| `ILA_V2C_ATTACK=ms` | l'attacco tenuto prima del loop (150 senza limite); troppo corto il loop può non riuscire e la nota si ferma |
| `ILA_V2C_KEEP=ms` | solo SPC: quanto si tiene al massimo di un suono senza loop (3500) |

Ci sono al massimo 255 suoni: con zone strette e tante note diverse si superano e il programma lo dice.

### Remix compatto (solo da riga di comando, prototipo)

Il **modulo compatto** suona i campioni del chip; il **remix** rifà la musica con materiale minuscolo, **una nota alla volta per
traccia**: per ogni timbro un solo ciclo d'onda con un breve attacco, per batteria, rumori e campioni senza una nota precisa un
estratto corto. Obiettivo: un brano intero entro circa 50 KB di ILBK.

```
ilarender remix brano.vgm uscita.ilmd [KB] [colonne] [canale effetti]
ilarender bake uscita.ilmd uscita.ilb
```

- **KB**: il limite del file ILBK (50 se manca, 0 = nessuno).
- **Uscita**: 4 tracce sui 4 canali Paula senza mixaggio: basso, melodia, una voce di armonia e, sulla quarta, quello che gli
  **effetti del gioco possono rubare** (percussioni). Gli altri canali del chip restano fuori.
- **Colonne**: `-` le propone e le stampa; `+` le propone e fa prendere **l'armonia dal chip**, con più voci insieme, come il
  modulo compatto (costa molti byte: entrano solo le voci che ci stanno). A mano: `"basso;melodia;armonia+;rubabile"`, canali
  scritti come per il modulo compatto; il `+` dopo una colonna prende la sua somma dal chip, senza suona la nota più nuova.
- **Colonne proposte**: le voci di campioni (PCM) che non sono basso né melodia vanno sulla quarta colonna; due campioni che partono
  insieme diventano un estratto solo. Con `+`, se non entrano almeno due voci il mix non si fa: l'armonia resta una voce a onda e le
  altre suonano solo dove una traccia tace.
- **Canale effetti** (1-4, di serie 4): il canale Paula della quarta colonna.
- **Onde mobili** (`~`): dove il timbro del chip cambia mentre la nota suona (il modulatore FM che si spegne, per esempio), l'onda
  non è un ciclo solo ma una fila di cicli presi dal chip uno dopo l'altro, e il loop dello strumento **avanza** su di essi senza
  far ripartire la nota. `"~"` da solo (o `+~`) lo permette a tutti i canali; `"basso~;melodia;armonia"` solo dove segnato. Dove
  il timbro non cambia non succede nulla. Il segno vale per il suono: se lo suonano due canali, si muove in tutti e due. Ogni onda mobile costa circa 1-1,5 KB: se il limite è stretto, a pagare sono gli estratti
  (batteria più corta e a frequenza più bassa). Il programma elenca le onde mobili, con finestre, durata e prima nota.
  Nell'editor il loop mobile si sente suonando il brano; non c'è ancora un comando per modificarlo a mano.
- **Cosa stampa**: per ogni canale del chip quante note suonano e quante sono perse; per ogni estratto quanti secondi tiene.
- **Limiti**: niente vibrato e tremolo dell'LFO del chip; accordi sintetici e arpeggio non ci sono (provati, all'ascolto da
  scartare). Il player dei giochi deve essere quello di IlaMED 0.62 o successivo. `ILA_RMX_ROW` fissa la riga.

### Non vengono convertiti

- il timbro «a ronzio» degli inviluppi hardware AY/SSG ripetuti molto velocemente: resta solo il loro volume medio;
- l'eco del DSP QSound (nel VGM Editor si sente, nel modulo no);
- l'LFO dello HuC6280 usato come modulazione di frequenza veloce (un timbro): nel modulo resta un vibrato a gradini di 10 ms;
  e il comando 0x32 di alcuni VGM CD-ROM² (Alnam no Kiba, Star Parodier...), non documentato, viene ignorato;
- oltre 255 strumenti, i meno usati vengono scartati (per il SID prendono lo strumento più simile).
- il volume dell'SSG usato come DAC dai PC-98 (flussi verso il registro del volume): si sente nel VGM Editor, nel modulo no;
- l'MSM6258 con l'ADPCM a 3 bit (nemmeno libvgm lo suona).

---

## 12. Export ProTracker (MOD)

**Export MOD** (pannello, oppure **Project ▸ Export ▸ ProTracker MOD...**, Amiga-E):

- **Formato**: **M.K.** a 4 canali, **Multichannel** oppure **One row per tick**.
  - **M.K.**: se il brano ha più di 4 tracce, scegli se esportare le tracce 1-4 o le quattro che partono da quella del cursore.
  - **Multichannel**: tiene tutte le tracce fino a 32 (il massimo dei MOD), con la sigla adatta: `6CHN`, `8CHN`, `10CH` … `32CH`. Un numero dispari di tracce viene arrotondato al pari. Le tracce oltre la 32ª vengono scartate e il report lo dice. Questi file si aprono in OctaMED, FastTracker e OpenMPT, ma non nel ProTracker originale.
  - **One row per tick** (una riga per tick, solo con brani fino a 4 tracce): un M.K. che tiene tutti i suoni e i volumi, vedi sotto.
- **Strumenti chip**: vengono renderizzati in sample a 8 bit.
- **Pan**: i comandi di pan diventano **8xx** (nelle celle libere; se la cella serve al volume, il pan viene scritto nella prima libera dopo). IlaMED rilegge 8xx come pan nei MOD con più di 4 canali.
- **Eco**: un MOD non ha l'eco, quindi le ripetizioni vengono scritte come note in canali aggiunti, in ritardo del numero intero di righe più vicino al tempo dell'eco (almeno una; il ritardo è calcolato sul tempo iniziale del brano) e a volume ridotto. Vale per le tracce con **E** attivo. In **Multichannel** si aggiunge un canale per traccia, o due (due ripetizioni) se ci stanno nei 32 canali e la seconda si sente; in **M.K.** si usano solo i canali lasciati muti. Il filtro dell'eco SNES non viene riprodotto. Il report dice quanti canali sono stati aggiunti e cosa non ci stava.
- **Sample a 16 bit**: convertiti a 8 bit con dither.
- **Note fuori dall'estensione di ProTracker** (C-1…B-3): gli strumenti vengono ricampionati, di ottave intere o, quando non basta, di semitoni, in modo che le note rientrino.
- **Cambi di altezza senza ripartenza** (0FFD con 15xx, usati dalle conversioni da VGM per slide e vibrato): a velocità 1 il portamento di ProTracker non si muove, quindi l'export usa gli slide fini **E1x / E2x** sulle righe libere. Per i salti molto grandi la nota viene riscritta e, quando possibile, riprende con **9xx** dal punto del sample a cui era arrivata, senza un nuovo attacco; il report li conta.
- **Salti di posizione** (0B): diventano **Bxx** verso il pattern corrispondente, anche quando blocchi lunghi sono stati spezzati.
- **Strumenti estesi oltre tre ottave**: vengono divisi in più sample, uno per registro.
- **Tempo con decimali**: un MOD accetta solo BPM interi, quindi l'export alterna i due valori vicini (Fxx su celle libere) perché il brano non vada alla deriva.
- **Livello**: un MOD non ha il guadagno del mix. Quello del brano viene portato nei dati dei sample e nei volumi.
- **Blocchi**: quelli più lunghi di 64 righe vengono spezzati, quelli più corti chiusi con un pattern break. Il tempo diventa Fxx.
- **Effetti**: i comandi vengono tradotti negli equivalenti ProTracker; quelli intraducibili sono elencati nel **report**.
- **Più di 31 strumenti → strumenti composti**: IlaMED arriva a 255 strumenti, ProTracker a 31 sample. Quando servono, l'export crea da solo degli **strumenti composti**:
  - gli strumenti con loop tengono un sample proprio;
  - gli altri vengono messi uno dopo l'altro dentro un unico sample ProTracker, ognuno allineato a 256 byte e raggiungibile con l'effetto **9xx** (sample offset);
  - ogni nota di uno strumento composto riceve il numero del sample e il suo `9xx`;
  - alla fine del suono viene inserito uno **stop**: `ECx` (note cut al tick giusto) oppure `C00`. Così la riproduzione non "sconfina" nel suono successivo. Lo stop può proseguire nel blocco seguente della sequenza;
  - il volume di ciascuno strumento è già applicato ai suoi dati; nell'intestazione del sample composto il volume è 64;
  - se i dati superano la memoria disponibile (31 sample, con ogni inizio entro 64 KB), i sample più grandi vengono dimezzati di frequenza, un'ottava alla volta, finché l'estensione delle note lo permette.

  **Limite**: ProTracker ha una sola colonna effetto. Se una nota composta ha bisogno insieme del `9xx` e di un volume diverso da quello base, il volume viene perso. Il report indica quante volte succede.

### One row per tick (un MOD che non perde suoni)

È il formato per i **moduli compatti** (sezione 11), che hanno spesso più di 31 suoni e un volume su quasi ogni nota: l'export M.K. normale ne dovrebbe scartare una parte. Qui IlaMED suona il brano come lo suonerebbe il player per i giochi e scrive ogni tick su una riga, a velocità 1.

- **Cosa tiene**: tutti i suoni, gli attacchi al loro posto, i volumi e le loro sfumature, il punto di ripetizione del brano. Quando i suoni sono più di 31 dividono i sample, raggiunti con **9xx**; in quel caso il volume di qualche nota può arrivare un tick dopo (circa due centesimi di secondo), e il report dice quante.
- **Cosa costa**: le righe scorrono veloci e il brano non è comodo da modificare, quindi lavora sempre sul file `.ilmd`. Il file è più grande di quello per i giochi.
- **Limiti**: al massimo 4 tracce; 100 pattern, cioè circa 2 minuti a 130 BPM; nessun cambio di altezza durante la nota (slide, vibrato, arpeggio). Se il brano non ci sta o non è adatto, IlaMED lo dice e non scrive nessun file. I BPM con decimali vengono arrotondati, senza alternanza. Con più brani nel progetto viene esportato solo quello aperto. L'eco non c'è.
- **Avviso**: se con M.K. o Multichannel resterebbero fuori dei suoni, o almeno 50 volumi, e questo formato li può tenere, IlaMED lo dice prima di salvare e propone **One row per tick**, **Leave them out** (esporta lo stesso) o **Cancel**. Con più brani nel progetto non lo propone, perché scrive un brano solo.
- **Da riga di comando**: `ilarender tomod brano.ilmd brano.mod tick`.

---

## 13. Import OctaMED (MED)

**Project ▸ Load** apre anche i moduli di OctaMED, in tutte le versioni del formato: **MMD0** (MED e OctaMED 2), **MMD1** (OctaMED 4), **MMD2** (OctaMED 5) e **MMD3** (OctaMED SoundStudio). Il formato si riconosce dal contenuto, non dall'estensione. Dopo il caricamento una finestra elenca quello che non è stato possibile portare.

### Cosa viene importato

- **Tracce**: tutte, fino a 64. Volume e pan di ogni traccia.
- **Blocchi** con i nomi e con le loro tracce: un blocco con meno tracce del brano resta così (tracce del blocco, sezione 4), e l'export OctaMED lo riscrive con le sue. I blocchi più lunghi di 256 righe (OctaMED ne ammette fino a 3200) vengono divisi in più blocchi consecutivi, e la sequenza viene allungata di conseguenza.
- **Sequenza**: le sezioni e le playing sequence di MMD2/MMD3 vengono messe una dopo l'altra in un'unica sequenza.
- **Strumenti** (fino a 63): sample a 8 e 16 bit, loop, volume, finetune, nome. I sample **stereo** vengono mixati in mono. I loop **ping-pong** vengono "srotolati": dopo il loop viene aggiunta una sua copia al contrario.
- **Tempo**: tutti i modi di OctaMED (SPD, BPM con righe per battuta, il modo a 8 canali), con i decimali.
- **Comandi**: tradotti nei comandi IlaMED. Le "pagine" di comandi in più di SoundStudio vanno nella seconda colonna effetto; i comandi `0C` (volume) vanno nella colonna volume, che così lascia spazio agli altri. Se in una cella restano più di due comandi, quelli che agiscono su tutto il brano (tempo, salti, loop: 09, 0B, 0F, 16, 1D, 1E) hanno la precedenza. Nota: i comandi di tempo nelle pagine extra vengono eseguiti come in OctaMED; libxmp non legge le pagine extra e OpenMPT a volte le perde, quindi su questi brani i due player di riferimento vanno a un tempo diverso da IlaMED.
- **Volumi**: esadecimali o decimali, e i volumi a 7 bit di SoundStudio (0-127, dimezzati a 0-64).
- **Eco** e **volume adjust** del mix (vedi Mixer, sezione 6).

### Cosa si perde

| Elemento | Cosa succede |
|---|---|
| Strumenti **synth** e **hybrid** | Importati per intero e suonati come in OctaMED: tutte le forme d'onda e le due tabelle (volume e forma d'onda) eseguite a ogni tick, con velocità, attese, salti, arpeggi, vibrato (anche con forma d'onda presa da un'onda dello strumento), slide di volume e di pitch, inviluppi e hold/decay. Il comando **0E** (synth jump) è supportato. Nella finestra Instruments il tipo compare come "OctaMED synth" o "hybrid" con il numero di forme d'onda. Tabelle e forme d'onda si modificano nel **Synth Editor** (sezione 8), e l'anteprima dalla tastiera esegue lo script anche a brano fermo. |
| Sample **packed** (ADPCM) | Non vengono caricati. |
| **Strumenti MIDI** | Importati: canale, preset (anche esteso), Suppress NoteOff, volume e transpose. I comandi sulle tracce MIDI mantengono il significato MIDI (sezione 17), i **messaggi MIDI** del brano (comando 10) e le definizioni dei controller **31-3F** vengono importati. Il report dice quanti strumenti e messaggi MIDI ci sono. Una traccia senza numero di strumento all'inizio di un blocco prende quello che aveva alla fine del blocco precedente nel file (di solito i brani MIDI tengono lo stesso strumento sulla stessa traccia). |
| Sample IFF a più ottave | Si tiene solo la prima ottava. |
| Comando **15** (finetune della nota) | Supportato, con valori da -8 a 7 (F8…07) su una riga con nota, come l'E5x di ProTracker. Valori fuori da questo intervallo vengono scartati e segnalati. Nell'export MOD diventa E5x. |
| **Hold/decay** dei sample (valori dello strumento e comando **08**) | Supportato, con le regole di OctaMED descritte da libxmp: con nota e strumento (non con il toneporta 03) l'hold parte dal valore dello strumento, o dal comando 08 sulla stessa riga (cifra destra = hold, sinistra = decay); scende di uno a ogni tick; uno strumento senza nota, oppure una nota con 03, sulla riga successiva lo mantiene; finito l'hold il volume scende di "decay" a ogni tick, o si azzera subito se il decay è 0. Verificato con libxmp: dove il brano non usa altro che lo distingua, il risultato coincide (correlazione 1,00). |
| Comandi **0FFD**, **0FF4/0FF5**, **20 xx**, **21/22**, **2F E1-E6** | Supportati come in OctaMED (sezione 7). OpenMPT e libxmp ignorano 0FFD e fanno ripartire la nota, e non eseguono 21/22: sui brani che li usano molto il confronto con loro dà valori più bassi anche se IlaMED è più fedele. |
| **Verifica con OctaMED originale** | Il comportamento è stato misurato su OctaMED SoundStudio 1.03c (freeware), registrando su disco in Mix mode un brano di prova costruito da OctaMED stesso. Misurati: la frequenza esatta delle note in Mix mode (il Do di riferimento è 8372 Hz, non gli 8363 dei player Paula), le slide 01/02 e 21/22 calcolate sulla frequenza, i ritardi e i retrigger 0FF1-0FF5 e 1Fxy (con TPL 6, 7 e 8), portamento 03 e vibrato 04/14 (calcolati sulla frequenza come le slide, e il vibrato senza ritornare al centro a ogni riga), le slide fini 11/12, 0FFD con hold/decay, 20xx (anche ai bordi del sample), il pan 2E, l'eco e 2F E1-E6, la separazione stereo 2F Dx. Registrati anche 05/06 e le slide di volume 0A/0D (uguali a ProTracker), il tremolo 07 (in OctaMED molto meno profondo: circa 1/4 di quello ProTracker, e continuo tra le righe) e l'arpeggio 00 (in OctaMED l'ordine è +x, +y, nota, invece di nota, +x, +y). IlaMED coincide con la registrazione entro lo 0,1% di intonazione su tutte le righe misurate; il test resta nella suite (`host/tests/octamed_ref.py`). |
| Comando **2F D0-DF** (separazione stereo) | Non eseguito: in OctaMED è un incrocio dei canali in controfase con un'intensità non documentata. |
| Comandi MIDI (**10**, **13**, **17**, **1C**, **31-3F**) su tracce **non** MIDI | Non hanno effetto (come in OctaMED) e vengono scartati; il report dice quanti sono. |
| **0FF8/0FF9** (filtro Amiga) | L'import dei moduli OctaMED li toglie: lì il filtro si comanda a mano, con **Filter** nel pannello principale (sezione 5). Scritti in IlaMED, o letti da un MOD (E01/E00), funzionano (sezione 7). |
| Più di 2 comandi nella stessa cella (oltre al volume) | I comandi in eccesso vanno persi. |
| Più canzoni nello stesso file (multi-modulo) | Diventano i brani del progetto (sezione 21). |

**Riproduzione**: il riferimento dei test è OpenMPT. Tutti i 700 moduli SoundStudio di prova si caricano. Su 60 di questi, scelti a caso tra quelli senza strumenti synth, lo spettro coincide in media al 99%. Nei brani che si scostavano di più, il confronto traccia per traccia dà quasi sempre una correlazione sopra 0,9. Sui brani con strumenti synth (per esempio Space Station, Moods-Yeah, Synthese) l'andamento del volume coincide con OpenMPT tra 0,9 e 0,99. Una differenza nota: OpenMPT suona i moduli MED circa lo 0,1-0,4% più veloce del tempo scritto nel file; IlaMED segue il tempo del file.

---

## 13b. Export OctaMED (MMD3, MMD2, MMD1)

**Project ▸ Export ▸ OctaMED module...** (Amiga e FamiOS, nel menu File: scelta del formato **MMD3**, **MMD2** o **MMD1**, poi il nome del file; desktop: i tre bottoni **MMD3...**, **MMD2...**, **MMD1...** nella finestra Export; da riga di comando `ilarender tomed in.ilmd out.med [3|2|1]`). Ogni brano del progetto diventa un modulo, e i moduli sono concatenati con `nextmod` come i multi-modulo di OctaMED. Alla fine un riquadro elenca quello che il formato non può tenere.

| Formato | Programma | Cosa tiene |
|---|---|---|
| **MMD3** | OctaMED SoundStudio | tutto quello che segue: Mix mode, 64 tracce, pan di traccia, eco (Normale e Cross), volume adjust, separazione stereo |
| **MMD2** | OctaMED 5 | come MMD3; in modalità hardware (brani non Mix di 4 tracce) senza pan |
| **MMD1** | OctaMED 4 | solo modalità hardware (Paula), niente eco né pan né volume adjust. Con 5-8 tracce è la modalità a 8 canali di OctaMED, che ha solo dieci tempi (da 97,7 a 177,6 BPM): il tempo diventa il più vicino e il brano può risultare molto diverso. Oltre 8 tracce OctaMED suona solo le prime 8 |

**Come vengono scritti**: strumenti campione a 8 o 16 bit con loop; il nome e i parametri hold/decay, finetune, MIDI; i comandi con i numeri OctaMED (quelli senza equivalente sono contati nel rapporto); la colonna volume e il secondo comando vanno nelle pagine di comandi extra del blocco; nomi di blocco, sequenza, tempo (anche frazionario, scegliendo le righe per battuta che ci si avvicinano di più, se il brano non ha comandi di tempo), messaggi MIDI e controller 31-3F.

**Brani in modalità hardware con 5-8 tracce** (MMD3 e MMD2): se il progetto ne ha, l'export chiede come scriverli (sul desktop: l'interruttore **5-8 hw tracks: 8 channels, not Mix** nella finestra Export; da riga di comando la versione con una `h`, per esempio `3h`):
- **Mix** (predefinito): il tempo resta esatto; le slide e il vibrato lavorano sulla frequenza invece che sul periodo di Paula (differenza piccola) e OctaMED li mixa in software, cosa pesante su un Amiga senza acceleratore;
- **Hardware 8 channels**: la modalità a 8 canali di OctaMED, suono Paula, ma con solo dieci tempi (97,7, 102,8, 108,5, 114,9, 122,1, 130,2, 139,5, 150,2, 162,8, 177,6 BPM: un tick dura 1,28 ms × (10 + tempo), misurato su OctaMED; la tabella usata finora da IlaMED e da OpenMPT, 99-179, era più veloce di circa l'1%): il brano prende il più vicino e può andare fuori tempo (142 → 139,5 BPM: mezzo secondo di scarto in 20 s).

Con più di 8 tracce i brani hardware vanno sempre in Mix (MMD3, MMD2).

**Altezza delle note**: OctaMED suona il Do-2 a 8372 Hz (Mix) o al periodo Paula 428, 8287 Hz su un Amiga PAL (hardware, come ProTracker; anche l'import dei brani hardware usa ora questo valore) e ha un limite in alto (Do-5 in Mix, Do-4 in hardware). IlaMED porta la frequenza del campione sulla sua con un numero intero di semitoni e il finetune (a passi di 1/8); quello che resta (fino a 1/16 di semitono) viene tolto ricampionando il campione (interpolazione lineare, al massimo lo 0,4%), così le tracce doppie leggermente scordate restano come erano. Gli strumenti le cui note superano il limite si dimezzano di un'ottava (o più) e le loro note scendono di 12; in MMD2 e MMD1, che non scendono sotto la nota 1, i campioni che servono più in basso si raddoppiano per interpolazione lineare.

**Non passano**: gli strumenti sopra il 63 (il formato ne ha 63), l'eco SNES, i comandi 2B/2C e quelli senza numero OctaMED, il mute di traccia (il file non lo ha), gli strumenti chip e synth restano come campione (la forma d'onda 0 per i synth), il BPM sopra 240 nei comandi 0F.

**Verifica con OctaMED SoundStudio 1.03c** (in Amiberry, registrando su disco): i moduli si caricano e, in Mix mode, suonano come in IlaMED (correlazione 0,99-1,00, stesso livello). Le prove hanno trovato e fatto correggere: l'estensione in fondo al file (OctaMED legge oltre e perde blocchi e strumenti), il tempo iniziale sopra 255 (Guru di divisione per zero), il flag stereo, il campo `channels` (deve contenere il numero di tracce, con 0 il Mix suona diverso), il flag della modalità a 8 canali, le note della modalità hardware, che contano come in ProTracker (1 = Do-1, 13 = Do-2) anche in MMD3, e la loro frequenza (Do-2 al periodo 428, 8287 Hz in PAL, non 8363). Queste due regole valgono anche per l'import. La modalità a 8 canali (solo MMD1 o con la scelta "Hardware 8 channels") suona solo in modo approssimato: oltre ai dieci tempi, il suo mixer fa ripartire i loop corti a ogni buffer, e i suoi comandi di tempo nelle celle diventano il comando 2D, con i decimali esatti. Anche l'import dei moduli a 8 canali usa i tempi misurati. Inoltre il modulo riletto da IlaMED e da OpenMPT (lettore indipendente) suona come l'originale (correlazione dell'inviluppo 0,97-1,00 su brani di OctaMED veri, con il Mix mode, MMD3 e MMD2 con lo stesso volume; MMD1 più forte, perché non ha il volume adjust). Il test è nella suite (`host/tests/run.sh`).

## 14. Formati di file

| Estensione | Formato | Lettura | Scrittura |
|---|---|---|---|
| `.ilmd` | Progetto IlaMED (IFF `FORM ILMD`: brano, blocchi, strumenti con patch chip e parametri MIDI, controller 31-3F e messaggi MIDI, VGM allegato; frequenza degli strumenti chip, provenienza dei sample e VGM collegati o copiati) | sì | sì |
| `.syx` (o qualunque file) | Messaggio MIDI grezzo, per la finestra MIDI | sì | sì |
| `.mod` | ProTracker / NoiseTracker (M.K., `xCHN`, `xxCH` fino a 32 canali) | sì | sì (export) |
| `.med` `.mmd0`-`.mmd3` | OctaMED (MMD0, MMD1, MMD2, MMD3), vedi sezione 13; i multi-modulo (catena `nextmod`) danno più brani | sì | sì: MMD3, MMD2, MMD1 (sezione 13b) |
| `.ilb` | Musica per giochi (ILBK), vedi sezione 22 | player in C e asm | **Export ILBK**, `ilarender bake` |
| `.ilastream` | Brano già mixato in due canali per i giochi (ILST), vedi sezione 22b | player in C e asm | **Export stream**, `ilarender stream` |
| `.vgm` `.vgz` | Video Game Music 1.00–1.72 | sì | `.vgm` |
| `.spc` | Musica SNES: viene convertita in un modulo al caricamento (vedi sotto) | sì | — |
| `.sid` | Musica del Commodore 64 (PSID v1–v4), nel VGM Editor: vedi sezione 10, [File SID](#file-sid-commodore-64) | sì (RSID no) | come `.vgm` |
| `.wav` | Sample 8/16/24 bit; brano o VGM interi (**Export ▸ WAV**) | sì | sì |
| `.8svx` / IFF | Sample Amiga | sì | sì |
| RAW | Sample 8 bit con segno | sì | — |
| `.ilpatch` | Patch chip IlaMED | sì | sì |
| `.tfi` | Patch OPN a 4 operatori | sì | sì |

Un progetto `.ilmd` salva di ogni blocco solo le sue tracce (sezione 4): un blocco più stretto del brano occupa meno spazio. Le versioni precedenti di IlaMED leggono questi file e allargano il blocco a tutte le tracce, vuote.

### Musica SNES (.spc)

**Project ▸ Load** apre i file `.spc`: IlaMED fa girare il programma sonoro del gioco su un chip audio SNES emulato e trascrive quello che fanno le sue otto voci. Il risultato è un modulo normale, modificabile e salvabile.

- Una traccia per voce usata; uno strumento a sample per ogni campione suonato, con il suo loop.
- Note, finetune, volume (compreso l'inviluppo), pan e variazioni di intonazione, una riga alla volta (TPL 1, BPM scelto in base al brano).
- Titolo e autore vengono dal file. La durata è quella scritta nel file, oppure 2 minuti se manca (massimo 10).
- L'**eco** del SNES diventa l'eco del brano, di tipo **SNES** (finestra Mixer): ritardo (ms), **Level** (volume dell'eco, 128 = come il suono diretto), **Fb** (quanto si ripete) e il filtro a 8 coefficienti del gioco, che si salva con il brano (non è modificabile dalla finestra). Ci vanno solo le voci che il gioco mandava all'eco (interruttore **E** nel Mixer). Se il gioco cambia le impostazioni dell'eco durante il brano, valgono quelle della prima nota con eco.
- Le voci di **rumore** suonano un sample del generatore di rumore del SNES, alla frequenza impostata dal gioco all'attacco della nota.
- Le note con **modulazione di intonazione** non si possono scrivere come note: il loro suono (al massimo 4 secondi, inviluppo compreso) diventa un sample a sé. Il messaggio dopo il caricamento lo segnala.
- Un file `.spc` non indica il punto di loop: il modulo finisce dopo la durata indicata e ricomincia dall'inizio.
- Gli archivi `.rsn` sono file RAR: vanno estratti prima.

La conversione richiede qualche secondo di calcolo, e più tempo sulle macchine lente.

---

## 15. Menu e scorciatoie

**Project**

| Voce | Scorciatoia |
|---|---|
| New | Amiga-N |
| Load... | Amiga-O |
| Save | Amiga-S |
| Save As... | Amiga-A |
| Export ▸ WAV... | |
| Export ▸ Stream, 4 bits... / Stream, 8 bits... | |
| Export ▸ Speech from a WAV... | |
| Export ▸ ProTracker MOD... | Amiga-E |
| Export ▸ OctaMED module... | |
| Export ▸ ILBK for games... | |
| Screen mode... | — |
| About... | — |
| Quit | Amiga-Q |

**Windows**

| Voce | Scorciatoia |
|---|---|
| Main panel | Amiga-1 |
| Block editor | Amiga-2 |
| Instruments | Amiga-3 |
| Chip Sample Lab | Amiga-4 |
| VGM Editor | Amiga-5 |
| Sequence & Blocks | Amiga-6 |
| Mixer | Amiga-7 |
| Sample Editor | Amiga-8 |
| Synth Editor | Amiga-9 |

**MIDI** (sezione 17)

| Voce | Scorciatoia |
|---|---|
| Input Active | — |
| Input Channel ▸ All, 1-16 | — |
| Read Volume | — |
| Read Key-Up's | — |
| Send Out Input | — |
| Note Killing: also $Bx 7B 00 | — |
| Reset Pitch/Presets | — |
| Send MIDI Reset | — |
| Controllers & Messages... | Amiga-0 |

**Settings**

- **Show 2nd effect + volume columns**
- **Use Paula instead of AHI** (vale subito: ferma il play e riapre l'uscita audio)
- **Screen font...** (sezione 3)
- **Save settings**

Le scorciatoie di menu usano il tasto **Amiga destro**.

---

## 16. Plugin

IlaMED si può estendere con **plugin**: file `.ilp` nel cassetto `plugins` accanto all'eseguibile (`PROGDIR:plugins/`).

- **Caricamento**: avviene all'avvio, e ogni plugin compare nel menu **Plugins**. Scegliere la voce attiva il plugin, oppure lo disattiva, o apre la sua finestra, secondo il plugin.
- **Esempio incluso, Metronome**: durante la riproduzione suona un clic a ogni battuta (ogni LPB righe) con lo strumento corrente, con l'accento sulla prima battuta di ogni gruppo di 4. Si attiva e disattiva dal menu.
- **camd MIDI** (`camdmidi.ilp`): il driver MIDI per Amiga, sezione 17.
- **Scrivere un plugin**: le istruzioni sono in `docs/PLUGINS.md` (API versione 2, con l'uscita e l'ingresso MIDI).
- **Linux e Windows**: gli stessi plugin, compilati come librerie native (`.so` su Linux, `.dll` su Windows), nella cartella `plugins` accanto al programma o nella cartella delle impostazioni. Al posto del menu c'è la finestra **Plugins** (sezione 19), con un bottone **Activate** per ogni plugin. Il Metronome è incluso anche lì.

---

## 17. MIDI

Come in OctaMED, uno strumento con un **canale MIDI** non suona un sample: le sue note e i comandi della sua traccia vanno all'**uscita MIDI**, verso un sintetizzatore o un modulo sonoro. IlaMED decide che cosa mandare e quando; un **plugin** si limita a trasportare i byte fino all'interfaccia MIDI.

### Collegamento

- **Amiga**: il plugin **camd MIDI** (`camdmidi.ilp`, nel cassetto `plugins`). Serve la **camd.library** (Aminet `mus/midi/camd` o `mus/midi/camd40`, oppure quella dell'interfaccia MIDI). L'uscita va al cluster camd `out.0`, l'ingresso viene da `in.0`: con la camd.library originale senza preferenze sono la **porta seriale** interna, dove si collega l'interfaccia MIDI. Altri cluster: `SetEnv SAVE IlaMED/camd_out out.1` e `SetEnv SAVE IlaMED/camd_in in.1`. **Plugins ▸ camd MIDI** mostra i collegamenti in uso.
- **Linux**: il plugin `hostmidi.so`. Nel sequencer ALSA compaiono i client **IlaMED** (porta "MIDI out") e **IlaMED in** (porta "MIDI in"). All'avvio l'uscita viene collegata al primo sintetizzatore o porta MIDI trovati (escluso "Midi Through") e tutti gli ingressi MIDI hardware all'ingresso; si cambia con `aconnect` o qpwgraph, oppure con **Activate** nella finestra Plugins, che passa alla porta successiva.
- **Windows**: il plugin `hostmidi.dll`. L'uscita è il primo dispositivo MIDI (**Activate** passa al successivo); tutti gli ingressi MIDI vengono aperti.
- **Senza plugin** gli strumenti MIDI non suonano, e lo stesso vale nel render WAV e nell'export MOD.
- **Tempi**: il player calcola il suono un buffer audio in anticipo. Ogni messaggio MIDI riceve l'istante in cui quel punto del buffer verrà sentito, e un processo ad alta priorità lo spedisce in quel momento: sull'Amiga è "IlaMED MIDI clock" (priorità 21, timer.device), sul desktop un thread. Così MIDI e audio restano allineati anche con buffer lunghi.

### Strumenti MIDI

I parametri sono nella finestra **Instruments** (sezione 8): **MIDICh**, **Preset**, **NoOff**, **Ext**. Nella lista uno strumento MIDI compare come `M Cxx`. Regole, misurate su OctaMED SoundStudio 1.03c:

- **Altezza**: C-1 è la nota MIDI 0, C-2 la 12 e così via; il Do centrale (MIDI 60) è C-6. La **Transp** dello strumento si somma. In IlaMED le note arrivano a B-8, cioè MIDI 95.
  - **Consiglio**: con le ottave che si usano per i sample (C-1…C-3) uno strumento MIDI suona 3-5 ottave più grave del previsto. Per le parti MIDI usa le ottave 5-7 (**F5**, **Shift-F1**, **Shift-F2**), oppure metti nella **Transp** dello strumento, per esempio, +48.
- **Velocity**: 2 × volume − 1, quindi 64 dà 127, 32 dà 63 e 1 dà 1. Il volume è quello della nota (strumento, `0C` o colonna volume) × volume della traccia / 64 × volume master / 64. Con volume 0 la nota non viene mandata. Un `0C` senza nota non cambia una nota che sta già suonando.
- **Program change**: viene mandato preset − 1, solo se il canale sta suonando un altro programma. Dopo ogni Play la prima nota di ogni strumento lo rimanda. Preset 0 = nessun program change.
- **Note off**: OctaMED lo manda come note on con velocity 0 (`9n nn 00`), e IlaMED fa lo stesso. Parte alla nota successiva sulla stessa traccia, con `0FFF` o `===`, allo stop (una per traccia) e alla fine dell'hold. Con **NoOff** non parte mai.
- **Hold**: con l'hold dello strumento, o con `08xx` sulla riga della nota (entrambe le cifre, in tick), il note off parte dopo quel numero di tick. Il decay non ha effetto sul MIDI.
- **Ordine sulla riga**: prima i note off di tutte le tracce, poi i comandi (anche `13` e `1C`, quindi pitchbend e preset arrivano prima della nota), infine program change e note on.
- Un **sample** sulla stessa traccia ferma la nota MIDI che stava suonando.
- I **tasti delle note** suonano lo strumento MIDI sul suo canale, come l'anteprima dei sample.

### Comandi sulle tracce MIDI

| Cmd | Effetto MIDI |
|---|---|
| 05 xx | Sceglie il numero di controller (00-7F) per il canale; non manda niente. |
| 00 xx | Manda il valore xx al controller scelto con 05 (`Bn cc xx`); 80 = valore 0, 0000 non fa niente. |
| 01 xx / 02 xx | Pitchbender su / giù di 8 × xx a ogni tick, anche il primo; resta dov'è finché un altro comando lo cambia. **0100** lo riporta al centro. |
| 03 xx | Pitchbender a xx con segno × 64 (00 = centro, 7F = massimo, 80 = minimo). Non si usa con una nota. |
| 13 xx | Come 03, ma insieme a una nota: il pitchbend parte prima della nota. |
| 04 xx | Modulazione (controller 1), 00-7F. |
| 08 xx | Hold di xx tick (entrambe le cifre), poi note off. |
| 0A xx | Aftertouch polifonico sulla nota della traccia. |
| 0C xx | Volume (velocity) della nota successiva. |
| 0D xx | Aftertouch di canale. |
| 0E xx | Pan (controller 10): 00 = sinistra, 3F = centro, 7F = destra. |
| 0F FA / 0F FB | Pedale di sustain on / off (controller 64 = 127 / 0). |
| 0F FF | Note off. |
| 10 xx | Manda il messaggio MIDI xx del brano (00 = il primo), anche SysEx. |
| 17 xx | Volume del canale (controller 7). |
| 1C xx | Cambia il preset dello strumento in xx; il program change parte con la sua nota successiva (o con la nota sulla stessa riga). |
| 31-3F xx | Manda xx al controller definito nella finestra MIDI (sotto). |

0B, 0F (tempo e salti), 16, 1D, 1E e 1F funzionano come sulle tracce normali. 1F e 0FF1/0FF3 ripetono la nota MIDI. 15, 18, 19, 1A e 1B non hanno effetto, come in OctaMED.

### Menu MIDI

| Voce | Funzione |
|---|---|
| **Input Active** | Le note dalla tastiera MIDI suonano lo strumento corrente se è un sample (uno strumento MIDI non viene suonato, come in OctaMED: per sentire la tastiera sul modulo c'è **Send Out Input**). In **Edit** vengono inserite: al cursore (che avanza di Step), oppure, mentre il blocco suona, sulla riga che sta suonando (registrazione dal vivo). La nota MIDI n diventa la nota n + 1 del tracker (MIDI 60 = C-6). Fino a tre note insieme. Attivo per default. |
| **Input Channel** | Accetta le note di un solo canale (1-16), oppure di tutti (**All**). |
| **Read Volume** | La velocity viene inserita come `0C` ((velocity + 1) / 2, il contrario dell'uscita) e regola il volume dell'anteprima. |
| **Read Key-Up's** | Durante la registrazione dal vivo, il rilascio del tasto inserisce `0FFF` sulla riga che sta suonando, se lì non c'è una nota. |
| **Send Out Input** | Rimanda all'uscita tutto quello che arriva all'ingresso. |
| **Note Killing: also $Bx 7B 00** | Allo stop, oltre ai note off delle tracce, manda "all notes off" su tutti i 16 canali. |
| **Reset Pitch/Presets** | Riporta al centro i pitchbender e fa rimandare i program change alla nota successiva. |
| **Send MIDI Reset** | Manda il messaggio di reset `FF`. |
| **Controllers & Messages...** (Amiga-0) | Apre la finestra MIDI. |

Le scelte vengono salvate nelle preferenze.

### Finestra MIDI (Amiga-0, sul desktop Ctrl-0)

- **Port**: la porta del plugin in uso.
- **Controller commands 31-3F**: per ogni comando, **Type** (Standard MSB, Standard LSB, RPN MSB, RPN LSB, NRPN MSB, NRPN LSB, come nella finestra MIDI Controllers di OctaMED) e **Number** (0-127 per i controller standard, fino a 16383 per RPN e NRPN). Standard LSB vale per i controller 0-31 e manda il controller + 32. RPN e NRPN mandano il numero (controller 101/100 o 99/98), poi il valore su 6 (MSB) o 38 (LSB). Per i valori a 14 bit si usa prima il comando LSB, poi quello MSB.
- **Messages (10xx)**: i messaggi del brano, con nome e lunghezza. **Load...** aggiunge un messaggio da un file di byte MIDI grezzi (per esempio un `.syx`) dopo quello selezionato. **Save...** lo salva, **Delete** lo toglie (i `10xx` successivi mandano allora il messaggio dopo), **Send** lo manda subito. Il nome si cambia nel campo **Name**.

Controller e messaggi vengono salvati nel brano `.ilmd` e importati dai file OctaMED.

### Verifica con OctaMED originale

Le regole di questa sezione vengono da OctaMED SoundStudio 1.03c, suonato in Amiberry con l'uscita MIDI collegata ad ALSA e registrata con `aseqdump`. Il test usa 7 brani di prova costruiti da OctaMED stesso via ARexx, per un totale di 182 messaggi: altezze, velocity, volume di traccia e master, preset e `1C`, note off, hold, NoOff, transpose, stop, e tutti i comandi della tabella tranne `10` e `31-3F`. IlaMED manda gli stessi byte, nello stesso ordine e con gli stessi tempi entro 3 ms (`host/tests/midi_ref.py`). Anche l'**ingresso** è stato misurato: OctaMED, con Input Active, Read Volume ed Edit, inserisce la nota MIDI n come nota n + 1 e la velocity come `0C` (velocity + 1) / 2, su ogni canale con Input Channel su All, e non suona lo strumento MIDI corrente. IlaMED fa lo stesso. Con la stessa cattura è stato provato anche il percorso completo. Sul desktop: IlaMED, plugin ALSA, porta MIDI. Sull'Amiga (OS 3.2 in Amiberry): IlaMED, plugin camd, camd.library originale, porta seriale. In entrambi i casi i messaggi sono gli stessi di OctaMED e le righe arrivano a tempo. In emulazione gli intervalli tra i tick del pitchbend variano di qualche decina di millisecondi; sull'hardware vero va ancora verificato.

### Differenze e punti non verificati

- **Nota MIDI 0 (C-1)**: OctaMED non le manda mai il note off, quindi la nota resta accesa sul sintetizzatore. IlaMED glielo manda.
- **Note sopra B-8** (MIDI 96-127): IlaMED non le ha. Nell'import vengono riportate a B-8, e il report le conta.
- **Non verificati sul programma originale** (seguono il manuale di OctaMED o la logica):
  - la codifica dei tipi dei controller 31-3F nei file MED (si assume l'ordine del menu della finestra di OctaMED) e la sequenza RPN/NRPN;
  - l'invio di `10xx`;
  - i preset estesi sopra 100;
  - la latenza stimata su hardware vero (un buffer audio con AHI e Paula).
- **Non presenti**: Slave mode, sincronizzazione (Send Sync, Ext Sync), active sensing, input map, cattura dei messaggi dalla tastiera nel MIDI Message Editor (i messaggi si caricano da file), salvataggio come Standard MIDI File.

---

## 18. Limiti noti

- **VGM**: non vengono riprodotti, tra gli altri, C140, K053260 e YMF271; dello YM2608 manca la batteria interna. I file NSF non sono supportati. L'elenco completo è in [Chip supportati](chip_supportati.md).
- **Export MOD**: oltre 31 strumenti si usano gli strumenti composti (sezione 12), con il limite dell'unica colonna effetto.
- **Conversione VGM → modulo**: vedi la sezione 11.
- **SPC (SNES)**: senza punto di loop; l'eco usa le impostazioni iniziali; rumore e modulazione di intonazione provati solo su file modificati apposta (sezione 14).
- **MIDI**: vedi i punti non verificati alla fine della sezione 17.
- **Import OctaMED**: gli elementi elencati nella sezione 13. I formati MMD0 e MMD2 seguono la documentazione ma finora non sono stati provati su file reali; MMD1 è stato provato su un modulo (traccia per traccia, spettro tra 0,96 e 0,99 rispetto a OpenMPT).

---

## 19. Versione Linux e Windows

IlaMED esiste anche per Linux e Windows. Usa lo stesso motore della versione Amiga (player, mixer, formati di file), quindi un brano suona e si salva allo stesso modo. L'interfaccia ha lo stesso aspetto e le stesse finestre.

### Avvio

- **Linux**: `ilamed [brano]`. Serve la libreria SDL3.
- **Windows**: `IlaMED.exe [brano]`. Tieni nella stessa cartella `SDL3.dll` e `libwinpthread-1.dll`.
- Si può anche trascinare un file sulla finestra per aprirlo.

### Menu

In alto c'è la barra dei menu, come sullo schermo Amiga. Un clic su un titolo apre il menu e un clic su una voce la esegue. Si può anche tenere premuto il pulsante sul titolo, scendere fino alla voce e rilasciare. Un clic fuori dal menu, o di nuovo sul titolo, lo chiude senza fare nulla. Da tastiera: **F10** apre il primo menu, le frecce si spostano (**Destra** apre un sottomenu o passa al menu successivo), **Return** sceglie, **Esc** chiude. Mentre un menu è aperto, i tasti non arrivano all'editor.

| Menu | Voci |
|---|---|
| **Project** | **New**, **Load...**, **Save**, **Save As...**, **Export ▸** (WAV, Stream 4 o 8 bit, MOD, OctaMED, ILBK), **Export window...** (apre la finestra Export, Ctrl-E), **Load sample...**, **Import VGM files as songs...** (sezione 11); **Next song**, **Previous song**, **Add a song**, **Remove this song**; **About...**; **Quit** |
| **Windows** | Le finestre, con le loro scorciatoie (**Ctrl-1** … **Ctrl-0**), più **Export** e **Plugins**. Un segno di spunta indica quelle aperte. In fondo **Reset layout**. |
| **Settings** | **Show 2nd effect + volume columns**, **Edit mode**, **Follow playback**, **Keys play like a synth** (la nota si ferma quando si lascia il tasto; spento, suona fino alla fine o nel suo loop finché non si preme Stop o il tasto destro); **Quality** (Nearest, Linear, Cubic, Sinc: l'interpolazione del mixer); **Font**, **Zoom** (1x-4x), **Full screen** (**F11**); **Save settings** |
| **MIDI** | Come il menu MIDI dell'Amiga (sezione 17): **Input Active**, **Input Channel** (All, 1-16), **Read Volume**, **Read Key-Up's**, **Send Out Input**, **Note Killing: also $Bx 7B 00**; **Reset Pitch/Presets**, **Send MIDI Reset**, **Controllers & Messages...** (**Ctrl-0**) |

Le voci fanno le stesse cose dei bottoni del pannello e delle scorciatoie. **Save settings** scrive subito `ilamed.ini`, che viene comunque salvato anche all'uscita. Oltre alle impostazioni e a posizione, dimensione e stato aperto di ogni finestra interna, `ilamed.ini` ricorda la **finestra del programma**: posizione, dimensione e se era ingrandita o a schermo intero. Al riavvio si riapre così, prima di sistemarci dentro le finestre, che quindi tornano dove erano (se il punto salvato non è più su nessuno schermo, per esempio dopo aver tolto un monitor, la finestra si apre al centro).

### Finestre

Le finestre sono interne alla finestra del programma, sotto la barra dei menu, come sullo schermo Amiga:

- si spostano trascinando la barra del titolo;
- il quadratino a sinistra le chiude;
- l'angolo in basso a destra, o uno qualunque dei bordi, le ridimensiona (il puntatore cambia forma sopra i bordi);
- un clic le porta in primo piano;
- si attaccano tra loro e ai bordi come calamite (**Maiuscole** premuto: libere), due finestre attaccate si ridimensionano insieme trascinando il bordo in comune, e **Windows ▸ Fit to screen** le allarga nello spazio libero (vedi la sezione 3).

Posizione, dimensione e finestre aperte vengono salvate all'uscita.

| Finestra | Contenuto |
|---|---|
| **IlaMED** (pannello) | Bottoni **New**, **Load**, **Save**, **Save As**, **Export MOD**, **Sample..**; una riga di bottoni che aprono e chiudono le altre finestre (va a capo se il pannello è stretto); trasporto **Play Song**, **Cont Song**, **Stop**, **Play Block**, **Cont Block** (un quarto più grandi); interruttori **Edit**, **Follow** (la vista segue la riproduzione), **Ext cols** (seconda colonna effetto e volume); campi **Trks**, **BPM**, **TPL**, **LPB**, **Blk** (blocco corrente), **Len** (righe del blocco), **Seq**, **New Blk**, **BTrk** (tracce del blocco, sezione 4), **Oct**, **Step**, **Ins**; impostazioni **Font**, **Zoom**, **Reset layout**; riga di stato. **New**, **Load**, l'uscita (anche chiudendo la finestra) e un file trascinato sulla finestra chiedono se salvarlo (Save, Save as..., Don't save, Cancel) se il brano è stato modificato; un VGM trascinato no, perché si apre nel VGM Editor e il brano resta. |
| **Block Editor** | Come sulla versione Amiga (sezione 6). Un clic sposta il cursore, la rotella scorre le righe, un clic sul nome della traccia la mette in mute. |
| **Mixer** | Per ogni traccia: VU meter, volume (clic o trascinamento sulla barra, oppure rotella), **M**/**S** (mute e solo), pan. Sotto, la riga della qualità (**Quality**, **Halve 5-8ch**) e quella dell'eco (il bottone **Echo** passa da Off a Normal, Cross e SNES, poi **Depth** (con SNES: **Level** e **Fb**), **ms** e **Sep**), come sull'Amiga; accanto a **M** e **S** il bottone **E** manda la traccia all'eco (sezione 6). La qualità si salva nelle impostazioni. In fondo le pagine **<** **>**, **Master**, **Gain%** e **Stereo** (0-16, parte da 16). |
| **Instruments** | A sinistra l'elenco dei 255 strumenti (S = sample, C = chip, M Cxx = MIDI). A destra **Name**, tipo, **Volume**, **Finetune**, **Transp**, **C-2 Hz** (frequenza del sample alla nota C-2), **Loop** e **Len**, **MIDICh**, **Preset**, **NoOff** ed **Ext** (sezione 17), i bottoni **Load...**, **Save...** (WAV o IFF 8SVX, secondo l'estensione) e **Clear**. Sotto, la forma d'onda con i punti di loop. |
| **Sample Editor** | Forma d'onda dello strumento corrente. Si seleziona un intervallo trascinando con il mouse (**Shift**-clic lo estende); senza selezione le operazioni valgono per tutto il sample. La rotella ingrandisce intorno al puntatore e la barra sotto la forma d'onda la fa scorrere. Bottoni: **Play**, **Play rng**, **Stop**, **Cut**, **Copy**, **Paste**, **Delete**, **Crop**, **Reverse**, **Normalize**, **Fade in**, **Fade out**, **Silence**, **DC fix**, **Undo / Redo** (un livello), **Loop=rng**, **Loop off**, **Gain%** (con il valore nel campo a sinistra), **Resample** (alla frequenza nel campo a sinistra), **To 8-bit**, **Zoom all**, **Zoom rng**. I bottoni vanno a capo seguendo la larghezza della finestra. Si apre anche con **Edit...** nella finestra Instruments. |
| **Synth Editor** | Come sull'Amiga (sezione 8, Synth Editor): strumento, **Sample / Synth / Hybrid**, velocità delle sequenze, **Edit**; a sinistra la forma d'onda da disegnare con **Wave**, **Len**, **Add / Copy / Del** e i preset, a destra lo script (clic per spostare il cursore, rotella per scorrere). Si apre con il bottone **Synth** del pannello, con **Ctrl-9** o con **Synth...** nella finestra Instruments. |
| **Chip Sample Lab** | Come sull'Amiga (sezione 9). In alto **Chip** (frecce **<** **>**), **Name**, **Clock**; poi **Note**, **Hold ms**, **Rel ms**, **Rate** del render; i bottoni **Get instr**, **Default**, **Render > Instr** (per i chip PCM: **Codec**), **Load...** e **Save...** dei patch (`.ilpatch`, oppure `.tfi` per i chip FM a 4 operatori) e **ROM waves...** (le onde del Namco WSG dallo zip di MAME, sezione 9). Sotto, i parametri: si cambiano trascinando su e giù, con la rotella, oppure selezionandoli con un clic e usando le frecce (**Shift**: di 8 in 8). Forma d'onda e macro si disegnano con il mouse. Quando la finestra è attiva, i tasti delle note suonano il patch dal vivo. |
| **VGM Editor** | Come sull'Amiga (sezione 10). Bottoni **Load...**, **Save...** (VGM non compresso), **Play**, **Play cur**, **Play A-B**, **Stop**, **Follow**, **To module...**; filtro per chip (**<** **>**) e, scelto un chip, per canale; **Hide waits** quando sono mostrati tutti i chip; **Value** modifica il valore dell'evento selezionato. Sotto la lista, con un chip scelto, i bottoni per mettere in mute i suoi canali. Con la finestra attiva valgono i tasti della sezione 10: frecce, **PagSu/PagGiù**, **Home/Fine**, **Sinistra/Destra** (valore -1/+1, con Shift ±16), **Canc**, **Return**, **M**, **A**, **S**, **C**, **L**, **Spazio**. Un file VGM/VGZ aperto con **Load** o trascinato sulla finestra si apre qui. |
| **VGM to module** | La conversione della sezione 11: elenco dei canali (un clic li include o li esclude, fino a 64), **Row (0.1ms)**, **Detect**, **A-B only**, **Sample Hz**, **Convert**. |
| **Plugins** | Un bottone **Activate** per ogni plugin caricato, con nome e descrizione (sezione 16). |
| **MIDI** | Si apre con il bottone **MIDI** o **Ctrl-0**. In alto la porta, poi le voci del menu MIDI dell'Amiga come interruttori (**Input Active**, **Read Volume**, **Read Key-Up's**, **Send Out Input**, **In chan**, **Kill: Bx 7B 00**, **Reset pitch**, **MIDI reset**), sotto i controller 31-3F e i messaggi, come la finestra MIDI dell'Amiga (sezione 17). |
| **Export MOD, OctaMED, ILBK, stream, WAV** | Si apre con **Export MOD** o **Ctrl-E**. **Format**: **M.K. 4 channels** (con quattro campi **Ch1**-**Ch4** per scegliere la traccia di ogni canale, 0 = muto, e le scorciatoie **Tracks 1-4** e **From cursor**), **Multichannel** (6CHN … 32CH, la sigla e il numero di canali sono indicati) oppure, fino a 4 tracce, **One row per tick**. **Dither 16 -> 8 bit**, poi **Export...** chiede il nome del file. Dopo l'export la finestra elenca le note di conversione (sezione 12). **Stream...** esporta il brano corrente già mixato (`.ilastream`), a 4 bit se **Compressed (4 bits)** è acceso, altrimenti a 8 (sezione 22b); **WAV...** il brano corrente come WAV. |
| **Sequence & Blocks** | A sinistra la sequenza, con **Ins** (inserisce il blocco corrente dopo la posizione), **Del**, **Up**, **Down** e **Play** (suona da quella posizione). A destra i blocchi, con **New**, **Clone**, **Del**, poi **Name** e **Rows** del blocco corrente. |

I campi numerici si cambiano con **-** e **+**, oppure con la rotella del mouse sopra il valore. Nei campi di testo (nomi, Loop, C-2 Hz, ms...) si clicca e si scrive: **Return** o **Tab** confermano, così come un clic fuori dal campo; **Esc** annulla. Mentre un campo è in modifica, la tastiera non suona note.

### Font e zoom

- **Font** sceglie uno dei font bitmap incorporati: 6x13, 8x13, 9x15 e 10x20. Sono i font "misc-fixed" di X11, di pubblico dominio. Cambiando font le finestre tornano alla dimensione di partenza.
- **Zoom** (1x-4x, anche **Ctrl +** e **Ctrl -**) ingrandisce tutta l'interfaccia mantenendo i pixel netti. Su uno schermo 1920x1080 un buon punto di partenza è zoom 2x con il font 6x13 o 8x13, oppure zoom 1x con il 10x20.

### Tastiera

I tasti delle note e dell'editor sono gli stessi della versione Amiga (sezione 6) e vengono letti per **posizione**: sulla tastiera italiana le note stanno negli stessi punti di una tastiera americana. Differenze:

| Tasto | Funzione |
|---|---|
| **Ctrl-C / Ctrl-X / Ctrl-V** | copia, taglia e incolla la traccia (con **Shift**: il blocco). Sull'Amiga si usa il tasto Amiga. |
| **Ins** o **Return** | inserisce una riga; **Backspace** la cancella (con **Shift**: tutte le tracce) |
| **PagSu / PagGiù**, **Home / Fine** | 16 righe su e giù, inizio e fine del blocco |
| **Ctrl-O / Ctrl-S / Ctrl-Shift-S** | Load, Save, Save As |
| **Ctrl-N / Ctrl-E / Ctrl-Q** | nuovo brano, export MOD, uscita |
| **Ctrl-1 … Ctrl-9** | pannello, Block Editor, Instruments, Chip Sample Lab, VGM Editor, Sequence & Blocks, Mixer, Sample Editor, Synth Editor (come Amiga-1 … Amiga-9) |
| **Ctrl-0** | finestra MIDI (come Amiga-0) |
| **F11** | schermo intero |
| **F10** | apre i menu (vedi sopra) |

### File

- **Load** apre i brani IlaMED (`.ilmd`), ProTracker (`.mod`) e OctaMED (`.med`), e i VGM/VGZ (nel VGM Editor). Dopo un import OctaMED compare il report di quello che non è stato importato.
- **QSound**: per l'emulazione esatta del QSound, metti `qsound.zip` (di MAME) o `dl-1425.bin` accanto al programma, in una sottocartella `roms`, oppure nella cartella delle impostazioni.
- **Save** salva in `.ilmd`. **Export MOD** apre la finestra di export descritta sopra.
- **Sample..** carica un sample (WAV, IFF 8SVX, RAW) nello strumento corrente.

Le impostazioni sono nel file `ilamed.ini`:
- **Linux**: `~/.local/share/IlaMED/IlaMED/`;
- **Windows**: `%APPDATA%\IlaMED\IlaMED\`.

### Cosa manca ancora

Non c'è il tasto **Filter**: il filtro è un circuito dell'Amiga. Se però è il brano ad accenderlo (0FF9, E00 dei MOD) IlaMED lo imita (12 dB per ottava da 3,1 kHz), anche nei WAV. I plugin ci sono anche qui, come librerie native: vedi la sezione 16. Il MIDI usa il plugin `hostmidi` (sezione 17).

## 20. Versione FamiOS

La versione per FamiOS (cartella `famios/`, manuale in `famios/MANUALE.md`) è disposta come quella Amiga: il pannello
principale, il Block Editor sotto e una finestra per ogni altra parte (Sequence & Blocks, Instruments, Mixer, VGM Editor, VGM to module,
Compact module, Sample Editor, Synth Editor, MIDI via `camd.library`, Chip Sample Lab). Si apre su uno schermo suo; con il tooltype `SCREEN=WB` resta sul Workbench.

**New**, **Open**, **Close** e **Quit** chiedono conferma se il brano è stato modificato, come sull'Amiga, su Linux e su Windows. **File → Import VGM files as songs...** converte più VGM insieme in brani del progetto (sezione 11, «Più file VGM in una volta»); le tracce di ogni blocco si cambiano in **Song → Block rows and tracks...** insieme alle righe.

Oltre a progetti, MOD e MED, apre la musica SNES (`.spc`, convertita in brano) e i file VGM/VGZ, che si vedono, ascoltano e modificano
nel VGM Editor e si convertono (semplice o assistita; la assistita salva il `.mod`). Nel Mixer la casella **E** manda la traccia
all'echo; l'echo SNES si sceglie in Song > Mix settings..., che ne chiede anche Level e Feedback.

I plugin `.ilp` si caricano come nella versione Amiga, tranne quelli che portano un driver MIDI (il MIDI è quello di FamiOS).

## 21. Più brani in un progetto

Un progetto può contenere **più brani** (menu, livello 1, game over...) che **condividono lo stesso banco di strumenti**: uno strumento
usato da due brani sta in memoria, e nel file, una volta sola.

- **Amiga e desktop**: nel pannello principale il campo **Song** sceglie il brano (sull'Amiga il campo di testo accanto cambia il nome del brano; sul desktop il campo a destra dei bottoni), **Add song** ne aggiunge uno vuoto, **Remove song**
  toglie quello aperto (gli strumenti restano). Sul desktop sono i bottoni del pannello; sull'Amiga le voci **Next song**,
  **Previous song**, **Add a song**, **Remove this song** del menu Project. **FamiOS**: menu Song (le stesse voci); il brano
  aperto è scritto nel titolo della finestra principale (`song 2/3`). Cambiando brano la riproduzione si ferma, il cursore torna all'inizio e Annulla riparte da zero.
- **.ilmd**: i brani dopo il primo sono blocchi `SBSG`. I lettori vecchi li saltano e vedono solo il primo brano.
- **MOD**: i brani stanno uno dopo l'altro nella stessa lista d'ordine, con gli stessi 31 strumenti, e **ogni brano finisce con un
  `Bxx` che torna al proprio inizio** (la convenzione dei giochi: il motore parte dalla posizione d'ordine di quel brano). Gli
  altri lettori li riproducono in sequenza o in loop; IlaMED riconosce i brani dai salti, e in più il file ha in fondo un
  elenco `ILMS` (nome e tracce di ogni brano). Il limite di 128 posizioni e 31 strumenti vale per tutti i brani insieme.
- **OctaMED**: i moduli concatenati (`nextmod`, "multi-module" di OctaMED) diventano i brani del progetto; gli strumenti uguali
  fra moduli vengono uniti. Si esporta l'inverso: **Export OctaMED module** (sezione 13b) scrive un modulo per brano, concatenati con `nextmod`.
- **Da riga di comando**: `ilarender join out.ilmd a.mod b.med c.ilmd` mette più file in un solo progetto (gli strumenti identici
  si uniscono); `out.mod` invece scrive un MOD multi-brano. `ilarender info` elenca brani e strumenti; `ILA_SONG=n` sceglie il
  brano di `render`.

## 22. Musica per giochi (ILBK)

Per usare un brano in un gioco si apre in IlaMED (va bene anche un MOD fatto altrove) e si sceglie **Export ILBK**: su desktop il bottone
**ILBK...** della finestra Export (Ctrl-E), su Amiga **Project ▸ Export ▸ ILBK for games...**, su FamiOS **File ▸ Export ▸ ILBK for games...**. Alla fine compare il report. Dentro vanno
tutti i brani del progetto, senza le tracce messe in muto. Da riga di comando: `ilarender bake brano.ilmd brano.ilb` (accetta ogni formato che
IlaMED legge), dove si può anche scegliere la frequenza di mixing per l'Amiga 500 (dalla finestra è quella predefinita). Si ottiene un file
compatto e di sola lettura, **con tutti i brani del progetto e gli strumenti condivisi**. Campioni a 8 bit, note come periodi Paula
(il periodo di base dello strumento ha una frazione), pattern compressi. Il report dice cosa il player non ha (viene tolto) e se il brano ha l'eco.

Il player (cartella `player/`, in C e in assembler 68k, vedi `player/README.md`) ha tre uscite:

- **mixer software** (`ilb_mix`): qualunque numero di tracce (fino a 32), 68020 o più;
  `ilb_set_linear` accende l'**interpolazione lineare**: meno rumore, acuti un po' più morbidi, 6-8 volte la CPU (per PiStorm);
  `ilb_set_track_volume` cambia il volume di **una traccia** (0-64): il gioco zittisce una traccia la cui voce presta a un
  effetto, o sfuma un gruppo di tracce con una curva sua;
- **Paula** (`ilb_paula_update`): se il brano ha **4 tracce o meno** (il file lo segna) suona sui canali hardware, senza mixare,
  pilotato da un timer CIA (`ilb_cia.c`, in C) che segue il tempo del brano;
- **Amiga 500** (`ilb_play000.s`, 68000): brani di **8 tracce o meno**. Una traccia da sola su un canale Paula suona in hardware;
  due tracce sullo stesso canale (la traccia t va sul canale t & 3) si mixano in software alla frequenza scelta nel bake:
  `ilarender bake brano.med brano.ilb 11000` (Hz; predefinita 11015, più bassa = meno CPU e suono più cupo). Fa anche l'eco
  (Normal e Cross come l'editor, SNES senza il filtro); se il brano non ce l'ha, quel codice non gira. Non fa pan, separazione
  stereo e guadagno del brano. Il report del bake ha una riga "Amiga 500" con quanti brani può suonare e quanti canali mixa.
  Per sentire sul PC cosa suonerà un A500: `ilarender a500 brano.ilb prova.wav [brano] [secondi] [periodo] [canali]`.

**Tutta la musica di un gioco in una volta** (giochi RTG o FamiOS, che mixano da sé): `ilarender gamehq cartella_vgm cartella_nuova`
converte ogni VGM alla qualità massima (44100 Hz, senza modulo compatto; rilasci FM di 0,6 secondi, `ILA_V2S_REL=ms` per allungarli, anche con `vgm2ilmd`) e scrive per ognuno il progetto `.ilmd` e il file `.ilb`. Alla
fine una tabella con tracce, KB, livello rispetto all'originale e picco, e se basta un volume unico per tutti i brani. La cartella
d'uscita non deve esistere già. `ILA_LINEAR=1 ilarender ilbplay brano.ilb prova.wav` fa sentire il player con l'interpolazione.

**Cosa segue dell'editor**: tempo (anche frazionario e i cambi di tempo), livello del mix (volume adjust e master, il dimezzamento
"halve" di OctaMED), pan, separazione stereo, **eco** (Normal, Cross e SNES con il suo filtro; vuole un buffer di RAM dato dal
chiamante con `ilb_set_echo_buffer`, senza il brano suona asciutto), limiti di nota e di periodo degli strumenti.

**Effetti**: arpeggio, slide, portamento, vibrato, tremolo (07), hold/decay, salti, volume, velocità e tempo, slide fini, note cut, sample
offset, retrigger, **ritardo della nota** (1Fx0, EDx di ProTracker), **ripetizione di un pezzo di blocco** (16, E6x) e **pausa** (1E, EEx), pan, **15xx** (finetune) e **0FFD** (cambia altezza senza ripartire: li usano le conversioni da SNES e VGM).

**Verifiche** (`sh host/tests/run.sh`): il file suonato dal player C contro il render dell'editor (correlazione dell'inviluppo e
livello) su brani veri, `ilb_test` (formato, dedup, tempo frazionario, guadagno, 15xx, 0FFD, eco) e il player asm identico a quello C
sotto vamos (anche con eco). Sui brani SNES (SPC) il baked segue l'editor con correlazione dell'inviluppo 0,97-0,999 su 7 di 8 file
provati; sui brani OctaMED con eco o con molte tracce 0,90-0,997.

**Differenze che restano** (nei MOD di ProTracker le altezze sono invece le stesse): l'altezza è quantizzata al periodo intero di Paula (fino a circa 0,5% sulle note molto acute, 9 cent), l'editor
usa periodi frazionari; il mixer, se non si chiede l'interpolazione, è "come Paula" (energia in più sopra gli 8 kHz); gli strumenti synth/hybrid di
OctaMED suonano solo la prima forma d'onda; non ci sono gli effetti 20 e 2F, né 0FF1, 0FF4 e 0FF5 (il report li elenca); nei moduli OctaMED un hold prolungato da uno strumento senza nota, a cavallo di una
ripetizione (16, 1E), può scartare di un passo di volume.

**MOD di ProTracker**: un MOD fatto altrove si converte direttamente, con i comandi 0-F e da E0 a EF (tranne E8).
IlaMED non legge, e quindi non passa al player: **E8** e 8xx nei MOD a 4 canali. Questi, non essendo letti, non
compaiono nel report.
L'**invert loop** (EFx, qui 23Fx) cambia i campioni mentre il brano suona, come in ProTracker: il file `.ilb` di un brano che lo usa deve
stare in RAM scrivibile (gli altri vengono solo letti). Ogni volta che il brano parte il player rimette i loop com'erano; la copia per
farlo occupa nel file quanto i loop interessati. Serve il player della **0.66**, e il report dice quante volte compare. L'export
**One row per tick** non lo può scrivere e lo dice.
Dopo un **9xx** il campione resta spostato: una nota **senza numero di strumento**, o un retrigger (E9x), riparte da lì e non dall'inizio,
e un altro 9xx si somma, finché non arriva un numero di strumento. Lo fa ProTracker, e dalla 0.66 anche l'editor e il player; un player
più vecchio riparte dall'inizio, e il report dice quante note sono. Vale per i MOD a 4 canali importati con la 0.66 (l'indicazione
resta nel `.ilmd`): i progetti importati prima vanno reimportati, e nei MOD a più canali, fatti con altri tracker, non succede.
Il **cambio di strumento senza nota** suona come in ProTracker: il volume cambia subito, e il suono in corso, arrivato in fondo (o
alla fine del giro di loop), lascia il posto al loop del nuovo strumento; se questo non ha loop, segue il silenzio. Vale anche per
uno strumento con portamento (3xx, 5xx). Il player deve essere quello di IlaMED **0.63** o più recente: uno più vecchio cambia solo
il volume, e il report dice quante volte succede. Vale solo per i brani nati da un MOD importato con la 0.63 (l'indicazione resta nel
`.ilmd`): nei moduli OctaMED e negli altri brani un numero di strumento da solo continua a cambiare soltanto il volume. Un progetto
importato da un MOD con una versione precedente va reimportato. L'export **One row per tick** non può scrivere questi cambi e lo
dice: per quei brani si usa **M.K.**; l'export OctaMED li scrive come numeri di strumento, che OctaMED legge a modo suo.
L'**altezza delle note** viene dalla tabella di ProTracker, non dal calcolo: circa una nota su tre è più bassa di un periodo, e due
canali che suonano insieme battono in un altro modo. Dalla 0.64 la usano l'editor e il player dei giochi (anche per l'arpeggio), e
il brano suona uguale nei due. Nel file sono 72 byte per ogni finetune usato. Un player più vecchio li ignora e suona le altezze
calcolate. Vale per i campioni alla frequenza normale (8287 Hz) dei brani nati da un MOD.
Un **E9x su una riga senza nota** fa ripartire il suono anche sul primo tick, come in ProTracker: serve il player della **0.64**, e il
report dice quante volte succede. Un **EEx con un salto** (Bxx, Dxx) sulla stessa riga salta subito e aspetta sulla riga d'arrivo, le cui note non suonano: il brano
riprende da quella dopo, come in ProTracker. Un campione il cui **loop non entra** nel campione viene aggiustato all'apertura (inizio
scritto in byte dai vecchi Soundtracker, o qualche byte di troppo).
Un **ECx** oltre la fine della riga non taglia niente; i player fino alla 0.63 tagliavano la nota dopo.
Il ritardo della nota (ED), i tempi da 240 BPM, il filtro (E0), il glissando (E3) e le forme d'onda (E4, E7) chiedono il player di
IlaMED 0.62 o più recente: uno più vecchio li ignora, e il report lo ricorda. Il **filtro** resta come lo lascia il brano, anche
dopo la fine (come in ProTracker): il gioco, se vuole, lo rimette a posto quando esce.

Il report del convertitore va letto prima di usare un brano. La qualità della conversione SPC→brano (editor contro l'SPC originale)
è un'altra cosa: su alcuni file (sfondi rumorosi, effetti) è bassa già nell'editor.

## 22b. Brani già mixati letti dal disco (.ilastream)

Un brano che come modulo costerebbe troppo, o che non si riesce a rifare bene come modulo, si dà al gioco **già mixato**: due
canali pronti, sinistro e destro, alla frequenza di Paula (periodo 323 in PAL, 10981 Hz). Sull'Amiga non si mixa niente: il player
copia i due lati in due anelli in chip RAM che due canali di Paula suonano da soli. Il brano è diviso in **pezzi di 16 KB**: un gioco
con poca memoria ne tiene solo 4 (64 KB) per quanto lungo sia il brano, e legge i successivi **dal disco mentre suona**. Il metodo
viene dal port di Chequered Flag (dicembre 2026), dove i brani di gara suonano così.

**Export**: dal menu **Project ▸ Export ▸ Stream, 4 bits...** o **Stream, 8 bits...** (su FamiOS il menu **File**); sul desktop anche il
bottone **Stream...** della finestra Export (Ctrl-E), con l'interruttore **Compressed (4 bits)**. Si esporta il **brano corrente** del
progetto, suonato dall'editor (senza le tracce in muto) fino a dove finisce o ricomincia; alla fine compare il report. Un file **SPC**
aperto diventa un brano e si esporta così; per avere invece il suono del chip SNES originale c'è `ilarender stream file.spc` (sotto).
Dal **VGM Editor**, **Export...** fa lo stream dal suono dei chip del VGM, con il suo loop (sezione 10).

**WAV**: **Project ▸ Export ▸ WAV...** (e il bottone **WAV...** della finestra Export sul desktop) salva il brano corrente come lo suona
l'editor, una volta, fino a dove ricomincia o si ferma: 16 bit stereo a 44100 Hz. Dal VGM Editor, **Export...** salva anche il WAV del VGM.

- **4 bit** (compresso): 9 byte ogni 16 campioni, poco più di metà degli 8 bit; circa 1 MB ogni 2 minuti e mezzo. Si sente un po' di
  rumore: in Chequered Flag lo copre il motore, ed è stato approvato all'ascolto. Per un brano che si ascolta da solo, o un gioco
  quieto, provare anche gli **8 bit** prima di decidere, e giudicare sul brano intero, sopra il resto del gioco.
- **Il loop**: un brano che torna all'inizio (o salta indietro con 0B) ricomincia da lì, senza scatto (gli ultimi 200 campioni sfumano
  in quelli prima del punto di ritorno). Un brano che si ferma (0F FE) suona una volta, con le code delle note. Uno che non fa né
  l'una né l'altra cosa entro 10 minuti viene tagliato lì. Il report dice che cosa ha trovato.
- **Il volume**: i campioni sono stirati sugli 8 bit dal picco del brano; il report dice il volume di Paula che rende il livello
  originale (64 x picco). Il gioco può usarne un altro, per stare in equilibrio con i suoi effetti (in Chequered Flag si è
  misurato contro MAME).

**Da riga di comando**:

```
ilarender stream brano.ilmd brano.ilastream [4|8]          # un brano (ogni formato che IlaMED legge; ILA_SONG=n per un altro brano del progetto)
ilarender stream brano.vgm brano.ilastream [4|8]           # un VGM: il suono dei chip, con il loop scritto nel VGM
ilarender stream brano.spc brano.ilastream [4|8]           # un SPC: il chip SNES, fino al punto in cui la musica ricomincia
ilarender wav brano.ilmd brano.wav                         # lo stesso WAV di Export > WAV (anche da un VGM, come Export... del VGM Editor)
ilarender stream mame.wav brano.ilastream 4 inizio loop fine   # un WAV a 16 bit (una registrazione di MAME): secondi; loop -1 = nessuno, fine 0 = fino in fondo
ilarender streamplay brano.ilastream prova.wav [giri]      # quello che suona il player, a 10981 Hz, con il loop ripetuto (2 giri)
ilarender speech voce.wav voce.ilastream [4|8] [Hz] [byte]  # parlato: mono, una volta sola (sotto); di serie 4 bit, 8007 Hz, pezzi di 4 KB
```

Per catturare un brano da MAME, un comando sonoro alla volta e con il punto di loop esatto, vedi `docs/CONVERSIONI.md` (2h).

**Il player** (cartella `player/`, vedi `player/README.md`): `ils.c` in C e `ils_play.s` in assembler 68020, che fanno la stessa cosa
(una prova li confronta). Il gioco chiama `ils_fill` a ritmo fisso (un interrupt di vertical blank, un timer), e Paula suona i due
anelli da sola. Se il file sta tutto in memoria basta questo. Se no il gioco tiene in memoria la sola intestazione e il player prende
i pezzi da **4 slot** che riempie il lettore (`ils_read.c`), chiamato una volta per frame dal programma principale: su AmigaOS
legge con pacchetti DOS senza aspettare (`ils_dos.c`). Se un pezzo non è ancora arrivato il brano **aspetta** in silenzio, non salta;
il contatore `waits` lo dice. Per leggere dal disco **il sistema deve girare accanto al gioco** (niente Forbid, gli interrupt del disco
lasciati al sistema): come si fa è nel README del player. `example_stream.c` suona un file dalla memoria o dal disco.

### Caricare altro e far parlare mentre la musica suona

**Caricare i file del gioco mentre il brano arriva dal disco.** Il gioco non legge più da sé: dà i suoi caricamenti (un file, un
pezzo di file, verso un buffer suo) al **disco condiviso** del player (`IlsDisk`, `ils_load_begin`), che lo chiama una volta per frame
al posto del lettore. Il disco fa **una lettura alla volta**: prima i pezzi di uno stream che ha uno slot libero, poi un **pezzo**
del caricamento (16 KB di serie, si sceglie). Così il brano non resta mai senza: gli manca al massimo il tempo di un pezzo del gioco,
mentre ne ha circa 4 s già letti. Il gioco guarda `state` (in corso, arrivato, fallito) e può mettere in coda più caricamenti o
annullarne uno.

**Parlato su un canale libero.** Una voce (una frase, un annuncio) si prepara da un WAV con **Export ▸ Speech from a WAV...** (chiede il WAV, 4 o 8 bit e dove salvare, poi mostra il resoconto) o con `ilarender speech`: un file `.ilastream`
**mono**, a una frequenza più bassa (di serie 8007 Hz, a 4 bit: 4,4 KB al secondo), in pezzi piccoli (4 KB), suonato **una volta**.
`ilarender streamplay voce.ilastream prova.wav` la fa sentire come la suona il player. Il gioco la suona con un **secondo player**
sui canali liberi, avviato con una chiamata sua quando serve (`ils_start`) mentre la musica suona già, e la voce **finisce da sola**.
Con i due canali liberi (2 e 3) sullo stesso anello la voce esce **al centro**; con uno solo esce da un lato, perché Paula ha due canali
a sinistra e due a destra. Musica, voce e caricamenti del gioco passano dallo stesso disco condiviso, a turno. I file mono sono la
versione 2 del formato: i player fino alla 0.68 non li suonano.

**Quanto ci sta** (dettagli nel README del player): la musica chiede 12,1 KB al secondo a 4 bit (21,4 a 8), la voce 4,4. In una
prova sul PC, con un disco **simulato** da 400 KB/s (circa quello misurato nel port di Chequered Flag), musica, voce quasi continua e
caricamento insieme: il gioco carica a circa 250 KB/s, e musica e voce non aspettano mai; una frase parte 3 frame dopo la chiamata
(fino a 8 con pezzi del gioco da 64 KB). Da un disco simulato come un floppy (20 KB/s) la musica a 4 bit prende quasi tutto, e con la
voce non resta niente per il gioco: lì musica e voce vanno tenute in memoria. Non è ancora stato provato su un Amiga.

**Verifiche** (`make test`): un brano inventato (accordi, rumore, un'onda quadra al massimo) scritto a 4 e 8 bit, riletto (ogni
campione dentro gli 8 bit, lo stato del decoder al loop giusto) e suonato dal player C con una Paula simulata: dalla memoria, dal disco
con letture subito o lente, e con un nuovo brano avviato mentre gli slot sono pieni di quello vecchio. Il player 68020 è identico al C,
fill per fill, sotto vamos, anche sulla voce mono. Il parlato da solo (scritto, riletto, suonato dalla memoria e dal disco) e
musica, voce e caricamenti insieme sul disco simulato (byte caricati identici, nessuna attesa dopo l'avvio). **Sull'A1200 vero** (23-12-2026) `example_stream` ha suonato dal disco un brano di SRW4 a 4 e a 8 bit,
alla velocità giusta, senza letture fallite; poi lo stesso brano con una frase ripetuta sui canali 3 e 2 (sentita al centro) e, insieme,
un file da 1,5 MB ricaricato di continuo a 2274 KB/s: nessuna lettura fallita, la voce parte 3 vblank dopo la chiamata. Attenzione: con il sistema acceso il vertical blank non è sempre a 50 Hz (sull'A1200 con
FamiOS arrivava a 57-70 Hz), e il player va informato del tempo vero fra due chiamate: come si fa è nel README del player.
La lettura dal disco mentre il gioco gira è stata misurata anche nel port di Chequered Flag, con il suo codice in assembler.
