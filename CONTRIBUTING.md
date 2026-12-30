# Contributing to InkScriptio Go

Thank you for considering a contribution. Bug reports, documentation fixes and
code are all welcome.

## Before you start

- **Security issues:** do not open a public issue. Follow the
  [InkScriptio security policy](https://github.com/michaelkalus/InkScriptio/blob/main/SECURITY.md)
  and mention InkScriptio Go.
- **Bugs and ideas:** use the
  [InkScriptio issues](https://github.com/michaelkalus/InkScriptio/issues) and
  put "InkScriptio Go" in the title. Include the board model and the firmware
  version (**MENU → Info**).
- **Larger changes and new boards:** open an issue first and describe what you
  want to do.
- **Never attach** real recordings, transcripts, passwords or tokens.

## Development setup

Install ESP-IDF **v5.5.5** and follow
[Build from source](README.md#build-from-source). The logic that does not depend
on hardware has tests that run on your computer, without a board:

```sh
make -C test/host
```

## Guidelines

- Keep pull requests focused: one topic per pull request, opened against `dev`.
- `main` and `mode_*` never access the hardware directly, only through `hal_*`
  and `svc_*`.
- Put logic that does not need hardware into separate files and add host tests
  for it.
- Take pins and chip settings from the manufacturer's documentation or example
  code, and say in the pull request where they come from.
- Code comments, commit messages and pull requests are in English. Older
  comments are in Czech; translate them when you change the code around them,
  not in separate mass edits.
- Source and configuration files contain ASCII characters only. Only the
  translations in `po/*.po` use other characters.
- Texts on the display and in the web portal are written in English as
  `_("text")` and translated in `po/`. After a change run
  `python3 tools/i18n.py extract` and update `po/cs.po`.
- In the portal, send texts with `page_text`, `page_textf` or `page_el`, which
  escape them. `page_send` is only for HTML from the code.
- Colors on the display come from `components/ui/include/ui_theme.h`.
- Do not add a required cloud service. The device sends recordings only to the
  server its owner has set up.
- Never log passwords or tokens.
- Only submit code you have the right to share, and name the source and license
  of anything you did not write.

## Add a language

You do not need to know programming or own a board.

1. Copy `po/inkscriptio-go.pot` to `po/<code>.po`, for example `po/de.po` or
   `po/pt_BR.po`.
2. Open the file in a text editor and fill in the header: `Language` (the same
   code as the file name) and `X-Language-Name` (the name of the language in that
   language, for example `Deutsch`). Remove the line `#, fuzzy` above it.
   You can then continue in [Poedit](https://poedit.net).
3. Translate the texts. Keep `%s` and `%d` in the same order and keep the line
   breaks. "max 22 characters" above a text means that no more fits on the
   display. A text without a translation is shown in English.
4. Check the file with `python3 tools/i18n.py check`. It reports the text and
   the reason when something is wrong.
5. Open a pull request against `dev`.

The display font covers most European languages written in the Latin script, but
not Romanian (S and T with a comma below). For it and for other scripts,
characters must first be added in `components/ui/fonts/gen_fonts.sh`; open an
issue before you start.

## Pull request checklist

- [ ] `idf.py build` finishes without errors and warnings
- [ ] `make -C test/host` passes
- [ ] Changes to device behavior were tried on a board, or the pull request says
      they were not
- [ ] `README.md` and `README.cs.md` updated if needed
- [ ] No secrets, internal host names or real recordings in the change

By submitting a contribution you agree that it is provided under the project's
[MIT License](LICENSE).
