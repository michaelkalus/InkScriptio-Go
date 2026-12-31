# Security policy

## Reporting a vulnerability

Please report security issues **privately**, not in public issues or pull
requests.

InkScriptio Go shares its reporting channel with the InkScriptio server: open
[Report a vulnerability](https://github.com/michaelkalus/InkScriptio/security/advisories/new)
and put "InkScriptio Go" in the title. Only the maintainer can see the report.

Please include the firmware version (**MENU → Info**), the board model, the
impact and the steps to reproduce it. Do not include real recordings,
transcripts, passwords or tokens.

This is a small project maintained on a best-effort basis. You can expect an
acknowledgement within about a week. Please allow a reasonable time for a fix
before disclosing an issue publicly.

## Supported versions

Security fixes are made in the latest release only.

## Known limits

These are properties of the device, not vulnerabilities:

- The web portal runs over HTTP without encryption. Use it only on a network you
  trust.
- Recordings, transcripts and settings, including the server token, are not
  encrypted. Anyone who has the device or its SD card can read them.
