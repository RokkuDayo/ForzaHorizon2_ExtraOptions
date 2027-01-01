r"""Writes forzavista_data.h: Forzavista's spots for Fast & Furious's cars, their media names and its help bar's words.

  python -I make_data.py <F&F spots.txt> <Fast & Furious gamedbRC.slt> <Furious Garage l10n dir> <out.h>

The spots are Furious Garage's (github: FH2-FuriousGarage, tools/garage/vista_pins.py) made from Fast & Furious's own car
zips: `python -I vista_pins.py "<F&F Mount>/media"` (its output path changed), one line a spot:
"<MediaName> <part> <x> <y> <z>". Each car is keyed by its Data_Car Id from Fast & Furious's database, which the game's
car keeps as its model (car +0x118). Every car's MediaName is written too (fv_media: the digital dash's page name). The words are Furious Garage's translations (l10n/*.po), the English its .pot.
"""
import re
import sqlite3
import sys
from pathlib import Path

KEYS = ["help.forzavista", "help.back", "help.gas", "vista.look", "vista.walk", "vista.get_in", "vista.get_out",
        "vista.engine_on", "vista.engine_off", "vista.lights_on", "vista.lights_off", "vista.wipers_on",
        "vista.wipers_off", "vista.hazards", "vista.open", "vista.close", "vista.part.doorLF", "vista.part.doorRF",
        "vista.part.doorLR", "vista.part.doorRR", "vista.part.window", "vista.part.hood", "vista.part.trunk",
        "vista.part.roof", "vista.part.aero", "vista.part.storage", "vista.part.vents"]
# Extra Options' language codes (shared/video_options_text.c) for Furious Garage's .po files
LANGS = [("EN", None), ("BR", "pt_BR"), ("DE", "de"), ("FR", "fr"), ("ES", "es_ES"), ("MX", "es_MX"), ("IT", "it"),
         ("JP", "ja"), ("KO", "ko"), ("CHT", "zh_Hant"), ("CZ", "cs"), ("HU", "hu"), ("PL", "pl"), ("RU", "ru"),
         ("NL", "nl")]


def po(path):
    out, ctx, mid, field = {}, None, None, None
    text = {}
    for line in Path(path).read_text(encoding="utf-8").splitlines() + [""]:
        m = re.match(r'(msgctxt|msgid|msgstr) "(.*)"$', line)
        if m:
            field = m.group(1)
            text[field] = m.group(2)
            continue
        m = re.match(r'"(.*)"$', line)
        if m and field:
            text[field] += m.group(1)
            continue
        if "msgid" in text:
            key = text.get("msgctxt") or text["msgid"]
            out[key] = (text["msgid"], text.get("msgstr", ""))
        text, field = {}, None
    return {k: (v[1] or v[0]).encode().decode("unicode_escape").encode("latin-1").decode("utf-8") if "\\" in (v[1] or v[0])
            else (v[1] or v[0]) for k, v in out.items()}


def num(v):
    t = f"{float(v):.3f}"
    return "0.000" if t == "-0.000" else t


def wide(s):
    def one(c):
        if c in '"\\':
            return "\\" + c
        return c if 32 <= ord(c) < 127 else f"\\u{ord(c):04x}"
    return 'L"' + "".join(one(c) for c in s) + '"'


def main():
    spots, db, l10n, out = sys.argv[1:5]
    con = sqlite3.connect(f"file:{db}?mode=ro", uri=True)
    cars = sorted(con.execute("SELECT Id, MediaName FROM Data_Car WHERE MediaName IS NOT NULL"))
    ids = {n: i for i, n in cars}
    rows = []
    for line in Path(spots).read_text(encoding="utf-8").splitlines():
        p = line.split()
        if len(p) == 5 and p[0] in ids:
            x, y, z = (num(v) for v in p[2:5])
            rows.append(f'    {{{ids[p[0]]}, "{p[1]}", {x}f, {y}f, {z}f}}, /* {p[0]} */')
    english = po(Path(l10n) / "FuriousGarage.pot")
    english = {k: v for k, v in english.items()}
    tables = []
    for code, name in LANGS:
        words = english if name is None else {**english, **{k: v for k, v in po(Path(l10n) / f"{name}.po").items() if v}}
        tables.append(f'    {{"{code}", {{' + ", ".join(wide(words[k]) for k in KEYS) + "}},")
    enum = ",\n    ".join("FV_" + re.sub(r"[^A-Za-z]", "_", k.split(".", 1)[1]).upper() for k in KEYS)
    Path(out).write_text(
        "/* Made by make_data.py: don't edit. Forzavista's spots for Fast & Furious's cars (by Data_Car\n"
        "   Id; car-local metres, +x right, +y up, +z front, from the model's origin) and its help bar's words, from\n"
        "   Furious Garage (FH2-FuriousGarage: vista_pins.py on Fast & Furious's car zips, l10n). */\n"
        "typedef struct { int car; const char *part; float x, y, z; } FvSpot;\n"
        f"static const FvSpot fv_spots[] = {{\n" + "\n".join(rows) + "\n};\n"
        f"enum {{\n    {enum},\n    FV_WORDS\n}};\n"
        "typedef struct { const char *code; const wchar_t *words[FV_WORDS]; } FvLanguage;\n"
        "static const FvLanguage fv_languages[] = {\n" + "\n".join(tables) + "\n};\n"
        "/* every car of Fast & Furious's database: its Data_Car Id (car +0x118) and MediaName (the digital dash's page) */\n"
        "typedef struct { int car; const char *media; } FvMedia;\n"
        "static const FvMedia fv_media[] = {\n" + "\n".join(f'    {{{i}, "{n}"}},' for i, n in cars) + "\n};\n",
        encoding="utf-8", newline="\n")
    print(out, len(rows), "spots,", len(cars), "cars")


if __name__ == "__main__":
    main()
