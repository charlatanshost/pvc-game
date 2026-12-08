# Project notes for AI assistants

A game engine rendered entirely by SYCL compute kernels on an Intel Data Center GPU Max 1100 (PVC); the RTX 5070 only displays frames.

- Read first: `README.md` (overview), `docs/GUIDE.md` (run/controls/options), `docs/ARCHITECTURE.md` (how it works, where things go), `docs/FINDINGS.md` (measurements, toolchain gotchas, perf lessons), `docs/ROADMAP.md`.
- Build: `./build.sh`. Run: `./play.sh [w h]`. Needs `source /opt/intel/oneapi/setvars.sh` for manual runs.
- The project path contains spaces: always quote paths.
- Verify visuals with `PVC_DUMP=file.ppm` (not xwd), timings with `PVC_PROFILE=1`. Use `PVC_GAME=0 PVC_PAUSE=1` for repeatable results; the user may be playing in the window during tests. Time with `PVC_MODE=pt` (what `play.sh` runs): without it the raymarch preview is measured.
- After rendering changes, run `tests/golden.sh` (and `--update` for intended changes, after looking at the images).
- After any kernel change, re-measure (see "Testing workflow" in FINDINGS.md) and record new numbers or lessons in `docs/FINDINGS.md`.
- Keep rendering compute-friendly (SDF, path tracing, grids); avoid divergent per-ray work in `scene()`.
