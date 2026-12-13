# IlaMED per FamiOS – cosa cambia per chi lo usa

Questa è la versione FamiOS di IlaMED. Il motore è lo stesso delle versioni AmigaOS, Linux e Windows: player, mixer
e formati dei file. Quindi un brano suona e si salva allo stesso modo. Cambia il "guscio", che è quello comune a
tutti i programmi FamiOS: menu, tasti, aspetto, finestre e richieste. Il resto del manuale (`docs/MANUAL.md`) vale
anche qui, salvo quanto scritto sotto.

**Stato**: il programma è compilato e ha superato il controllo del contratto FamiOS, ma **non è mai stato provato**
né su FamiOS, né su WinUAE, né su un Amiga vero (vedi `NOTES.md`).

## Requisiti

- **FamiOS su scheda grafica (RTG)** e una **FPU**: 68040 o 68060 con la loro FPU, oppure PiStorm con Emu68.
- Su FamiOS Classic, o su un 68LC040/68LC060 senza FPU, IlaMED dice perché non può partire e si chiude.

## Avvio

```
IlaMED [file] [SCREEN=WB|OWN|nome] [PAULA]
```

- `file`: un progetto `.ilmd`, un modulo OctaMED (MMD0-MMD3) o ProTracker. Un sample WAV o 8SVX finisce nello
  strumento corrente.
- `PAULA`: l'audio va direttamente su Paula, senza AHI.
- `IlaMED -h` stampa l'aiuto.
- Se IlaMED è già aperto, quello in esecuzione viene in primo piano e apre il file. Prima chiede di salvare, se ci
  sono modifiche.
- Non ci sono più `ASKMODE`, `NOAUDIO`, `LOG=`, `SNAPSHOT=`, `QUIT`: lo schermo lo sceglie FamiOS.

## Una finestra, nove viste

Le finestre della versione Amiga diventano **viste** della stessa finestra:

| Vista | Tasto | Prima |
|---|---|---|
| Block editor | Ctrl+1 | Amiga-2 |
| Sequence and blocks | Ctrl+2 | Amiga-6 |
| Instruments | Ctrl+3 | Amiga-3 |
| Mixer | Ctrl+4 | Amiga-7 |
| VGM | Ctrl+5 | Amiga-5 |
| Sample Editor | Ctrl+6 | Amiga-8 |
| Synth Editor | Ctrl+7 | Amiga-9 |
| MIDI | Ctrl+8 | Amiga-0 |
| Chip Sample Lab | Ctrl+9 | Amiga-4 |

Le viste si scelgono anche dal menu **View** e con le ultime nove icone della barra.

Sotto la barra c'è la **riga del brano**: nome, tempo, blocco, posizione, ottava/step, strumento. Ogni parte si può
cliccare:

| Parte | Clic |
|---|---|
| Nome | Lo rinomina lì dove è scritto. |
| Tempo | Apre le impostazioni del brano. |
| Blocco | Apre il numero di righe. |
| Posizione | Va alla sequenza. |
| Strumento | Va agli strumenti. |

Il pannello principale con i suoi campi numerici non c'è più. I valori si cambiano nei **pannelli dei parametri**
di FamiOS, uno slider con il numero accanto:

