#!/usr/bin/env python3
"""IlaMED - write docs/chip_supportati.md from the sources and tools/chipdoc.ini.

From the code: the chip table (core/chips/chip.c, g_info), what a VGM plays and
which chips it only names (core/vgm/vgm.c), the Chip Lab (chippatch_voices in
core/chips/chippatch.c, chiplab_pcm_color in core/chiplab.c). From
tools/chipdoc.ini: what the code cannot tell. A chip without its section there,
or a section without its chip, is an error. Every build runs this; the file is
written only when its text changes.

--readonly-ok: a docs folder that cannot be written is not an error (the FamiOS
build in its sandbox); the chips are checked all the same.

License: GPL-2.0-or-later
"""
import configparser
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "docs", "chip_supportati.md")
INI = "tools/chipdoc.ini"

GROUPS = (("CHIPFAM_FM", "Yamaha FM"), ("CHIPFAM_PSG", "PSG"), ("CHIPFAM_WAVE", "Wavetable"),
          ("CHIPFAM_PCM", "PCM / ADPCM"), ("CHIPFAM_SID", "Commodore 64"))


class Error(Exception):
    pass


def source(path):
    with open(os.path.join(ROOT, path), encoding="utf-8", errors="replace") as f:
        text = f.read()
    return re.sub(r"/\*.*?\*/|//[^\n]*", " ", text, flags=re.S)


def block(text, pattern, what):
    m = re.search(pattern, text, re.S)
    if not m:
        raise Error("cannot find %s: the code changed, update tools/chipdoc.py" % what)
    return m.group(1)


def enum_names(header, typename, stop, prefix):
    body = block(source(header), r"typedef enum\s*\{([^}]*)\}\s*%s\s*;" % typename, "enum " + typename)
    names = re.findall(r"\b(%s\w+)" % prefix, body)
    if stop not in names:
        raise Error("cannot find %s in enum %s (%s)" % (stop, typename, header))
    return names[:names.index(stop)]


