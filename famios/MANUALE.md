# IlaMED per FamiOS – cosa cambia per chi lo usa

Questa è la versione FamiOS di IlaMED. Il motore è lo stesso delle versioni AmigaOS, Linux e Windows: player, mixer
e formati dei file. Quindi un brano suona e si salva allo stesso modo. Cambia il "guscio", che è quello comune a
tutti i programmi FamiOS: menu, tasti, aspetto, finestre e richieste. Il resto del manuale (`docs/MANUAL.md`) vale
anche qui, salvo quanto scritto sotto.

**Stato**: provato su FamiOS, in emulazione e su un Amiga 1200 con PiStorm; cosa è stato provato è scritto in `NOTES.md`.

## Requisiti

- **FamiOS su scheda grafica (RTG)** e una **FPU**: 68040 o 68060 con la loro FPU, oppure PiStorm con Emu68.
- Su FamiOS Classic, o su un 68LC040/68LC060 senza FPU, IlaMED dice perché non può partire e si chiude.

## Avvio

```
IlaMED [file] [SCREEN=WB|OWN|nome] [PAULA]
```

- `file`: un progetto `.ilmd`, un modulo OctaMED (MMD0-MMD3) o ProTracker. Un sample WAV o 8SVX finisce nello
  strumento corrente.
- **Schermo**: IlaMED apre uno **schermo suo**, uguale a quello di FamiOS per dimensioni e colori. Per tenerlo invece sul
  Workbench si aggiunge all'icona il tooltype `SCREEN=WB` (Workbench: *Icone → Informazioni*), oppure si avvia con
  `IlaMED SCREEN=WB`. Vale anche il nome di uno schermo pubblico; l'argomento vince sul tooltype.
- `PAULA`: l'audio va direttamente su Paula, senza AHI.
- `IlaMED -h` stampa l'aiuto.
- Se IlaMED è già aperto, quello in esecuzione viene in primo piano e apre il file. Prima chiede di salvare, se ci
  sono modifiche.
- Non ci sono più `ASKMODE`, `NOAUDIO`, `LOG=`, `SNAPSHOT=`, `QUIT`.

## Il pannello e le finestre

Il programma è disposto come la versione Amiga: in alto a sinistra la **finestra principale** con il pannello, sotto il
**Block Editor**, e una finestra per ognuna delle altre parti. Ogni finestra si sposta e si ridimensiona da sola; posizione,
dimensioni e finestre aperte si ricordano per la volta dopo (tranne le tre della conversione VGM, che si riaprono dal VGM Editor).
Le finestre si attaccano tra loro e ai bordi come calamite (con **Maiuscole** premuto restano libere), due finestre attaccate si
ridimensionano insieme dal gadget di ridimensionamento, **View ▸ Fit to screen** (This window / All windows) le allarga nello
spazio libero, e all'uscita un gadget di ridimensionamento fuori dallo schermo fa chiedere se salvare quella finestra
(sezione 3 di `docs/MANUAL.md`).

| Finestra | Tasto | Amiga |
|---|---|---|
| Block Editor | Ctrl+1 | Amiga-2 |
| Sequence & Blocks | Ctrl+2 | Amiga-6 |
| Instruments | Ctrl+3 | Amiga-3 |
| Mixer | Ctrl+4 | Amiga-7 |
| VGM Editor | Ctrl+5 | Amiga-5 |
| Sample Editor | Ctrl+6 | Amiga-8 |
| Synth Editor | Ctrl+7 | Amiga-9 |
| MIDI | Ctrl+8 | Amiga-0 |
| Chip Sample Lab | Ctrl+9 | Amiga-4 |
| VGM to module | – (**To module...** nel VGM Editor) | – |
| Compact module | – (**Compact...** in VGM to module) | – |
| Instrument fine tune | – (**Instrument fine tune** in VGM to module) | – |

Il tasto apre la finestra o la porta davanti. Le voci del menu **View** hanno la spunta quando la finestra è aperta:
sceglierle la apre o la chiude. **Ctrl+W** e il gadget di chiusura chiudono solo la finestra in cui si è; nella finestra principale
chiudono il programma. I tasti dell'editor valgono anche quando è attiva la finestra principale, e il tasto destro del mouse
dà gli stessi menu in tutte le finestre.

