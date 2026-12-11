# AGENTS.md — rules for every AI agent working on Deckboy

Codex, Claude or anything else: this file applies to you. Read it all before
the first edit.

1. **Read `CLAUDE.md` first.** It is the architecture map and the house rules
   for this codebase, and it is written for every agent, not one vendor.
2. **If `private-notes/` exists, read `private-notes/AGENT_RULES.md` next.**
   It holds the owner's standing rules on releases, version numbers, public
   text and decisions. Those rules are binding. Where anything conflicts, the
   owner's logged decisions win.

## Engineering rules (the short form; CLAUDE.md has the reasons)

- **Shared working tree.** Other agents may have uncommitted work here. Stage
  files by name, never `git add -A`, never `git stash`, never
  `git pull --rebase --autostash`. Read `git diff --cached --stat` before every
  commit. Before every push, `git log origin/main..HEAD` must show only your
  commits.
- **Every change works on Windows, macOS and Linux.** Check the `#ifdef`
  structure, and build the disabled configurations (`-DENABLE_ASIO=OFF`,
  `-DDECKBOY_INPROC_DECODE=OFF`) before calling something done.
- **No raw pixel sizes in the UI.** Every size, offset and gap goes through
  `uiScaled()` or is derived from a rect that already is. 150% is the Windows
  default on 4K, so a 1x-only check is the minority case.
- **No colour literals in the UI.** Use the theme: `pal.*`,
  `paletteInkOnFill`, `paletteToggleFill`/`paletteToggleInk`,
  `paletteNotice` for toasts and warnings. Toasts take a `ToastKind`, never a
  colour.
- **Look at what you changed, in a dark theme and a saturated one** (Virtual
  Boy, Ganon), at 1.5x. Run `Deckboy --contrast-check <dir>` and open the
  screenshots it writes. A number alone has been wrong before.
- **Run the audits** before claiming a control works: `tools/audit_actions.py`
  (dead or duplicate action ids), `tools/audit_scaled_layout.py`,
  `tools/audit_encoding.py`. Action ids: grep `= <id>;` before allocating.
- **Claim only what you measured.** "All themes pass" means you ran every
  theme on the whole desk, not one control. A 30-second test does not prove
  a drift fix; measure for as long as the fault took to appear.
- **`docs/manual.html` is generated** from `MANUAL.md` by
  `tools/build_manual_page.py`. Edit the manual, run the generator, commit both.
- **Vendored code** lives in `native/extras/upstream/`, byte-identical to its
  source, with provenance and hashes in `UPSTREAM.md`. Verify a third-party
  file against its official release before committing it.
- **Check whether it already exists** before building it. It usually does:
  unwired, or working but hard to find.
- **Design the control with the feature.** A feature nobody can reach, or a
  control that changes nothing, is the most common waste in this project.

## Translations (`native/core/i18n.cpp`, `data/lang/*.tsv`)

Every drawn string goes through `i18n::translate()`. Three rules keep the 34
full languages complete:

- **New text is translated as it is committed.** `tools/hooks/pre-commit` runs
  `tools/i18n_translate.py --staged`, which translates the strings a commit adds
  with `claude -p` and stages the catalogues it wrote. Install once per clone:
  `git config core.hooksPath tools/hooks`. CI's `audit_i18n.py --gate` fails on
  any drawn string that skipped the hook. A string that must stay English (a
  trade word, a name) goes on `tools/i18n_keep_english.txt`, never into a
  catalogue as an identical line.
- **Build a sentence with `i18n::format`, not `+`.** `format("New media joins {1}
  by itself", {name})` translates the template, then puts the name in.
  `"New media joins " + name + " by itself"` can never be translated.
- **The gate sees only what it is told is drawn.** `tools/audit_i18n.py`
  reads literals inside the calls listed in `DRAW_HELPERS`. A new helper that
  carries text to the screen goes on that list (INFO's `addInfoLine`, and every
  `format(...)` template, were missing until 2026-12-10, and INFO shipped in
  English in every language).
- **A catalogue is UTF-8, end to end.** On 2026-11-14/15 several runs wrote
  2,604 lines with letters turned into `?` ("VORW?RTS"); they shipped in
  0.99.428-431. Never pipe catalogue text through a console code page.
  `i18n_translate.py` now exits 1 and lists "FAILED CALLS" when a call fails
  (a usage limit, an overload): a run that says so is not done.
- **Labels and numbers need no code.** When a string has no line of its own,
  `translate()` takes it apart: `Deck 2` looks up `Deck {n}`, `Bitrate: 6000
  kbps` translates `Bitrate`, columns split on two spaces, and `Name (qualifier)`
  is looked up half by half. `tools/i18n_pieces.py` lists the pieces a run's
  misses (`DECKBOY_I18N_MISSES=<file>`) still need. CTest `i18n` tests the rules.

## Checks (lessons of 2026-12-10)

- **An odd reading is a lead, not noise.** Find the mechanism before you
  loosen a check: that day a playhead "stepping back", a meter reading -120
  and a window found minimised each led to a real fault or a real explanation.
- **Desk settings are not in the show** since the desk/show split: they live in
  `desk-settings.deckboy` in the state folder. A check that looks for a desk
  setting in the show file is stale.
- **Use tracked fixtures.** A check that read `data/default.deckboy` passed
  here and died on CI, where no such file exists.
- **A timing gate needs its baseline before AND after** what it measures, or
  a runner that slows over the minute is charged to the feature.
- **Put a CI step on every check you rely on.** Two checks not in CI had
  quietly gone stale.
- **Brace every `if`** you add a line to: a line slipped between an unbraced
  `if` and its statement once let a muted playlist reach the speakers.

**The README and the site describe RELEASED versions only.** `README.md` and
`docs/` are the public pages (GitHub's front page and Pages): pushing them to
main announces whatever they say. Text for the next version (what's new, a
download button, a release link) waits in CHANGES.md "Unreleased" and is
written into the README and site in the release step, when James says
"release". `tools/audit_site_version.py` (CI) fails if either names a version
without a dated CHANGES heading. On 2026-11-24 both said "0.99.430" with 430
nowhere near done, and the README linked a release page that did not exist.
