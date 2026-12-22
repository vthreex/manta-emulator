Graphics and video models. Nothing here draws a menu or a synthetic OSD: every OSD pixel comes from guest RAM.

- GE (2D engine): fills, copies, stretches, glyphs, gradients. Strict mode runs only the proven commands; the rest is behind `--exploratory-ge-*`.
- GOP preview: composes the guest's enabled OSD windows (docs/gop-preview-presenter.md). It is a preview, not verified panel scan-out.
- Signals and pictures: HDMI/YPbPr/VGA modes, line inputs, PAL and ATV picture, teletext, all EXPLORATORY.
- Decoders: `mpeg2_video.*` (libmpeg2: DTV, `.ts` files and recordings) and `h264_video.*` (OpenH264: USB movies), EXPLORATORY stand-ins for the MVD and HVD blocks.

Current state: ../../docs/STATUS.md.
