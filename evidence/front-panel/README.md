# Side-panel buttons from the live save state (2026-12-13)

Native engine (`manta_native_full`, Linux build), web live profile (`site/live/config.json`) resumed from `site/live/state.snap`
(SCART, NO SIGNAL, dispatch 1 300 000 100); each button pressed with `--ir-script <base+20M>:PANEL_<KEY>`, frame taken 30 M dispatches later.

- `side-buttons-from-live-state.png` (left to right, top to bottom): MENU opens the main menu (Picture page); SOURCE opens the Input Source list;
  CH+ and CH- leave NO SIGNAL unchanged (frame checksum `0xccf225b5e17edfe6`, identical to IR raw 0x1F CH+ in the same state); VOL- 14 -> 13;
  VOL+ 14 -> 15 (IR raw 0x15 also gives 15).
- `vol-plus-hold-sweep.png`: PANEL_VOL+ with `--panel-key-hold` 7, 8.5, 12, 15, 20, 25, 30, 40 M dispatches -> volume 15, 15, 16, 17, 19, 21, 23, 27.
  5 M and shorter are not registered (the firmware wants the key on several 10-sample polls). Default hold: 8 M = one step.