Una nota suonata con i tasti (o da MIDI) **suona tutta**, o va avanti nel suo loop se ne ha uno, anche quando il tasto viene
lasciato. La fermano **Stop** (tasto del pannello, menu Play, F9) o il **tasto destro del mouse**: finché una nota suona, il
tasto destro la ferma in ogni finestra invece di aprire i menu, che tornano appena il suono è finito (sulla forma d'onda del
Sample Editor e di Instrument fine tune il tasto destro resta la fine del loop). Con **Settings ▸ Keys play like a synth**
acceso la nota si ferma appena il tasto è lasciato, come prima.

Il **pannello** ha, una riga per parte:

| Riga | Contenuto |
|---|---|
| Trasporto | Play Song, Cont Song, Stop, Play Block, Cont Block (un quarto più grandi degli altri tasti); sotto **Edit**, Oct, Step, **Filter** |
| Song | nome, Trks, BPM, TPL, LPB |
| Block | `<` `>`, New, Del, Rows, Trks (le tracce del blocco), Name |
| Seq | `<` `>`, Blk (il blocco di quella posizione), Ins, Del |
| Instr | `<` `>`, nome, Instruments... |
| File | Load, Save, Save As, Export MOD, Block Editor, Chip Lab, VGM |

I valori nei riquadri scuri si cambiano **cliccandoli**: si scrive il numero o il nome e si preme Invio (Esc annulla). Fermando il puntatore
su una voce compare la spiegazione. Gli stessi valori, e gli altri, stanno anche nei **pannelli dei parametri** di FamiOS:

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
| Chiudi la finestra | – | Ctrl+W |
| Esci | Amiga-Q | Ctrl+Q |
| Annulla / Ripeti | – | **Ctrl+Z / Ctrl+Y** |
| Taglia / copia la traccia | Amiga-X / Amiga-C | Ctrl+X / Ctrl+C |
| Taglia / copia il blocco | Shift+Amiga-X / C | **Ctrl+Shift+X / Ctrl+Shift+C** |
| Incolla | Amiga-V | Ctrl+V |
| Export MOD | Amiga-E | Ctrl+E |
| Export OctaMED (MMD3 / MMD2 / MMD1) | – | – (menu File, "Export ▸ OctaMED module...") |
| Import VGM files as songs | – | – (menu File, "Import VGM files as songs...": fino a 64 VGM/VGZ, Shift-clic nel requester; ognuno diventa un brano del progetto, strumenti condivisi dove il suono è lo stesso) |
| Menu da tastiera | – | F10 |

I tasti dell'editor sono quelli di OctaMED: note, Del, Backspace, Return, frecce, F1–F9, Spazio, Tab. Vedi la
sezione 6 del manuale.

## Novità

- **Più brani in un progetto**: menu Song > Next song / Previous song / Add a song / Remove this song. Quale brano è aperto è scritto nel
  titolo della finestra principale (`song 2/3`); gli strumenti sono di tutti i brani. Cambiando brano la riproduzione si ferma e Annulla riparte da zero.
- **Annulla e Ripeti** per tutto il brano: note, blocchi, sequenza, impostazioni, mixer, nomi, sample caricati o
  cancellati. Prima c'era solo nel Sample Editor.
- **Appunti condivisi**: una traccia o un blocco copiati diventano testo, con la riga `IlaMED cells`. Si possono
  incollare in un editor di testo e reincollare da lì. Un testo che non è di IlaMED viene rifiutato, con un messaggio.
- **Suoni sugli appunti condivisi**: nel Sample Editor Cut e Copy (bottoni, o Edit > Cut / Copy / Paste e Amiga+X, C, V
  quando la finestra dei sample è quella in uso) mettono la selezione sugli appunti di tutto l'Amiga in due forme
  insieme: **AIFF a 16 bit**, che i programmi FamiOS (FamiSoundDesign) prendono interi, e **8SVX a 8 bit**, che legge
  ogni programma di suono Amiga. Paste prende il suono migliore che trova: AIFF, poi 8SVX, poi il primo file di suono
  (WAV, AIFF, 8SVX) copiato in FamiFiles. Un suono con un'altra frequenza viene ricampionato alla frequenza del sample,
  così l'altezza resta giusta; in uno strumento vuoto arriva con la sua frequenza. Se gli appunti non hanno un suono,
  Paste lo dice e non cambia nulla.
- **Trascinare un file** sulla finestra: un brano viene aperto, un sample va nello strumento corrente.
- I nomi di **blocchi** e **strumenti** si rinominano nella lista: secondo clic lento sul nome, oppure F2.
- **Solo**, nel Mixer, serve solo per ascoltare. Le tracce in mute del brano restano quelle salvate. Salvando, il solo
  viene spento.