- **Song ▸ Song settings...**: Tracks, BPM, TPL, LPB.
- **Song ▸ Mix settings...**: eco, profondità, ritardo, separazione, OctaMED mix, Halve.
- **Song ▸ Block rows and tracks...**: le righe del blocco e le sue tracce (da 1 a quelle del brano; l'editor mostra solo quelle, le altre non si salvano).
- **Instrument ▸ Instrument settings...**: volume, transpose, finetune, C-2 Hz, loop.

## Tasti che cambiano

Le scorciatoie sono **Ctrl+tasto**; Amiga destro + tasto fa lo stesso.

| Azione | Prima (Amiga) | Ora |
|---|---|---|
| Apri (Load) | Amiga-O | Ctrl+O (File ▸ Open...) |
| Salva con nome | Amiga-A | **Ctrl+Shift+S** (File ▸ Save as...) |
| Chiudi | – | Ctrl+W |
| Esci | Amiga-Q | Ctrl+Q |
| Annulla / Ripeti | – | **Ctrl+Z / Ctrl+Y** |
| Taglia / copia la traccia | Amiga-X / Amiga-C | Ctrl+X / Ctrl+C |
| Taglia / copia il blocco | Shift+Amiga-X / C | **Ctrl+Shift+X / Ctrl+Shift+C** |
| Incolla | Amiga-V | Ctrl+V |
| Export MOD | Amiga-E | Ctrl+E |
| Export OctaMED (MMD3 / MMD2 / MMD1) | – | – (menu File, "Export OctaMED module...") |
| Import VGM files as songs | – | – (menu File, "Import VGM files as songs...": fino a 64 VGM/VGZ, Shift-clic nel requester; ognuno diventa un brano del progetto, strumenti condivisi dove il suono è lo stesso) |
| Menu da tastiera | – | F10 |

I tasti dell'editor sono quelli di OctaMED: note, Del, Backspace, Return, frecce, F1–F9, Spazio, Tab. Vedi la
sezione 6 del manuale.

## Novità

- **Più brani in un progetto**: menu Song > Next song / Previous song / Add a song / Remove this song. Il brano aperto è nella riga
  in alto (`2/3 "Nome"`); gli strumenti sono di tutti i brani. Cambiando brano la riproduzione si ferma e Annulla riparte da zero.
- **Annulla e Ripeti** per tutto il brano: note, blocchi, sequenza, impostazioni, mixer, nomi, sample caricati o
  cancellati. Prima c'era solo nel Sample Editor.
- **Appunti condivisi**: una traccia o un blocco copiati diventano testo, con la riga `IlaMED cells`. Si possono
  incollare in un editor di testo e reincollare da lì. Un testo che non è di IlaMED viene rifiutato, con un messaggio.
- **Trascinare un file** sulla finestra: un brano viene aperto, un sample va nello strumento corrente.
- I nomi di **blocchi** e **strumenti** si rinominano nella lista: secondo clic lento sul nome, oppure F2.
- **Solo**, nel Mixer, serve solo per ascoltare. Le tracce in mute del brano restano quelle salvate. Salvando, il solo
  viene spento.
- **Settings**:
  - **Mixing quality**: Nearest, Linear, Cubic, Sinc.
  - **Editor letters**: piccole (topaz 8), medie o grandi (FamiMono).
  - **Sound through Paula only**: vale subito (ferma il play e riapre l'uscita audio).
  - **Amiga audio filter**: accende o spegne il filtro passa-basso dell'Amiga (il bit del LED); la scelta si ricorda e all'uscita il filtro torna com'era all'avvio.
  - Le scelte restano tra un avvio e l'altro.
- Un modulo MED o MOD aperto viene salvato come `.ilmd`: Salva propone il nome accanto al modulo.

**Export MOD** ha il formato **One row per tick** (fino a 4 tracce), che tiene tutti i suoni e i volumi di un modulo compatto;
se l'export normale ne perderebbe, il programma lo dice prima e lo propone. Vedi la sezione 12 di `docs/MANUAL.md`.

**Export ILBK for games...** salva tutti i brani del progetto nel formato del player per i giochi e mostra il report (sezione 22).

## Sample Editor

La vista **Sample** (Ctrl+6) mostra la forma d'onda dello strumento scelto. Si trascina col mouse per scegliere un
intervallo (Maiusc+clic lo allunga); la rotella e Zoom in/out/all/range cambiano lo zoom, la barra sotto scorre.
Senza intervallo le operazioni valgono per tutto il sample. Pulsanti: Play, Play range, Stop, Cut, Copy, Paste,
Delete (anche il tasto Canc), Crop, Reverse, Normalize, Fade in, Fade out, Silence, DC fix, Loop = range, Loop off,
Gain... (0-400 %), Resample..., To 8 bits, Instr -/+. Ogni modifica è un passo di Annulla/Ripeti del programma.

## Synth Editor

La vista **Synth** (Ctrl+7) modifica gli strumenti synth e hybrid di OctaMED. I pulsanti Sample, Synth, Hybrid cambiano il
tipo dello strumento. A sinistra la forma d'onda, che si disegna col mouse; a destra lo script, volume e forma d'onda
affiancati, un byte per riga. Con **Edit** acceso i tasti modificano lo script (Su/Giù, Sinistra/Destra, Tab, cifre esadecimali
per i livelli, lettere per i comandi, Invio inserisce, Canc cancella); spento, i tasti delle note suonano lo strumento.
Pulsanti: Speeds..., Wave -/+, Length..., Add wave, Copy wave, Del wave, i preset (Sine, Saw, Ramp, Square, Triangle,
Noise, Clear), Instr -/+. Ogni modifica è un passo di Annulla/Ripeti.

## Chip Sample Lab

La vista **Chip Sample Lab** (Ctrl+9) crea strumenti dai chip delle schede arcade (FM, PSG, wavetable; per i chip PCM c'è
il codec). Chip - / Chip + scelgono il chip (con la sua patch di partenza), Clock... il clock. Le celle dei parametri si
cambiano trascinando su e giù, con la rotella o con le frecce (Maiusc: passi di 8); per l'FM c'è la tabella degli
operatori, per WSG e SCC la forma d'onda di 32 passi, per PSG e wavetable le macro di volume e arpeggio, che si
disegnano col mouse. Mentre la vista è aperta i tasti delle note suonano la patch dal vivo, a più voci.
**Render > Instr** (**Codec** sui chip PCM) mette il risultato nello strumento scelto, con Note -/+ e Render settings...
(durata, rilascio, frequenza) che dicono come; è un passo di Annulla. Get instr prende la patch dello strumento, Default
quella di partenza del chip, Load patch... e Save patch... (.ilpatch, .tfi per l'FM a 4 operatori) i file. Il nome
della patch non si modifica qui: lo strumento prende il nome del chip, si rinomina nella vista Strumenti. La patch in
corso di modifica non fa parte di Annulla.

## Plugin

I plugin `.ilp` sono quelli della versione Amiga (`docs/PLUGINS.md`, stessa API): si mettono in `PROGDIR:plugins/`, si
caricano all'avvio e ognuno ha una voce nel menu **Plugins**. Il MIDI però è quello di FamiOS (`core_midi`): un plugin che
porta un driver MIDI, come `camdmidi.ilp`, non viene caricato, per non aprire due volte `camd.library`.

## MIDI

Il MIDI passa per `camd.library` (qualunque driver CAMD: interfacce seriali, USB MIDI, schede audio), con la parte
condivisa di FamiOS, `core_midi`. Senza `camd.library` il programma funziona come prima e gli strumenti MIDI restano muti;
la riga in fondo alla vista dice perché. I cluster sono i soliti `in.0` e `out.0`, a meno che le variabili globali
`IlaMED.MidiIn` e `IlaMED.MidiOut` (`SetEnv`) ne nominino altri: si può collegare un cluster di un altro programma, o
l'uscita all'ingresso, senza apparecchi.

La vista **MIDI** (Ctrl+8) ha: Input Active, Read Volume, Read Key-Up's, Send Out Input, Kill: Bx 7B 00, Input channel...,
Reset pitch, MIDI reset; il canale, il preset e i flag MIDI dello strumento scelto (Instr channel..., Instr preset..., No
note off, Ext preset); i comandi controller 31-3F (Ctl type, Ctl number...); i messaggi inviati dai comandi 10xx (Msg
load..., Msg save..., Msg rename, Msg delete, Msg send). Controller e messaggi non fanno parte di Annulla: le modifiche
segnano il brano come modificato e cancellare un messaggio chiede conferma. Le opzioni MIDI non si ricordano tra una sessione
e l'altra.

## Musica SNES e VGM

Aprendo un file `.spc` (musica SNES) IlaMED lo converte in un brano. Aprendo un `.vgm` o `.vgz` lo carica nella vista **VGM** (Ctrl+5), che ha due pagine.

**Eventi**: l'elenco dei comandi del VGM (tempo, chip, registro, valore, canale, significato), filtrabile per chip e
canale. Si può ascoltare (Play, Play here, Play A-B; Spazio avvia e ferma), con la lista che segue e i canali del chip
silenziabili; si possono cambiare il valore (Value..., Sinistra/Destra), silenziare, duplicare o cancellare gli
eventi, marcare un intervallo A-B, mettere il punto di loop, salvare il VGM (Save VGM...). Annulla e Ripeti, mentre
questa vista è aperta, agiscono su queste modifiche. Il VGM modificato resta nel progetto `.ilmd`.

**To module...** apre la pagina della conversione: i canali da usare (clic per sceglierli), Row and rate... (lunghezza
della riga e frequenza dei sample), A-B only, Detect, e poi:

- **Convert**: converte in brano;
- **Assisted conversion**: dice cosa userebbe (tempo, speed, pattern, dimensione), lascia correggere i valori in un
  pannello, poi converte e salva il `.mod` dove si sceglie.

La conversione richiede tempo. Salva conserva il risultato come progetto `.ilmd` (per i VGM, insieme al VGM).

Nel Mixer la casella **E** manda la traccia all'echo. Scegliendo l'echo **SNES** in Song > Mix settings...,
un secondo pannello chiede Level e Feedback.

La ROM del DSP QSound (quella di MAME, non inclusa) si cerca come nelle altre versioni: `PROGDIR:roms/qsound.zip`,
`PROGDIR:roms/dl-1425.bin`, `PROGDIR:qsound.zip`, `PROGDIR:dl-1425.bin`. Nella vista VGM la riga delle informazioni dice
se è stata trovata.

## Cosa non c'è in questa versione

- Il tasto **Filter**, Screen mode, Screen font, posizioni delle finestre.
- L'apertura di un progetto dalla sua icona sul Workbench.
