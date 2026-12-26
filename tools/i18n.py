#!/usr/bin/env python3
"""Translations of the display and the web portal.

  i18n.py extract            write po/inkscriptio-go.pot from the source code
  i18n.py check              the .pot is up to date and every po/*.po is valid
  i18n.py generate --out F   write the C table for the firmware

Texts in the code are English: _("text"), or N_("text") in static data. A
comment "i18n: max=N" on the same or previous line limits the length. How to
add a language is described in CONTRIBUTING.md. Uses the standard library only.
"""
import argparse
import os
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
POT = "po/inkscriptio-go.pot"
FONT_SCRIPT = "components/ui/fonts/gen_fonts.sh"
# Shown by a browser, so the characters of the display font do not matter.
PORTAL = ("components/svc_portal/", "components/svc_wifi/", "components/svc_types/")
MAX_BYTES_PORTAL = 400
MAX_BYTES_DISPLAY = 300

TOKEN = re.compile(
    r'(?P<comment>//[^\n]*|/\*.*?\*/)|(?P<str>"(?:[^"\\\n]|\\.)*")|(?P<chr>\'(?:[^\'\\\n]|\\.)*\')'
    r'|(?P<name>[A-Za-z_]\w*)|(?P<space>\s+)|(?P<other>.)', re.S)
LIMIT = re.compile(r"i18n: max=(\d+)")
SPEC = re.compile(r"%(?:%|[-+ #0]*(?:\d+|\*)?(?:\.(?:\d+|\*)?)?(?:hh|h|ll|l|z|j|t)?[a-zA-Z])")
CODE = re.compile(r"[a-z]{2,3}(_[A-Z]{2})?")
ESCAPES = {"n": "\n", '"': '"', "\\": "\\"}


class I18nError(Exception):
    pass


class Entry:
    def __init__(self, msgid, files, limit=None):
        self.msgid, self.files, self.limit = msgid, files, limit

    @property
    def on_display(self):
        return any(not f.startswith(PORTAL) for f in self.files)


class Catalog:
    def __init__(self, code, name, messages):
        self.code, self.name, self.messages = code, name, messages


def unescape(literal, where):
    def one(m):
        if m[1] not in ESCAPES:
            raise I18nError(f"{where}: \\{m[1]} is not supported in a text")
        return ESCAPES[m[1]]
    return re.sub(r"\\(.)", one, literal[1:-1], flags=re.S)


def extract(sources):
    found = {}
    for name in sorted(sources):
        tokens, limits, line = [], {}, 1
        for m in TOKEN.finditer(sources[name]):
            kind, text = m.lastgroup, m[0]
            if kind == "comment":
                limit = LIMIT.search(text)
                if limit:
                    limits[line + text.count("\n")] = int(limit[1])
            elif kind != "space":
                tokens.append((kind, text, line))
            line += text.count("\n")
        code_lines = {t[2] for t in tokens}
        for i, (kind, text, line) in enumerate(tokens):
            if kind != "name" or text not in ("_", "N_") or tokens[i + 1:i + 2] == [] \
                    or tokens[i + 1][1] != "(":
                continue
            where, msgid, j = f"{name}:{line}", "", i + 2
            while j < len(tokens) and tokens[j][0] == "str":
                msgid += unescape(tokens[j][1], where)
                j += 1
            if j == i + 2 or j >= len(tokens) or tokens[j][1] != ")":
                raise I18nError(f"{where}: {text}() takes only a text in quotes")
            if not msgid or not msgid.isascii():
                raise I18nError(f"{where}: the text must be English, in ASCII and not empty")
            e = found.setdefault(msgid, Entry(msgid, set()))
            e.files.add(name)
            limit = limits.get(line, None if line - 1 in code_lines else limits.get(line - 1))
            if limit is not None:
                e.limit = min(limit, e.limit or limit)
    return [found[k] for k in sorted(found)]


def display_chars():
    text = (ROOT / FONT_SCRIPT).read_text(encoding="utf-8")
    ranges = re.search(r'^TEXT_RANGE="([^"]+)"', text, re.M)[1]
    chars = set()
    for part in ranges.split(","):
        first, _, last = part.partition("-")
        chars.update(range(int(first, 16), int(last or first, 16) + 1))
    return chars - {0xAD}   # soft hyphen: the font has it, but empty


_FONT = None


