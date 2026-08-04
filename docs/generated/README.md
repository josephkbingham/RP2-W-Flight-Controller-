# Generated documents — do not edit by hand

Everything in this directory is **machine-extracted from a preserved source file** and is authoritative
for nothing. It exists so the source is greppable, diffable, and reviewable in a pull request.

| Generated file | Extracted from | Tool |
|---|---|---|
| `GASB_ONE_Build_Guide_Rev3.md` | `../GASB_ONE_RP2350_madflight_Build_Guide_Rev3.docx` | `pandoc --from=docx --to=gfm --wrap=none --extract-media=.` |
| `images/image1.png` … `image3.png` | the same DOCX | the same extraction; moved from `media/` to `images/` with links updated |

The Markdown file records the source SHA-256 in its header. If it does not match the current DOCX,
the extraction is stale — regenerate it.

**This is not a second copy of the specification with independent standing.** If the Markdown and the
DOCX ever disagree, the DOCX is correct and the Markdown is stale. If the guide disagrees with
`GASB_ONE_Stepwise_Codegen_Plan.md`, the master plan's corrections win, and the resolution is recorded
in `../ARCHITECTURE.md` §3 — never by editing either copy.

See `../README.md` for the full document index and precedence rules.
