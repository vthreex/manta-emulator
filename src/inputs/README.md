Empty on purpose: the input code lives elsewhere.

- Remote (IR FIFO), virtual remote and side-panel keys: `src/input/`, key maps in `configs/input/` (docs/ir-key-semantics.md, docs/front-panel-keys.md).
- HDMI, YPbPr, VGA, line inputs, tuner and DTV signals: EXPLORATORY models in `src/peripherals/`, `src/video/` and `src/board/machine.cpp`
  (docs/hdmi-input-model.md, docs/analog-input-model.md, docs/line-input-model.md, docs/atv-tuner-model.md, docs/dtv-demod-model.md).

Current state: ../../docs/STATUS.md.
