#!/usr/bin/env python3
"""Tests of tools/i18n.py."""
import os
import sys
import unittest

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
sys.path.insert(0, os.path.join(ROOT, "tools"))
sys.dont_write_bytecode = True
import i18n  # noqa: E402

UI, WEB = "main/main.c", "components/svc_wifi/svc_wifi.c"
HEAD = 'msgid ""\nmsgstr ""\n"Language: cs\\n"\n"X-Language-Name: Cestina\\n"\n\n'


def entries(src, name=UI):
    return i18n.extract({name: src})


def entry(msgid, files=(UI,), limit=None):
    return i18n.Entry(msgid, set(files), limit)


class Extract(unittest.TestCase):
    def test_joined_literals_and_escapes(self):
        got = entries('f(_("one "\n   "two\\n\\"x\\" \\\\"));')
        self.assertEqual([e.msgid for e in got], ['one two\n"x" \\'])

    def test_static_text(self):
        self.assertEqual([e.msgid for e in entries('char *a = N_("Info");')], ["Info"])

    def test_same_text_in_two_files_is_one_entry(self):
        got = i18n.extract({UI: '_("Back")', WEB: '_("Back")'})
        self.assertEqual(len(got), 1)
        self.assertEqual(got[0].files, {UI, WEB})

    def test_comments_strings_and_other_names_are_skipped(self):
        self.assertEqual(entries('// _("a")\n/* _("b") */ x = "_(\\"c\\")"; my_("d"); \'"\''), [])

    def test_variable_is_an_error_with_place(self):
        with self.assertRaisesRegex(i18n.I18nError, "main/main.c:2"):
            entries("\nf(_(text));")

    def test_macro_inside_is_an_error(self):
        with self.assertRaises(i18n.I18nError):
            entries('_("a" SYMBOL "b")')

    def test_non_ascii_or_empty_source_is_an_error(self):
        for bad in ('_("\u010d")', '_("")'):
            with self.assertRaises(i18n.I18nError):
                entries(bad)

    def test_limit_from_comment(self):
        got = entries('// i18n: max=5\nf(_("DONE"));\nf(_("FREE"));')
        self.assertEqual([(e.msgid, e.limit) for e in got], [("DONE", 5), ("FREE", None)])

    def test_smallest_limit_wins(self):
        got = entries('f(_("A")); // i18n: max=9\n\nf(_("A")); // i18n: max=5\n')
        self.assertEqual(got[0].limit, 5)

    def test_limit_belongs_to_one_text(self):
        got = entries('f(_("A")); // i18n: max=5\nf(_("LONGER"));\n/* i18n: max=7\n note */\nf(_("Z"));')
        self.assertEqual({e.msgid: e.limit for e in got}, {"A": 5, "LONGER": None, "Z": 7})


class Validate(unittest.TestCase):
    def bad(self, e, text):
        self.assertTrue(i18n.validate(e, text), text)

    def good(self, e, text):
        self.assertEqual(i18n.validate(e, text), [])

    def test_variables(self):
        e = entry("%s has %d")
        self.good(e, "%s ma %d")
        for t in ("%d ma %s", "%s ma", "%s ma %d %s", "%s ma %u", "%s ma %d %n", "%s ma %d %"):
            self.bad(e, t)

    def test_percent_sign(self):
        self.good(entry("%d %% done"), "hotovo %d %%")
        self.bad(entry("%d %% done"), "hotovo %d %")
        self.bad(entry("done"), "50 % d")

    def test_font(self):
        self.good(entry("Row"), "\u0159")
        self.bad(entry("Row"), "\u0416")
        self.good(entry("Row", (WEB,)), "\u0416")
        self.bad(entry("Row", (WEB, UI)), "\u0416")
        self.bad(entry("Row"), "a\u00adb")      # soft hyphen, an empty glyph

    def test_control_characters(self):
        self.good(entry("a\nb"), "c\nd")
        self.bad(entry("a", (WEB,)), "a\tb")

    def test_length(self):
        self.good(entry("DONE", limit=6), "HOTOV\u00c9")
        self.bad(entry("DONE", limit=5), "HOTOVO")
        self.good(entry("x", (WEB,)), "a" * 400)
        self.bad(entry("x", (WEB,)), "\u0159" * 201)
        self.bad(entry("x"), "a" * 301)


class Po(unittest.TestCase):
    def test_translations(self):
        c = i18n.parse_po(HEAD + 'msgid "a "\n"b"\nmsgstr "x\\n"\n"\u0159"\n\nmsgid "n"\nmsgstr ""\n\n'
                          '#, fuzzy, c-format\nmsgid "f"\nmsgstr "g"\n\n#~ msgid "o"\n#~ msgstr "p"\n')
        self.assertEqual((c.code, c.name), ("cs", "Cestina"))
        self.assertEqual(c.messages, {"a b": "x\n\u0159"})

    def test_fuzzy_belongs_to_one_text(self):
        c = i18n.parse_po(HEAD + '#, fuzzy\n#~ msgid "x"\n#~ msgstr "y"\n\nmsgid "b"\nmsgstr "c"\n')
        self.assertEqual(c.messages, {"b": "c"})

    def test_errors_have_a_line(self):
        for body, line in (("msgid a\n", 6), ('msgid "a"\nmsgstr "b\n', 7), ('"x"\n', 6),
                           ('msgctxt "c"\n', 6), ('msgid "a"\n\nmsgid "b"\n', 8),
                           ('msgid "a"\nmsgstr "b"\n\nmsgid "a"\nmsgstr "c"\n', 9)):
            with self.assertRaisesRegex(i18n.I18nError, f"line {line}\\b", msg=body):
                i18n.parse_po(HEAD + body)

    def test_byte_order_mark(self):
        with self.assertRaisesRegex(i18n.I18nError, "line 1"):
            i18n.parse_po("\ufeff" + HEAD)

    def test_header_is_required(self):
        for h in (HEAD.replace("Language: cs", "Language: ../x"), HEAD.replace("X-Language-Name", "X"), ""):
            with self.assertRaises(i18n.I18nError):
                i18n.parse_po(h)

    def test_pot_can_be_read_back(self):
        pot = i18n.format_pot([entry('a "q"\n\\ %d', limit=22), entry("Zp\\n")])
        self.assertTrue(pot.isascii())
        self.assertIn("#. max 22 characters", pot)
        filled = pot.replace('"Language: \\n"', '"Language: de\\n"').replace(
            '"X-Language-Name: \\n"', '"X-Language-Name: Deutsch\\n"')
        self.assertEqual(i18n.parse_po(filled).messages, {})


class Generate(unittest.TestCase):
    def test_table(self):
        cat = i18n.Catalog("cs", "\u010ce\u0161tina", {"B": "\u01591", "old": "x"})
        out = i18n.format_c([entry("B"), entry("A")], [cat])
        self.assertTrue(out.isascii())
        self.assertLess(out.index('"A"'), out.index('"B"'))
        self.assertIn("\\305\\2311", out)
        self.assertNotIn("old", out)

    def test_order_is_the_same_as_strcmp(self):
        self.assertEqual([e.msgid for e in i18n.extract({UI: '_("b") _("B") _("a b") _("a")'})],
                         ["B", "a", "a b", "b"])


if __name__ == "__main__":
    unittest.main()
