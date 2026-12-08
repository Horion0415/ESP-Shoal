# Swimming and habitat interactions

Trace one interaction from input to world state to pixels in [shoal_core](../../../../components/shoal_core/). A touch on the tank and a Studio command can call the same C function. Keep behavior there so a DIY port inherits it.

| What to change | Where to start | What to observe |
| --- | --- | --- |
| Swimming and tail strokes | `move_fish()` in `shoal.c` steers and advances effort and phase. `shoal_render.c` projects the body and tail. | Track the same species through a powered stroke, a glide and a turn in each direction. Run `swimming` and `fin_motion`. |
| Food and mouth contact | `shoal_feeding.c` owns food selection and bites. Check the species' food mask and lip landmarks for a species-specific change. | Offer compatible food, pause at contact and check the pellet reaches the mouth. Run `feeding_render`. |
| Shrimp and plants reacting to a tap | Follow `shoal_tap()` in Knock mode to `shoal_startle()`, then `shoal_life_startle()` in `shoal_life.c`. Larger wildlife use `shoal_fauna_startle()`. | Tap beside an animal and then far away. Compare its response and recovery. |
| Water, sand and breeding | `shoal_water.c` samples current and draws surface effects. `shoal_ecology.c` owns sifting and nursery state. | Follow one bubble to the surface, a wafer to the sand or a nursery through a stage change. Run `water_current`, `bubble_surface` or `aquarium` as appropriate. |

For example, to make shrimp dart a shorter distance after a knock, adjust the shrimp response in `shoal_life_startle()` or the motion it triggers. Use the same seed, habitat and tap for the comparison. If a pose grows or moves outside its old bounds, update its footprint and check that both the old and new positions redraw without trails.

For a tail change, build the host tests and run the two swimming checks.

```sh
cmake -S tests -B build-host
cmake --build build-host
ctest --test-dir build-host --output-on-failure -R '^(swimming|fin_motion)$'
```

For new plant or wildlife artwork, use the matching `tools/pack_life.py` or `tools/pack_fauna.py` to regenerate `sprites.inc` from its source images. Rebuild the native consumer to pick up those sprites. Studio's draw time and refreshed area help compare changes with the same school and light. Measure device frame rate on the target when that is part of the request.