def read_code():
    chips = enum_names("core/chips/chip.h", "ChipType", "CHIP_COUNT", "CHIP_")
    vchips = enum_names("core/vgm/vgm.h", "VgmChip", "VC_COUNT", "VC_")

    chip_c = source("core/chips/chip.c")
    row = r'\{\s*(CHIP_\w+)\s*,\s*(CHIPFAM_\w+)\s*,\s*"([^"]*)"\s*,\s*"([^"]*)"\s*,\s*\d+\s*,\s*(\d+)\s*\}'
    table = block(chip_c, r"g_info\[CHIP_COUNT\]\s*=\s*\{(.*?)\n\};", "g_info")
    info = {m[0]: {"family": m[1], "name": m[2], "desc": m[3], "voices": int(m[4])} for m in re.findall(row, table)}
    if sorted(info) != sorted(chips):
        raise Error("g_info in core/chips/chip.c does not match ChipType: %s"
                    % ", ".join(sorted(set(info) ^ set(chips))))
    # cores used only to play VGM files (CHIP_CORE_*), described outside g_info
    for m in re.findall(row, chip_c.replace(table, "")):
        info[m[0]] = {"family": m[1], "name": m[2], "desc": m[3], "voices": int(m[4])}

    vgm_c = source("core/vgm/vgm.c")
    names = re.findall(r'"([^"]*)"', block(vgm_c, r"chip_names\[VC_COUNT\]\s*=\s*\{(.*?)\}", "chip_names"))
    if len(names) != len(vchips):
        raise Error("chip_names in core/vgm/vgm.c has %d names, VgmChip has %d chips" % (len(names), len(vchips)))
    body = block(vgm_c, r"ChipType\s+vgm_chip_type\s*\(VgmChip c\)\s*\{(.*?)\n\}", "vgm_chip_type")
    plays = {}
    for cases, chip in re.findall(r"((?:case\s+VC_\w+\s*:\s*)+)return\s+(CHIP_\w+)", body):
        for v in re.findall(r"VC_\w+", cases):
            if chip != "CHIP_COUNT":
                if chip not in info:
                    raise Error("vgm_chip_type returns %s, which core/chips/chip.c does not describe" % chip)
                plays[v] = chip
    if not plays:
        raise Error("no chip found in vgm_chip_type")
    others = re.findall(r'\{\s*0x[0-9A-Fa-f]+\s*,\s*0x[0-9A-Fa-f]+\s*,\s*"([^"]+)"\s*\}',
                        block(vgm_c, r"void list_missing\(.*?other\[\]\s*=\s*\{(.*?)\};", "list_missing"))
    if not others:
        raise Error("no chip found in list_missing")

    lab = block(source("core/chips/chippatch.c"), r"int chippatch_voices\(ChipType t\)\s*\{(.*?)\n\}", "chippatch_voices")
    lab_voices = {c: int(n) for c, n in re.findall(r"case\s+(CHIP_\w+)\s*:\s*return\s+(\d+)", lab)}
    col = block(source("core/chiplab.c"), r"int chiplab_pcm_color\(.*?\)\s*\{(.*?)\n\}", "chiplab_pcm_color")
    codec = set(re.findall(r"case\s+(CHIP_\w+)", col))
    if not lab_voices or not codec:
        raise Error("no chip found in chippatch_voices / chiplab_pcm_color")

    # one row per chip: key = the section of chipdoc.ini
    rows = []
    for v, name in zip(vchips, names):
        rows.append({"key": v, "name": name, "vc": v, "core": plays.get(v)})
    for c in chips:
        if "VC_" + c[len("CHIP_"):] not in vchips and "VC_" + c[len("CHIP_"):].replace("_", "") not in vchips:
            rows.append({"key": c, "name": info[c]["name"], "vc": None, "core": c})
    for name in others:
        if name not in names:
            rows.append({"key": "VGM:" + name, "name": name, "vc": None, "core": None})
    for r in rows:
        core = r["core"]
        r["info"] = info.get(core)
        if not core:
            r["lab"] = "no"
            continue
        own = r["vc"] is None or r["vc"][len("VC_"):] == core[len("CHIP_"):].replace("_", "") or r["vc"][len("VC_"):] == core[len("CHIP_"):]
        if core not in chips:
            r["lab"] = "no"
        elif not own:
            r["lab"] = "no (c'è lo %s)" % info[core]["name"]
        elif lab_voices.get(core):
            r["lab"] = "suona dal vivo, %d voci" % lab_voices[core]
        elif info[core]["family"] == "CHIPFAM_PCM" and core in codec:
            r["lab"] = "solo codec"
        else:
            r["lab"] = "no"
    return rows


def annotate(rows):
    ini = configparser.ConfigParser(interpolation=None)
    with open(os.path.join(ROOT, INI), encoding="utf-8") as f:
        ini.read_file(f)
    keys = [r["key"] for r in rows]
    problems = ["no section [%s] in %s for the chip %s of the code" % (r["key"], INI, r["name"])
                for r in rows if not ini.has_section(r["key"])]
    problems += ["section [%s] of %s: no such chip in the code" % (s, INI) for s in ini.sections() if s not in keys]
    if problems:
        raise Error("\n  ".join(problems))
    for r in rows:
        a = dict(ini[r["key"]])
        need = {"macchine"} | ({"conversione"} if r["core"] and r["vc"] else set()) | (set() if r["info"] else {"tipo"})
        extra = set(a) - need - {"tipo", "limiti", "ascolto"}
        if need - set(a) or extra:
            raise Error("section [%s] of %s: %s" % (r["key"], INI, "; ".join(
                t for t in (need - set(a) and "missing " + ", ".join(sorted(need - set(a))),
                            extra and "unexpected " + ", ".join(sorted(extra))) if t)))
        r["note"] = a


def cell(text):
    return " ".join(text.split()).replace("|", "\\|") or "—"


def table(head, lines):
    out = ["| " + " | ".join(head) + " |", "|" + "---|" * len(head)]
    return out + ["| " + " | ".join(cell(c) for c in line) + " |" for line in lines]


