# Bottom dwellers and ribbon grass

Original transparent artwork for a cherry shrimp, a horned nerite snail and a ribbon-grass clump. Run `python tools/pack_life.py` with Pillow and NumPy to rebuild `sprites.inc`.

Each sprite has a row directory and spans of RGB565 palette indices plus four-bit alpha values. Lighting palettes match the planted tank, clear stream and blackwater habitats. The shrimp poses animate the tail, legs and antennae. The snail poses animate the foot and feelers. Grass bends above its fixed crown at runtime.
