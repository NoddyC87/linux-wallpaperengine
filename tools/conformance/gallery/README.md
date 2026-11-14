# Effect gallery

`gallerybase.tex` is a small picture drawn by a script for this project (a sky, a sun, hills and a
foreground band). The harness builds one scene per shipped effect around it at run time
(`source: "gallery:<effect>"` in `corpus.json`): the picture with that one effect on it, with the
effect's default settings. The effects themselves are read from the Wallpaper Engine install.

Goldens of gallery entries are kept in the local store, not in the repository.
