# Architecture

Everything visual is computed by SYCL kernels on the Max 1100 (PVC). The CPU
only handles input, small per-frame decisions, and asset loading. The RTX 5070
only displays finished frames.

## Hardware and data flow

```
 keyboard/mouse (X11)
        |
        v
   main loop (CPU) --- GameInput ---> gameTick kernel (PVC, gameQ)
        |                               player physics, orb pickups,
        |  <-- GameState (64 B) ---     camera collision
        |
        |-- pose character (CPU) --> character bake kernel (PVC, q)
        |
        |-- wavefront path tracer (PVC, q): ~20 kernels per sample  }
        |-- denoiser (PVC, q): temporal + 5 a-trous passes      } at the internal resolution
        |-- upscaler (PVC, q): jittered samples -> window res, sharpen (when render scale < 1)
        |-- tonemap + HUD (PVC, q)
        |
        |-- copy frame to host memory (PVC copy engine, copyQ)
        v
   display thread (CPU) --> Vulkan on the RTX 5070 (zero-copy import of the same host pages)
```

Three in-order SYCL queues on the PVC:
- **`q`** renders. Everything that changes world data for the current frame
  (character upload and bake) is enqueued here too, so it is ordered with rendering and can't race it.
- **`gameQ`** runs the tiny physics tick and the NPC walk. On the Max 1100 it still runs behind work already queued on `q` (one compute engine): a read-back of its results waits for the previous frame's render. The NPC walk is therefore pipelined (each frame uses the walk queued the frame before); the player's tick is read back at once (`PVC_PROFILE` prints the host's wait as `game step + readback`).
- **`copyQ`** copies finished frames to host memory, overlapping the next frame's rendering.

## Source files

| File | What it is |
|---|---|
| `main.cpp` | Window, input, main loop, wiring of all systems, environment options |
| `vecmath.hpp` | `V3` float3 math, shared by host and device |
| `scene.hpp` | The SDF world: `scene()` / `sceneSolid()`, materials, sky/sun, camera rays, `WorldState` (device global), orbs, character SDF evaluation, the legacy megakernel tracer |
| `wavefront.hpp` | `WavefrontPT`: the main path tracer (one small kernel per stage, compacted ray queues) |
| `probes.hpp` | Light probes (on in the open world; `PVC_GI=off` to trace every bounce): `ProbeGrid`, three camera-centred lattices (1, 4, 16 m) of L1 SH irradiance plus depth in 16 directions; `probeIrradiance` for shade; the probes' rays run through `WavefrontPT::traceProbes` on a second, small `WavefrontPT` |
| `denoise.hpp` | `Denoiser`: SVGF-style temporal + a-trous filter, G-buffer |
| `upscale.hpp` | `Upscaler`: temporal upscaling (TAAU) from the internal to the window resolution, plus sharpening |
| `post.hpp` | `PostFX`: bloom mip chain, GPU auto exposure; `gradeColor()` |
| `mesh.hpp` | Triangles (`Tri`, `TriPos`), OBJ loader, procedural knot, TBB binned-SAH BVH builder, BVH traversal on the GPU |
| `embree_backend.hpp` | `EmbreeScene`: Embree 4 SYCL scene for the hardware RT units, cutout filter |
| `materials.hpp` | glTF-style PBR materials, texture atlas, sampling, alpha test |
| `gltf.hpp` | glTF 2.0 loader (cgltf + stb_image), parallel texture decode |
| `bake.hpp` | Mesh to SDF baking on the GPU, baked grid sampling |
| `terrain.hpp` | Open world: noise, island heightfield bake, tree/rock cells, coarse max tiles, terrain queries |
| `crowns.hpp` | Oak and birch crowns: built from lobes and leaf clumps on the host, baked into 3D distance and shade grids on the GPU, looked up by `objectSDF` |
| `sky.hpp` | Atmosphere (single scattering) sky table on the GPU, time of day → sun/moon/light/exposure |
| `world.hpp` | Scene files: loads each model once, bakes it, places `model` (traced) and `prop` (baked SDF) entries |
| `house.hpp` | Procedural village houses: a triangle mesh of non-overlapping boxes and prisms, materials and small detail textures |
| `game.hpp` | `GameState`, player physics, camera collision, orb pickups |
| `staging.hpp` | Pinned (USM host) staging ring for per-frame uploads: `stage(&x, n)` so a `q.memcpy` doesn't block the CPU |
| `ui.hpp` | GPU UI: bitmap font, per-frame draw list (rects + text) drawn by one kernel, immediate-mode widgets (slider, button, swatch) |
| `customizer.hpp` | Character customizer panel layout and palettes |
| `character.hpp` | Parametric SDF character: parameters, skeleton animation (walking, work poses with a tool), per-frame GPU bake |
| `dialogue.hpp` | What NPCs say: facts (`TalkInfo`), written lines (`npcSay`), the language model's prompt (`npcPrompt`) and reply checks (`npcClean`, `npcCheck`) |
| `forage.hpp` | Things growing wild to pick (`Forage`): placed once from the terrain's objects and slopes, a 32 m grid for nearby lookups, picked spots regrow after `kRegrowDays` (deadwood `kRegrowWood`) |
| `errand.hpp` | Villagers' needs (`NpcNeed`, rolled daily) and the errands that meet them (deliver, borrow, visit, orbs, fetch), each villager's memory, village gossip (`Village`); the lines for them (`TalkSpecial`) |
| `llm.hpp` | `DialogueLLM`: optional language model (llama.cpp) on a CPU worker thread, prompt prefix cache |
| `footprints.hpp` | Footprints in the snow: steps recorded on the host (`Footprints`), the GPU's list and cell grid near the player (`SnowPrints`); no SYCL |
| `npc.hpp` | NPCs: GPU movement (`npcTick`), host posing, one batched GPU bake for all of them (`NpcCrowd`) |
| `walkgrid.hpp` | Where villagers can walk: a 0.5 m grid built on the GPU, connected regions, A* paths straightened into waypoints (`WalkGrid`) |
| `vkpresent.hpp` | `VkPresenter`: Vulkan swapchain on the 5070, imports host frame buffers |
| `displaythread.hpp` | `DisplayThread`: presents on its own thread (vkQueuePresent blocks ~11 ms here) |
| `assets_impl.cpp` | The only other translation unit: cgltf + stb_image implementations (host only) |
| `build.sh`, `play.sh` | Build (AOT for PVC, links Embree if present); build-if-needed and run |
| `tests/errand_test.sh` | Plays every need and its errand through `Village` on the host (offer, reminder, steps, thanks, gossip, the friend's visit), checks the daily roll, hints and fading, the errand queue (three held, a fourth refused, focus, brought forward by talking, waiting ones moving on, the next one up), the woodcutter's axe (the first hand lent, or a FRIENDLY greeting at work; not a stranger's; then remarks on what you've split), jobs (shared out, work gifts once a day, work talk, products as rewards, lending a hand once a day), cooking (recipes, a full bag, dishes as gifts, the meal need), a place of your own (word of the empty house, the key at three friendly villagers and not from a stranger, the chest's limits, the workbench (ingredients used, a full bag refuses, a crafted gift), furniture (made into your arms, one carried at a time, the limits of a kind and in all), things on show (put up, taken down, the wreath mentioned, the visitor admiring the shelf), friends calling about 2 days in 5, the visitor's present at your door), and that each written line passes `npcCheck` |
| `tests/footprints_test.sh` | Footprints on the host: prints at a stride, alternating sides; none off the snow or across a jump; every near print named in its cell; filling in (faster while it snows); full cells keep the newest |
| `tests/golden.sh`, `tests/imgdiff.py` | Golden-image regression test: fixed views compared with `tests/golden/*.png` |
| `third_party/` | cgltf, stb, Embree 4.4.1 (source, build tree, install) |

Everything except `assets_impl.cpp` compiles as one translation unit (`main.cpp`).

## The world

The world is two things traced together:

1. **The SDF world** (`scene()` in scene.hpp). A function from a point to the
   distance to the nearest surface plus a material id. Rays march through it.
   - Material ids:

     | id | what |
     |---|---|
     | 0 | checker floor |
     | 1 | pillars (infinitely repeated) |
     | 2 | bobbing glossy blue sphere |
     | 3 | orbiting red emissive sphere |
     | 4 | triangle mesh (its own material from the `MaterialSet`) |
     | 5 | baked prop |
     | 6 | orb |
     | 7 | character |

   - `sceneSolid()` is the same world without orbs and the character. Physics and the camera collide with it.
2. **One triangle mesh**, traced by our BVH (`traceMeshInline`) or by Embree on
   the hardware RT units (`embreeClosest` / `embreeOccluded`). The closer of the two hits wins.
   It is the merge of every `model` entry in the scene file, transformed to world space.

**Scene loading** (`World` in world.hpp):
1. Every distinct file is loaded once and centered. Materials and textures from all files go into one `MaterialSet`.
2. Each model is baked into its own SDF on the GPU, using a temporary BVH of just that model.
3. Each entry becomes a `PropInstance`:
   - `kPropRender` (props) is drawn and solid in `sceneSolid`.
   - `kPropCollide` (traced models) is only a collision proxy, used by `collideDist`.
   - Drawn instances come first in the array, so `scene()` loops only over those.

**Dynamic world data lives in one device global**, `gWorld` (`WorldState` in
scene.hpp): baked grids and their instances, the orb bitmask, and the character. Kernels
read it without extra arguments. The host writes all or part of it with
`q.memcpy(gWorld, &src, size, offsetof(WorldState, field))`.
- The type must stay trivially default constructible: no default member initializers.
- Host source memory for async copies must outlive the copy. The main loop uses small ring buffers (`poseRing`, `charRing`).

## Open world (terrain.hpp, sky.hpp)

A scene file with a `terrain` line sets `WorldState::open`, and `sceneSolid()` then uses `openSolid()` instead of the gallery's floor and pillars. Imported models and props work the same in both.

**Baked at startup on the PVC** (`Terrain`, about 50 ms):
- **Heightfield:** 4096² samples at 0.5 m, a 2 km island. `islandHeight()` combines domain-warped fBm for continents and hills with ridged noise for mountains, flattens the start, and sinks the edges into the sea. The gradient is stored too (half2), for smooth normals.
- **Objects:** one per 8 m cell (pine, oak, birch, rock, or none), chosen from a forest-density noise, height and slope. Each is jittered (±0.6 m), but stays `kObjMargin` inside its cell, so crowns may reach at most about 2.4 m from the trunk. Points in `clear` (the start, the orbs) are kept free.
- **Erosion** (`erodeIsland`, before the height bake): droplet erosion on a 1024² grid (2 m) over the island. One work-item per raindrop; 2M drops in 32 sequential batches so later drops follow earlier channels. Drops of a batch read the heights as the batch started and add their changes (eroding a 3x3 brush, depositing bilinearly) to a delta grid with fixed-point integer atomics, applied after the batch, so the island is identical on every run. They never cut below sea level, and stop in the sea. Many drops of a batch can fill the same pit, so afterwards an opening (3x3 min, then 3x3 max) cuts deposits that stand more than 1 m above it, never below the pre-erosion ground; without it, pits grew into needles up to 100 m tall. The height change is added bilinearly to the 0.5 m heightfield, so the fine noise stays. Eroded and deposited totals (3x3 blurred) become the `wear` map (half2) that `terrainAlbedo`/`grassCover` read: rock and dark streaks in gullies, gravel fans and thinner grass on thick sediment. `PVC_EROSION=0` turns it off (or `=0.5` for half the drops).
- **Paths** (`path` lines, before erosion): distance to the nearest path segment on a 2048² half grid (`TerrainView::path`, `pathDist()`), with a little noise so edges wander. The height bake lowers the ground about 12 cm along paths; placement keeps objects 3.4 m away; `grassCover` and `terrainAlbedo` turn it into bare earth with pebbles.
- **Water** (`applyWater`): a Fresnel mirror plus emitted "body" light. In the open world the body light is the bottom seen through one refracted ray (heightfield lookup, no marching), lit by sun and sky and absorbed per meter, blended into the deep color; shallow water near the waterline gets animated foam (diffuse white, mixed into the mirror).
- **Saves, compass, points of interest** (savegame.hpp, main.cpp): the save file holds the GameState (position, velocity, orbs collected, timer, `alive` orb mask that gameTick mirrors from WorldState::orbAlive) plus time of day, weather, view and the discovered-POI mask. Loading writes the GameState to the device and the mask into `gWorld`. The compass and POI discovery are host-side (a few dozen points per frame) and drawn through the UI draw list.
- **Atmosphere** (atmosphere.hpp; open world): `WavefrontPT::bakeSunShadow` rebuilds a 512² orthographic sun shadow map each frame (basis and snapped center set on the host in `SkyState`). The same launch bakes a 1/32 slice of the far map (1024² over 1.2 km, double-buffered: `farShadowFrame` on the host fixes each bake's light, axes and center, and swaps it into `SkyState::shFar` when done). Shading looks up the near map, else the far one (`sunShadowMapped`): bounce rays for the whole sun shadow, camera hits beyond their first `MarchLimits::mapNear` (20 m) of marching. `WavefrontPT::fog` runs on camera rays between sdfHit and shade: valley fog + haze sampled with shadow-map visibility (light shafts) near the camera, analytic height fog beyond, then the aerial haze. It adds in-scattered light to the radiance and to the G-buffer's `fog` channel (kept out of the denoiser's albedo demodulation) and dims the path throughput. `sky.valley` and `sky.shaft` (density per meter) are set per frame from the time of day and rain.
- **Ground detail:** bushes (`kObjBush`) fill some empty cells, more at forest edges. Rocks are ellipsoids cut by 5 random planes, mossy on top. Flowers live in `grassTrace`: in noise patches (`flowerPatch`) the first blade of a column becomes a straight stem with a sphere head, returned as material 16 (`flowerAlbedo`: one palette color per clump).
- **Tree shapes** (`objectSDF` in scene.hpp), all varied per tree by its hash:
  - Pine: trunk plus 5 stacked capped cones with drooping, ragged skirts, smooth-unioned. A bounding cone skips the tiers when a point isn't near the foliage.
  - Oak: trunk, three branches (only evaluated below the crown's middle and within 1.55 sizes of the trunk top) and a baked crown.
  - Birch: slender leaning trunk with white bark and dark marks, and a tall, narrow baked crown.
  - Baked crowns (crowns.hpp): 8 variants per type, built at startup (4 ms, 16.9 MB). `crownShape` makes each on the host: oaks a core, 6-8 lobes round it and one on top; birches 6-7 small lobes stacked up a leaning axis, stretched upward. Leaf clumps (spheres, about 28 per lobe on a jittered Fibonacci sphere) sit on each lobe where no other lobe covers it, some left out as gaps. `bakeCrowns` samples, on a grid of about 0.085 tree sizes, the smooth union of the clumps over the lobes' inner mass plus two octaves of value-noise bumps, then lowers each value to at most a neighbor's plus the spacing (24 passes) so the slope along each axis is at most 1, and keeps a lower bound. A second grid holds the shade: how far out of the inner mass a point is, and its clump's tint. `objectSDF` picks the variant by hash bits, mirrors it by another, turns it by the tree's yaw and scales by its size; `crownDist` is a trilinear lookup (outside the box: the distance to the box plus most of the margin the crown keeps inside it, and within 0.4 tree sizes of the box the larger of that and the grid at the nearest point on the box less the way there, so distant rays, whose hit tolerance is up to 0.3 m, don't stop on the box's faces).
  - Wind (`treeSway`): pines, oaks and birches bend along +x+z by up to `kSwayMax` (0.14 sizes) at the top, as the square of the height, each at its own phase, in gusts rolling across the island (`sky.cloudTime`, frozen when paused). Away from a tree, the still tree's bounds less `kSwayMax` are returned first, which spares the sines.
  - Leafy bumps (`leafy()`): on pines and bushes, two octaves of sine products, added only near the surface and faded out between 25 and 50 m from the camera.
  - Colors: per-tree hue, about 1 in 9 broadleaf trees in autumn colors. Broadleaf crowns take their shade from the grid (dark crevices, lighter yellower tips, a tint per clump) and, within 45 m, a leaf texture of 3D value noise on the swaying crown (in the albedo: the denoiser keeps it). Oak bark has furrows (noise stretched up the trunk).
- **Coarse max tiles:** for 16 m and 128 m tiles, the highest terrain or object top in the 3x3 tiles around each tile.
- **Slope tiles** (`slopeK`, one half4 per 4 m tile): the steepest terrain slope G within reach of a step of up to 4, 16, 64 and 128 m (4 m and 16 m tiles dilated 3x3, 16 m tiles dilated 9x9, 128 m tiles dilated 3x3), stored as the step factor 0.95 / sqrt(1 + G²).
- **Clearance map** (`clear`, a float4 per 2 m texel, 4x4 per object cell): the horizontal gap from the texel to the nearest footprint (`objectReach`) of another cell's object, the highest top among objects within that gap + 8 m, the gap to all the others, and the cell's `emptyR`.

**Distance (`openSolid`)** is all O(1) grid lookups, the same work for every lane:
1. Above the whole world: the height above the top.
2. Coarse tiles: min(tile size, height above the tile max). This gives steps of up to 128 m above the ground.
3. Near the ground: min(terrain bound, objects bound).
   - Terrain: (height above the ground) × the slope factor, for each step length up to 4, 16, 64, 128 m; the largest that stays within its length.
   - Objects: the exact distance to the object in this cell, and for all other cells' objects the clearance map's bound (gap to their footprints, or height above their tops), never below the distance to the cell border + margin (objects stay that far inside their cells; the marcher takes a bound near 0 as a hit).

Water is a plane at y = 0 in `scene()`. It is not in `sceneSolid()`, so you can walk on the lake bed. It is a Fresnel mirror (`applyWater`) with animated ripple normals.

**Grass** (`grassOnRay`, `grassTrace` in scene.hpp, material 13):
- Not in `scene()`: millions of thin blades would make every ray take tiny steps.
- After `sdfHit` finds a terrain hit within `sky.grassR` (40 m) of the camera (camera rays only; bounce rays land on the grass-tinted ground), it walks only the stretch of the ray inside the 0.5 m grass layer, column by column on an 11 cm grid (2D DDA, at most 48 columns).
- Each column has up to 3 blades (hashed position, height, lean, wind sway). A blade is a tapering tube from root to tip, tested against the ray in closed form (closest points of two lines). Blades are never thinner than about a pixel.
- Rays that start inside the layer (bounce and shadow rays from the ground or blades) walk out of it the same way, so grass shades the ground and itself.
- Density follows the terrain colors (`grassCover`: none on beaches, rock, snow; thin on dirt) and fades out towards `grassR`. Beyond that, the ground color is blended toward the grass color.

**Clouds and weather** (`CloudMap` in sky.hpp; `cloudsAlong`, `cloudShadow` in scene.hpp):
- A layer from 1.5 to 2.7 km. Its shape is a tileable 512² noise map (40 m texels, baked once on the GPU), scrolled by the wind and thresholded by `sky.cover`. Thicker cover grows taller clouds; heavy cover becomes a continuous deck. A cheap 3D value noise erodes the edges.
- Camera and mirror rays that miss everything march the layer (32 jittered steps, 2 light samples each) in `shade`: single scattering with a two-lobe phase function, a softer multiple-scattering term, and grey ambient light. Far clouds fade into the horizon haze.
- Diffuse bounce rays and the fog color use one cover lookup instead of marching.
- Ground shadows: the sun's shadow ray weight is multiplied by the cover where the ray crosses the middle of the layer (one lookup).
- Weather (G key) eases the cover toward clear / fair / cloudy / overcast. Above 0.85 cover it rains: screen-space streaks in the display kernel (`rainStreaks`), wetter ground (`sky.wet`: darker albedo plus a faint glossy lobe), and 5x the fog.

**Sky** (`SkyLUT`, `skyForTime`):
- Every frame, a 256x128 lat-long table of single-scattering Rayleigh + Mie sky radiance for the sun and the moon is integrated on the GPU, including the planet's shadow (twilight). It takes 16 view × 6 light samples per texel.
- The host computes the sun's direction from the hour and its color from air-mass transmittance.
- It picks the light for next-event estimation: the sun by day, the moon by night. It also sets the exposure, which is higher at night.
- All of that is `WorldState::sky`, uploaded through a ring of host copies like the character.

**Rays:**
- Camera rays and mirror bounces (tracked per path in `spec_`) also see the sun and moon disks and the stars (`skyDirect`). Diffuse bounces get the sun only through NEE, so it isn't counted twice.
- Fog (aerial perspective) is applied at the first hit in `shade`: radiance × T + horizon sky color × (1 − T).
- `MarchLimits` gives the open world longer rays: 4 km primary, 300 m bounces, 400 m shadows.
- `march()` stops rays that are climbing above `sky.rayTop`, the top of the world or the player.
- The fire's smoke (atmosphere.hpp `smokeAlong`) is integrated in the fog pass, camera rays only: a column over the fire that widens and drifts with the breeze (`smokeAxis`), with noise scrolling up for billows, lit by the sun (shadow map), the sky and the fire. Only rays through its bounding cylinder take samples.
- Shadow rays first run `terrainAlong()` (scene.hpp): a heightfield-only march whose step is the gap to the ground divided by how fast it can close along this ray (descent + steepest slope within reach x horizontal travel; `TerrainView::slopeG`, floats per 4 m tile). It returns a distance not past the first ground or water hit (1e30: none in range). `march()` passes `tAlong - d` down to `openSolid`, where it raises the heightfield and water terms (`along`): objects still bound the step as usual. Camera and bounce rays don't use it (no gain; FINDINGS.md).

## Path tracer (wavefront.hpp)

Per sample, `generate` makes one camera ray per pixel. Then, for each bounce (4 at most):

| Stage | Work |
|---|---|
| `meshHit` | closest mesh hit (our BVH or Embree) |
| `sdfHit` | march the SDF up to the mesh hit; normals from `sdfNormal()` |
| `npcHit` | NPCs, primary rays and first bounce only (skipped when none are drawn): see "NPCs" below |
| `itemRays` / `shadowItem` | small things on the ground (`WorldState::items`: the errand item and the nearest plants to pick, up to 32). `itemHit` in scene.hpp: a sphere around them all, each one's bounding sphere, then a short march of that item alone. Camera rays and their shadows only, and only while there are any |
| `chars` | character and item hits only: color and gloss (`characterSurface`, `itemAlbedo`) into `charAlb_` / `hitUV_`, so `shade` carries no character or item code |
| `shade` | materials, emission, light sampling (next-event estimation, see below), scatter (diffuse or metal lobe), Russian roulette. Appends survivors and shadow rays to compact queues. On the first sample's first bounce it also writes the denoiser's G-buffer |
| `shadowMesh` / `shadowNpc` / `shadowSdf` | shadow rays, each with its own max distance (`shT_`); unblocked ones add their light. Sun/moon rays from bounce 1 on (not from characters or items) are shadowed from the sun shadow map in `shade` (`sunShadowMapped`) and marked `kShadowMapped`: `shadowSdf` adds them without marching |
| `farField` | bounce rays (not after a mirror) that reached their 60 m range: the land beyond, from a coarse `terrainAlong` march and simple shading, or sky (`hm` -3 with the colour in `hitN_`, or -1) |

**Light sampling** (`scatter()` in scene.hpp, shared with the megakernel tracer):
- `WorldState::lights` holds up to 64 sphere lights: lamps first (lantern night's 12 paper lanterns, the villagers' 4 lanterns, then the `lamp` lines), then the 25 orbs (position from `orbCenter`, gone when collected), then the gallery's red sphere. `lightAt()` returns a light's current center, radius and radiance; lamps are scaled by `sky.lamps` (0 by day, 1 at night), except `orb == -3`: the lantern inside your home, lit day and night (and its bulb with it); main.cpp sets its radius and emission when the house becomes yours (0: off). The kernels loop over lights from `lamp0`: main.cpp (`setLamp0`) sets it past the festival lanterns while they're all out, and past the villagers' while none is lit, so they cost nothing by day or on other nights. The villagers' lanterns (`npcLight0`, 4 `-3` lights): `NpcCrowd::setLanterns` (on while `sky.lamps > 0.35`) puts a lantern in the hand of everyone out and not working, and `NpcCrowd::lanterns()` lists the lit ones drawn last bake, nearest the camera first; main.cpp moves the 4 lights to the nearest with a candle flicker each, emission 0 for the rest. A bulb lit by `orb == -3` gets its light's colour (dimmed) as its albedo, so light from the fire and its neighbours doesn't wash a coloured lantern white. `orb == -4` is the cooking fire (`WorldState::fireLight` is its index): its center wanders a few cm (`fireWander`) and its radiance flickers (`fireFlicker`, three sines of `sky.cloudTime`), lit only after dark; `lampsHit` draws it as three stretched ellipsoid tongues (`fireTongue`) and up to `kSparks` rising sparks (`fireSpark`: looping flights, a new direction each) inside a bounding sphere, colored by height, lit by day too (`kFireDay`). One more `-3` light after the lamps is the lantern you carry: main.cpp puts it at `CharPose::lantern` (the world position of the lantern `buildCharacter` draws in your right hand once `CharacterAnim::lanternAmt` passes half; `lantern` is set when `sky.lamps > 0.35`) with a candle flicker, and emission 0 otherwise. Light picking (in `scatter`, scene.hpp) uses your home's box (`homeC` and friends, set once it's yours): inside, only the home's lantern is picked; outside, it's picked at a fifth of its weight.
- Each diffuse bounce sends **one** shadow ray: to the sun/moon or to one light. All candidates get a cheap irradiance estimate (luminance × r²/d² × cosine) and one is picked by weighted reservoir sampling (one pass, one random number). The result is divided by the pick probability, so it stays unbiased.
- A light is sampled uniformly inside the cone its sphere subtends; the shadow ray stops just before the sphere.
- Each light's reach is bounded: its weight fades smoothly to 0 below `kLightCutoff`, so far lights don't send long shadow rays.
- No double counting: a diffuse bounce that hits a sampled light (`isSampledLight`) adds no emission; camera and mirror rays still see it.
- Lamps aren't in `scene()`: bulbs and posts are ray-tested analytically after the march (`lampsHit`), so they add nothing per step. Their posts don't cast shadows or collide.


**Queues:**
- Each (sample, bounce) has its own counter, so one memset per frame resets them all and no host round trips are needed.
- Appends use a work-group prefix sum plus one atomic per group. Per-sub-group atomics were 10× slower.
- Each path belongs to exactly one pixel, so radiance needs no atomics.

## Post effects (post.hpp)

After denoising/upscaling, on the window-resolution HDR image:
- **Bloom:** 6-level mip chain. 13-tap downsample (Karis-weighted on the first level, so fireflies don't bloom), 3x3 tent upsample accumulating each level. The display kernel blends it in with `lerp(hdr, bloom, 0.06 / levels-normalized)`: energy-preserving, so only bright things visibly glow.
- **Auto exposure:** log-average luminance of the 1/8-resolution mip by a `sycl::reduction`, then a single-task kernel adapts a device-side factor (log space, about 1.5/s). The factor multiplies the time-of-day exposure and stays within [0.5, 1.6], tightening to 1.15 at night so nights stay dark. No host readback.
- **Grading** (`gradeColor`, after ACES): saturation 1.1, a desaturated blue shift in dark areas at night, soft vignette.
- About 0.3 ms at 720p. X toggles all of it.

## Denoiser (denoise.hpp)

SVGF-style, all per-pixel kernels:
1. **Demodulate:** lighting = radiance / albedo, so textures never get blurred.
2. **Temporal:** reproject each pixel into the previous camera and check that the history belongs
   to the same surface (world position and normal). Then blend, tracking luminance moments to get the variance.
   History is capped at 12 frames while animating and 64 when paused.
   Points on a character (the G-buffer's `who`) first move to where they were last frame (motion vectors, below).
3. **Spatial:** 5 a-trous passes (step 1, 2, 4, 8, 16) with edge stops on normal, plane distance and
   luminance relative to the noise. The first pass's output feeds the history.
   Glossy pixels get only the first passes, so reflections stay sharp.
4. **Remodulate:** multiply the albedo back in.

## Temporal upscaling (upscale.hpp)

When the render scale is below 1, `WavefrontPT` and `Denoiser` are created at
the internal resolution (`buildRenderTargets` in main.cpp; U recreates them), and `Upscaler` produces the window resolution.

1. **Jitter:** `nextJitter()` gives a Halton(2,3) sub-pixel offset (16-frame cycle). Sample 0's camera rays all use it
   (`generate` in wavefront.hpp), so the position of every internal sample is known.
2. **Current frame:** for each output pixel, the 4x4 nearby internal samples, weighted by distance from the
   pixel center (Gaussian about 1 internal pixel wide) and by inverse luminance (anti-flicker).
3. **History:**
   - The pixel's world point comes from the G-buffer: the closest depth among the near samples, so edges follow the foreground. Sky uses its direction.
   - That point is reprojected into the previous camera, and the output-resolution history is sampled with a 4x4 Catmull-Rom filter.
   - **Motion vectors** (denoiser and upscaler): a point on a character is first carried to where it was last frame
     (`characterPrevPoint`): rigid, from the body's position and facing now and then (`CharacterSDF::prevPos`, `prevCosY`, `prevSinY`).
     The player's are kept in main.cpp; the NPCs' per NPC in npc.hpp, because the draw slots are re-sorted by distance every frame.
     Limbs swinging within the body are left to the same-surface tolerance.
4. **Clamp and blend:**
   - The history is clipped to the min/max of the near current samples; whatever it remembers that isn't there now is ghosting.
   - Blend weight is 1/frames, capped at 12 frames while animating and 32 when paused, halved on heavy clipping.
5. **Sharpen:** contrast-adaptive, limited to the neighborhood range so it can't ring. It runs after the history is stored, so it never feeds back.

The upscaler costs about 0.5 ms at 1080p, and the frame drops from 19.8 to 10.7 ms at scale 0.67.
The upscaler's output replaces the denoiser's output in the tonemap kernel.

## Meshes and materials

**Our BVH** (mesh.hpp):
- Built on the CPU with TBB: binned SAH, then a depth-first relayout.
- Traversal reads `TriPos` (48 B: v0, e1, e2), and the full `Tri` only for the final hit.
- `TriPos._p0` = 1 marks an alpha-tested triangle. Only those pay for a texture lookup during traversal.

**Embree** (embree_backend.hpp):
- Opaque triangles are geometry 0. Cutout triangles are geometry 1, with an argument filter function that runs the alpha test.
- The feature mask is a compile-time template parameter (`Alpha`) so Embree can specialize its traversal.

**Normal maps:** the tangent frame comes from each triangle's position/UV derivatives at hit time, so no stored tangents are needed (`meshHitInfo`).

## Baking meshes into SDFs (bake.hpp)

One work-item per voxel (128³ by default):
- **Distance:** nearest triangle through the BVH.
- **Sign:** ray-crossing parity, majority vote over 3 directions.
- **Color:** albedo at the closest point.

Results:
- Grids are stored as fp16 distance plus RGBA8 color.
- `bakedDistance` uses the bounds box as a cheap lower bound far away, and trilinear sampling near the prop.
- Cutout triangles are left out of the bake: they are too thin for the grid.

## Game (game.hpp)

**`gameTick` kernel** (one work-group):
- Work-item 0 steps the player:
  - Body = 3 stacked spheres, pushed out along the SDF gradient, sliding on contact, in 4 substeps.
  - Collides with `sceneSolid` plus the traced models' collision proxies.
  - Places the third-person camera by marching the world back from the head.
- Queued early (main.cpp `submitTick`): frame k+1's step goes on the queue in the middle of frame k, after its path tracing and before its denoise, upscale, post and HUD, and reads back into `gameNext`. The CPU gets it while those passes run and readies frame k+1 meanwhile. It uses the keys and view of frame k's start (a millisecond or two older than before, not a frame); the host re-places the orbit camera for the current view at the step's distance. Loading and restarting drop a pending step (`dropTick`). `PVC_TICK_EARLY=0`: the old order, for A/B.
- One work-item per orb tests pickup (atomic bit clear), followed by a group reduction for the score.

**HUD and UI** (ui.hpp):
- Every frame the host builds a `UiList` of rectangles and text runs. Widgets (`UiBuilder::slider`, `button`, `swatch`) hit-test the mouse as they are added (immediate mode).
- `UiRenderer` uploads the list (from a ring of host copies) and one kernel draws it over the finished frame, covering only the UI's bounding box with 8x32 tiles.
- The HUD (orb count, timer, help line, crosshair) and the customizer both use it.
- The frame-time graph (F3) uses a second `UiRenderer`, so its bars don't stretch the HUD's box across the screen.
- A click inside the previous frame's UI box goes to the UI, not to camera dragging.

## Character (character.hpp)

The character is a list of up to 160 primitives (about 110 in use) in character space, smoothly blended (`smin`).
- **Shapes:** round cones, spheres, caps (a sphere cut by a plane: eyelids), ellipsoids (cranium, face, torso, breasts, hair, hats), tori (glasses) and cylinders (cap brim, lenses).
- **Clip planes:** any primitive can keep only one side of a plane (`CharPrim::cn/co`): hairlines, beards, hats.
- **Carves:** a primitive with `kCarve` is subtracted instead of added. The mouth line is carved between the lips, and a carve only cuts what was added before it.
- **Color switch:** a round cone can switch color at a fraction of its axis (`CharPrim::split`). This gives clean sleeve, short and waist lines; without it, the nearest-primitive rule made jagged boundaries.
- **Colors:** each hit point takes the color of the primitive whose surface is closest (smallest |distance|, which also works on carved surfaces). `partColors` derives the eye whites, pupils, lips, mouth and soles from the chosen colors.
- **Face:** built in head-radius units around the skull center. `faceZ` marches the primitives emitted so far to find the face's depth, so the eyes, lips, brows and glasses sit on the actual surface. Brows are painted in `characterColor` (an arch in head units, `CharacterSDF::browX/browW`), not modeled.

**Host side:**
- **Parameters:** `CharacterParams` covers sex, age, proportions, hair style and part colors. `randomCharacter` draws plausible people (heights, skin tones, hair and eye colors, styles and everyday clothes weighted by sex and age).
- **Animation:** `CharacterAnim` handles the walk phase, stride amount, facing, and airborne blend.
- **Work poses:** `CharacterAnim::work` (set by npc.hpp while a villager stands at their work) blends in `workAmt` over about a second; `buildCharacter` loops a tool's motion on `workT` (rod bobbing with a tug now and then, hoe raised and struck, axe from over the shoulder into the trunk, broom swept side to side), places both hand grips on it and reaches each arm for its grip with a two-bone solve (elbows down and out), blended with the normal arm swing. The tool is up to 4 round cones in the parts `kPartWood`, `kPartMetal` (metallic in `characterSurface`) and `kPartStraw`, drawn once the blend is past half. A rod makes the bake box several times larger; `planCharGrid` keeps the voxel count under its cap by coarsening the grid.
- **Posing:** `buildCharacter` poses a small skeleton and emits the primitives.

**GPU side, every frame (`CharacterBaker`):**
- The primitives are baked into a tight 6 mm fp16 distance grid (`PVC_CHAR_VOXEL`). Each voxel skips primitives whose bounding sphere can't affect a value clamped to `kCharClamp`.
- Rays sample that grid: a box test plus 8 reads, no matter how many primitives there are.
- The exact primitives are evaluated only at hit points, for normals and part colors (`characterNormal`, `characterColor`). They use `characterNear`, which skips primitives more than a few cm away, and a 4-sample tetrahedral gradient.
- Details much thinner than a voxel (under about 7 mm) break up in the grid, so glasses frames and brims are chunky on purpose.

The bake is enqueued on `q`, so it is ordered with rendering.

**Customizer** (Tab, customizer.hpp + main loop):
- The game freezes: `GameInput.dt = 0`, so no movement and no timer.
- The camera frames the character to the right of the panel. Dragging turns the character (`previewSpin`).
- Sliders, buttons and swatches edit `CharacterParams` directly; the next frame's pose and GPU bake pick up the change.
- The panel has four tabs (`CustomizerTab`). On FACE and HAIR, main.cpp eases the camera to a head close-up (`custZoom`).
- The save file lists every parameter by name. Missing keys keep their defaults, so older saves load.
- `saveCharacter` / `loadCharacter` read and write `saves/character.txt`, which is loaded at startup.

## NPCs (npc.hpp)

- **Spawning:** `npc` lines in the scene file give groups (home, count, radius). Each NPC gets `randomCharacter` from its own seed, a name, a walking speed (slower when old), a wake hour (5:30–8:30) and a bedtime (20:00–23:30, earlier when old).
- **The routine (CPU, `NpcBrain`, `NpcCrowd::think`):** decides what each NPC does and writes an `NpcCmd` (stand, walk to a target, appear, hidden; face the player) for the GPU.
  - Day: pick a spot in the home disk, walk there, stand for 1.5–7.5 s. Evening (the last 2.5 h before bed): spots within 35% of the radius, near the green's lamps.
  - Bedtime, with a house (`house` lines within 25 m of the green; NPCs are shared out over the nearest): walk to the porch (1.4 m in front of the doorway), then through the doorway to a spot 1.7 m inside, then hidden (not drawn, not collided with). In the morning they appear at that spot (when the camera is more than 5 m from it) and walk out. `lampsOn` lights the lantern inside the house (main.cpp `houseLight0 + h`, an `orb == -3` light with radius and emission 0 while off) for 1.5 h after bedtime and the hour before waking; light picking weighs those lanterns (`WorldState::houseLight0`, `houseLightN`) by 0.2, as it does your home's from outside, since they're seen only through a window or the door. Every house's window material is clear (`World`'s constructor: an alpha cutout that's never there; the collision bake keeps the opaque one). Furniture (main.cpp `houseFurn`): a bed and a stove in the back corners, a table and a chair under the front window on the side away from the door (the door swings open on its other side), pushed as items (spot -3) for the three nearest houses within 45 m, and a second chair at the table's end. An evening at home (`kNpcHome`, `thinkHome`): a villager arriving inside in the first `kHomeEvening` (1.5) hours after bedtime walks on to a chair (`HomeSeat`: a spot beside it, the seat, its yaw and height; `setHomeSeats`, two per house, the resident's rank in the house picks one) and sits at the table (the guest sit: `seated`, `guestSeat`, `guestYaw`, `guestSeatH`), then goes to bed (hidden) when the time's up. In the morning's last hour before waking they appear at the table instead of by the door (when the camera is more than 6 m away), have breakfast, and walk out at waking. They don't carry their lantern indoors, and `lampsOn` keeps the house lantern lit while anyone's at home. Talking to one (`VillageCtx::atHome`: 1 evening, 2 breakfast) gets a welcome half the time and the prompt says where they are. `PVC_HOUSELIT=1` (test aid) lights every villager's lantern; `PVC_ATHOME=1` puts everyone with a seat at their table at once.
  - Bedtime, without a house: walk to their own spot on the edge of the green, then go indoors there. In and out happen only while the camera is more than 25 m away, so nobody pops in or out in view.
  - Within 2.2 m of the player: stop and face them for 2–5 s; in a conversation, stay until it ends.
  - Targets are picked on the host (height from the terrain). The GPU checks each new target once (`serial`) and reports `targetOk`; an unreachable target or door is replaced next frame, and `blocked` (no free step) makes them pause and choose again (blocked 9 times without arriving anywhere: the target counts as unreachable).
  - The way there (walkgrid.hpp `WalkGrid`): `setTarget` asks the walk grid for a path (`routeTo`) and the brain hands the GPU its waypoints one at a time (`NpcBrain::path`, `pathK`), moving on within 0.7 m of each without stopping; the last is the target itself. No way there on the grid (`noRoute`) is handled like a target the GPU rejects, at once. Stepping in and out of a house (porch to inside and back) and appearing go straight (`route` false): the porch lines up with the doorway. Stuck for 4 s: up to 3 detours (3.5–6.5 m aside, alternating sides), each followed by a new path from there.
  - Why the split: decisions are branchy, few and easy to script on the CPU; walking needs `collideDist`, which only exists on the GPU.
- **The walk grid (walkgrid.hpp):** built once at startup when there's terrain, 256 m square around the groups in 0.5 m cells (512x512).
  - GPU build (6 ms): one work-item per cell puts it on the ground (`npcGround` from 1.6 m above the terrain, so under tree crowns and door lintels) and stores the height and the room at waist height (`collideDist`). Walkable: dry and more than 0.3 m of room, as `npcFree` tests while walking. About half the cells are walkable on `assets/open.txt` (the rest: lakes, trees, rocks, walls).
  - Neighbors (8-connected) connect when the step is under 0.3 m (0.42 m diagonally). Diagonals need no free cell beside them: free cells on both sides of a 0.25 m wall are at least 0.85 m apart, and a doorway at 45 degrees to the grid is only passable diagonally. A flood fill labels connected regions: `reachable` is a lookup, and an A* search only runs when there is a way.
  - Search (CPU): weighted A* (octile heuristic times 1.5), each step costing its length, up to 3 times more within 0.8 m of something (paths keep off walls and trunks). The cells are then straightened: from each kept point, on to the farthest cell within 16 m in plain sight (`sight`: every quarter meter walkable, 0.4 m of room, no step over 0.3 m).
  - `block` takes cells out (the cooking fire, from `setAvoid`). Job placement uses `reachable` from the middle of the green.
  - Test aids: `PVC_WALKDUMP=x,z,r` prints the grid around a point at startup; `PVC_PATHDBG=1` prints each search (length, A* time, cells expanded, waypoints).
- **Walking (GPU, `npcWalk` on `gameQ`):** one work-item per NPC, against `collideDist` like the player. `NpcCrowd::tick` reads back the walk queued last frame (into `hostNext_`, swapped with `host_`) and queues the next, so the CPU never waits behind a render; the commands are staged (`cmdStage_`) because `cmdHost_` may change before the copy runs.
  - Each step probes 0.7 m ahead (straight, then ±35°, then ±75°) for ground that is free, dry and not too steep, and pushes away from NPCs closer than 1 m.
  - Ground height comes from a short downward march.
  - The host reads the bodies back each frame, and the player's physics (`stepPlayer`) pushes the player out of each drawn NPC.
- **Talking (main.cpp, `npcSay`):** E near an NPC (2.6 m) starts a conversation; after each line the box lists choices (1-5: `Village::askNeed`, news, `Village::askLike`, the gift list (`giftMode`: 1-9 give, E back), goodbye); E again is the news choice. News gives the next line: a greeting with their name, then in turn a hint to the nearest orb (compass direction and distance from them), a tip about the nearest undiscovered point of interest, and small talk that depends on the hour, weather, their age and whether they're heading home. Walking 3.5 m away or 20 s of silence (`kTalkHold`) ends it. The box is drawn by the HUD.
  - Errands and memory (errand.hpp, `Village`): the first line may instead finish an errand that ends with this villager, or recall what they told you last time (an orb you since found, a place you visited); the first news line may be gossip about the last finished errand, or a new errand. These are `TalkSpecial` lines: a written line, a task for the model and the words a reply must contain. Offers, reminders and thanks are `writtenOnly`. The errand queue: `Village::errand` is the one you're on (the HUD, compass, and every check that finishes one use it), `queued` holds up to `kErrandMax` - 1 more, waiting. A new offer (`offer`, `storyOffer`) `shelve`s the current one to the front of `queued`; a finished one `promote`s the next. `greeting`, `give` and `askNeed` first `bringForward(i)`: if the one you're on isn't from or for villager i and a waiting one is, it becomes the one you're on, so a delivery or a return never misses. `update` moves every errand on (`progress`: a place reached, the item found, enough gathered), and main.cpp draws every waiting fetch item (`itemInWorld(..., k)`). `givesErrand` (any held) replaces the old "errand from i" checks in the daily needs and offers; `errandLine` is `hudLine` for any of them. Saved as `queued` lines (the `errand` fields, then ix iz). The villager book (main.cpp `bookOpen`, `bookRows`, `trackNpc`): J toggles it; while open it takes E, W/S and the arrows (`bookMove`, `bookSel`) and the number keys, the step gets no wish or jump, and the talk box is hidden. Rows are the errands (E: `focus`) and the villagers with `talks > 0` by friendship (E: `trackNpc`, cleared once they're in talk reach). Waypoints: the errand's goal and the followed villager get compass marks (magenta, cyan) and, unless the book or customizer is open, an arrow in the view: projected with `primaryDir`'s camera (u = 1.5 x/z in units of the screen height), drawn over a villager's head (2.15 m) or 0.8 m over the ground, with the distance, hidden within 4 m.
  - Needs: `Village::newDay` runs every frame but acts once per game day (`VillageCtx::day`, counted in main.cpp when the clock passes midnight): needs older than `kNeedDays` fade, and about half of the villagers without one get one (hashed from the seed, the day and the villager; at most one ill at a time). A villager only offers an errand for their own need (`offer`); others may hint at it once (`NpcNeed::hinted`). Finishing the errand clears the need (`finish`).
  - Gathering (forage.hpp): main.cpp builds `Forage` once (about 3,600 spots, 2 ms) and every frame uploads the nearest within 40 m with the errand item (`uploadItems`, only when the list changes) and a 64x64 bit mask of 0.5 m texels around the player where `grassTrace` draws no blades. Walking within `kPickReach` puts one in the bag; `Village::gatherKind` tells the compass what to look for. Picked spots are saved (`picked` lines). Deadwood (kind `kItemFirewood`, built last so older saves' spot numbers hold; by about one tree in three, 1-2.5 m out, gentle slopes, then driftwood on a 12 m grid 0.5-1.6 m above the water; 1,138 in all) is drawn as item shape 41 (a fallen branch, life size at `kPlantScale`), isn't picked by walking over it, and regrows after `kRegrowWood` (4) days in any season. main.cpp: E within 1.8 m (`nearWood`) with `Village::axe` starts `chopSpot`: you're drawn 0.8 m beside the branch's middle facing it (the lending-a-hand blend: `lendAt`, `lendYaw`, `lendAmt`) in the `kWorkSplit` pose (character.hpp: the axe raised over the head, brought down in front), for `kChopTime` (6 s); a move key or a conversation stops it. Then the spot is picked, a bundle goes in the bag and `woodChopped` counts it. The woodcutter gives the axe (the first `lendDone` with them, at any friendship; else a greeting at work at `friendLevel` 1) and remarks on `woodChopped`; both are saved as the `axe` line. With the axe, a firewood `kErrBring` errand's compass goal is the nearest deadwood.
  - Friendship and the bag: `NpcMemory::friendship` (0-100, `friendLevel`) goes up in `greeting` on the first talk of a day, in `finish` for help, and in `give` by what they think of the gift (`Village::likes` / `dislikes`, hashed from the seed); `newDay` lets it fade after `kFriendAway` days without a talk. `Village::bag` counts the items the player carries: `finish` adds a reward two times in three, close friends add a present every 3 days, `give` takes one (number keys in main.cpp, slot order from `bagSlot`). `takeGift` hands main.cpp the reward to announce. Saved as `bag` and `friend` lines.
  - Work (errand.hpp `assignJobs`, main.cpp, npc.hpp `NpcCrowd::setJob`): jobs are hashed from the seed, shared out among villagers under `kRetireAge` (every job taken before one is doubled) and not saved. At startup main.cpp finds each worker's spots on the host (2 ms): the fisher the nearest lake shore (dry ground, water 2.4 m and 6 m out, at most one steep side, so not a pond in a pit), the farmer a furrow of 4 flat spots 15–45 m out and 3 m from paths, the woodcutter the nearest oak 12–120 m out (standing at its trunk), the keeper 4 spots round the green. Each must be reachable from the middle of the green on the walk grid (`pathOk`, so within 128 m of it). A job with no spot falls back to the next job. During `kJobHours` a worker (not ill, not visiting) walks to the next spot, works there 25–60 s facing `workFace`, then moves on (now and then a break). `workPose` gives the bake the pose unless they're greeting the player or talking. Spots the GPU rejects, that the walk grid has no way to, or that they can't get closer to after 3 detours, are dropped.
  - Cooking (errand.hpp `kRecipes`, `Village::canCook` / `cook`; main.cpp): a `fire` line gives the village one fire (`fireP`): item shape 13 at `kFireScale` in the item list, a low orange lamp with no post as its glow, kept clear of fetch items, plants, work spots (`nearFireAt`) and wandering villagers (`NpcCrowd::setAvoid`, which also moves anyone who starts inside it). E within 2.4 m with nobody to talk to opens the recipe box (drawn with the talk box); number keys then cook instead of giving. Dishes (items 15-19) are gifts worth `kFriendDish`. The meal need (`kNeedMeal`, rolled only with a fire and forage) asks for one dish (`kErrMeal`): `goal` points to the fire (`errand.ix/iz`) until `hasMeal`, then to the giver; talking with the dish in the bag, or giving it, finishes it.
  - A place of your own (world.hpp `home` lines, errand.hpp, main.cpp): a `home` line is a `house` with `HousePlaced::home` set, so it gets the leveled pad, the door lantern and its own window material (clear, like every house's), but `NpcHome::mine` keeps villagers from being assigned to it. `Village::homeDay` (-1: not yours) is set in `greetingLine` by the first villager at least FRIENDLY you talk to once `friendlyCount() >= kHomeFriends` (3); until then `secondLine` mentions the empty house now and then (`VillageCtx::home`, `homeX/Z`: its door). main.cpp places three furniture items along the back wall from `HouseInfo` (house-local x along the door wall, z outward; item yaw = the house's yaw): bed (shape 14), stove (16), chest (15) and, on the side walls towards the door, a workbench (20) and a shelf (21, whose `amt` is a bit mask of what's on it), modeled in meters at `kFurnScale` (4.6, so a 2 m bed fits the item bounding sphere), pushed to the item list with spot -3 while the house is yours and within 60 m. E within each one's reach (bed 1.8 m, others 1.5 m) with nobody to talk to: the bed moves the clock to 7:00 (from 20:00 to 5:00 only, next day if before midnight) and saves; the stove counts as `nearFire`; the chest toggles its box, where 1-9 call `putAway` (bag slot) and Shift+1-9 `takeOut` (chest slot), `kChestMax` of a kind; the workbench (reach 1.3 m, so the chest's reach doesn't overlap it) toggles the craft box, where 1-4 call `Village::craft` (`kCrafts`: recipes like `kRecipes`, both made by `make`; crafted items 20-23 are gifts worth `kFriendCraft`). The shelf toggles its box, where 1-4 call `Village::showToggle` (`onShow`, saved as a `show` line): the wreath is drawn as shape 22 beside the door outside (`houseWreathX`: the narrower side, clear of the front window; else over the doorway), the others on the shelf. `secondLine` has villagers mention the wreath (a third of days, at most once a day each, `NpcMemory::wreathDay`), and the friend's visit admires something on the shelf (+1 friendship). Visitors: `newDay` picks, about 2 days in 5 after the day the house became yours, a villager at FRIEND level or above (not ill, not in today's meeting) as `visitor`; from 13:30 to 17:30 main.cpp has `NpcCrowd::setCall` send them to the porch (`door + out * 1.8`; targets within 1.2 m) until their greeting there (within 10 m of the door) gives a present and sets `visitDone`. Then, if a chair of yours is placed (one within 1.2 m of a table first, else the nearest the door) with a free spot 0.62 m beside it (in front, either side or behind: inside the walls, clear of the fixed furniture and other pieces) and the visitor is within 6 m of the porch, `NpcCrowd::setGuest` gives them the way in (`GuestSeat`: outside the door, inside it, beside the chair, the seat). `thinkGuest` walks them straight from point to point (no walk grid: it marks the house solid), slowly indoors, finishing any conversation on the porch first; stuck for 3 s they're put at the point. At the seat they stand where the GPU walk stops them (the chair isn't in the collision world; a seat by a wall is sat on from the spot beside it) and `bake` draws them slid onto the seat and turned to the chair's facing as `CharacterAnim::sitAmt` blends in; `buildCharacter` lowers the hips to `seatH` + 9 cm, pitches the thighs so the shins reach the floor (forward, if the seat is low), rests the hands on the thighs and lays a skirt over the lap. main.cpp ends the visit (`setGuest(i, nullptr)`: up, and back out the way they came, then their routine) two hours after the hello, by 18:00, when you're more than 30 m from the house, or when their chair is picked up. Once seated, a word about your furniture (3.6 s after the announcement; which line depends on the placed tables, rugs and chairs). You can sit too: main.cpp `sitPiece` (E within 0.9 m of a free placed chair, if it's nearer than the nearest villager; Q now picks pieces up, E only tables and rugs). Your feet stay where you stood (the step gets no wish or jump while seated; a move key, Space or E with nobody in reach stands you up) and, like a guest, you're drawn slid onto the seat and turned to the chair's facing by `charAnim.sitAmt`; the camera follows the drawn position, 0.42 m lower when fully seated. A meal (`mealDish`, `mealTable`, `mealChair`, `mealEaten`): sitting at a table within 1.2 m of both your chair and the guest's, before a meal today, 1-5 takes that dish from the bag. Shape 34 is drawn (spot -3, at the table top's height, 0.763 m) as the serving dish where it's clearest of the plates and a plate at the table edge in front of each chair (`amt`: dish + 10 for a plate + eaten); `mealEaten` rises by dt / `kMealSecs` (40 s) while both sit there, then the guest's friendship goes up `kFriendMeal` and they thank you; the visit lasts past `guestUntil` to finish it (till 19:00), and the table is cleared when the guest goes. Not saved: after a load they don't come back in. The home's windows glow 18:00 to 00:30 while it's yours. Saved as `home`, `chest` and `visit` lines (only once it's yours).
  - A walk with a close friend (npc.hpp `setCompanion`, `thinkCompanion`; main.cpp `walkWho`): talk choice 6, shown at `kFriendLevel` 3, starts one (not while they work, `workHours`; ill; a guest; after 18:30; or walked with today, `walkedDay`) or ends it. `think` hands a companion to `thinkCompanion` before everything else (work, gatherings, calls, greetings). main.cpp sets the player's heading, speed and whether they're ashore (`setPlayerHeading`) each frame. The companion's spot is 1.3 m to the player's left and 0.5 m back (the right, from then on, if the GPU says the left can't be stood on), plus 1 m ahead while the player moves so they keep level; the target moves when the spot has moved 0.7 m (1.6 m once the player stops, so they don't step back), walked straight with the GPU walk's own steering, at the player's speed plus 1.2 m/s per meter behind (up to 7 m/s). More than 30 m behind, or no closer for 4 s with the player over 4 m away, they appear 6 m behind the player if that's behind the camera. While the player is in the water (ground 0.3 m under the waterline) they stand and wait. Standing, they face the player 3 s in 9, else the way the player faces. main.cpp ends it at 19:30, when you're inside your house, when they fall ill or when sent home: `setCompanion(i, false)` (back to their routine from there) and, after 60 s or more, `kFriendWalk` (once a day). Remarks every 30-50 s while they're within 6 m and no message is showing: a place (`pois`, once each a walk), a villager within 8 m (once each), the view (35 m above the water), rain or snow, the hour or the season, then a few general lines; finds every 50-80 s, 3 times in 5: a wild kind (`inSeason`, room in the bag). Not saved.
  - Furniture you make (errand.hpp `HomePiece`, `kPieceRecipe`, `makePiece`; main.cpp; scene.hpp shapes 30-32): the workbench's keys 5-7 make a chair, table or rug, not into the bag but as an unplaced `HomePiece` in `Village::pieces` (`carried()`: the one not placed; one at a time, `kPieceMax` of a kind, `kPiecesMax` in all). Pieces live in the house's own frame (x along the door wall, z out, yaw from the house's), so they're independent of the island's coordinates. Each frame while carrying, main.cpp sets the carried piece to 0.55 m plus its half depth ahead of the player along the view, its yaw facing the player snapped to eighths of a turn from the walls and its position to 5 cm, and `pieceFits` checks its footprint: the four corners inside the walls (3 cm in), and no overlap (2D separating axes, `rectsOverlap`) with `homeFixed` (the bed, chest, stove, workbench and a 1.2 x 1 m doorway box) or other placed pieces; rugs only against rugs. E puts it down if it fits (`carryOk`); otherwise a message. Drawn with the other furniture (spot -3), the carried one at the floor indoors (else the ground) with `amt` 1 where it won't fit (`itemAlbedo` tints it red). Not carrying, Q within reach of a placed piece (chair 0.9 m, table 1.1, rug 0.7; the nearer of it and the fixed furniture) picks it up; so does E for a table or rug (E on a chair sits on it). Furniture items get their own bounding sphere (`ItemState::bound`, `itemBound`) since the shared one is far too big for them (FINDINGS.md). Saved as `piece` lines (kind, x, z, yaw, placed); a carried one is still carried after loading. Not solid (like the rest of the furniture): you walk through it.
  - Items in view only: `uploadItems` drops items outside a 66-degree cone around the camera (widened by their size), so the item passes don't run when nothing is in view; picking looks up `Forage::nearest` directly, so plants behind you are still picked.
  - The work to see (main.cpp `WorkThing`, scene.hpp shapes 17-19, `ItemState::amt`): placed after the jobs, each kept clear of wandering (`NpcCrowd::setAvoid`, which also blocks the walk grid there; the grid's regions are relabeled once, at the next query). Each farmer with 4 spots gets 4 crop beds 1.15 m beside the furrow (the clear side), each `sown` at a staggered time so one is ripe; growth is `(day + hour/24 - sown) / kGrowDays`. The first woodcutter gets a woodpile 3.4-5 m from the fire, logs towards it (9 logs to start, `kPileMax` 15). Each fisher gets a rack 2-5 m up the bank behind the first spot (`kRackMax` 6 fish). `NpcCrowd::takeWorkDone` hands main.cpp each finished spell of work (who, which spot): a ripe bed beside that spot (within 1.4 m) is harvested and sown again, the woodpile gains 3 logs, the rack a fish. A new day takes 6 logs and empties the racks; each dish cooked takes a log. Saved as `work` lines (amount, day sown) in placing order; a save with a different count (another island) is ignored. `PVC_WORKFULL=1` (test aid) starts the pile and racks full. Items in a long row (logs, cabbages) are evaluated in a bounding box first, then only the nearest log or plants.
  - The seasons' work (errand.hpp `jobPose`, `jobDoing`, `jobProduct`; main.cpp `applySeason`; character.hpp `kWorkSow`, `kWorkHarvest`, `kWorkShovel`): main.cpp keeps each worker's own spots (`JobPlace`) and, at startup and whenever `seasonOf(day)` changes, calls `NpcCrowd::setJob` again with the season's pose and spots. The farmer sows (spring), hoes (summer), carries a harvest basket (autumn; tool pieces can now be cylinders and tori, and `kPartLeaf` colors the cabbages) and in winter works 10-14 at the woodpile, beside its stump (the item's local x 0.85, z 0.2; three candidate spots, clear ground), in the chop pose; those spells add 2 logs. The keeper shovels in winter. In winter the crop beds draw bare (growth 0) and are re-sown each day, so they start from nothing in spring. The woodcutter adds 4 logs a spell in autumn; winter nights burn 9 instead of 6. The keepers' heaps (`piles`, shape 33, 1.1 m ahead of each keeper spot on clear ground): each spell in autumn or winter adds 0.25 (to 1), drawn as leaves (autumn) or snow (+10 in `amt`); emptied when the season turns; saved as `pile` lines. Each fisher in the fishing pose gets a float (shape 29, like yours) 1 m past where the water along their facing is 35 cm deep, in an ice hole where the ice reaches. `jobDoing` goes to the language model; the farmer's and keeper's lines are always the season's (`kSeasonWork`), the others' half the time. In views without the game (`PVC_GAME=0`) items are re-uploaded each frame when they change, so the floats see the season's ice.
  - Villagers' stories (errand.hpp `kStory`, `StoryStep`; main.cpp `StoryThing`; scene.hpp shapes 23-26, 35-40): each villager's story is set by their job (`storyKind`: fisher's boat, farmer's scarecrow, keeper's bench, woodcutter's signpost, a retired villager's old friend). It has `kStoryChapters` (3) steps, each an errand of its own: the existing kinds plus `kErrBring` (bring n of an item: firewood from the woodcutter, wildflowers) and `kErrAsk` (ask another villager for something, then bring it back). `Errand::story` is kind * 4 + chapter, so the reminders, HUD (prefixed with the villager and the story's title), compass, thanks and `npcCheck` words come from the step's table entry. `storyOffer` (from `askNeed` and `secondLine`, ahead of needs) wants FRIENDLY, no errand, someone other than the last helped, and a day after the last chapter; steps the village can't do (no woodcutter, no fire for meals, no forage) are skipped; a step that needs something out of season waits for it. `finishStory` gives the usual help friendship; the last chapter adds `kFriendStory` and a present (the old friend story: the two meet instead) and leaves news (`kErrStory`) for gossip. Saved as `story` lines (chapter, day) and the errand's 10th field. main.cpp places the things once, after the work things (no save needed: the same each run): the boat on water 3.5-9 m out from the fisher's first spot, deeper than 0.35 m under all of its hull, along the shore; the scarecrow 1.5-4 m past either end of the crop beds, facing the green; the bench 2.6-3.2 m from the fire, inside the lantern-night ring, facing it; the flower bed along the wall 1.5-2.3 m beside the door of the retired villager's house; the signpost (shape 35) 7-15 m from the fire beside a footpath (0.9-2.2 m from one; else anywhere off the paths), facing the fire, its three arms pointing at the nearest places 20 m or more away and at least 40 degrees apart (`StoryThing::amt`: each arm's direction from the post's facing in 32nds of a turn, 5 bits each). They're pushed as items (spot -4, `kFurnScale`) once `Village::storyDone`, and walked round from then on (`setAvoid`, the first time it's drawn). `PVC_STORYALL=1` (test aid) shows them all.
  - Second stories (`kStoryFirsts` + the first's kind: `kStoryJetty`, `kStoryHive`, `kStoryWell`, `kStoryBirds`, `kStoryBear`): `storyNow` is the first story until it's done, then the second; `NpcMemory::story` counts on to `2 * kStoryChapters`, so saves keep their format. The second wants FRIEND and `kStoryRest` (2) days after the first ended. `storyStepOk` returns 0 (never in this village: the chapter is skipped), 1, or 2 (out of season: the story waits). Their things carry `StoryThing::second` and are drawn once `storyDone2`: the jetty (shape 36, its local +x out over the water) from where the bank comes down to its deck's height (see "Out on the jetty" below for where it is tried), over water from a meter out, at least 1.15 m from the boat's centre; the beehive (37) 2.2-4.5 m to the side of the crop beds, its door to them; the well (38) 8-13 m from the fire, 12 m or more from another keeper's well; the bird table (39) 1.3 m out from the retired villager's door, 1.4-2.8 m to the side, apart from the flower bed; the carved bear (40) 1.8-4 m from the woodpile (else 4.5-8 m from the fire), facing the fire. `PVC_STORYALL=2` shows those too.
  - Out on the jetty (game.hpp `Deck`, `deckDist`, `onDeck`; `WorldState::decks`; walkgrid.hpp `WalkGrid::deck`): items aren't solid, so each built jetty adds a deck, an oriented slab 0.2 m thick under its planks (4.6 x 1.04 m), to `collideDist`, which only the player's physics, the camera and the villagers use, not `scene()`: rendering is unchanged. main.cpp adds it the first frame the jetty is drawn (and takes the decks away again if a new game unbuilds it), uploads `decksUp` and tells the crowd: the walk grid marks the cells within 0.67 m of the deck's middle line walkable at its top (kept for undoing), and `sight` keeps straightened paths over those wet cells on the deck itself; `npcFree` says yes on a deck without the waist probe (at the land end it would find the steep bank behind). The fisher gets a work spot by the mooring posts (`NpcCrowd::addWorkSpot`, re-added when the season resets the spots) and goes there next. The placement wants a site the fisher can walk onto (`NpcCrowd::deckJoins`, on a copy of the grid): first beside their spot, then anywhere on the bank within 12 m, out the way it goes down; else any site that fits. Your rod works on a deck (`onDeck`), with `kBigFishOddsJetty`; a companion treats you as off shore there. `PVC_ATWORK` puts the fisher on it at once; `PVC_DECKDUMP=1` prints the walk grid round each deck.
  - Seasons (errand.hpp calendar): `kSeasonDays` (7) days each from spring on day 0; `seasonOf(day)`. What grows wild: `inSeason(item, day)`, used by `Forage::available` (out of season: not drawn, not picked) and, two days ahead (`inSeasonAhead`, `recipeInSeason`), by gather and meal needs and `storyStepOk`. The look: main.cpp computes the year phase (day and hour, or `PVC_SEASON`) and `seasonLook` turns it into six `SkyState` values (fresh, dry, turn, wither, snow, bloom) uploaded with the sky each frame. Shaders read only those: `seasonGrass` (blades and grass from afar, and `farField`), the leaf color in `objectAlbedo` (a tree turns if its hash is under `turn`), `bloom` scales the flower share in `grassTrace`, `snow` thins `grassCover` and `seasonSurface` (wavefront `shade`, the megakernel and the raymarch preview, after `surfaceOf`) lays snow on surfaces by their normal, with noise at the edges, less on paths. The clock shows the season; main.cpp says when one comes.
  - Fishing (errand.hpp `fishWait`, `Village::landFish`, `rod`; main.cpp `fishState`; scene.hpp shape 29; character.hpp `CharacterAnim::rodOwn`): the fisher's at-work talk gives the rod to a FRIENDLY player (`Village::rod`, saved with the catch as a `fishing` line). main.cpp looks for water 1-5 m out where the camera looks (0.3 rad to either side first, else straight: a float straight ahead hides behind the player in third person) and runs off / cast (`kCastTime`) / wait (`fishWait`) / bite (`kBiteWindow`) states; walking off, talking or flying reels in. The player takes the villagers' fishing pose (`kWorkFish`) with `rod` driving the rod's pitch (dip on a bite, lift on the strike); the float is one item (spot -5, `kItemScale`), `amt` = its bob + 10 in a hole in the ice + 20 during a bite (a ripple). Ice where `snowCover` is high and the water is shallow enough (applyWater's edge, without its noise).
  - Your garden (errand.hpp `GardenBed`, `Village::gardenAct`, `gardenDayEnd`; main.cpp `gardenBeds`; scene.hpp shape 28): `kGardenBeds` (3) beds placed at load 2.4-5 m out from your door, either side of it, yours once the house is (drawn and walked round from then). The crop is the season's (`gardenCrop`: items 24-26, `isGrown`). E plants, waters (once a day; rain counts) and harvests `kGardenYield` once it has `kGardenGrow` watered days. main.cpp calls `gardenDayEnd` for each day that ends (with whether it rained): watered beds grow, unripe crops out of season wither. Saved as `garden` lines (bed, crop, days grown, day watered). Drawn as items with `amt` = crop * 4 + 2 if watered today + growth; the shape evaluates only the nearest plant of a grid (each keeps 2.5 cm clear of its cell edge, which bounds the neighbors). Recipes asking for vegetables take garden ones too (`Village::have`); a garden crop is a present (`kFriendGrown`) and can go on the feast table.
  - Footprints in the snow (footprints.hpp, scene.hpp `snowPrintAt`, main.cpp): `Footprints::step` is called each frame for the player (on the ground, not flying) and every villager within 80 m who isn't indoors, with whether their feet are on snowy terrain (`snowCover` ≥ 0.15, within 12 cm of the terrain height, above the water, outside every house's box). Each walker leaves a print every stride (0.3 m + 0.11 s × speed, 0.32-0.85 m), alternately 8.5 cm left and right of their way, facing it; a jump of over 2 m starts over. Prints are kept world-wide in a ring of 8192 with their time on a fill clock (game hours, running 6 times as fast while snow falls); they fill in from 30% of `kLife` (36 game hours) to all of it. `build` makes the GPU's view (`WorldState::prints`, `SnowPrints`): up to 1024 of the newest prints within a 48 m grid around the player (0.5 m cells, corner snapped to 2 m), each named in every cell its 14 cm reach touches, at most 4 to a cell (the newest win: a trodden cell keeps its latest). Uploaded (header, cells, the used prints) when there's a new print, the grid moves, or a quarter hour passes on the fill clock. `seasonSurface` on terrain (mat 9) looks up the cell and evaluates each print as a shoe (two ellipses, sole and heel) in its own frame: the deepest gives the depth (scaled by freshness) and its slope. Pressed snow is grayer and cooler, and the walls are lit as if the normal tilted: albedo times the sun's light on the slope over that on flat ground. The normal itself isn't changed: writing it made `shade` 0.04 ms slower in every view (FINDINGS.md). On paths the prints use the cover before the path thins it. `PVC_TRAIL=1` lays two test trails. Not saved.
  - Winter: while snow lies (`SkyState::snow` > 0.3, main.cpp `snowCover`), rain is drawn as `snowFlakes` instead of `rainStreaks` (screen space, after tone mapping), doesn't wet the ground, and is "SNOW" in the HUD and dialogue. `applyWater` turns shallow water to ice, out to a depth growing with the cover (a noisy edge, snow-dusted, matte). `NpcCrowd::setWinter` swaps each villager's clothes (long sleeves or a hoodie, most a beanie, `CharacterParams::scarf` in a knit `kPartAccent` color: a torus round the neck and one hanging end) and back at the thaw. Both it and the player use character.hpp `winterClothes`; the player's (main.cpp, `keepStyle`) keeps their own choices: long sleeves, a beanie only without a hat, the scarf in their accent color. Only what's drawn changes: the customizer shows and saves `charParams` as they are.
  - Midwinter night (errand.hpp `isMidwinter`, `midwinterPhase`): the year's day 24, `kMidwinterFrom` (17:00) to `kMidwinterTo` (22:00). Lantern night's lanterns hang lit all evening in warm colors (never let go), `setGather` brings everyone round the fire, and `greetingLine` gives a present from `kGiftItems` once a night each (`NpcMemory::winterDay`), with invitations the day before and that day. Lantern night skips the day if they coincide. `PVC_MIDWINTER=1` makes every evening one.
  - The harvest feast (errand.hpp `isFeastDay`, `feastPhase`): the year's day 20, autumn's last. `VillageCtx::feast` gives invitations (the day before, that morning) and the welcome (`NpcMemory::feastDay`); the first villager greeted at the feast with a dish in your bag takes it (`Village::feastShared`, not saved) and everyone's friendship rises by `kFriendFeast`. main.cpp places two tables (shape 27, `feastThings`) 5-7.5 m from the fire at load, walked round (`setAvoid`), and pushes them as items from 9:00 to 20:00 on the day; from `kFeastFrom` to `kFeastTo` `setGather` brings everyone round the fire. `PVC_FEAST=1` (test aid) makes every day a feast.
  - Lantern night (errand.hpp `festivalPhase`; main.cpp): every `kFestivalEvery` days (days 3, 8, 13...). `VillageCtx::festival` (1 tomorrow, 2 tonight, 3 now) gives the invitation in `secondLine` and the welcome in `greetingLine`, once a day each (`NpcMemory::festDay`). From `kFestivalFrom` (19:30) main.cpp calls `NpcCrowd::setGather(on, fireP, kFestivalTo)`: villagers stay up till `kFestivalTo` and pick spots on a 3.5-6 m ring round the fire (clear of `setAvoid` areas), facing it. The 12 lanterns hang in a 5.5 m ring over the fire; from `kFestivalRelease` (22:00) each is let go in turn, rises (14h + 6h² m after h game hours), drifts and fades out 24-38 m up. Their lights are re-uploaded only when they change. `PVC_FESTIVAL=1` (test aid) makes every day a festival.
  - Work talk: `VillageCtx::atWork` comes from `NpcCrowd::atWork`. In `greetingLine`, a worker at work who is at least FRIENDLY gives their product once a day (`NpcMemory::workGiftDay`, saved in the `friend` line); otherwise half the time a line about the work. `finish` rewards a worker's help with their product half the time. Lending a hand (talk choice 6 while they're at work, any friendship; `lendOffer`, `lendDone`, `NpcMemory::lentDay`, saved as the `friend` line's 8th field): main.cpp `lendWho` runs `kLendTime` (15 s) of their work beside them: your pose is their `workKind`, and you're drawn (and the camera follows) at `lendAt`, blended in by `lendAmt` as when sitting, while your feet stay put: a quarter of the way round the woodcutter's trunk (`workFaceNow`), else 1.1 m beside them facing their way (0.8 m behind and 0.4 m aside on a jetty). `NpcCrowd::setHelper` keeps them working instead of greeting you, and the talk passed to `tick` is dropped for them so they turn back to the work while their line shows. A move key, or walking 4 m off, stops it; if they stop work it counts once 60% is done. `lendDone`: `kFriendLent` (5) and their product (`jobProduct`), unless the bag's full or they're the keeper. `TalkInfo::job` and `atWork` go into the written hello, small talk and the model's prompt.
  - Needs change the routine (npc.hpp, `NpcCrowd::setNeeds`, every frame from `Village::ailing` and `Village::meeting`): the ill pick targets within 2.5 m of their door, walk at 55% speed and stand longer; a friend who got a letter walks to the villager they visit, and both stand and face each other while within 2.6 m, for the rest of that day.
  - `Village::update` runs every frame (reaching the errand's place, collecting its orbs, picking up a fetch item); `Village::goal` gives the compass its magenta mark. The village state is saved in the game file (`day`, `errand`, `fetch`, `favors`, `news`, `villager`, `need`, `needday`, `meet` lines).
  - Fetch errands: `Village::placeItem` picks one of the three places nearest the giver and a spiral of spots 5–17 m from it, keeping the first that `VillageCtx::clearSpot` accepts (main.cpp: `Terrain::clearSpot`, which wants dry, gently sloped ground away from trees and rocks, plus distance from props and houses). If none is clear, the villager asks a different favor. The host uploads `WorldState::item` (`ItemState`) when the item appears or is picked up; `itemShape` draws the 8 kinds from a few primitives each, and `grassTrace` leaves no blades within 0.9 m of it.
- **Language model (optional, `llm.hpp`):** with `PVC_HAVE_LLM`, the line is asked of Bonsai 8B (1-bit) on a CPU worker thread; the box shows "..." for about 1 s.
  - The game chooses the topic and the facts; the prompt (`npcPrompt`, Qwen3 chat format, thinking off) has fixed instructions and four examples, then the villager (name, age, personality, time, weather) and the task.
  - The fixed part stays in the model's cache: only the last turn (about 60 tokens) is read per line. A warm-up prompt at load fills it.
  - `npcCheck` rejects replies with a different direction, a missing place name or hint, wrong numbers, or distance words that don't fit ("a few hundred meters" for 20 m); those, and replies later than 5 s, show the written line instead.
- **Posing (host):** `CharacterAnim` gets each NPC's speed and the GPU's facing. `buildCharacter` runs for all drawn NPCs in parallel (TBB).
- **Bake (GPU, one launch):** one pinned upload holds every pose's primitives, bounds and a job table. One kernel covers all NPCs' voxels (work-item → NPC by voxel range) into fixed 8 MB grid slots. The voxel grows with camera distance (6 mm up to 3 m, then up to 3.6 cm); NPCs beyond 120 m are not drawn.
- **Rendering:** `WorldState::npcBound` (a sphere around all drawn NPCs, nearest first) plus `npcs[]` (one `CharacterSDF` each).
  - NPCs are not in `scene()`, so the march loop doesn't grow with them.
  - `npcHit` and `shadowNpc` (`npcMarch`): ray vs the crowd's sphere, then vs each NPC's bounding sphere into a bitmask, and sphere tracing of only those grids up to the current hit.
  - A hit stores which character it is (`characterRef`: 0 player, 1 + i NPC i) in the mesh-material slot. `chars` and `shade` read it, so no pass searches the characters again.
  - The player rides along in the path tracer (`WorldState::playerPass`, mask bit `kPlayerBit`, `WavefrontPT::player`): in `scene()` it cost every march step (about 1 ms). The raymarch preview and the megakernel keep the player in `scene()`.
  - The raymarch preview (P) and the legacy megakernel don't draw NPCs.

## Presentation

- The PVC renders into device memory.
- `copyQ` copies the frame into one of 4 host buffers. These are page-aligned `aligned_alloc` memory, also registered with `prepare_for_device_copy`.
- The display thread hands that same memory to Vulkan on the 5070 through `VK_EXT_external_memory_host`, with zero copies. The swapchain prefers mailbox, then immediate.
- The fallback is XPutImage (`PVC_PRESENT=x11`).

## Extending it: where things go

- **New SDF object:** add it to `sceneSolid()` (collides) or `scene()` (visual only), give it a material id, and handle that id in `albedoOf` / `surfaceOf`. If it's a light, end paths on it in `shade` and `tracePath`.
- **New dynamic state the GPU needs:** add a field to `WorldState`, upload with `q.memcpy(gWorld, ..., offsetof(...))`.
- **New per-pixel pass:** a kernel on `q` between the path tracer and the tonemap in `main.cpp`.
- **New game rule:** `gameTick` (device) and the game block of the main loop (host), plus text in the HUD.
- **New character feature:** emit more primitives in `buildCharacter`. Rendering cost stays flat because of the per-frame bake.
- **New object most rays never come near** (NPCs, lamps, the errand item): give it its own ray pass with a cheap bounding test (`npcHit`/`shadowNpc`, `itemRays`/`shadowItem`, `lampsHit`) instead of adding it to `scene()`, whose code every march step pays for. Not in `sdfHit`/`shadowSdf`/`shade` either: they are at their register limit, and code that never runs still costs there (see FINDINGS, "errand item").
- **New view worth guarding:** add a line to `VIEWS` in `tests/golden.sh` and run it with `--update <name>`.
- **New NPC behavior:** `npcTick` (npc.hpp, one work-item per NPC); add fields to `NpcState`.
