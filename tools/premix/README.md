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
- `ilb2mod.py`: MOD a 4 canali da un .ilb compatto, con tutti i suoni e i volumi (una riga per tick, campioni condivisi con 9xx). Era il prototipo: ora lo fa IlaMED (`core/fmt_modtick.c`, `ilarender tomod brano.ilmd out.mod tick`); lo script resta per confronto.
- `cc.sh`: il comando `compact` in C su un brano, fino al WAV del simulatore A500. `chosen.py`: ricette dei cinque brani fatti col prototipo.
- `holes.py`: buchi di 25-150 ms, ogni canale di Paula contro le sue voci; `worst.py`: quarti di secondo peggiori (da solo non basta).
- Codici: 21-24 livelli 1-4, 31 finale. I file `mkpN.py` riscrivono il `pmxN.py` che sta nella cartella corrente.
- `check.py`: attacchi divisi (`starts`), secondo giro contro il primo (`loop`), livelli e spettrogramma a un secondo preciso (`look`).

Lezioni, ricetta, controlli e strade scartate: `docs/CONVERSIONI.md`.
