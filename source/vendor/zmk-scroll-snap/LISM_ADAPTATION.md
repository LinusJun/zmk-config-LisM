# LisM complete-frame adaptation

Reference: https://github.com/kot149/zmk-scroll-snap
Pinned revision: `6b2dccaab2d5b99ca8b79300b9a792fefb01c42d` (v1 resolved 2026-11-16).
The upstream source, binding, defaults and MIT license here are reference
material, not an implicitly updated dependency or a second compiled processor.

LisM compiles `src/lism_device_scroll_snap.c` for the receiver only. This
implements automatic horizontal/vertical alignment using complete signed XY
radio frames before unpacking. Upstream handles axes separately and its default
10-sample gate / 200ms lock is not appropriate for this low-latency path.
Its diagonal branch is also unfinished. This is a LisM adaptation, not the
unmodified kot149 module or a claim that all upstream options are supported.

Device (4) only: process the first complete frame immediately; initial ties
choose vertical, later ties retain the previous axis. A 40ms non-refreshing
lock suppresses near-diagonal jitter. Pure perpendicular or >=2:1 motion can
switch immediately; after the lock, a 25% perpendicular advantage is enough.
120ms idle or a layer change clears direction and fraction. The original 1/16
scale is preserved, using 32-bit arithmetic; Y inversion remains downstream.
Fractional motion below one wheel step accumulates, without batching frames.
The filtered secondary axis and fractional old-axis residue are intentionally
discarded; this is axis snapping, not free diagonal scrolling.

PAW, ESB, ordinary cursor, Nav and Mark processing are unchanged. A software
regression runs this actual processor with the pinned unpacker/mapper/transform
and signed packed XY including extrema. Physical scroll feel remains untested.