def validate(entry, text):
    """Problems of one translation, an empty list when it can be used."""
    global _FONT
    problems = []
    if SPEC.findall(entry.msgid) != SPEC.findall(text):
        problems.append("the variables (%s, %d, ...) must be the same and in the same order")
    if SPEC.sub("", text).count("%") > SPEC.sub("", entry.msgid).count("%"):
        problems.append("a single % must be written as %%")
    if any((ord(c) < 32 and c != "\n") or ord(c) == 127 for c in text):
        problems.append("control characters are not allowed")
    if entry.on_display:
        if _FONT is None:
            _FONT = display_chars() | {10}
        missing = sorted({c for c in text if ord(c) not in _FONT})
        if missing:
            problems.append("the display font does not have: " + " ".join(missing))
    if entry.limit and len(text) > entry.limit:
        problems.append(f"{len(text)} characters, at most {entry.limit} fit")
    size = MAX_BYTES_DISPLAY if entry.on_display else MAX_BYTES_PORTAL
    if len(text.encode("utf-8")) > size:
        problems.append(f"longer than {size} bytes")
    return problems


def parse_po(text):
    if text.startswith("\ufeff"):
        raise I18nError("line 1: save the file as UTF-8 without BOM")
    raw, seen = {}, set()
    state = {"msgid": None, "msgstr": None, "fuzzy": False}
    field = None

    def finish(n):
        if state["msgid"] is None:
            return
        if state["msgstr"] is None:
            raise I18nError(f"line {n}: msgstr is missing")
        if state["msgstr"] and (not state["fuzzy"] or state["msgid"] == ""):
            raw[state["msgid"]] = state["msgstr"]
        state.update(msgid=None, msgstr=None, fuzzy=False)

    lines = text.split("\n")
    for n, line in enumerate(lines, 1):
        line = line.strip()
        if not line or line.startswith("#"):
            if state["msgstr"] is not None:
                finish(n)
            if line.startswith("#,") and "fuzzy" in [x.strip() for x in line[2:].split(",")]:
                state["fuzzy"] = True
            elif line.startswith("#~"):
                state["fuzzy"] = False
            field = None
            continue
        m = re.fullmatch(r'(?:(msgid|msgstr)\s+)?("(?:[^"\\]|\\.)*")', line)
        if not m or (m[1] is None and field is None):
            raise I18nError(f"line {n}: not understood: {line}")
        value = unescape(m[2], f"line {n}")
        if m[1] == "msgid":
            finish(n)
            if value and value in seen:
                raise I18nError(f"line {n}: the text is in the file twice")
            field, state["msgid"] = "msgid", value
        elif m[1] == "msgstr":
            if state["msgid"] is None or state["msgstr"] is not None:
                raise I18nError(f"line {n}: msgstr without msgid")
            if state["msgid"] in seen:
                raise I18nError(f"line {n}: the text is in the file twice")
            seen.add(state["msgid"])
            field, state["msgstr"] = "msgstr", value
        else:
            state[field] += value
    finish(len(lines))

    header = dict(h.split(":", 1) for h in raw.pop("", "").split("\n") if ":" in h)
    code = header.get("Language", "").strip()
    name = header.get("X-Language-Name", "").strip()
    if not CODE.fullmatch(code):
        raise I18nError("header: Language must be a code such as de or pt_BR")
    if not name or len(name.encode("utf-8")) > 40:
        raise I18nError("header: X-Language-Name must be the name of the language, for example Deutsch")
    return Catalog(code, name, raw)