def document(rows):
    out = ["# IlaMED – Chip supportati", "",
           "File generato a ogni build da `tools/chipdoc.py`: non modificarlo a mano. I chip, le voci e il supporto",
           "vengono dal codice; macchine, conversione e limiti da `tools/chipdoc.ini`.", "",
           "- **VGM ascolto**: il VGM Editor suona il chip (anche due uguali sulla stessa scheda).",
           "- **VGM conversione**: le parti del chip finiscono nel modulo (**To module...** / **Module...**).",
           "- **Chip Lab**: *suona dal vivo* = patch da modificare e suonare; *solo codec* = dà a un sample il suono del chip.",
           "- **Voci**: quelle dello strumento IlaMED, non sempre tutte quelle del chip vero.", ""]
    for family, title in GROUPS:
        lines = []
        for r in rows:
            i, a = r["info"], r["note"]
            if not i or i["family"] != family:
                continue
            play = a.get("ascolto", "sì" if r["vc"] else "no")
            lines.append((i["name"] if r["vc"] is None or r["vc"][3:] == r["core"][5:] else r["name"],
                          a.get("tipo", i["desc"]), str(i["voices"]), a["macchine"], play,
                          a.get("conversione", "no"), r["lab"], a.get("limiti", "")))
        if lines:
            out += ["## " + title, ""]
            out += table(("Chip", "Tipo", "Voci", "Macchine tipiche", "VGM ascolto", "VGM conversione",
                          "Chip Lab", "Limiti"), lines) + [""]
    unknown = [r for r in rows if r["info"] and r["info"]["family"] not in dict(GROUPS)]
    if unknown:
        raise Error("chip family without a group in tools/chipdoc.py: " + unknown[0]["info"]["family"])
    out += ["## Riconosciuti ma non supportati", "",
            "Questi chip non si sentono e non vengono convertiti: i loro comandi restano nel file VGM e il messaggio",
            "della conversione li elenca. I chip che non compaiono in questa pagina non vengono nemmeno nominati.", ""]
    out += table(("Chip", "Tipo", "Macchine tipiche", "Note"),
                 [(r["name"], r["note"]["tipo"], r["note"]["macchine"], r["note"].get("limiti", ""))
                  for r in rows if not r["info"]]) + [""]
    out += ["## Da verificare e formati non letti", "",
            "- **YM2610B (da verificare)**: i VGM di questa variante (6 canali FM) probabilmente perdono 2 canali FM",
            "  all'ascolto. `core/vgm/vgm.c` salva il flag (`flags2610b`) ma nessuno lo legge, e",
            "  `core/chips/chip_ymfm.cpp` crea solo il core `ymfm::ym2610`, che ha 4 canali FM.",
            "- **NSF** (musica del NES) non è supportato: non viene aperto. L'APU del NES si ascolta e si converte dai VGM.", ""]
    return "\n".join(out)


def main():
    readonly_ok = "--readonly-ok" in sys.argv[1:]
    try:
        rows = read_code()
        annotate(rows)
        text = document(rows).encode("utf-8")
    except (Error, OSError, configparser.Error) as e:
        print("chipdoc: ERROR, docs/chip_supportati.md not made:\n  %s" % e, file=sys.stderr)
        return 1
    try:
        with open(OUT, "rb") as f:
            if f.read() == text:
                return 0
    except FileNotFoundError:
        pass
    tmp = "%s.%d.tmp" % (OUT, os.getpid())     # builds may run at the same time
    try:
        with open(tmp, "wb") as f:
            f.write(text)
        os.replace(tmp, OUT)
    except OSError as e:
        if readonly_ok:
            print("chipdoc: docs/chip_supportati.md is out of date and cannot be written here (%s): "
                  "any build outside the sandbox updates it" % e.strerror)
            return 0
        print("chipdoc: ERROR, cannot write docs/chip_supportati.md: %s" % e, file=sys.stderr)
        return 1
    print("chipdoc: docs/chip_supportati.md updated")
    return 0


if __name__ == "__main__":
    sys.exit(main())
