# Contributing

Geckokit is only built and tested through the games that use it, so work on it from a game repo
([mkdd-ultra](https://github.com/ultra-gc/mkdd-ultra) or [strikers-ultra](https://github.com/ultra-gc/strikers-ultra)).

## Changing geckokit from a game repo

The submodule in a game repo is a full clone. Switch it to a branch once, then commit there:

```bash
git -C geckokit switch master
```

1. Make the change in `geckokit/` and build the game.
2. Run the game's `same` check (`./ultra.sh same`, `./strikers.sh same`). It builds the DOL of the last commit and of
   your working tree and lists the functions that differ; for a cleanup it should report the same DOL.
   `same --disc` compares the whole ISO with a manifest kept before the change with `same --disc --keep`.
3. Run the game's tests if the change touches what they cover.
4. Commit and push geckokit, then commit the new submodule pointer in the game. `setup.sh` sets
   `push.recurseSubmodules on-demand`, so pushing the game pushes the geckokit commit first.

The other game picks up the change with `git submodule update --remote geckokit`, followed by its own `same` check.

A pull request goes here first, then one in the game with the new pointer. If the change affects both games, say in
the pull request whether you checked both.

## Code

- Geckokit has no game-specific code. Addresses, names, pages and art belong in the game repo.
- Match the file you edit: its naming, formatting and comment density. `.editorconfig` has the basics: 4 spaces for
  Python and C, 2 for shell, LF, 120 columns.
- Comments say what the code doesn't: a hardware quirk, a timing, why something is done in that order. Skip comments
  that repeat the code.
- C runs without a C library. The headers in `geckokit/code/` are included straight into a game's code, so their
  functions are static and their variables use `STATE`.
- devkitPPC stays at r41, since another compiler version changes every game's DOL.
- `geckokit/graphics/bti.py` and the fonts are third-party files. Leave them as they are.

By contributing you agree to license your work under GPLv3 (`LICENSE`).
