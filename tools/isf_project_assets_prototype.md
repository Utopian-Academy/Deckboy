# Read-only project-relative ISF asset prototype (not integrated)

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

## Integration requirements

- Have one shader-aware project-relative resolver with an explicit project file
  context, including inspector `shaderOfCue` / editing, all engine source plans
  (including offline workers), and project missing-media/relink.
- Keep saved raw legacy paths unchanged. Resolve the explicit marker at the
  application boundary before passing a real filesystem path to the compiler
  and engine. Never fall back to an unrelated CWD file when a portable URI fails.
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
does not wire the nested URI into that CLI or production show open yet.