def po_string(s):
    parts = s.split("\n")
    rows = [p + "\n" for p in parts[:-1]] + ([parts[-1]] if parts[-1] else [])
    quoted = ['"' + r.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"' for r in rows]
    return quoted[0] if len(quoted) == 1 else "\n".join(['""'] + quoted)


def format_pot(entries):
    out = ["# InkScriptio Go: texts of the display and the web portal.",
           "# Generated by tools/i18n.py extract, do not edit.",
           '#, fuzzy', 'msgid ""', 'msgstr ""',
           '"Project-Id-Version: InkScriptio Go\\n"',
           '"Language: \\n"',
           '"X-Language-Name: \\n"',
           '"MIME-Version: 1.0\\n"',
           '"Content-Type: text/plain; charset=UTF-8\\n"',
           '"Content-Transfer-Encoding: 8bit\\n"', ""]
    for e in entries:
        if e.limit:
            out.append(f"#. max {e.limit} characters")
        out += [f"#: {f}" for f in sorted(e.files)]
        if SPEC.search(e.msgid):
            out.append("#, c-format")
        out += ["msgid " + po_string(e.msgid), 'msgstr ""', ""]
    return "\n".join(out)


def c_string(s):
    out = ""
    for b in s.encode("utf-8"):
        c = chr(b)
        out += "\\n" if c == "\n" else "\\" + c if c in '"\\' else c if 32 <= b < 127 else f"\\{b:03o}"
    return f'"{out}"'


def format_c(entries, catalogs):
    entries = sorted(entries, key=lambda e: e.msgid)
    out = ["// Generated by tools/i18n.py, do not edit.", '#include "i18n_table.h"', "",
           "static const char *const ids[] = {"]
    out += [f"    {c_string(e.msgid)}," for e in entries] + ["    0", "};"]
    for i, c in enumerate(catalogs):
        out += ["", f"static const char *const lang{i}[] = {{"]
        out += [f"    {c_string(c.messages[e.msgid]) if e.msgid in c.messages else '0'}," for e in entries]
        out += ["    0", "};"]
    out += ["", "const i18n_lang_t i18n_langs[] = {", '    { "en", "English", 0 },']
    out += [f"    {{ {c_string(c.code)}, {c_string(c.name)}, lang{i} }}," for i, c in enumerate(catalogs)]
    out += ["};", f"const int i18n_langs_n = {len(catalogs) + 1};",
            "const char *const *const i18n_ids = ids;", f"const int i18n_ids_n = {len(entries)};", ""]
    return "\n".join(out)


def read_sources():
    files = {}
    for top in ("main", "components"):
        for path in (ROOT / top).rglob("*.[ch]"):
            name = path.relative_to(ROOT).as_posix()
            if not name.startswith(("components/i18n/", "components/ui/fonts/")):
                files[name] = path.read_text(encoding="utf-8")
    return files


def read_catalogs(entries):
    known, catalogs, problems = {e.msgid: e for e in entries}, [], []
    for path in sorted((ROOT / "po").glob("*.po")):
        try:
            c = parse_po(path.read_text(encoding="utf-8"))
            if path.stem == "en":
                raise I18nError("English is in the source code, it has no .po file")
            if c.code != path.stem:
                raise I18nError(f"header: Language {c.code} does not match the file name")
        except (I18nError, UnicodeDecodeError) as e:
            problems.append(f"{path.name}: {e}")
            continue
        for msgid, text in c.messages.items():
            if msgid in known:
                problems += [f"{path.name}: {msgid!r}: {p}" for p in validate(known[msgid], text)]
        catalogs.append(c)
    if problems:
        raise I18nError("\n".join(problems))
    return catalogs


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=("extract", "check", "generate"))
    ap.add_argument("--out")
    ap.add_argument("--complete", default="", help="check: languages that must have every text, e.g. cs")
    a = ap.parse_args()
    if a.command == "generate" and not a.out:
        ap.error("generate needs --out")
    try:
        entries = extract(read_sources())
        problems = [f"{e.msgid!r}: {p}" for e in entries for p in validate(e, e.msgid)]
        if problems:
            raise I18nError("\n".join(problems))
        pot = ROOT / POT
        if a.command == "extract":
            pot.parent.mkdir(exist_ok=True)
            pot.write_text(format_pot(entries), encoding="utf-8")
            print(f"{POT}: {len(entries)} texts")
            return 0
        catalogs = read_catalogs(entries)
        if a.command == "generate":
            Path(a.out).write_text(format_c(entries, catalogs), encoding="utf-8")
            return 0
        if not pot.exists() or pot.read_text(encoding="utf-8") != format_pot(entries):
            raise I18nError(f"{POT} is out of date, run: python3 tools/i18n.py extract")
        for c in catalogs:
            missing = [e.msgid for e in entries if e.msgid not in c.messages]
            unused = len(set(c.messages) - {e.msgid for e in entries})
            print(f"{c.code}: {len(entries) - len(missing)} of {len(entries)} texts, {unused} no longer used")
            if c.code in a.complete.split(",") and (missing or unused):
                raise I18nError(f"{c.code} must be complete, missing: {missing}, no longer used: {unused}")
        return 0
    except I18nError as e:
        print(f"i18n: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
