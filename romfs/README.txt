LayerForge ships with no bundled assets: the UI uses the 3DS system font
(loaded internally by citro2d) and game icons are read live from each
title's SMDH metadata.

This directory therefore stays empty on purpose. If you later want to add
custom fonts or overlay graphics, drop them here and uncomment the
addition of `ROMFS := romfs` in the Makefile (the 3dsx build will embed
them through `--romfs`, and the CIA build picks the folder up via the
RomFS section of meta/cia.rsf).
