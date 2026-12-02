# Arena material comparison

The canyon polish was applied to the main **arena-02** on 25 November 2026.
Your normal engine launch now uses it. The comparison commands below switch
between the current arena and the snapshot saved immediately before promotion;
both keep the existing character and animations.
The visual rules remain in `docs/artdirection.md` and `docs/palette.json`.

From the repository root:

```sh
python3 tools/material_review.py run polished
python3 tools/material_review.py run original
```

Close one window before launching the other. Both use the same built engine and
copied project settings. The normal engine launch uses the main project with the applied polish.
Only `output/material-review/runtime/Assets/Game/Project.json` changes when switching.
The active backup and integration report are identified by `latest-integration.txt`.
The older images and isolated `arena-02-polished` package below are archived study
outputs; they predate the character's addition to the main arena.

## What changed

- Five separate color maps: clay top, clay side, sand, water and wood.
- The native generated drafts were **1254 × 1254**. The delivered maps are
  **2048 × 2048 upscales**, sharpened gently and edge-finished. No API key was used.
  Upscaling does not create native 2K detail.
- Repeated edges have identical RGB values. Clay side repeats horizontally;
  vertically it is a full-height wall profile rather than a repeating tile.
- Wall bevels use the same surface classification for material assignment and UVs.
- Water surface UVs sample the new XY texture rather than a shoreline-gradient strip.
  Bank colors are softened. Pool geometry and layout are preserved.
- Existing wood geometry gets local vertex shading in the engine's `COLOR_0` layer,
  lighter upper faces, and a restrained upper-edge highlight on metal bands.
- The barrel rim's covering disk caps are removed in both the study and main arena, exposing
  its existing recessed lid boards. The source kit recipe is unchanged.
- Sand retains the arena's existing broad variation and contact shading.
- Grass geometry, gameplay layout, camera and authored collider/script components
  remain as in the source arena. The blade silhouette still needs separate work.

## Files to review

- `engine-before-start.png` / `engine-after-start.png`: actual engine, authored camera.
- `engine-before-centre.png` / `engine-after-centre.png`: actual engine, identical
  translated camera focused on the centre of the arena.
- `engine-before-props.png` / `engine-after-props.png`: actual engine, matching
  close-up cameras on the crate and barrel.
- `before.png` / `after.png`: Blender previews, not engine screenshots.
- `arena-02-polished.blend`: independent Blender copy. Select
  `Arena02_MaterialReview` if another scene is active.
- `../material-textures/polished-2k/`: reusable PNG textures, the lighter wood
  variant, and the unique arena ground map.
- `runtime/Assets/Game/Scenes/arena-02-polished/`: imported scene, catalog,
  GLB, materials, textures and scripts.

The runtime review references unchanged shared/engine assets through symlinks.
It is meant to run inside this checkout, not as a portable game distribution.

## Verification and regeneration

```sh
python3 tools/material_review.py check
```

This checks map dimensions, exact repeated-edge continuity and the recorded
hashes of the pre-promotion backup. Exact edge
continuity is not a guarantee that a large repeating field has no visible motifs;
judge that from the gameplay camera too.

`python3 tools/material_review.py prepare` rebuilds the PNG study from its native
drafts. To rebuild the independent scene in Blender with the Haki add-on enabled:

```python
import runpy
review = runpy.run_path('/home/nginze/Documents/engine-sandbox/tools/blender/arenas/material_review.py')
review['apply']()
review['export']()
```

The script appends a fresh copy of the saved source arena if no study scene exists.
It does not overwrite the source Blender file. Its Haki export uses the existing
add-on metadata and importer, exporting only the active study scene and its active
vertex color layer. The archived study stays separate; its approved finish is now
applied to the main arena.
