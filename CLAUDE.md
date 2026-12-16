# IlaMED: note per chi ci lavora con Claude

- **Prima di ogni conversione (VGM, SID, moduli per i giochi) o modifica a `core/vgm/`, leggere `docs/CONVERSIONI.md`** e seguirne
  ricetta e controlli. Le lezioni nuove si aggiungono lì, nello stesso commit.
- Un difetto segnalato a un certo minuto si guarda prima di tutto a quel minuto: `tools/premix/check.py look`.
- Si giudica il suono della macchina (`ilarender a500` / `ilbplay`), su tutto il brano; decide l'orecchio dell'utente.
- File approvati all'ascolto: non sovrascriverli, versioni nuove con nomi nuovi.
- Ogni funzione nuova va nel manuale (`docs/MANUAL.md`, in italiano). Tutte le finestre sono ridimensionabili.
- Mai committare dati delle ROM: VGM, campioni, moduli convertiti, WAV (stanno in `build/`).
- Prima di consegnare: `make test` e le build `linux windows amiga famios` senza avvisi.
- La versione FamiOS ha l'agent (Ask Agent) disattivato: il rilievo `[ask-agent]` del controllo di conformità è voluto, si
  ignora (gli altri no).
