#!/usr/bin/env bash
set -euo pipefail

# Regenerates all 5 high-resolution STLs and verification PNG renders
# using OpenSCAD's fast Manifold CSG backend.

DIR="$(cd "$(dirname "$0")" && pwd)"
STL_DIR="$DIR/stl"
RND_DIR="$DIR/renders"
OPENSCAD="${OPENSCAD_BIN:-$(command -v openscad)}"

mkdir -p "$STL_DIR" "$RND_DIR"

echo "==> Exporting STLs (OpenSCAD Manifold backend, \$fn=72)..."
"$OPENSCAD" --backend=manifold -o "$STL_DIR/front_bezel.stl"       "$DIR/front_bezel.scad"
"$OPENSCAD" --backend=manifold -o "$STL_DIR/back_shell.stl"        "$DIR/back_shell.scad"
"$OPENSCAD" --backend=manifold -o "$STL_DIR/stand_desk_15deg.stl"  -D "tilt_deg=15" "$DIR/stand.scad"
"$OPENSCAD" --backend=manifold -o "$STL_DIR/stand_shelf_5deg.stl"  -D "tilt_deg=5"  "$DIR/stand.scad"
"$OPENSCAD" --backend=manifold -o "$STL_DIR/snap_fit_test.stl"     "$DIR/snap_fit_test.scad"

echo "==> Rendering verification PNGs..."
# Front 3/4 view (front screen faces +Y after rotate([90,0,0]), so azimuth ~160° looks directly at FRONT!)
"$OPENSCAD" --backend=manifold --imgsize=1600,1000 --colorscheme=Tomorrow \
    --camera=0,0,27,76,0,160,190 -D 'mode="assembled"' \
    -o "$RND_DIR/assembly_front.png" "$DIR/assembly.scad"

# Rear 3/4 view (azimuth ~330° looks cleanly at REAR: dovetail stand, USB-C recess, ESP32 micro-vent!)
"$OPENSCAD" --backend=manifold --imgsize=1600,1000 --colorscheme=Tomorrow \
    --camera=0,0,26,72,0,330,195 -D 'mode="assembled"' \
    -o "$RND_DIR/assembly_rear.png" "$DIR/assembly.scad"

# Longitudinal cross-section through Y=0 looking directly into the cut face (+Y side removed!)
"$OPENSCAD" --backend=manifold --imgsize=1600,1000 --colorscheme=Tomorrow \
    --camera=0,-2,7,102,0,180,155 -D 'mode="section_usb"' \
    -o "$RND_DIR/assembly_side_section.png" "$DIR/assembly.scad"

# Transverse snap-fit cross-section through X=+23 mm looking straight at the cut face!
"$OPENSCAD" --backend=manifold --imgsize=1600,1000 --colorscheme=Tomorrow --projection=ortho \
    --camera=23,0,7,90,0,90,130 -D 'mode="section_snap"' \
    -o "$RND_DIR/section_snap.png" "$DIR/assembly.scad"

# Exploded architectural view (all 5 components — bezel, board, back shell, 90° USB-C plug, stand!)
"$OPENSCAD" --backend=manifold --imgsize=1600,1000 --colorscheme=Tomorrow \
    --camera=0,-8,22,64,0,235,280 -D 'mode="exploded"' \
    -o "$RND_DIR/exploded.png" "$DIR/assembly.scad"

echo "==> Done! Exported STLs:"
ls -lh "$STL_DIR"/*.stl
echo "==> Verification renders:"
ls -lh "$RND_DIR"/*.png
