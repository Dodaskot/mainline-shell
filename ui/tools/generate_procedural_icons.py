#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Expand the supplied icon model to the times used in native animation previews."""
import json
from pathlib import Path
import runpy


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "materials/icons/scalable/procedural"
STEP_MS = 25


def main():
    reference = json.loads((SOURCE / "states.json").read_text())
    model = runpy.run_path(str(SOURCE / "model.py"))["motion_sample"]
    duration = reference["duration_ms"]
    assert duration % STEP_MS == 0
    states = {}
    for mode, samples in reference["animation_samples"].items():
        for elapsed, layers in zip(reference["sample_ms"], samples.values(), strict=True):
            assert model(mode, elapsed) == layers, (mode, elapsed)
        for elapsed in range(0, duration + 1, STEP_MS):
            states[f"animation-{mode}-{elapsed}"] = model(mode, elapsed)
    states["browser-tab-count"] = reference["browser_tab_counter"]["illustrative_layers"]
    data = {"source": "states.json and model.py", "frame_step_ms": STEP_MS, "states": states}
    (SOURCE / "runtime-states.json").write_text(json.dumps(data, ensure_ascii=False, separators=(",", ":")) + "\n")


if __name__ == "__main__":
    main()
