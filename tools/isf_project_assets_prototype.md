# Project-relative ISF asset prototype and read-side integration

The existing shader cue stores `pattern://isf:<filesystem path>`. Existing
relative paths historically resolve against the process CWD; they are not
silently changed by this prototype. The new explicit nested marker
`pattern://isf:project://show_media/shaders/.../foo.fs` represents a literal
project-folder-relative path, not a network URL or percent-encoded URL.
Paths must be regular files, with both canonical target and canonical importing
folder contained in the project directory. Symlink checks are a preflight,
not protection against concurrent untrusted filesystem mutations.

`project_assets::inspect` reads the bounded shader source and uses the
production ISF parser and imported PNG/JPEG decoder. It returns a read-only
manifest preserving the shader filename and relative asset topology; exact
duplicate imports are deduplicated, obvious nonportable filenames and
ASCII-case target collisions are refused. It does not compile GLSL, stage or
copy files, update show files, or guarantee immutable snapshots of source files
while another process is modifying them. Actual platform filesystem collision
and staged read/decode checks are still required.

## Current read-side draft

The shared show codec now creates a runtime-only binding for each explicit URI
when deserializing the show. The plain serialized URI never changes. Numeric
parameter lookup, inspector/edit, live engine and generated fallback share it.
A missing or invalid binding fails closed; it can be retried by reopening the
show after its assets are restored. Ordinary legacy absolute and CWD-relative
paths remain unchanged. Cross-folder saves of a bound show and desk bundle
export with a project-relative shader are intentionally refused until asset
copy/rebase is transactional. Moving the whole saved directory with its assets
and reopening is the supported portable read path.

`tools/check_isf_project_read.py --exe ... --work <new-directory>` runs
the actual desk legacy, moved-bundle, save and missing-file cases. Native
show codec checks separately exercise serialization and cross-folder guard.

## Remaining export integration requirements

- Keep read-side binding context coherent during future asset relink, missing
  media scan and explicit exporter-created cues. Existing raw legacy paths
  must remain unchanged. No CWD fallback for an explicit marker.
- In `exportProjectBundleTo`, before the existing filesystem-media exclusion,
  recognize shader cues and prepare a collision-free dedicated asset directory
  per unique shader source. Copy every validated import preserving its relative
  name. Reparse and decode the staged shader, ensure asset boundaries, validate
  or compare staged byte snapshots, and only then publish the directory/project
  and rewrite the *bundled copy* of the cue path. Never modify the original
  show or silently export only one missing part of the shader. Preserve
  previous successful exports if publication fails.
- Stage/project writes need actual platform atomicity and path/case semantics
  (including Unicode and directory collisions), with explicit failure/reporting.
- End-to-end acceptance: original show and source assets, export through real
  UI/remote command, remove originals, move portable folder, reopen in another
  working directory, take all imported shaders and compare actual output
  pixels and scalar cue settings. Include duplicate basename, missing import,
  symlink escape, destination collision, failed copy, save/reopen, existing
  external path, Windows/macOS/Linux, no new hot-path directory scans.
- This prototype adds no live dynamic image binding or multipass functionality.

## Reproduction (from repo root, new empty scratch directory name)

```sh
g++ -std=c++20 -pthread -Inative tools/isf_project_assets_check.cpp \
    native/engine/isf.cpp -o /tmp/deckboy-isf-project-assets-check
/tmp/deckboy-isf-project-assets-check /tmp/deckboy-isf-project-fixture-new \
    tools/isf_tests/imported_texture.fs
```

The fixture intentionally copies only test data, deletes its own temporary
originals, moves its own bundle, and leaves the relocated fixture/pixels
available for inspection. It prints the resolved path for the actual native
`--gpu-source-dump isf:<resolved-path> ... 96x64 2` command. The prototype
does not wire the nested URI into that CLI (which accepts a physical source
path rather than a show context). The desk show-open path uses the binding.