- **Settings**:
  - **Mixing quality**: Nearest, Linear, Cubic, Sinc.
  - **Editor letters**: piccole (topaz 8), medie o grandi (FamiMono).
  - **Sound through Paula only**: vale subito (ferma il play e riapre l'uscita audio).
  - **Amiga audio filter**: accende o spegne il filtro passa-basso dell'Amiga (il bit del LED); la scelta si ricorda e all'uscita il filtro torna com'era all'avvio.
  - **Keys play like a synth**: spento (all'inizio), la nota di un tasto suona tutta o nel suo loop fino a Stop o al tasto destro; acceso, si ferma quando il tasto è lasciato.
  - Le scelte restano tra un avvio e l'altro.
- Un modulo MED o MOD aperto viene salvato come `.ilmd`: Salva propone il nome accanto al modulo.

**Export MOD** ha il formato **One row per tick** (fino a 4 tracce), che tiene tutti i suoni e i volumi di un modulo compatto;
se l'export normale ne perderebbe, il programma lo dice prima e lo propone. Vedi la sezione 12 di `docs/MANUAL.md`.

**Export ▸ ILBK for games...** salva tutti i brani del progetto nel formato del player per i giochi e mostra il report (sezione 22).

Le esportazioni stanno nel sottomenu **File ▸ Export**: **WAV...** (il brano corrente come lo suona l'editor, 16 bit a 44100 Hz),
**Stream, 4 bits...** e **Stream, 8 bits...** (il brano corrente già mixato in due canali, `.ilastream`, per il player che lo legge
dalla memoria o dal disco mentre suona: sezione 22b di `docs/MANUAL.md`), **Speech from a WAV...** (una voce da un WAV, a 4 o 8
bit, come `.ilastream` mono che il gioco suona sui canali liberi mentre va la musica), **ProTracker MOD...**, **OctaMED module...**, **ILBK for
games...**. Nella vista VGM, **Export...** salva il suono dei chip del VGM come WAV o come stream, con la finestra di avanzamento: il suo **Stop** interrompe l'export e non scrive niente. Nelle conversioni (To module..., Compact..., SPC) lo **Stop** non può fermare il calcolo, che arriva in fondo: il risultato però viene scartato e il brano resta com'era.

## Sample Editor

La finestra **Sample Editor** (Ctrl+6) mostra la forma d'onda dello strumento scelto. Si trascina col mouse per scegliere un
intervallo (Maiusc+clic lo allunga); la rotella (nel punto del puntatore) e Zoom +, Zoom -, Zoom all, Zoom range cambiano
lo zoom, la barra sotto la forma d'onda scorre la parte ingrandita.
Senza intervallo le operazioni valgono per tutto il sample. Pulsanti: Play, Play range, Stop, Cut, Copy, Paste,
Delete (anche il tasto Canc), Crop, Reverse, Normalize, Fade in, Fade out, Silence, DC fix, Loop = range, Loop off,
Find loop (cerca da solo un loop che si chiude senza clic), Loop... (inizio e lunghezza del loop, in frame), Gain... (0-400 %),
Resample..., To 8 bits, Instr -/+. Ogni modifica è un passo di Annulla/Ripeti del programma.

Con **Loop play** acceso, Play suona il sample in continuazione (il suo loop, o tutto il sample se non ne ha), come in Audacity:
i due segni del loop (le linee col quadratino in alto) si trascinano col mouse sulla forma d'onda e il suono li segue mentre
si spostano; anche Find loop, Loop... e Loop off si sentono subito. Una linea mostra il punto che sta suonando. Il
trascinamento di un segno è un solo passo di Annulla.

Il loop si imposta anche così (sempre sentito subito, ogni volta un passo di Annulla):

| Comando | Cosa fa |
|---|---|
| **Ctrl + clic** sinistro sulla forma d'onda | l'inizio del loop in quel punto (il trascinamento semplice resta la scelta dell'intervallo) |
| clic **destro** sulla forma d'onda | la fine del loop in quel punto (sopra la forma d'onda il tasto destro non apre i menu) |
| **Sinistra / Destra** | l'inizio del loop un frame indietro / avanti |
| **Maiusc + Sinistra / Destra** | la fine del loop un frame indietro / avanti |
| con **Ctrl** (anche con Maiusc) | il punto salta al passaggio per lo zero in salita precedente / successivo |

Un tasto tenuto premuto è un solo passo di Annulla. Se il sample non ha loop, il primo punto messo crea il loop (da quel
punto alla fine, o dall'inizio a quel punto).

## Synth Editor

La finestra **Synth Editor** (Ctrl+7) modifica gli strumenti synth e hybrid di OctaMED. I pulsanti Sample, Synth, Hybrid cambiano il
tipo dello strumento. A sinistra la forma d'onda, che si disegna col mouse; a destra lo script, volume e forma d'onda
affiancati, un byte per riga. Con **Edit** acceso i tasti modificano lo script (Su/Giù, Sinistra/Destra, Tab, cifre esadecimali
per i livelli, lettere per i comandi, Invio inserisce, Canc cancella); spento, i tasti delle note suonano lo strumento.
Pulsanti: Speeds..., Wave -/+, Length..., Add wave, Copy wave, Del wave, i preset (Sine, Saw, Ramp, Square, Triangle,
Noise, Clear), Instr -/+. Ogni modifica è un passo di Annulla/Ripeti.

## Chip Sample Lab

La finestra **Chip Sample Lab** (Ctrl+9) crea strumenti dai chip delle schede arcade (FM, PSG, wavetable; per i chip PCM c'è
il codec). Chip - / Chip + scelgono il chip (con la sua patch di partenza), Clock... il clock. Le celle dei parametri si
cambiano trascinando su e giù, con la rotella o con le frecce (Maiusc: passi di 8); per l'FM c'è la tabella degli
operatori, per WSG e SCC la forma d'onda di 32 passi, per PSG e wavetable le macro di volume e arpeggio, che si
disegnano col mouse. In quella finestra i tasti delle note suonano la patch dal vivo, a più voci.
**Render > Instr** (**Codec** sui chip PCM) mette il risultato nello strumento scelto, con Note -/+ e Render settings...
(durata, rilascio, frequenza) che dicono come; è un passo di Annulla. Get instr prende la patch dello strumento, Default
quella di partenza del chip, Load patch... e Save patch... (.ilpatch, .tfi per l'FM a 4 operatori) i file. ROM waves...
chiede lo zip di MAME di un gioco Namco (Pac-Man, Galaga, Mappy...) e ne mette le 8 onde del WSG in strumenti chip,
negli strumenti vuoti da quello scelto in avanti (ognuno un passo di Annulla; `docs/MANUAL.md` sezione 9). Il nome
della patch non si modifica qui: lo strumento prende il nome del chip, si rinomina nella finestra Instruments. La patch in
corso di modifica non fa parte di Annulla.

## Plugin

I plugin `.ilp` sono quelli della versione Amiga (`docs/PLUGINS.md`, stessa API): si mettono in `PROGDIR:plugins/`, si
caricano all'avvio e ognuno ha una voce nel menu **Plugins**. Il MIDI però è quello di FamiOS (`core_midi`): un plugin che
porta un driver MIDI, come `camdmidi.ilp`, non viene caricato, per non aprire due volte `camd.library`.

## MIDI

Il MIDI passa per `camd.library` (qualunque driver CAMD: interfacce seriali, USB MIDI, schede audio), con la parte
condivisa di FamiOS, `core_midi`. Senza `camd.library` il programma funziona come prima e gli strumenti MIDI restano muti;
la riga in fondo alla finestra MIDI dice perché. I cluster sono i soliti `in.0` e `out.0`, a meno che le variabili globali
`IlaMED.MidiIn` e `IlaMED.MidiOut` (`SetEnv`) ne nominino altri: si può collegare un cluster di un altro programma, o
l'uscita all'ingresso, senza apparecchi.

La finestra **MIDI** (Ctrl+8) ha: Input Active, Read Volume, Read Key-Up's, Send Out Input, Kill: Bx 7B 00, Input channel...,
Reset pitch, MIDI reset; il canale, il preset e i flag MIDI dello strumento scelto (Instr channel..., Instr preset..., No
note off, Ext preset); i comandi controller 31-3F (Ctl type, Ctl number...); i messaggi inviati dai comandi 10xx (Msg
load..., Msg save..., Msg rename, Msg delete, Msg send). Controller e messaggi non fanno parte di Annulla: le modifiche
segnano il brano come modificato e cancellare un messaggio chiede conferma. Le opzioni MIDI non si ricordano tra una sessione
e l'altra.

## Musica SNES e VGM

Aprendo un file `.spc` (musica SNES) IlaMED lo converte in un brano. Aprendo un `.vgm` o `.vgz` lo carica nella finestra **VGM Editor** (Ctrl+5).

**Eventi**: l'elenco dei comandi del VGM (tempo, chip, registro, valore, canale, significato), filtrabile per chip e
canale. Si può ascoltare (Play, Play here, Play A-B; Spazio avvia e ferma), con la lista che segue e i canali del chip
silenziabili; si possono cambiare il valore (Value..., Sinistra/Destra), silenziare, duplicare o cancellare gli
eventi, marcare un intervallo A-B, mettere il punto di loop, salvare il VGM (Save VGM...). Annulla e Ripeti, quando
l'ultima finestra usata è una di quelle del VGM, agiscono su queste modifiche. Il VGM modificato resta nel progetto `.ilmd`.

**To module...** apre la finestra della conversione, **VGM to module**: i canali da usare (clic per sceglierli), Row and rate... (lunghezza
della riga e frequenza dei sample), A-B only, Detect, **Instrument fine tune** (gli strumenti della conversione uno per uno prima di importarli, con loop play, Find loop, Resample, Delete e Commit; sezione «Instrument fine tune» di `docs/MANUAL.md`), e poi:

- **Convert**: converte in brano;
- **Assisted conversion**: dice cosa userebbe (tempo, speed, pattern, dimensione), lascia correggere i valori in un
  pannello, poi converte e salva il `.mod` dove si sceglie.

La conversione richiede tempo. Salva conserva il risultato come progetto `.ilmd` (per i VGM, insieme al VGM).

**Instrument fine tune** converte come Convert (stesse scelte, con la barra di avanzamento) ma non tocca il brano: apre la
finestra **Instrument fine tune** con gli strumenti che la conversione ha deciso di importare, uno alla volta (numero, nome,
frame, frequenza, loop, e la forma d'onda con la barra di scorrimento sotto). Pulsanti: Play e Stop (anche **Spazio**; con
**Loop play** acceso il suono va avanti in continuazione e segue il loop mentre lo si cambia), Find loop, No loop, Loop... (inizio
e lunghezza), Zoom +, Zoom -, Zoom all (anche la rotella, nel punto del puntatore), Resample... (lo rifà dal VGM alla frequenza
scelta), Delete (non verrà importato; anche Canc), **< Previous** e **Next >** (anche le frecce Su e Giù). Sulla forma d'onda:
clic **sinistro** = inizio del loop in quel punto (tenendo premuto lo si trascina), clic **destro** = fine del loop, e i due segni
si trascinano; **Sinistra / Destra** spostano l'inizio di un frame, con **Maiusc** la fine, con **Ctrl** al passaggio per lo zero
in salita. I tasti del pianoforte suonano lo strumento mostrato. Ogni pulsante che non può fare niente lo dice nella riga in
fondo. **Import instruments only** acceso: Commit
mette solo gli strumenti negli slot vuoti del brano aperto (un solo passo di Annulla; il VGM resta copiato nel progetto solo
con Keep VGM = Copied, per un SID o un VGM modificato); spento:
Commit mette l'intero modulo al posto del brano, come Convert (chiedendo prima se ci sono modifiche non salvate). **Cancel** o
la chiusura della finestra buttano via la conversione.

Nelle opzioni della conversione il campo **OKI phrases** dice quanto può durare un sample fatto da una frase dell'OKIM6295:
*30 s* (di norma: B.Rap Boys suona la musica come frasi di 15-17 secondi, ma il modulo pesa 1,5 MB) o *10 s* (modulo più
piccolo, le frasi lunghe si interrompono). La qualità Compact e il modulo compatto usano sempre 10 secondi.

Nel Mixer la casella **E** manda la traccia all'echo. Scegliendo l'echo **SNES** in Song > Mix settings...,
un secondo pannello chiede Level e Feedback.

La ROM del DSP QSound (quella di MAME, non inclusa) si cerca come nelle altre versioni: `PROGDIR:roms/qsound.zip`,
`PROGDIR:roms/dl-1425.bin`, `PROGDIR:qsound.zip`, `PROGDIR:dl-1425.bin`. Nel VGM Editor la riga delle informazioni dice
se è stata trovata.

## Cosa non c'è in questa versione

- Screen mode e Screen font: lo schermo e i caratteri sono quelli di FamiOS.
- L'assistente di FamiOS (*Ask Agent*): IlaMED non lo usa.
- L'apertura di un progetto dalla sua icona sul Workbench.
