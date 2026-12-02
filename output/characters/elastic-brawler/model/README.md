# Elastic brawler: assembled character

Open **elastic-brawler-polished.blend** to inspect the separate character file.
All textures are packed. Your existing arena and kit files are unchanged.

Use **View → Cameras → Active Camera** for the studio view, or orbit around the
character in Material Preview. Select `ElasticBrawler_Rig` and enter Pose Mode
to test the skeleton. The file opens in the neutral A-pose; it has no gameplay
animation clips yet.

To bring it into another Blender scene, use **File → Append**, choose this file,
then **Collection → ElasticBrawler_Character**. Move the `ElasticBrawler` root
to place the whole character. The studio floor, lights and camera are separate.

- One skinned mesh; six textured material slots.
- 65 bones from the supplied rig, with normalized weights and at most four
  bone influences per vertex.
- 1.8 m tall, feet at ground level, Blender forward direction `-Y`.
- 22,989 vertices and 44,795 triangles before GLB vertex splitting at UV seams.
- Original 4K color textures retained. UVs remain separate per material.
- Sleeve-covered skin is removed to prevent overlap. Hidden clothing boundaries
  are intentional; this is not a watertight model for printing.
- No paid generation was used in this assembly pass.

**elastic-brawler-polished.glb** contains the character and rig without the
studio setup, with embedded textures. Importing it back into Blender was checked
against the saved assembly. Geometry, UVs and skeleton are included; stretch
attacks, Haki materials and gameplay clips remain future work.

Previews: `preview-three-quarter.png`, `preview-front.png`, `preview-back.png`,
`preview-gameplay.png` (steep-angle close-up), and `preview-rig-check.png`
(temporary arm/leg pose used for checking weights).

`assembly.json` records cleanup counts, source hashes and validation results.
The reproducible assembly tool is `tools/blender/characters/assemble_elastic_brawler.py`.

## Polish pass

`tools/blender/characters/polish_elastic_brawler.py` polished this file against
`../character-sheet.png`. The state before polishing is kept as
`elastic-brawler-polished.pre-polish.blend` (and `.glb`).

- **Sandals:** soles widened to the foot plus about 1 cm, so the toes no longer
  hang over, and thinned so the foot stands on the insole instead of sinking into
  it. Straps widened and shrink-wrapped onto the forefoot at about 2 mm clearance.
- **Sash and jacket:** the band is worn under the open jacket, which is lifted
  clear of it. The knot and tails sit in front of the jacket, with the jacket
  tucked behind them. The band now follows the torso bones.
- **Buttons:** flattened from about 5 cm deep pegs to flat buttons seated on the
  jacket front, facing out along the cloth. They follow the jacket's weights.
- **Rig:** the unweighted end bones (`HeadTop_End`, `*Toe_End`, finger tips)
  were shortened so they stay inside the mesh. Deformation is unchanged. The rig
  now shows as sticks.
- **Textures:**
  - the forehead and temple skin under the hair is evened out: no dark baked
    patch or seam;
  - light specks on the hair and grey specks on the sash and buttons are removed;
  - the skin is shifted from orange to the sheet's tan (#DDA073).

  The edited maps are packed as `ElasticBrawler_*_color`; the generated source
  JPEGs are unchanged.
- **Checks** (recorded in `assembly.json` under `polish`):
  - 0 sandal-strap vertices inside the foot;
  - 0 button vertices inside the jacket;
  - 0 jacket vertices inside the sash;
  - valid weights (4 influences at most), rest pose unchanged, rig still moves
    the mesh.

## Animation

`tools/blender/characters/animate_elastic_brawler.py` adds three looping, in-place
clips from Mixamo (`../animations/`) to the rig. The state before this pass is kept as
`elastic-brawler-polished.pre-anim.blend` (and `.glb`).

| Clip | Source | Length | Natural ground speed |
|---|---|---|---|
| `Idle` | Idle.fbx | 10.0 s | standing |
| `Walk` | Walking.fbx | 1.03 s | 1.26 m/s |
| `Run` | Running.fbx | 0.63 s | 4.11 m/s |

- Each clip is an action on its own (muted) NLA track; in Blender, pick it in the
  Action Editor or unmute its track to preview it.
- The rig rests in an A-pose and Mixamo in a T-pose, so each bone copies the source
  bone's direction, not its rotation from rest. Hips motion is scaled to the shorter
  legs and the clips are lowered or raised so the soles touch the ground.
- The ground speeds are measured from the planted foot; the engine's speed blend uses
  them, so feet don't slide at those speeds.
- The GLB contains the three clips (linear, 30 fps). `preview-animation.jpg` shows
  8 frames of walk and run (side, front) and idle.
- To change a clip, replace the FBX (In Place, 30 fps) and re-run the script with `-- all`.
- The root scale and rig rotation are baked into the rig and mesh data, so every
  object in `ElasticBrawler_Character` has an identity transform. This keeps the
  character upright when the engine parents it to a turning player.
