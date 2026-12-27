#!/usr/bin/env python3
"""Generate a Sponza scene with a camera that frames the grid."""

import argparse
import math

p = argparse.ArgumentParser()
p.add_argument("cols", type=int, help="entities along X")
p.add_argument("rows", type=int, help="entities along Z")
p.add_argument("--dx", type=float, default=34.0, help="X spacing")
p.add_argument("--dz", type=float, default=22.0, help="Z spacing")
p.add_argument("--guid", type=int, default=2)
a = p.parse_args()

if a.cols <= 0 or a.rows <= 0:
    p.error("cols and rows must be positive")
if not (math.isfinite(a.dx) and math.isfinite(a.dz)):
    p.error("dx and dz must be finite")

# Sponza is about 30 by 19 world units. Keep the 8x8 scene's camera angle and
# scale its distance by the grid footprint, including the outer buildings.
width = (a.cols - 1) * abs(a.dx) + 30
depth = (a.rows - 1) * abs(a.dz) + 19
distance_scale = max(1.0, width / (7 * 34 + 30), depth / (7 * 22 + 19))
eye_xz = 195.0 * distance_scale
eye_y = 5.0 + 70.0 * distance_scale

print(f"""schemaVersion: 1
camera:
  position: [{eye_xz:.3f}, {eye_y:.3f}, {eye_xz:.3f}]
  target: [0.0, 5.0, 0.0]
entities:""")

for r in range(a.rows):
    z = (r - (a.rows - 1) / 2) * a.dz
    print(f"  # Row {r + 1}")
    for c in range(a.cols):
        x = (c - (a.cols - 1) / 2) * a.dx
        print(f"""  - components:
      - type: Transform
        position: [{x}, 0.0, {z}]
      - type: Model
        guid: {a.guid}""")
