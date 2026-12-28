# Findings: measurements, gotchas, lessons

Hard-won knowledge from building this engine on the Max 1100. Check here before
optimizing or touching the toolchain. All dates are 2026-12-06.

## Where the time goes (start here before optimizing)

The normal play view: open world, game camera behind the player at the start, 1920x1080 window,
rendered at 1286x724 and temporally upscaled, 1 spp, 10 NPCs on the village green in the
distance. `PVC_PROFILE=1`, measured 2026-12-07.

| Stage | GPU ms | Share | What it is |
|---|---|---|---|
| sdfHit | 9.34 | 45% | sphere tracing the SDF world (terrain, trees, rocks, character), all bounces |
| shadowSdf | 4.08 | 20% | shadow rays through the same SDF |
| denoise + upscale + post + UI | 3.26 | 16% | SVGF, TAAU, bloom and exposure, HUD (the frame total minus the stages) |
| shade | 1.65 | 8% | materials, sky and clouds, scattering, queue appends |
| sunShadow | 0.60 | 3% | the sun shadow map for fog light shafts |
| npcHit + shadowNpc | 0.69 | 3% | NPC grids (bounces 0 and 1, and shadows) |
| fog | 0.34 | 2% | valley fog and shafts on camera rays |
| chars | 0.30 | 1% | character surface colors |
| meshHit + shadowMesh | 0.27 | 1% | glTF models (lamps, helmet) through the BVH |
| clear, generate, counters | 0.07 | 0% | |
| **frame** | **20.60** | | "GPU busy 93%" leaves out the character bakes and game kernels, which run before the timed window (player bake 0.41 ms since brick culling); CPU: NPC posing 0.5 ms, copy to host 0.37 ms (overlapped) |

Two thirds of the frame is marching the SDF. Work that doesn't make `scene()` cheaper,
or march fewer steps, moves the total by at most a few percent. Rejected on these grounds
(2026-12-07): grid-gradient character normals, coarser shadow-ray grids, overlapping mesh
and SDF queues, and launch-shape audits all target stages under 2 ms. Sorting rays by
material before `shade` was measured and made the frame slower (see Lessons).

## Hardware and software setup

- **The cards:**
  - **Intel Data Center GPU Max 1100** (PVC): 56 Xe-cores, 48 GB HBM2e, compute only. No Vulkan or OpenGL driver, only Level Zero and OpenCL.
  - **RTX 5070:** runs the X server and displays frames. NVIDIA has no SYCL backend here, so `gpu_selector_v` always picks the PVC.
- **Toolchain:** oneAPI 2026.1 (`icpx`), Ubuntu 24.04, X11, i915 driver.
- **Build target:** `-fsycl-targets=spir64_gen -Xsycl-target-backend=spir64_gen "-device pvc"`.
  This is the same as `intel_gpu_pvc`, but in the form Embree's device library links against.
- **Embree 4.4.1 must be built from source:**
  - The driver (NEO 25.18 + `libze-intel-gpu-raytracing` 1.1.0) only exposes `ZE_experimental_rtas_builder`, but Embree 4.5 needs `ZE_extension_rtas`.
  - The prebuilt Embree releases bundle a SYCL runtime that is ABI-incompatible with oneAPI 2026.1.
  - The source build lives in `third_party/embree-4.4.1-src`, `third_party/embree-build` and `third_party/embree` (installed, AOT for XE_HPC_CORE).
- **Expected warnings:**
  - Linking with Embree prints "Undefined function intel_ray_query_*" warnings. They are harmless, and build.sh filters them.
  - Linking with Embree also needs `-Xclang -fsycl-allow-func-ptr`, because the filter functions are called through function pointers.
- **Device globals:** SYCL `device_global` works with AOT on PVC. The type must be trivially default constructible: no default member initializers.

## Display path

- vkQueuePresentKHR blocks about 11 ms per call here, probably because of the remote session. Presentation therefore runs on its own thread, with its own X connection. Sharing the main thread's X connection stalled input handling.
- **Vulkan zero-copy:**
  - Importing SYCL host USM into Vulkan fails (error -2).
  - Plain `aligned_alloc` pages imported with `VK_EXT_external_memory_host` work. The same pages are registered on the PVC with `prepare_for_device_copy`.
- **The displayed frame rate falls with the window's size, not the game's** (2026-12-23). Paused, render about 112 fps: a 960x540 window showed 101 fps; the same frame scaled into 1879x995 (fullscreen or a large window) 28-31; an unscaled 1813x926 game also 30; 1280x720 56. About 50 Mpixels a second reach the screen whatever the frame's size, so the scaling blit costs nothing; the remote session's copy of the window is the limit. On this setup a big window or fullscreen caps the shown rate near 30 fps; the game's own frame time is unchanged.
- XPutImage costs 3–5 ms of CPU at 1080p and about 10 ms at 4K. It is now only a fallback.
- With the copy on its own queue and the display thread, frame time equals GPU render time, with 0 ms of CPU presentation cost.
- **Screenshots:**
  - Use `PVC_DUMP=file.ppm`.
  - `xwd` screenshots come out striped and grey and are unreliable. To check the display path itself (scaling, fullscreen), `xwd -id <window>` of the game window did work (2026-12-23); PIL can't read xwd, so decode its 100-byte header and BGRX pixels with a few lines of Python. The window's title changes while running: find it by size in `xwininfo -root -tree`.
  - The user may be playing remotely while tests run, so input can move the camera in dumps. Use `PVC_GAME=0 PVC_PAUSE=1` for repeatable images and timings.

## Performance numbers (GPU ms per frame, 1 spp)

**SDF scene, 1080p**

| Configuration | ms |
|---|---|
| Wavefront path tracer | 3.6, later 4.15 after materials |
| Megakernel (legacy) | 5.8 |

**65k-triangle knot, 1080p**

| Configuration | ms |
|---|---|
| Wavefront + our BVH | 5.8 |
| Wavefront + Embree RT | 4.6, later 4.98 after materials |

**4M-triangle knot, 1080p**

| Configuration | ms |
|---|---|
| Wavefront + our BVH | 27.6 (23.6 of it mesh work) |
| Wavefront + Embree RT | 10.4 (6.4 mesh work) |

**DamagedHelmet, textured, 1080p**

| Configuration | ms |
|---|---|
| Embree | 4.94 |
| Our BVH | 6.4 |

**At 4K**

| Configuration | ms |
|---|---|
| SDF only, wavefront | 13.3 |
| SDF only, megakernel | 22.3 |

**Default 1280x720 game scene**

| Configuration | ms |
|---|---|
| Knot + 5 baked props + 25 orbs + denoiser | about 7.3 |
| + SDF character in third person | about 10.5 |

**Default scene file** (720p, 1 spp, denoiser, character in third person)

| Configuration | ms |
|---|---|
| 6 traced models (98k triangles) + 5 props + 6 collision proxies | about 10.7 |

**Individual costs**

| Item | ms |
|---|---|
| Denoiser | about 1.25 |
| 5 baked-prop copies | about 2.4 (SDF stages 1.65 → about 4) |
| SDF character | about 3 |
| Bake 128³ of a 65k-triangle mesh | 16–20 (once, at load); 1–15k-triangle models take 3–13 ms |
| Load + decode 5 textured glTF samples | about 2.3 s (mostly PNG/JPEG decoding) |
| Character re-bake (about 2M voxels) | small; included in the frame |

**Open world** (`./play.sh open`, 1 spp, denoiser, character, game on)

| Window | ms | sdfHit | shadowSdf |
|---|---|---|---|
| 1280x720 native | 12.4 | 6.55 | 3.0 |
| 1760x940, upscaled 0.67 | 11.1 | 5.65 | 2.76 |
| 1920x1080, upscaled 0.67 | 12.9 | 6.6 | 3.0 |
| Aerial view, 120 m up, 720p | 10.2 | | |

| Item | Time |
|---|---|
| Terrain bake: 4096² heights + gradients + 65k object cells + max tiles | 47 ms (once) |
| Sky table, 256x128, sun + moon | negligible, every frame |
| Without the coarse max tiles | 14.6 ms, and distant mountains run out of steps (drawn as sky) |

**Load times**

| Item | Time |
|---|---|
| BVH build, 4M triangles, TBB parallel | 0.78–1.8 s (8.3 s single-threaded) |
| Embree build, 4M triangles | 0.58 s |

## Lessons

**Only the lights near the camera, and lit** (2026-12-16, 1080p, path tracer). `scatter` loops over a per-frame list of light indices (`WorldState::near`, main.cpp `lightMask`) instead of every light from `lamp0`: lights more than 230 m from the camera, lamps and fires by day and dark lanterns are left out. Against the commit before it (Willowmere), built the same way and measured in the same session:

| View | Every light | Near and lit |
|---|---|---|
| Game | 12.78 ms | 12.53 ms |
| Green | 11.16 ms | 10.98 ms |
| House | 8.17 ms | 7.96 ms |
| Night | 11.46 ms | 11.38 ms |
| Woods | 10.15 ms | 9.92 ms |
| Sunrise | 10.90 ms | 10.73 ms |

- A bit per light (skip the light if its bit is off) saved only 0.07 ms: the test costs every remaining light too, and the woods got 0.05 ms slower in `shade`. A list of indices does the test once per frame on the host.
- Leaving out Willowmere's 12 lights from Oakhollow gave about 0.1 ms. The rest came from the day: lamps and fires by day, and dark lanterns inside houses, cost a loop step each just for `lightAt` to say no. The night view gains least, since its lights are lit.
- The golden images all pass (noise only): a light 230 m off lights nothing in view but its own bulb, which `lampsHit` still draws.
- **Comparing against an old commit: build it with Embree.** A `git worktree` checkout has no `third_party/embree` (it isn't tracked), so `build.sh` quietly builds without it, and the mesh BVH it builds instead is slower (`meshHit` 0.08 ms against 0.04, and 0.2-0.3 ms more per frame in all). The first measurement of this change was made that way and reported 0.2-0.5 ms (also in its commit message); the table above is the fair one. Symlink `third_party/embree` into the worktree before building: each untracked directory inside the worktree's own `third_party` (it is tracked, for cgltf and stb), not `third_party` itself, or `ln -sfn` drops the link inside it as `third_party/third_party` and the build still has no Embree (and no language model: the binary is 11.7 MB instead of 15.7). Check the binary's size against the main build's. It happened again on 2026-12-20: the faces A/B first showed the new build 0.2-0.35 ms faster everywhere, all of it Embree.

**Market day: what it costs, and walking to it** (2026-12-16, 1080p, path tracer). Same session, same build method: no difference in the six views on an ordinary day (game 12.53 against 12.53 ms, the others within 0.05 ms), with the stall shape added to the item kernel. Stalls are items, so they cost nothing out of view.
- On the first market-day run, Oakhollow's stall-keepers left at 7:45 and walked the whole road in view of the player at Oakhollow at a stroll: the fisher reached Willowmere at 14:30, after the market. Hops only help where nobody's looking, and from a green the road is in view for 100 m or more. Walking faster the farther from the camera (up to 4x from 90 m off, where a figure is a few pixels tall) got them all there between 8:30 and 10:55, and home by 16:00.
- Stalls are kept out of with `setAvoid`, so the villagers' random wandering takes different turns: the golden views with villagers about (cook, firelight, feast, midwinter) changed only in where a few of them stand.

**The fisher's boat out on the lake, and loads carried** (2026-12-16, 1080p, path tracer). The six views on an ordinary day: no difference (game 12.53, green 10.99, house 7.98, night 11.42, woods 9.93, sunrise 10.76 ms, against 12.53, 11.00, 7.96, 11.42, 9.93, 10.76 for the market day). The rowing view (`boat_row` at 1080p) costs 10.84 ms against 9.65 for the same view of empty water: a villager close up, the boat item and their reflections, about what a villager close by on land costs. Carrying adds nothing measurable (12.31 against 12.30 ms in `carry`): the loads are the character's tool pieces, which a worker at work has anyway.
- **The island's lakes are ragged.** A 1 m grid of water deeper than 0.4 m round each fisher's spot showed every fisher beside a pool of 13-112 cells, none joined to the open water 20-50 m away. So the boat is placed by a breadth-first search: moored where the water joins open water (cells with 4 m of water all round, 15-40 m away along the water), else it stays where it was and never goes out. Four fishers out of four found joined water within 60 m; the ways out were one to four legs once pulled straight.
- **The open water's beaches shelve gently**: 0.3 m of water is 3-5 m out, so the boat is moored that far off and the fisher wades out (drawn walking, their feet under the surface). The jetty (4.6 m) only reaches it across a stretch of beach; where even that doesn't reach (two fishers of four), it goes out from their old spot.
- **Where a villager stands, the GPU decides.** The first place to get in from was 0.05 m above the water; `npcFree` refuses ground less than 0.15 m above it, so the fisher walked to within a few meters and gave up ("can't get to the boat"). Now 0.25 m.
- **The NPC bound followed the body, not the drawing.** A villager in a boat is drawn 5-40 m from their body (hidden ashore), and the bounding sphere the renderer tests first was built from the bodies: the boat showed with nobody in it. It's built from the drawn positions now (`CharacterSDF::pos`), with 1.2 m more for the oars and rod.
- Game hours are 30 s, so walking 50 m to the boat takes about 1.7 of them, and rowing 40 m 1.3: a trip is most of the fisher's morning (set off 6:30-7:20, get up later for some, in by about 8-10:30, home by 11-13). Fixed hours left no time to fish; `boatTo` is now set on getting in.

**Moods, faces and gestures** (2026-12-16, 1080p, path tracer). Two kernel changes: ellipsoids can pitch (`charPrimShape` turns the point back by `asin(rb)`: a square root and four multiplies per ellipsoid, always), and `characterColor` turns skin hit points back into head axes before the blush and the painted brows (which now rise and knit). The six views: no difference beyond noise (game 12.53 → 12.53/12.54, green 10.99 → 11.02/11.03, house 7.98 → 7.97/7.98, night 11.42 → 11.44/11.43, wood 9.93 → 9.94/9.93, sunrise 10.76 → 10.79/10.79 ms). Everything else is host posing (a gesture is one more reach per arm; the nod and bow a pass over the head's or upper body's 60-90 primitives).
- **Turning the head needs turning the ellipsoids.** A first nod turned only points and axes; the cranium stayed upright, which looked fine until the glasses: tipped 10 degrees down, their rims vanished at the sides and the bridge went. Not the skull, it turned out (the ellipsoid pitch made no visible difference there), but the bake: a 3.6 mm tube (the rim) is thinner than a 6 mm voxel's half diagonal once it runs across the grid at an angle, so the trilinear field never reaches zero between samples. Analytic ray casts of the nodded and upright heads matched exactly (a host test), which pointed at the grid. Frames are now at least 4.6 mm thick (`gt`); a little chunkier everywhere (customizer_face golden updated).
- **Paused views don't turn villagers.** The GPU turns a villager toward their facing target over time; with `PVC_PAUSE` the dt is 0, so a hug in a paused view hugs the air beside you. The social goldens let time run (`NOPAUSE=1`).
- **Cosmetic randomness gets its own stream.** The reactions (a laugh while chatting, a dance at a gathering) first drew from each villager's `rng`, which also picks their targets and waits: every view with time running (feast, midwinter) put the villagers somewhere else. `reactRng` keeps their day as it was; feast and midwinter then matched their goldens.
- Moods are worked out for everyone twice a second on the host (a `VillageCtx` and a few comparisons each): nothing measurable.

**Activities, villagers among themselves, coming to you** (2026-12-16, 1080p, path tracer). One kernel change: a ball (item shape 46: a sphere, its seam a second color) in `itemShape` and `itemAlbedo`. The six views: unchanged (game 12.53/12.53, green 11.01/11.02, house 7.98/7.98, night 11.43/11.43, wood 9.94/9.93, sunrise 10.76/10.77 ms). A game of catch against a plain chat in the same spot: render 11.98 against 12.13 ms (noise); the NPC tick 0.01-0.04 ms. Everything else is host logic: friends lists every 5 s (a pair's `rel` is a hash and a lookup), the chats villagers start, one approach at a time.
- **Greeting the player cancelled villagers' chats.** A villager on the way to a friend who passed within 2.2 m of you stopped to greet you; the greeting's wait ran out into `newTarget`, which ends any chat. Villagers on their way to a friend now walk on (`meetGo`).
- **Face to face is wrong for singing.** Sung facing each other a metre apart, the outstretched arms went through each other. Singers stand side by side, facing the fire if there's one within 15 m, else the camera.
- **The talk box hides what's done in it.** At 640x360 the talk box covers the middle of the screen, where a third-person camera puts you and whoever you're talking to. The activities close the talk 4 s after it starts so the game shows; a high five (too short for that) is tested in the customizer (`gesture_high_five`), and the high five draws you in to 0.78 m like a hug.
- **A forced quarrel needs no luck.** `PVC_MEET=a,b` puts a beside b at once and `PVC_QUARREL=1` makes every chat a quarrel, so the quarrel golden doesn't wait on villagers finding each other.

**Villagers walking between villages** (2026-12-16). Game time runs 30 s real to the hour, so a villager walking the 507 m road at a stroll takes most of a game hour, and every visible metre of it counts. With a 3-hour visit, they spent the whole of it on the road. They now jump to the next road point every half second wherever nobody can see: more than 140 m from the camera, or more than 25 m and outside a cone round the view direction. Watched from Oakhollow's green, a visitor walks the last 80 m or so of the road. A villager who is late home is put back on their own green, but only if they're out of sight, more than 40 m from the camera and more than 60 m from their house, so nobody vanishes in front of you.

**A second village: what it costs** (2026-12-16, 1080p, path tracer). Willowmere (6 villagers, 4 houses, 2 lamps, a fire) against the same build with the previous scene file:

| View | Before | With Willowmere |
|---|---|---|
| Game | 12.63 ms | 12.76 ms |
| Green | 11.05 ms | 11.16 ms |
| House | 8.06 ms | 8.17 ms |
| Night | 11.29 ms | 11.45 ms |
| Woods | 10.03 ms | 10.15 ms |
| Sunrise | 10.80 ms | 10.89 ms |

- The 0.1-0.17 ms is its 12 lights (2 lamps, the fire, 4 door lanterns, 4 lanterns inside, and the one orb light that was missing), from 360 m away: every shading point loops over every light (scene.hpp `scatter`), about 0.01 ms each at 1080p. Its villagers, houses and items cost nothing out of view (villagers are drawn within 120 m, items within 90 m or so). More villages would want the light list culled per frame, keeping each village's lights only within a few hundred meters (they light nothing visible further off but their own bulbs).
- `kMaxLights` was 64 and already full: the 25th orb had no light. It's 96 now (WorldState grows by 1.5 KB).
- A walk grid per village (5 ms each at startup) instead of one grid round both: one 256 m grid can't cover two greens 360 m apart, a bigger one costs A* time, and villagers don't walk between villages yet. Keeping the home village's grid centered on its own green kept its routes, jobs and the golden images the same.
- Finding the site: a flat test (height range in a 30 m circle, trees, distance to water) and an ASCII height map of the island (`~` water, `,` shore, `^` steep, `T` trees) showed the north shore unreachable without a 900 m detour round a lake. The lakeside meadow 360 m north-east was the nearest open, flat, dry ground with a walkable shore line to it; `PVC_PATHCHECK` then caught a leg through the water's edge and one too steep, and the path takes the gentle slope behind the beach there instead.

**Animals: what they cost** (2026-12-15, 1080p, path tracer). Deer, foxes and rabbits (creatures.hpp) are simulated on the host and drawn as items, so they cost nothing where none is in view.

| View | Animals off (`PVC_CREATURES=0`) | On |
|---|---|---|
| Game | 12.64 ms | 12.66 ms |
| Green | 11.05 ms | 11.05 ms |
| Herd close-up (4 deer filling the screen, `PVC_CAM=31,12.9,-54.5,170,-8`) | 9.27 ms | 10.38 ms |

- The worst case is the item stage (`itemRays`/`shadowItem`) at 1.13 ms, a deer being 15-20 SDF pieces (body, chest, haunch, neck, head, ears, four two-piece legs, tail) where the other items have a handful.
- Two attempts at the close-up gave the same time and identical images: skipping the legs when the point is further from their box than from the body, and one `sincos` per animal instead of one per leg (each leg's offset uses constant sines). The item kernels are short of work, not math: a few hundred pixels per deer, one item list for all. Accepted as the worst case; a cheaper far stand-in (one ellipsoid beyond 40 m) would only matter with dozens in view.
- Behaviour is tested without the GPU: `tests/creatures_test.sh` builds a made-up island (a house, clumps of trees, a wall) and checks placement, determinism, 10 minutes of grazing within range, watch-then-flee, the running player's longer reach, herds fleeing together, never crossing the wall, rabbits zigzagging, hours, and appearing only out of sight.
- Placing them purely by habitat put most of them kilometers from the village where nobody sees them; sorting candidate spots by distance to the houses plus a random amount (deer 700 m, rabbits 250 m, foxes 900 m) keeps most within a walk.

**Distant camera rays: what they cost, and object normals** (2026-12-15, 1080p, path tracer, probes and far shadows on).
- Upper bound: camera rays capped at 300 m (`PVC_PRIMARY_RANGE=300`) save 1.1-1.3 ms (game 12.88 → 11.59, green 11.34 → 10.23, sunrise 11.25 → 10.02). Removing trees and rocks beyond 300 m from the village instead (an experiment build) saves most of that: 0.54, 0.79 and 1.08 ms. The distant terrain itself is cheap.
- **Not the step count.** With and without the distant objects, primary rays take 37.6 vs 38.3 steps (`PVC_STEPSTATS`), and object bounds limit only 1-4% of steps. Skipping just the cell's own object after the clearance read saves as much as removing them, so the clearance map isn't the cost; replacing distant crowns with spheres saves only 0.08 ms, so the baked crown lookups aren't either. The cost is in being hit: each tree hit's normal took 6 full `scene()` calls (terrain, water, orbs, props, character), and shadow rays then start in foliage.
- Tried and dropped: fewer primary steps (320 → 160: 0.1-0.2 ms, edges change), a hit tolerance cap of 0.6 m instead of 0.3 (slower: shadow rays stop on object bounds, 0.2-0.7 ms worse), terrain normals on distant object hits (sdfHit 0.2 ms faster but shadowSdf slower and wrong).
- **Object normals from the object alone** (`objectNormal`): a hit lies in its own object's cell (objects stay `kObjMargin` inside), so the normal is that object's `objectSDF` gradient, 4 samples on a tetrahedron. And no sway beyond 300 m from the camera (`kSwayFar`; half a pixel there), which mostly helps the sun shadow map's bake at sunrise (0.80 → 0.62 ms: its columns skim distant woods). Frames: game 12.87 → 12.65, green 11.34 → 11.06, house 8.10 → 8.03, night 11.51 → 11.29, woods 10.08 → 9.90, sunrise 11.24 → 10.79 ms. Images: speckle-level differences on distant trees (under 0.1% of pixels over 8/255); all goldens pass unchanged.
- What's left (about 0.5 ms) is drawing distant woods at all; less would need a simpler far shape for trees, which would change their look.

**Distant sun shadows from the shadow maps** (2026-12-15, 1080p, path tracer, probes on).
- With the probes on, camera rays and their shadows are most of the frame. Capping ranges as an upper bound: camera rays at 300 m saved 1.4 ms (game 13.67 → 12.19), shadow rays at 40 m saved 2 ms at sunrise (14.72 → 12.67): long sun shadow rays skimming the land under a low sun.
- **20 m marched, the map beyond.** A step along the light stays in the same shadow-map texel, so the map at p + 20 m × L answers "is anything further than that between p and the sun". Shadow rays from camera hits march 20.5 m (`MarchLimits::mapNear`, marker `kShadowMappedFar`); the NPC and item passes still test the whole ray (they aren't in the map), and the mesh pass its 40 m. Near shadows stay marched and sharp; beyond 20 m the real penumbra is wider than the map's 0.4 m texels. 10, 20 and 40 m cost the same. Sunrise 14.73 → 12.69 ms, game and woods 0.25 ms faster, images the same.
- **A far map for what the near one doesn't cover** (beyond about 100 m from the camera): 1024² texels over 1.2 km, baked 1/32 per frame into a back buffer with its own light direction, axes and center, swapped in when done (the sun moves 0.25° in that time; a jump of over 1°, e.g. sleeping, discards it). In a launch of its own a slice cost 0.3 ms whatever its size (1/16 or 1/32; the whole map in one launch 1.2 ms): the time was the slowest columns' march, not the number of texels. Folded into the near map's launch (far texels first), it costs 0.03-0.07 ms.
- **The map's "nothing found" was "lit".** A column stops marching 120 m (near) or 700 m (far) past the camera's plane; ground further down the column was counted lit. Texels now hold where the march stopped plus `kMapMiss` (1e6): lit above it, unknown below (`shadowMapVis` returns false, so the ray marches). An out-of-steps "hit" (march() accepts up to 0.004 × distance above a surface, metres at these distances) with `scene()` still over 0.3 m there is treated the same way.
- **Net** (all views 1080p, before → after): game 13.70 → 12.87, village green 12.23 → 11.34, house 8.29 → 8.10, night 12.55 → 11.51, woods 10.49 → 10.08, sunrise 14.76 → 11.24 ms. `shadowSdf` halves in most views; the probes' `shadowSdf` 0.49 → 0.29 ms.
- **The old images were wrong, not the new.** Sunrise (0.08% of pixels) and the midwinter golden (2%) differ: distant slopes are now in the shadow of hills 800 m toward the sun. With marched shadows reaching 1500 m (`PVC_MAP_NEAR=0 PVC_FARSHADOW=0 PVC_SHADOW_RANGE=1500 PVC_SHADOW_STEPS=800`) the old way gives exactly the new images: the 400 m shadow range missed those long low-sun shadows. Midwinter's snowy hill behind the village is no longer moonlit at 17:40. Lesson: when a cheaper approximation changes the image, check against a reference without the old limits before calling it a regression; here two plausible-looking fixes (a fixed bias, skipping grazing surfaces) changed nothing, and a per-pixel debug print showed the occluder 800 m away.
- The graphics compiler (IGC) crashed on a debug `printf` with 19 arguments in `shade`; split into several printfs of under 10 it built.

**Light probes instead of diffuse bounces (2026-12-15; the default in the open world since then, `PVC_GI=off` for the old way)**
- What: probes.hpp. Three camera-centred lattices (1 m 48x24x48, 4 m 48x16x48, 16 m 48x12x48, toroidal storage) of L1 SH radiance and depth (mean, mean square) in 16 directions. Each frame 6144 probes in use (near a surface, not inside one) trace 16 rays through the normal kernels on a second `WavefrontPT` (bounce limits, the sun shadow map; each ray ends at its hit with direct light plus the probes' light there, so bounces carry over frame to frame); a sub-group of 16 lanes per probe folds them in (L0/L1 sums over lanes, lane q gathers depth direction q), hysteresis 0.06 (depth 0.2). In `shade`, from bounce `giFrom` on, a diffuse bounce adds `thr * E / pi` (thr already carries the albedo) and ends; specular bounces (water, metal) are still traced, and so are points no probe can serve.
- Cost of the probes: about 1.3 ms a frame at 1080p (their sdfHit 0.53, shadowSdf 0.5, shade 0.23, the rest small); with probes off, the lookup code in `shade` costs about 0.1 ms (game view 14.59 -> 14.72 ms).
- probe0 (from the camera's hit) against off, 1080p, paused: game view 14.72 -> 13.76 ms, village green 12.39 -> 12.29, in front of a house 11.05 -> 8.34, night 12.68 -> 12.61, woods 16.04 -> 10.57, sunrise 14.40 -> 14.89, your home from the doorway 11.82 -> 10.90. The green and night views are mostly camera rays to far land and their sun shadows, which probes don't touch; at sunrise the sun is too low for the shadow map, so the probes' own shadow rays march. Brightness (mean of the image): -0.4% to +0.4% outdoors, house front +5.5% (some light through the doorway onto the ceiling), your home +3.3%. probe1 (from the second hit) was slower everywhere (it only saves bounces 2-3, which are cheap).
- Leaks, and what fixed them: (1) depth in six axis bins (cos^2 lobes) let a probe outside a wall "see" into the room (rays running along the wall averaged in): narrow cos^8 lobes round 16 directions. (2) Houses are triangle meshes, not in `scene()`, so probes inside their rooms were classified "nothing near" and never traced; the ceiling then fell to the 4 m probes outside (mean brightness of your home +30%). Classification now also takes `propsDistance(.., kPropCollide)`. Debugging aid: `EXTRA_FLAGS=-DPVC_GI_DEBUG=<pixel index> OUT=...` tints camera hits by the level used (red: none) and prints that pixel's eight probes.
- The blend with one work-item per probe and 16x16 ray-direction weights took 0.88 ms (private arrays); per sub-group as above, 0.01 ms.
- Made the default (the user liked it in play). Goldens: 47 of 48 views changed (the gallery has no probes). Mostly 1-3% of pixels; rooms (home, chest, guest, furniture) 15-50% of pixels but +3-4% in brightness: at 1 m spacing in a 4 m room the probes spread the room's bounce light into corners that are darker when traced (walls beside the door; lowering the back-facing weight floor 0.2 -> 0.02 changed nothing, so it isn't light through the walls). The midwinter night is 13% brighter: the probes carry light over from frame to frame, so in effect light bounces without limit, and in snow (albedo ~0.9) the 3-bounce path tracer lost a lot; fisher_ice and the other snow views barely moved.
- The list of probes in use was first appended with one atomic per work-group, so its order (and which probes update on which frame) varied between runs; now a count per group, a prefix sum over the groups and a write, in slot order, and the goldens repeat exactly.

**Atomics**
- Never append to a queue with one atomic per sub-group on a single counter: about 130k same-address atomics per launch made `shade` take 10 ms.
- A work-group prefix scan with one atomic per group fixed it (0.9 ms).

**Work-group size**
- `shade` uses 256. At 1024, occupancy dropped once materials made the kernel bigger (1.87 → 1.36 ms when going back to 256).

**Megakernel (legacy)**
- Inlining the mesh traversal into the megakernel thrashed the instruction cache. Making `traceMesh` noinline took it from 82 to 137 fps.
- Separately, it became 2.4× slower after the 48-byte `TriPos` change, cause unknown. Don't use the megakernel as a baseline.

**Large meshes are memory-latency-bound** (4M triangles is about 350 MB, far more than L2).
- These made no difference: SIMD width, GRF mode, noinline, a smaller `TriPos`, node relayout.
- The hardware RT units (Embree) fixed it: 2.6× faster frames.

**Embree feature masks must be compile-time constants.** A runtime branch between the plain and the
alpha-filter traversal compiled both into one kernel and made opaque meshes 2.4× slower.
Hence `template <bool Alpha>`, with the host choosing the kernel.

**Embree cutouts need their own geometry**
- Argument filters only run on geometries with `rtcSetGeometryEnableFilterFunctionFromArguments` and a scene with `RTC_SCENE_FLAG_FILTER_FUNCTION_IN_ARGUMENTS`.
- Enabling a filter marks that geometry's triangles non-opaque in the hardware BVH. Keep opaque triangles in a separate geometry.

**SIMD divergence is the main enemy of SDF objects**
- Bounce and shadow rays are scattered. A small object evaluated in `scene()` makes nearly every SIMD32 group pay for it, because at least one lane is always nearby.
- The SDF character as 25 primitives cost 9 ms. Re-baking it into a grid every frame (about 2M voxels of easy parallel work) brought it to 3 ms, and the cost no longer grows with detail.
- **Rule:** anything complex in `scene()` should be a grid lookup behind a cheap bound.
- **Hit points diverge too.** Going from about 30 to about 70 primitives (face, hands, clothes) added about 0.9 ms. That came from the exact normal at character hits (6 × all primitives, while the rest of the SIMD group waits), not from the bake or the grid: 8 mm and 11 mm voxels cost the same.
  - Skipping primitives whose bounding sphere is more than a few cm away, and using a 4-sample gradient, brought it back to 9.2 ms (from 9.1 before the extra detail).
  - With PVC_NOCHAR, the frame is 7.9 ms, so the character now costs about 1.3 ms in the gallery view.

**NPCs (2026-12-07, 720p open world, 1 spp, denoiser)**

| View | Frame ms | NPC passes |
|---|---|---|
| Before NPCs (previous commit) | 19.26 | |
| No NPCs (`PVC_NPCS=0`) | 18.85 | (shade got cheaper: see below) |
| The start, 10 NPCs 25–35 m away | 19.6 | npcHit 0.45, shadowNpc 0.24, chars 0.29 |
| 6 NPCs around the player | 21.1 | npcHit 1.0, shadowNpc 0.6 |
| Gallery (no NPCs) | 10.64 (was 10.74) | |

CPU per frame for 10 NPCs: GPU tick + readback 0.05 ms, posing + upload + one bake launch 0.3–0.4 ms.

Lessons:
- **Keep per-lane object choices out of `shade`.** Shading any of several characters (a per-pixel pointer into an array) instead of the one player made `shade` 1.5 ms slower, even with no NPC in view. Masking the material id or reordering `WorldState` didn't help. What fixed it was a separate small `chars` pass for character hits, with `surfaceOf<false>` compiling character code out of `shade`. `shade` went from 2.11 to 1.64 ms, plus 0.27 for `chars`: faster than before.
- **Don't add rarely-hit objects to `scene()`.** NPCs in `scene()` cost 0.4 ms of `sdfHit` with zero NPCs: code in the march loop costs every step of every ray. As their own passes (`npcHit`, `shadowNpc`, like `lampsHit`) they cost nothing when absent.
- **NPC routines run on the CPU, walking on the GPU** (2026-12-07). Routines started inside the GPU walking kernel. They moved to a host script (`NpcBrain`) that sends one small command per NPC per frame. The schedule, doors, greeting and talking are branchy and few, and easy to extend there. Collision probes need `collideDist`, which only exists on the GPU. The GPU validates host-picked targets once each (serial number) and reports unreachable ones back.
- **`gameQ` waits don't starve the GPU** (checked 2026-12-07, correcting an earlier guess). The NPC readback can block the CPU for 9–15 ms in free-camera mode, but the next frame is already queued, so the GPU stays busy. In game mode the player readback waits 0.5 ms. "GPU busy" below 100% comes from GPU work outside the timed render window, not idle time:

  | Mode | Wall minus render window |
  |---|---|
  | Free camera, no NPCs | 0 |
  | Free camera, NPCs | 1.1 ms |
  | Game, no NPCs | 1.4 ms |
  | Game, NPCs | 2.2 ms |

  Those windows hold the player's bake (`player bake` in `PVC_PROFILE`), the NPC bake (`NPC bake`), uploads and the game kernels.
- **Bake with per-brick primitive lists** (`charCullGroup`). Each 256-voxel work-group first lists, in order, the primitives within reach of its brick: one lane per primitive and one prefix scan. Each voxel then loops over only those, instead of bound-testing all ~100–160.
  - The cutoff is the same as the per-voxel skip, so images are bit-identical (golden test).
  - The player's bake (2.5 M voxels at 6 mm) went from 0.76 to 0.41 ms.
  - Frame wall time at 1080p: 22.7 ms vs 23.2–24.1 ms without (`-DPVC_BAKE_NOCULL`).
  - NPC bricks are rows of voxels, so their culling is weaker (0.12 → 0.10 ms at village distance).
- **Cull per ray, not per step.** Testing the ray against each NPC's bounding sphere once and marching only the hits (a bitmask) cut shadowNpc from 0.59 to 0.24 ms. NPCs in deeper diffuse bounces (2–3) cost 0.5 ms for no visible change, so `npcHit` runs for camera rays and the first bounce only.
- **The player out of `scene()` too (2026-12-09).** In the wavefront path tracer the player is now one more bit (`kPlayerBit`) in `npcMarch`'s mask (`WorldState::playerPass`; the raymarch preview and the megakernel keep it in `scene()`, as does `PVC_PLAYER_SCENE=1` for A/B). Game view at 1080p: render kernel 15.98 → 15.01 ms (sdfHit 5.56 → 4.75, shadowSdf 2.59 → 2.21, npcHit 0.53 → 0.72, shadowNpc 0.24 → 0.42). Like the NPCs, the player now drops out of diffuse bounces 2 and up and out of the sun shadow map; 300-frame undenoised images of the player differ by under 1% in region means (game_hud, forage, firelight goldens updated).
- **Seasons are a few uniforms, not new work (2026-12-09).** Six floats in `SkyState` tint what's already computed (grass, leaves, flower share) and `seasonSurface` adds snow after `surfaceOf` (one early return outside winter). Game view at 1080p: 15.01 → 15.19 ms in spring (shade +0.07 ms, sdfHit +0.05 ms: spring's bloom draws 30% more flowers), 15.15 in summer, 14.88 in winter (the snow flattens 90% of the grass, sdfHit 4.60). All open-world goldens changed (new games start in spring: brighter grass, no turned trees).
- **Winter costs nothing extra (2026-12-09).** Snowfall is a screen-space pass like the rain; ice is a few lines in `applyWater`; winter clothes are ordinary primitives in the bake. Game view at 1080p: 15.42 ms in spring, 15.06 ms in midwinter (less grass under the snow).
- **...and can slow kernels that never call it.** The same garden commit raised `fog` from 0.32 to 0.43 ms and `sdfHit` by 0.05 ms in the game view, although neither calls `itemShape` (confirmed: the seasons commit plus only the garden's scene.hpp gives the same numbers). It looks like a compiler side effect of the larger header, not work; worth checking (`PVC_PROFILE` per stage) after any big addition to scene.hpp. Spring game view: 15.19 → 15.42 ms.
- **A new item shape can move every golden (2026-12-09).** Adding the garden bed's case to `itemShape` changed the grass in views without any bed: same look, different blades (41% of pixels past the tolerance in `forage`). The code is shared across kernels and built with fast math, so a different inlining or contraction flips the `floor` in blade placement. Confirmed by building HEAD with only the new scene.hpp. Look at the images (the noise is new but the scene isn't), then `--update`. The beds themselves cost 0.12 ms of `item` close up with all three planted (0.70 → 0.82 ms).
- **The CPU slept through every frame, then the GPU waited for it (2026-12-10).** Game view at 1080p: render 14.4 ms, wall 16.2-17.2 ms, GPU busy 86-91%. Timing the main loop showed the HUD's upload blocking for 13 ms: a `q.memcpy` from ordinary (pageable) host memory doesn't return until the in-order queue reaches it, here behind the whole frame's render. Then the CPU did all of the next frame's preparation (game step, player pose, villagers' bakes, items, sky: about 2.7 ms) while the GPU sat idle. Three changes:
  - The HUD's draw-list ring is pinned (`malloc_host`), and so is every other per-frame upload (sky, items, lights, the player's pose and bounds, a house's windows) through `staging.hpp`'s ring. Each upload alone just moved the wait to the next one: the CPU blocks at the first pageable copy after the render is queued.
  - The game step for frame k+1 is queued in the middle of frame k, between its path tracing and its denoise/upscale/post/HUD (only one compute engine is exposed, so a step queued after the frame waits for all of it). Its result is back while those passes run.
  - Measured with `PVC_PROFILE` at 1080p: wall 16.2 → 15.4 ms (busy 96%); without profiling (time of 1800 frames minus 600) the old build swings between 15.4 and 18.4 ms with the display's timing, the new one holds about 15.4. At 1280x720: 15.6-17.6 → 14.8 ms. Fps table: game view 62 → 65 fps at 1080p, 65 → 68 at 720p, 70 → 74 at 1760x940; default scene 720p 99 → 101. Goldens unchanged (the paused views step the same way). `PVC_TICK_EARLY=0` restores the old order.
  - Not done: the Max 1100 can expose 4 compute engines (`ZEX_NUMBER_OF_CCS`), but that splits its cores between them, which would slow the render.
  - Tried with scripted input (`tests/xinput.cpp` sends X key and mouse events to the window; `PVC_DUMP_INPUT=1 PVC_TRACE=1`): walk, drag to turn 2 rad, F5, walk, F9, R, in both orders. The walk speed is the same (0.17 m a frame at most), the orbit camera stays on the player within 0.02 degrees while turning, F9 lands on the saved spot in one frame and R on the start, with no stale step snapping back. (Standing still, the player jitters by 2 mm a frame in both orders.)
  - `PVC_AUTOWALK` runs aren't repeatable (the villagers walk in real time and the player bumps into them differently); compare positions only with the villagers paused.
- **Fishing costs nothing until you fish (2026-12-10).** One more item shape (the float, shape 29) and the player's rod pose: the game view at 1080p stays 14.39 ms, no golden moved (with `fog` and `charSurface` pinned to SIMD32, the new code didn't flip any kernel's width this time). Fishing on the shore: render 14.44 → 14.60 ms (`item` +0.01 ms; most of the rest is the rod in the player's pose). Two lessons from placing the float: the third-person camera looks over the player's shoulder along the cast, so a float cast straight ahead is hidden by the player's own body (now cast 0.3 rad to one side), and some shores are too steep to stand on (the player slides into the water), so fishing allows wading at the edge.
- **Furniture you make: a tight bounding sphere per item; don't mirror with `fabs` (2026-12-10).** The chair, table and rug (shapes 30-32) are items at furniture scale, where the shared bound (`kItemBoundU * scale`) is a 1.2 m sphere: far too big for a 0.5 m chair, and indoors the pieces fill the view, so most floor rays marched through several of them. The house from the doorway with a rug, a table and two chairs, 1080p: `item` 0.36 → 0.82 ms (render 11.68 → 12.32), the table alone +0.30, two chairs +0.17, the rug +0.04. `ItemState::bound` (`itemBound`: 0.65 m chair, 0.8 m table, 1.14 m rug, else the old bound) and evaluating the table's jar and flowers only near them: `item` 0.66 ms, render 12.17. Mirroring the legs (`fabs(p.x)`, one leg instead of four) made `item` 0.59 ms but `shade` 1.49 → 1.91 ms in every view, even with no furniture (shade calls `itemShape` for the colors; it stayed SIMD16 with no spills, so it's the code IGC made, not the width): reverted. Game view at 1080p 14.48 ms (noise against 14.38-14.44). With no furniture made, nothing is drawn.
- **The seasons' work, and IGC's inlining budget (2026-12-11).** The new poses (sow, harvest basket, shovel) are host-side; the keepers' heaps are one more item shape (33), the fishers' floats the existing shape 29. Adding shape 33's code made `shade` 1.82 → 2.02 ms in every view (game view 14.48 → 14.69 ms), though shade never runs item code (`surfaceOf<false>`; items are colored in `charSurface`). Not the shape's cost: a single ellipsoid did the same, and so did putting it inside the rug's case. The ISA showed shade still SIMD16 with no spills, but 13 calls instead of 10: `scatter`, `albedoOf` and `applyWater` had stopped being inlined. IGC inlines against a budget for the whole module, so code added to `itemShape` (inlined into the item kernels) pushed shade's helpers out. Forcing them inline (`PVC_INLINE`, `__attribute__((always_inline))`, also on `terrainAlbedo`): shade 1.81 ms, game view 14.46 ms, with the full heap shape. So when an unrelated kernel gets slower after a change, besides the SIMD width (the fog regression above), count the calls in its `.asm` (`grep -c call`) against the previous build. Costs: eight leaf heaps in view +0.10 ms (`item` 0.51 → 0.61), a fisher's float +0.02 ms.
- **Footprints and villagers' lanterns (2026-12-13).** Every lamp costs every ray, lit or not: the 4 lantern lights for the villagers made `shade` 1.80 → 1.84 ms in a spring day view (about 0.0125 ms each, as lantern night's 12 cost 0.16 ms). They sit right after lantern night's lanterns, and `lamp0` skips them while none is lit: no cost by day. The footprints first tilted the shading normal in `seasonSurface` (the dent's walls, from the depth's gradient): `shade` +0.04 ms in every view, snow or not, inlined or `noinline` alike, and the same with the print code still there but the normal left alone was +0.01 ms. A function that may write the normal costs the kernel everywhere (the normal stays live and can't be assumed unchanged); the print code itself costs nearly nothing while it doesn't run. So the walls' light is folded into the albedo instead (the sun on the slope over the sun on flat ground), which looks the same in path-traced views. Game view at 1080p, A/B against the previous commit in one session: 14.46 → 14.48 ms (shade 1.80 → 1.81-1.82); the shade kernel is still SIMD16 with no spills, 630 instructions longer. The host side (steps of the player and ten villagers, rebuilding the 74 KB cell grid when a print lands) doesn't show in the frame time.
- **Guests sitting (2026-12-13).** No kernel changed: sitting is a pose built on the CPU (`buildCharacter`), drawn by the same bake and NPC march. A guest at your table costs what any villager that close does. The guest view at 1080p, the same fixture with and without `PVC_GUEST=1`: NPC bake 0.10 → 0.92 ms (0.20 → 3.44 M voxels: 6 mm voxels close up), `npcHit` 0.22 → 1.17 ms, `shadowNpc` 0.15 → 0.51 ms, `chars` 0.10 → 0.24 ms, about 2.2 ms in all. The rest is unchanged.
- **A meal at the table (2026-12-14).** One new item shape (scene.hpp 34: a serving dish, a plate or a cup and saucer, by `amt`), drawn only while a meal is on your table. The lesson about item-shape code slowing `shade` (above) was checked: the previous commit built with the same third_party, same guest view at 1080p, no meal on the table, twice: render kernel 13.31 → 13.32-13.33 ms, `shade` 1.51 → 1.51, `sdfHit` 2.81 → 2.80, `item` 0.64 → 0.66 ms (the item kernel carries the new case). With the meal on the table (serving dish and two plates, the meal view at 1080p): `item` 0.79 → 0.84-0.85 ms, nothing else changed. Your sitting costs nothing (a pose and a drawn offset, like a guest's).
- **A walk with a friend (2026-12-14).** No kernel changed: the companion is the CPU brain choosing targets for the same GPU walk. A friend beside you costs what any villager that close does: the walk view at 1080p, with and without `PVC_WALK=0`: render kernel 14.12 → 14.70 ms (`npcHit` 0.65 → 0.94, `shadowNpc` 0.34 → 0.59, `chars` 0.17 → 0.19), NPC bake 0.10 → 0.52 ms (0.12 → 1.92 M voxels), about 1 ms in all. Following: with the first speed rule (1.1 m/s per meter from the player) they trailed 5-6 m behind at the player's 5 m/s, since that's where the rule reaches 5 m/s; matching the player's speed plus 1.2 m/s per meter behind, and aiming 1 m ahead of the spot while the player moves, keeps them 1.5-1.8 m away (`PVC_AUTOWALK`, sampled every second).
- **The woodcutter's signpost (2026-12-14).** One more item shape (scene.hpp 35: a post, a roof and three arms, each turned by its own 5 bits of `amt`, so three sin/cos pairs, but only within its 0.8 x 1.2 m box). Checked against the previous commit (same third_party) on the signpost view at 1080p, twice: render kernel 13.28-13.29 → 13.29-13.30 ms, `shade` 1.71-1.72 → 1.71, `item` 0.52 → 0.52-0.53 ms. With the finished stories drawn (`PVC_STORYALL=1`: the signpost and the keeper's bench in view) `item` is 0.61 ms, render kernel 13.33 ms.
- **Second stories: five more item shapes (2026-12-15).** The jetty, beehive, well, bird table and carved bear (scene.hpp 36-40), each behind its own bounding box like the others. Against the previous commit (same third_party), 1080p, two runs each, no second-story thing drawn: `shade` is unchanged everywhere (1.76 and 1.82 ms), but `item` moves either way, because the bigger switch changes how the compiler lays out the other shapes: the signpost view 0.48 → 0.42 ms, the village green view (`PVC_CAM=-3,8.5,6,-48,-11`) 0.78 → 0.55 ms, but the view with the woodpile close in front (`second_stories` golden view) 0.61-0.62 → 0.73 ms. With the well and the bear drawn there (`PVC_STORYALL=2`) `item` is 0.91 ms, render kernel 14.75 ms. Putting the five shapes in a `noinline` function called from the switch was worse everywhere (0.54, 0.96 and 1.26 ms in those views): a real call per march step costs more than the code it keeps out. Where the cases sit in the switch (before the meal, or last) made no difference.
- **Out on the jetty: a deck in the collision world only (2026-12-15).** Items aren't solid, so each built jetty adds an oriented box to `collideDist` (game.hpp), which the player's step, the camera and the villagers' walk use but `scene()` doesn't: no render kernel changed. Game view at 1080p, decks off and on (`PVC_STORYALL` 0 and 2, two jetties): `sdfHit` 3.60 / 3.59 ms, `shade` 1.63 / 1.63, render kernel 13.80 / 13.94 ms, the difference being `item` (0.45 → 0.59 ms) drawing the keepsakes in view. Lessons: (1) the jetty's yaw was turned 90 degrees in the second-stories commit (the boat's along-the-shore formula, `-atan2(ux, -uz)`; an item's local +x is `(cos yaw, -sin yaw)`, so out along u is `atan2(-uz, ux)`); a top-down view (`PVC_CAM=x,14,z,0,-89`) shows such things at once. (2) The villagers' waist probe (`collideDist` 0.9 m up > 0.3) fails at the foot of a steep bank (48 degrees here): the terrain distance is a conservative bound, so a villager stood at the jetty's land end and couldn't step on. On a deck `npcFree` now skips that probe. (3) Both lakes' banks are too steep for the walk grid right by the fishers' spots, so a jetty beside the spot was cut off from the land on the grid: placement now tests each site on a copy of the grid with the deck added (`deckJoins`, about 3 MB copied per site tried; all jobs and things placed in 24 ms) and looks round the lake within 12 m. (4) A 0.5 m walk grid marks deck cells up to 0.67 m from the deck's middle line (connected at any angle), but a straightened path across those cells can leave the 1.04 m deck: `sight` checks each sample over a wet cell against the deck itself.
- **Furnished houses, clear windows (2026-12-15).** Every house's panes are now clear, the villagers' houses get a bed, a stove, a table and a chair as items (the nearest three houses within 45 m, so at most 12 items), and the evening glow is a lantern inside each house instead of emissive glass. Against the previous commit (same third_party), 1080p, two runs each, paused: game view 14.41 → 14.52 ms (`shade` 1.82 → 1.86, `item` 0.42 → 0.44), village green 12.10 → 12.20, in front of a house (`PVC_CAM=-16.5,4.0,9.5,200,-6`) 10.56 → 10.88 (`item` 0 → 0.16 for the furniture, `shade` 1.75 → 1.80, `sdfHit` 2.80 → 2.86 through the windows), the village at night (`PVC_CAM=-4,6,16,-80,-9`, 21:30) 12.38 → 12.53. With every lantern lit (`PVC_HOUSELIT=1`): 14.55, 12.22, 10.97 and 12.54 ms. Six more lights cost little while they're dark (`lightAt` returns before any work), and lit ones are weighed by 0.2 outside. From across the green the lit rooms show as warm windows, dimmer than the old emissive panes; by day a house whose owner is out is dim inside, lit through its windows.
- **Deadwood: item shape 41 costs nothing measurable (2026-12-15).** A fallen branch (three round cones behind a box test) added to `itemShape` and its albedo. Against the previous commit (worktree, same third_party), 1080p, two runs each, paused: game view 14.52 → 14.53 ms, village green 12.22 → 12.23 (`item` 0.55 → 0.58: two deadwood in the 40 m list), in front of a house 10.88 → 10.88, the village at night 12.54 → 12.56, the woods by the nearest deadwood (`PVC_CAM=11.8,4.3,-8.2,-135,-22`) 15.83 → 15.85. `shade` unchanged, so the bigger item switch didn't upset IGC's inlining this time.
- **Speckled boxes round distant trees at sunrise: rays stopped on the crown's box (2026-12-15).** Outside a crown's box `crownDist` returned the distance to the box plus 0.9 of `kCrownMargin`: on the faces only 0.11 tree sizes, below the hit tolerance of distant rays (`0.001*d`, up to 0.3 m). Camera rays grazing a far tree stopped on its invisible box and drew its outline as specks, plainest against the bright haze at sunrise; the sun's shadow map for the light shafts stopped on the boxes too (streaked shafts), and the third-person camera, which marches back from the head until the distance is under 0.2 m, was pulled in by the box near an oak. Now, within 0.4 tree sizes of the box, the grid is also read at the nearest point on the box, less the distance there (the field is 1-Lipschitz), and the larger bound is used. Cost: none measurable. Against the previous commit (worktree, same third_party), 1080p, paused: game view 14.54 → 14.59 ms, village green 12.23 → 12.27, in front of a house 10.88 → 10.92, night 12.55 → 12.55, woods 15.82 → 15.89, sunrise (`PVC_CAM=-3,8.5,6,-48,-4`, 6:30) 14.25 → 14.27. The extra deadwood (368 → 1,138 spots, driftwood included) measured the same as the old placement.
- **`-ffast-math` fused `p - clamp(p)` into an FMA: every crown vanished (2026-12-15).** The first version of that fix measured "outside" as `len(p - clamp(p, lo, hi))`. `p` comes from a multiply (`crownPoint`: `r * (1/s)`), and the compiler fused the subtraction with it into an FMA, which leaves a residual of about 1e-8 instead of 0 inside the box: every point counted as outside, `crownDist` returned the margin instead of the inside distance, and camera rays went through every crown within a few tens of meters (far ones still hit within their larger tolerance; shadows looked plausible). A standalone test of the same function passed, since its `p` wasn't a product. Found with a debug build printing points where the old and new distances disagreed in sign (`sycl::ext::oneapi::experimental::printf`, built with `EXTRA_FLAGS=-DFOO OUT=...`). Fix: measure the overshoot per axis as `fmax(lo - p, p - hi, 0)`, exactly 0 inside, as `crownCell` does. Lessons: never test "inside" by a computed difference being exactly 0 under fast-math; and a perf change of +0.5-1.5 ms from a bound that should only lengthen steps means something broke, so look at the images before believing the cost (the first measurement here was read as the fix's price).
- **Villagers at home in the evening (2026-12-15).** Villagers now sit at their table for 1.5 h after bedtime and the hour before waking, so they're drawn there instead of hidden. No kernel changed; the cost is just more villagers in view. 1080p, two runs each, paused, 21:30, every house lantern lit either way (`PVC_HOUSELIT=1` vs `PVC_ATHOME=1`): looking through house 4's side window at its two residents (`PVC_CAM=-12.5,3.9,3.2,-95,-4`) 12.57 → 13.21 ms (`npcHit` 0.24 → 0.64, `shadowNpc` 0.14 → 0.42, NPC bake 0.12 → 0.23 ms, 0.20 → 0.59 M voxels); the village green at night 12.56 → 12.23, cheaper, since those villagers are indoors rather than out with lanterns.
- **Pin the sub-group size of every hot kernel (2026-12-10).** The garden's fog slowdown (0.32 → 0.43 ms) was the compiler, not the fog: with the bed's code in `itemShape`, IGC compiled `fog` and `charSurface` (and the startup erosion) as SIMD16 instead of SIMD32, though none of them draws items. The choice is per module, not per kernel: moving the bed into its own `noinline` function didn't bring fog back (and cost `item` 0.17 ms in calls). Found by dumping the ISA of both builds (`IGC_ShaderDumpEnable=1 IGC_DumpToCustomDir=dir ./build.sh`; the width is in each `.asm` file name). `fog` and `charSurface` now have `reqd_sub_group_size(PVC_SDF_SG)`: fog 0.32 ms again. Of the unpinned kernels, `shade` is SIMD16 in both builds; pinning it to 32 made shade faster (1.92 → 1.59 ms) but `sdfHit` 0.65 ms and `shadowSdf` 0.18 ms slower, so it stays unpinned (`PVC_SHADE_SG` to try again). If a kernel gets slower after an unrelated change, dump the ISA and compare widths and `//.spill size`.
- **3 bounces, not 4 (2026-12-10).** Split by bounce, `sdfHit` in the game view at 1080p was 1.94 ms for camera rays, 1.89 for bounce 1, 0.57 for bounce 2 and 0.46 for bounce 3. Dropping the 4th bounce: render 15.29 → 14.38 ms (sdfHit 4.87 → 4.40, shadowSdf 2.27 → 2.08, shade 1.92 → 1.82). The light lost (`PVC_FURNACE=2`, 256 frames): village by day mean 0.2964 → 0.2963, at night unchanged, inside the house from the doorway 0.0573 → 0.0568 (median −1.6%). Goldens: only the gallery moved (mirror spheres and the metal knot, mean difference 1/255, no visible change). `PVC_MAX_BOUNCES=4` builds the old path length.
- **Frame rates re-measured (2026-12-10, after both of the above).** Default scene, wall time: 1280x720 99 fps; 1920x1080 54 native, 91 upscaled 0.67, 119 at 0.5; 3840x2160 28 upscaled. Before the two fixes the same table was 84 / 50 / 82 / 105 / 27: the small and upscaled sizes had lost most since 2026-12-07 (98 → 84 at 720p) while native 1080p held, so the new per-frame work (NPCs, player pass, items) is mostly fixed cost. The island at 1920x1080 upscaled: game view on the village green 62 fps (render 14.38 ms of a 16.14 ms frame), lake 98. At 1280x720 the GPU is busy 90% of the frame; the rest is the host (game step, present).
- **Batch small GPU jobs.** One bake per NPC (2 uploads + 1 kernel each) cost about 1 ms of CPU in submissions for 10 NPCs; posing them in parallel didn't help. One upload and one kernel for all NPCs cut it to 0.3 ms.
- `static_assert` caught the host struct for the combined `npcBound` + `npcs[]` upload having different padding than `WorldState` (fixed with `alignas(16)`).

**SDF character modeling notes**
- **Blend radii (`k`) are absolute (meters).** A 6–8 cm blend that looks fine on the torso swells a face by about 2 cm and buries the eyes and lips. Keep face blends around 1–2 cm.
- **Thin details:** anything thinner than about one bake voxel (6 mm now, 8 mm before) breaks up into specks. Glasses frames and brims must be at least about 8 mm thick.
- **Placement:** the face's front is the skull sphere, not the jaw. Place the eyes, lips and glasses from the skull's surface depth (`surfZ`), or they end up inside the head.
- **Realistic upgrade (2026-12-07):** ellipsoid primitives (cranium, face, pelvis, chest, breasts, beard) with optional clip planes, a 6 mm voxel, sex/age-driven proportions and colors.
  - Cost: game view 720p went from 18.78 to 19.27 ms; shade from 1.84 to 2.11 ms. The 6 mm voxel is about 0.15 ms of that versus 8 mm.
  - Eyelids need tiny blends (k about 2 mm): an 8 mm blend swelled the lids over the eyeballs and hid the eyes.
  - Color comes from the nearest primitive, so a shape just under the skin tints a wide patch around it. Brows as thin cones in the skin still came out as dark wedges where the brow ridge blends. They are now painted in `characterColor` (an arch in head units with hair noise): free in shade time, and they always look like brows.
  - Glasses arms must run outside the head (via a hinge) or they paint stripes on it. The frame needs a gap of more than a voxel (about 1 cm) in front of the face, or it fuses with the skin and smears dark patches.
  - Tubes only 1–2 voxels thick ripple into beads (trilinear interpolation of the grid); the arms are about 7 mm thick, and where they meet the rim they start as thin as the rim, so there is no lump.
  - Hairline: a hair shell shifted back and up sinks into the forehead, so the hair thins out to nothing at the front instead of ending in a ledge (the helmet look).
  - Skirt: a clip plane gives a flat hem instead of the round cone's bulb.
  - The polish (painted brows, glasses, hairline, skirt) measured the same: 19.27 ms, shade 2.11 ms.
  - Merging the part lookup into the color lookup made shade slower (2.1 to 3.2 ms; register pressure under -ffast-math). Two separate lookups are faster.
  - Remaining rough spots: faces still look a bit like mannequins (smooth skin, glassy eyes), and glasses arms ripple slightly.
- **Painted detail and exact hits (2026-12-16):** the "glassy eyes" weren't a material problem. Camera hits on a character stop within a voxel (6 mm) of the surface, but an eyelid sits only 1.4 mm in front of the eyeball, so `characterNear` picked lid or eyeball at random: the eyes came out as blotches of skin and white. The irises (a few mm) never showed at all.
  - Fix: in `charSurface` (wavefront.hpp), camera rays on near characters (voxel < 15 mm) take up to 4 steps of the exact field along the ray (clamped to 1.5 voxels), and the normal is recomputed if the point moved. Bounce rays and far villagers skip it.
  - With exact hits, the lids turned out to have been tuned against the blurred grid: the eyes were slits about 2 mm tall. The lid planes lean forward, so their edges cross the front of the eye much lower than the plane height. Lid planes now sit at 0.64 and 0.58 eye radii (were 0.26 and 0.47), and the lids are added before the eyeball with a 6 mm blend, so they merge into the socket instead of sitting in it like balls.
  - Irises (fibers, a lighter ring around the pupil, a dark rim), pupils, the sclera, lash lines, the lower-lid rim, lid creases, lip lines, hair in locks and strands, cloth weave, hems with stitching, seams, a button placket (long sleeves) and a hoodie pocket are all painted in `characterColor`. They are sharp at any distance because they use the exact primitives. `characterNear` returns the nearest primitive, so hems come from a cone's color split or a clip plane.
  - Lines on clothes must be about 3-6 mm wide: a pixel is about 3 mm on a villager nearby, and 1 mm seams vanished.
  - Painted detail is camera-only (`characterColor(..., detail)`): bounce light only needs the average color.
  - Eyes are now plain dielectric (metallic 0, was 0.08): the mirror look hid the iris.
  - Cost at 1080p (ms, before -> after): customizer face close-up 12.90 -> 13.30; game 12.82 -> 12.81; green 11.22 -> 11.02; house 8.12 -> 7.98; night 11.64 -> 11.44; wood 9.91 -> 9.93; sunrise 10.89 -> 10.78. Game views got slightly faster because bounce hits skip the painting. The first version, which refined and painted every bounce, cost +0.4-0.8 ms everywhere.
  - A finer (3 mm) grid for near characters wasn't needed: refinement gives exact hits for 4-9 field evaluations, while a 3 mm grid would be 8x the voxels and bake time.
  - Garment shapes (step 2) are placed by marching the primitives on the CPU (`surf` in buildCharacter). Posing 10 villagers went from 0.6 ms to about 0.8-1.1 ms. The hem search is binary, the marches start near the body and stop at 1.5 mm; a 40-step linear search had doubled it. Frames are GPU-bound (98% busy), so this overlaps. The extra primitives (93 by default, at most 115 of 160) cost the GPU 0.03-0.1 ms.
  - Extra hair volume must yield to hats: the crown volume poked through the beanie and cap and turned them into headbands. It is skipped when a hat is on.
  - The `book` golden's "villagers you've met" total (10, now 16) had drifted before this work; the previous build shows 16 too.
  - The `lanterns` golden had drifted (0.46% with the old build, from a villager's timing). It was updated along with the face goldens.
- **Life goals (2026-12-16):** no kernel changed; the game view at 1080p is 12.87 ms as before. The goldens changed only where the HUD's first line is drawn (29 views, about 1% of pixels each); free-camera and customizer views are untouched.
  - Rewarding milestones already reached when a save loads would have changed the fixtures' bags, and so which bag slot the scripted gift and swap tests give, as well as flooding the screen with toasts. The first check after a load is quiet: it marks them and gives nothing.
  - The HUD line needs the village context (names, positions, the orbs); building it every frame is wasted work, so the text is refreshed twice a second and whenever the goal or step changes.
  - The UI font has no parentheses: "(3/10)" showed as "3/10". Progress is written as "  3/10".
- **The village project: a bridge (2026-12-16):** two more item shapes (scene.hpp 48, an 8 m bridge section; 49, the building site), each behind its own box test, drawn only within 150 m of the bridge. Against the previous commit built in a worktree, 1080p, two runs each, paused: customizer face 13.41 → 13.43 ms, game 12.86 → 12.85, green 11.06 → 11.07, house 7.98 → 7.98, night 11.48 → 11.48, wood 9.93 → 9.93, sunrise 10.83 → 10.83, home 10.09 → 10.07. No change: the two new `itemShape` cases didn't change register use. At the bridge itself: the finished bridge filling the view (seven sections, posts, planks, railings) 10.96 → 11.29 ms; the site with two builders at work 10.79 → 11.18 ms (with the two villagers drawn there).
  - Planks repeated with `round(x * 5) * 0.2 - 0.1` pick the wrong cell for half of each plank: that undercuts the next plank, and every other one showed a gap as wide as a plank. `floor(x * 5) * 0.2 + 0.1` (cells [n*0.2, (n+1)*0.2), plank in the middle) is right.
  - The first line, across the lake's shallow south-east corner, would have needed 92 m of bridge: the lake there is under 0.7 m deep and the far bank much farther than the map suggested. A map of heights along candidate lines showed the bay's mouth, 56 m from bank to bank, as the narrowest crossing.
  - Villagers walk road legs straight. With the far end joined straight to the road's end at Willowmere, a villager on a trip stood still at a house wall on that line for over two game hours. The walk grid round it (`PVC_WALKDUMP`) showed the house; the `bridge` line's `to` points now go round it, and the finished bridge cuts the road between the villages from 507 m to 462 m. Joining each end to the nearest path point instead saved only 27 m, since the nearest point at the far end was back along the road round the bay.
  - The scan for the banks needs the deck height (0.55 m over the water), not the water's edge: the beaches rise slowly, so the deck starts half a meter onto dry sand. Players and villagers step onto it there.
- **Your yard (2026-12-16):** five more item shapes (scene.hpp 50-54: fence, gate, planter, lamp post, arbor; the bench reuses 25), each behind its own box test; the item cap went from 32 to 48 so a full yard leaves room for the plants to pick; `collideDist` gained a second list of oriented boxes (`Solids`, up to 40) beside the decks. Against the previous commit built in a worktree, 1080p, two runs each, paused: customizer face 13.41 → 13.44 ms, game 12.87 → 12.88, green 11.07 → 11.06, house 7.98 → 7.98, night 11.48 → 11.47, wood 9.94 → 9.94, sunrise 10.84 → 10.84, home 10.08 → 10.09. No change where there's no yard. Your yard filling the view (`tests/golden/yard_save.txt`: 10 fences, a gate, 2 lamp posts, 2 planters, a bench and an arbor, close up) 11.28 → 12.50 ms; the same view without the pieces 11.29. Nearly all of it is the item passes (0.73 → 1.62 ms): marching the pieces where they cover the screen. By kind: the fences 0.39 ms, the arbor 0.28, the lamp posts 0.19, the rest 0.15. Neither a thinner box test round the fence (0.2 → 0.12 m deep) nor bounding spheres centered halfway up the lamp post and arbor (radius 2.2 → 1.4 and 2.55 → 1.88) changed it by more than 0.02 ms, so both were left out: rays that miss a piece are cheap already.
  - Lights are compared by what they put out, emit times radius squared, not by emit. The first lamp post light (radius 0.035, emit 30) was a fifth of a village lamp's (0.09, 21): its candle glowed but lit nothing round it. Radius 0.06 (what the lantern's frame leaves room for) and emit 48 match the village lamps.
  - A carried piece 0.55 m ahead, right for a chair indoors, puts a 2 m fence under the camera: only its picket tips showed at the bottom of the screen. Yard pieces go 1.1 m plus their half depth ahead.
- **The mill (2026-12-22):** a new item shape (62: a stone millhouse 3.2 × 3.5 m on footings, a 2.6 m wheel, a slate roof) and mending (CPU only). Against the previous commit built in a worktree, 1080p, paused, two runs each: the mill filling a quarter of the view 9.77 / 9.77 → 10.19 / 10.22 ms, all of it in the item pass (0.13 → 0.53 ms); the yard at night 13.40 / 13.42 → 13.11 / 13.11; the party on the green 13.38 / 13.38 → 13.15 / 13.17. Those two "faster" numbers were the worktree build, not the mill: see the flour entry below. Re-measured with the worktree built properly: the mill view 9.71 / 9.71 → 10.20 / 10.20 ms (the mill's cost, 0.49 ms, stands), and the yard and the party are unchanged. Skipping the wheel unless its own box is nearer than what's found made no difference: the cost is the mill's size on screen, not the wheel's trigonometry.
  - The lakes shelve gently: 1.6 m out from the shore line the water is 0.1-0.3 m deep. The first placement asked for 0.3 m there and found no shore at all; the wheel now stands in 0.1 m or more, its foot in the lake bed.
  - A distance bound clipped too tight cuts a shape: the wheel reached 0.25 m past the mill's bounding box on the lake side and lost that part of its rims. And an early-out round the spokes and paddles alone (its distance taken for theirs outside it) let the march step into the paddles: the early-out must cover everything inside it and return a distance no larger than the true one.
- **Flour and baking (2026-12-23):** five flour dishes, three of them with their own plate shapes in item shape 34 (stacked griddle cakes, half-moon turnovers, a round flatbread; the two pies reuse the pie). 1080p, paused, against the previous commit: the meal 10.23 → 10.21 ms, the yard at night 13.09 → 13.09, the party 13.14 → 13.14. No cost.
  - **A worktree build is not the same program.** `build.sh` turns on Embree and the dialogue model (`-DPVC_HAVE_EMBREE`, `-DPVC_HAVE_LLM`) only if their libraries are under `$PWD/third_party`, which git doesn't track, so a `git worktree` build of an older commit compiled without them and ran about 0.3 ms slower on the same code (the yard 13.43 against 13.09). Before an A/B against a worktree build, symlink `third_party/embree`, `third_party/llama.cpp-build` and `third_party/llama.cpp-src` into it, and check both builds time the same on a scene the change doesn't touch.
- **The village pump (2026-12-23):** item shape 68 (a cast-iron pump on a stone block over a trough). Against the previous commit built in a worktree, 1080p paused, two runs each: the pump in view 11.32 / 11.30 ms against 11.16 / 11.17 (+0.15 ms, all of it the item stage, 0.28 to 0.44: the old build has no pump there); your yard at night 13.17 / 13.17 against 13.19 / 13.20. So a small shape added to `itemShape` cost nothing measurable elsewhere, unlike the forge's 0.06-0.09 ms: the growth that slows every item hit seems to come with the building-sized shapes.
  - A villager standing about by day wanders on more often than they work, so the pump's share of new targets decides how busy it looks: at 20% one villager went to it in two game hours of a working morning; at 40%, eleven or twelve in an afternoon.
- **Come hither, body swap and the love potion (2026-12-23):** no kernel code changed, so no timing. The swap costs one MakeHuman rebuild of each body when it starts and ends (the same as changing clothes).
  - `Crowd::isFree` (used to pick who comes to you) also refuses a villager chatting with a friend or on a visit, which would turn many summons down. `canCome` allows those (the approach ends the chat) and still refuses work, stalls, boats and anyone busy with you. In the test save at 10:30 the villager in view was on her way to work and was refused; at 17:30 and 19:00 she walked over and talked.
  - The swap must not write `charParams`: the customizer saves it to saves/character.txt, so a swap held at a save would have kept the villager's face for good. The player is drawn from a separate look instead.
- **Villagers past the 32nd never moved (found 2026-12-23).** `npcWalk` launched one work-group of 32 (`nd_range(32, 32)`), from when the island had fewer villagers than that; since the second village, everyone at index 32 and up (most of the second and third villages, children, newcomers, the spirits) stood where they started and never took a command, so a spirit meant to be hidden stayed in place, invisible but in reach of E (Ember beside the stove took presses meant for the house's pieces) and in the villager ray tests. Now the launch covers every villager, rounded up to 32. The fix changed no golden. In a house view, `npcHit` 0.42 to 0.15 ms and `shadowNpc` 0.29 to 0.13 ms: the unhidden spirit had been in the house's rays all along.
- **The game menu (2026-12-23): no render cost, and how it's tested.** The title, pause, load, name and controls screens are UI draw-list rects and text only: at 1080p the UI pass is 0.05 ms at the title (9 rects, 12 texts) and 0.04 ms for the save list, against 0.056 ms for the normal HUD (89 rects, 42 texts); the frame is unchanged (10.85 ms at the title's view). Lessons:
  - **Pause by `dt = 0`, not by flags.** Setting the frame's `dt` to 0 while the pause menu is open stops the clock, the villagers, the game step and the animations in one place. Nothing divides by `dt` without a check (the one place, the walking speed, tests `dt > 0`), and the path tracer keeps converging on the still frame behind the menu. The title screen keeps `dt`, so the village goes on living behind it.
  - **Don't list saves by file time in tests.** A git checkout gives every fixture the same modification time, so the order and the "today 09:26" were whatever the checkout did. Saves now record `saved <unix time>` (the file time only for older saves), and `PVC_NOW` fixes "now" for the "today/yesterday" words, so the menu goldens are stable (`tests/golden/menu_saves`).
  - **Flows were checked with scripted keys** (`tests/xinput.cpp`, `PVC_DUMP_INPUT=1`, a copy of the fixture saves): New game, typing a name, Tab to finish the character, Esc, Save made `ada-1/` with game.txt, character.txt and the portraits, and a fresh world (no friends, chest or pieces from the save loaded before); Load game, Del, Y removed `mara-1/`, Enter loaded `tobias-1`, Esc, Main menu saved it.
  - **The old save is copied in once.** A marker (`saves/open/.adopted`) stops "Your first game" coming back after you delete every save.
  - **`access()` is ambiguous under `using namespace sycl`** (sycl::access is a namespace): write `::access`.
- **Your name in what villagers say (2026-12-23).** Written lines say "you", so the name goes in by one rule (dialogue.hpp `withYou`): after the first sentence of five letters or more that isn't their own introduction ("Hello again, Ada!", "Have you seen the stray dog by the green, Ada?"), in three hellos in five; a first hello's "Nice to meet you" always takes it. With the name in every prompt, Bonsai 8B opened three of the first five lines of a talk with "Ada," (the news, the sky), so the model now hears it only for the hello and typed talk; then it used it in one first hello in two and no repeat hellos in three tries (it isn't made to). Once they know your name, a reply with "travel" in it fails the checks (without a name, "Hello, traveler." still passes), and your name is taken out before the direction and number checks (a "Weston" is no west). The model sometimes got the expecting couple's names wrong in the baby news ("Elin and Olav" for Liv and Olav), and the check let it through: fixed below.
- **A reply may name only the villagers it was told of (2026-12-23).** `npcCheck` now refuses a reply naming a villager (whole word, from `npcNames()`, filled from the crowd at each talk) who isn't in its task, written line, what you said, or their family, shared memories, what you told them, your tastes or the boat news. Others' baby news also must name both parents and mustn't make it the speaker's own (`TalkSpecial::never`: "we're expecting", "we're having", "our baby", "grandparent"). In five tries Bonsai 8B got that line wrong every time: "Elin and Olav are expecting a baby!" (Elin is Anton's mother: it reaches for the family names in its prompt) three times, "We're going to be grandparents soon", "We're expecting a baby!". All five fell back to the written line, which is right. The failure log now shows what the model said (`[model: ...]`) for every line, not only typed talk.
  - Also: `Crowd::setSpirit(show = false)` hides the spirit at once. Its `think` sets that too, but a paused game doesn't think, so a spirit joining while paused stood in reach until time ran.
- **The crystal ball and the magic mirror (2026-12-23):** item shapes 69 and 70; the mirror's glass is the first true mirror on an item (`itemShine`: metallic 1, roughness 0.03; the wavefront `charSurface` passes it through `huv`). Against the previous commit built in a worktree, 1080p paused, two runs each: the house with both in view 10.80 ms (the old build, without them, 11.05; the old build's cost was the unhidden spirit above), the item stage 0.93 to 1.09 ms for the two; a village view 11.80 vs 11.86 ms.
- **The mountain, wind and moon spirits (2026-12-23).**
  - A summit is no place to stand: the highest point within 70 m of Grey Crags was so steep the player slid 60 m down on arrival, out of talking reach. The spot is now the highest ground no steeper than 1 in 2 over 3 m each way (Grey Crags 211 m up instead of 249; Sunrise Hill 121 instead of 129).
  - Lowland meadows tend to be shore flats: the first moon meadow sat on low ground by the water. It needs 2 m above the water now (4 m found nothing within 320 m).
  - `spiritLook` ended its first chain with a bare `else` for the hearth spirit, so the three new ones got Ember's horns, hair and tunic before their own branch dressed them over it: Tor came out in a white dress with faun horns, and Lune kept the horns. A bare `else` in a table of cases breaks as soon as the table grows. Printing his top showed the right one; the outfit slot, which wins over a top, still held Ember's tunic. `PVC_HUMAN=1` renders gave it away.
  - Growth regrew everything picked within 30 m, the dug stone and ore too. `regrowNear(..., rock)` now does plants or outcrops, so unearth (Tor's) has something of its own to do.
  - Saves: the new three join on their own day (`spiritjoin2`), after anyone who joined since the first three, so an older save's villager numbers don't move (tested: a save with the first three at 42-44 loads them there and adds 45-47). Their `spiritTold` bits go at 11-19, clear of the old 0-8.
  - Timing, against the previous commit built in a worktree, 1080p paused path tracer, two runs each (governor: performance): a village view 11.75 ms vs 11.74 (three more villagers, hidden by day, cost nothing); Grey Crags at night 8.97 vs 8.18 ms, the difference being Tor and his light drawn there (the old build has no one on the summit; npcHit 0.36 and shadowNpc 0.34 ms with him in view).
  - Fixtures that set every villager's `likeKnown` can't show the moon dream (nobody left to dream of): its test clears the friend lines' third field.
- **The forge (2026-12-23):** item shape 67 (a brick hearth, hood and chimney, bellows, a quench tub) and the first glowing item part, its coals. Against the previous commit built in a worktree, 1080p paused, two runs each: the forge in view 11.35 / 11.36 ms against 11.04 / 11.04 (the old build has no forge there: +0.31 ms is the forge drawn, about what the workshop costs at that size); the workshop without a forge 10.00 / 10.01 against 9.94 / 9.95; your yard at night 13.20 / 13.19 against 13.11 / 13.11.
  - The +0.06-0.09 ms with no forge in view is all in the item stage (1.07 to 1.14 ms in the yard), though none of the new code runs there: a bigger item kernel. With shape 67 compiled out the yard took 13.17 ms (item 1.12), so its code is about 0.03 ms of it; stubbing the glow lookup in `charSurface` changed nothing. Each building-sized item shape added to `itemShape` slows every item hit a little; a third such building should come with a look at splitting the big ones into their own function or kernel.
  - A glow on an item has to pass through the wavefront path's `charSurface`, which only hands on an albedo, metallic and roughness: it goes as a spirit's glow does (emission = albedo squared times a negative metallic). With the glow's full hue as the albedo, the sun lit the coals into flat yellow sand by day; the coals' albedo is 0.3 of the hue and the metallic scaled up by 1/0.09 to keep the same emission.
- **Path lamps and the miller (2026-12-23):** 8 more lamp lights (orb -1, analytic posts), placed at startup and parked 1000 m below the ground until the tinker puts them up. Against the previous commit built in a worktree, 1080p paused, two runs each: the branch path at night with the lamps up 12.74 / 12.74 ms against 12.44 / 12.42 (+0.31 ms: the 8 near lights, each one more sample candidate and a little more shadow work for every ray in their reach); the same night with the lamps not up 12.31 / 12.29 against 12.29 / 12.27 (the parked lights: `lightMask` culls them by their anchor, and `lampsHit` loops over them without a hit); the mill by day 9.08 / 9.07 against 9.06 / 9.11.
  - A light parked out of reach costs nothing only while its anchor (`lightAnchor`, fixed at startup) is out of reach too; moving a light into place needs its anchor moved with it, or `lightMask` keeps culling it as if it were still 1000 m down.
  - A villager who works by a door blocks E at the door: `noTalk` (no villager in reach) gates every E-at-a-place action, and the miller sweeps 1 m from the mill's door. So what the door gives, the miller gives too when you talk with them; likewise the tinker takes the lamps' ore and firewood in talk, since they hammer at the bench by the workshop's E spot.
- **The tinker's workshop, the clock, the weathervane and the cart (2026-12-23):** four new item shapes (66 the workshop, 63 a case clock, 64 a weathervane, 65 a handcart) and a hammering work pose. 1080p, paused, against the previous commit (built in a worktree with `third_party` linked), two runs each: the workshop filling half the view 9.44 / 9.43 → 9.93 / 9.92 ms (item pass 0.26 → 0.87); the weathervane and cart in the yard 10.72 / 10.73 → 10.86 / 10.84; the yard at night 13.08 / 13.09 → 13.09 / 13.08, the meal 10.22 / 10.22 → 10.22 / 10.23, the party 13.15 / 13.14 → 13.17 / 13.17 (none of the new shapes in those: no cost).
  - First drawn with every part evaluated at every step, the workshop cost 0.81 ms (item pass 1.20) and the yard 0.16. Grouping the things inside it (the bench and vise, the gear, the anvil, the barrel and rods), each cart wheel and the weathervane's rooster behind boxes evaluated only when nearer than what's already found took a third of that off (0.49 and 0.12). The walls and roof, hit by most rays, are cheap boxes; it's the many small parts inside a big open shape that every passing ray paid for.
  - A dynamic building needs its own grass clearing: the item pass's trample mask (1 m round each item) let grass grow through the workshop's floor until its radius was its footprint's (2.3 m; the cart 1.25).
- **Enchanted lamp posts (2026-12-22):** a coloured light's bulb is drawn at the light's own emit, so a lamp bright enough to light anything (emit 48-52) clips every channel to white whatever its hue: a violet light {0.85, 0.62, 1} × 48 looked exactly like the warm ones, and even {0.62, 0.26, 1} only went lilac-white. The enchanted lamps got their own orb code, -5 (lit always, like -3), and their bulb's emissive is scaled so its brightest channel is `kEnchGlowMax` (1.4: 0.8 showed the colour best but looked dimmer than an ordinary lamp beside it). The light it casts keeps its full strength. Cost: none measured, 1080p paused, the yard at night with two lamp posts, two runs each: enchanted 13.12 / 13.13 ms against ordinary 13.15 / 13.14.
  - A fixture save's `hour` wins over `PVC_TIME`: for a night view, set `hour` in the save. And the game writes the save back on exit (`PVC_SAVE`), so make fixtures from a clean copy with sed, not from a save a run has been through.
- **Families and sweethearts (2026-12-17):** no new shapes (the wedding's arbor is the yard's, item shape 54, pushed with the work things); families, couples and the matchmaker are host logic. Against the previous commit built in a worktree, 1080p, two runs each, paused: customizer face 13.47 → 13.47 ms, game 13.03 → 13.02, green 11.07 → 11.06, house 7.98 → 7.98, night 11.48 → 11.48, wood 9.95 → 9.94, sunrise 10.84 → 10.84, home 10.09 → 10.10, yard 12.51 → 12.51, pets 12.71 → 12.70. A wedding day on the green (`PVC_WEDDING=1`, 15:36, looking at the arbor; the old build has no arbor there): 11.40 → 11.92 ms, the arbor's item box in view.
  - A spot picked for a scene ("5 m from the fire, toward the green") can land on a lamp post or in a cell the walk grid blocks. One of the couple then never arrived: the route search said "no way there", the villager took a step straight at it, gave up, stood, and tried again, crawling 4 m in a minute. Pick such spots by trying directions round the first one until the ground is clear (`clearSpot`) and both standing spots can be reached from the green (`NpcCrowd::canWalk`, the walk grid's regions).
  - A gathering's ring (3.5-6 m round its centre) fills fast, and someone who has to get to the middle through it is slowed. Send the people at the centre an hour early.
  - Working out families from the households alone needs care with siblings: making a grown child someone's son or daughter must make all their siblings that person's children too, and every one of them must fit (old enough apart, not already kin, not married to one of them), or brothers end up married to sisters. The test builds 40 made-up islands and checks partners are never kin, parents are 16+ years older, and every tie reads the same both ways.
  - Written lines are checked like the model's (`npcCheck`): "think" is a banned word (it catches the model's reasoning leaking out), and any number must be the line's `number`. "I think of them every day" and "married 15 years" both failed until reworded or given the number.
- **Your own sweetheart (2026-12-17):** host logic only (errand.hpp and main.cpp); your wedding reuses the villagers' arbor and gathering, and no kernel or shape changed. All 82 golden views match the previous commit, so there was no frame-time A/B.
  - A test aid that hands you a sweetheart has to make them close too. A fixture where you barely know them meets the neglect rule (friendship under 55 ends it) at the first new day, which runs on load. The sweetheart was gone before the first frame, with no error. `PVC_SWEET` now raises their friendship to 92.
  - A scratch copy of a fixture is rewritten by the game on exit (`PVC_SAVE`), so build a fixture from its clean source, never from a copy that has been played.
- **Homes and newcomers; the light cap, the orbs (2026-12-18):** five empty houses (one a village) for grown children and newcomers; the rest is host logic. **The light cap had been dropping lights silently.** Lights go into `WorldState::lights` in a fixed order (lamps and fires, your home's lantern, a lantern inside each house, your hand lantern, then the 25 orbs), each only while there's room under `kMaxLights` (96). Since Willowmere, only 5 orbs fit, so the other 20 gave no light at night; the five new houses then pushed the house lanterns out as a block (they're added all or none), and every villager's window went dark (the `at_home` and `house_lit` goldens caught it). `kMaxLights` is now 160 (`PVC_MAX_LIGHTS` to experiment; 126 used), and main.cpp warns when the house lanterns don't fit. Raising it alone cost 0.4-0.8 ms in every view, even the customizer: the orbs were "always near" in `lightMask`, so every lit orb was in every ray's light loop, and the light probes (which use the camera's near list) traced shadow rays to them everywhere. One orb 12 m from the camera by day cost 0.4 ms (probe shadowSdf 0.04 → 0.30 ms, camera shadowSdf +0.14) for a glow that daylight hides. Orbs are now culled like lamps: from their grid spot (they only bob 0.25 m), left out by day and once collected. Against the previous commit built in a worktree, 1080p, two runs each, paused: customizer face 13.08 → 13.00 ms, game 12.55 → 12.48, green 10.71 → 10.63, house 7.45 → 7.39, wood 9.30 → 9.25, sunrise 10.15 → 9.98, home 9.85 → 9.85, yard 12.15 → 12.08, pets 12.18 → 12.13, kids 10.96 → 10.89, stones 11.41 → 11.24: a little faster by day, as the old build kept 5 orb lights on all day. Night 11.19 → 11.64: the orbs light their surroundings again. In front of the new Heronwick house (`tests/golden/newcomer_save.txt`): 12.00 → 11.10 (the house hides the far land behind it).
- **Livelier faces (2026-12-20):** gaze (`CharacterSDF::gazeX/gazeY`, 16 bytes more per character), a bigger painted iris, a new part (`kPartTeeth`) and up to six more primitives per face (the philtrum; with the mouth open, a cavity carve, its back wall and two rows of teeth). Against the previous commit, both built in worktrees with Embree, 1080p, two runs each, paused: customizer face 12.99 → 13.03 ms, game 12.46 → 12.49, green 10.63 → 10.63, house 7.38 → 7.38, night 11.65 → 11.67, wood 9.25 → 9.25, sunrise 9.99 → 9.99, home 9.86 → 9.86, yard 12.07 → 12.09, pets 12.13 → 12.16, kids 10.90 → 10.92, stones 11.24 → 11.25, Heronwick 11.50 → 11.53. Only the face filling the view moves (+0.04 ms); eyes, blinks and speech are host-side pose changes in the bake there was anyway.
- **Soft skin and body types (2026-12-20):** a soft skin normal (the exact gradient blended 35/65 with one taken 15 mm apart: `characterSoftNormal`), skin painting (warmth, flush scaled by `blush`, two octaves of freckle noise, a beauty mark), and fuller figures (`weight`: thicker limbs, a wider body, a soft chin; a shirt layer over the hips). Against the previous commit, both built in worktrees with Embree, 1080p, two runs each, paused: customizer face 13.01 → 13.30 ms, game 12.47 → 12.67, green 10.63 → 10.63, house 7.38 → 7.38, night 11.65 → 11.66, wood 9.25 → 9.25, sunrise 9.99 → 9.99, yard 12.07 → 12.07, pets 12.16 → 12.34, kids 10.91 → 11.08, stones 11.25 → 11.24, Heronwick 11.53 → 11.80. Views without people near don't move.
  - **The soft normal first ran on every bounce** (`characterNormal` serves the NPC hit kernel and `sdfNormal` for all bounces): face +0.85 ms, views with villagers +0.15-0.38. Moving it to `charSurface`'s camera-ray refinement (near characters only, within about 7 m) halved that, and it looks the same: bounce light can't show a normal's fine shape. A blur only the eye sees belongs on camera rays.
  - Of what's left, the soft normal is about 0.15 ms in views with people close by (measured with it switched off); the rest is fuller villagers covering more pixels and the skin painting. Reusing the narrow normal already in `hitN` (4 evaluations, not 8) saved nothing measurable (within 0.02 ms).
- **MakeHuman bodies traced as triangles (2026-12-20, prototype):** the player as a MakeHuman mesh (about 39,000 triangles with clothes, hair, brows, lashes, eyes and teeth; textures 99 MB) in its own BVH, traced in the character pass instead of their SDF figure. Same build, 1080p, paused, PVC_HUMAN=0 → 1: customizer full figure 12.38 → 11.86 ms, face close-up 13.65 → 11.84. Cheaper, not dearer: `chars` (charSurface's exact-shape refinement, soft normal and face painting) 1.20 → 0.16 ms and `npcHit` 1.39 → 0.67 with a face filling the view. Textures replace the per-hit painting, and a BVH hit is exact, so there is nothing to refine. Building the person on the host is about 0.5 s with the first texture loads: fine for the character screen, not for animation (that needs skinning on the GPU and a BVH refit).
- **MakeHuman bodies posed every frame (2026-12-20):** about 51,000 skinned vertices and 39,000 triangles: the face units' offsets, the skinning, the triangles remade and the BVH refitted bottom-up (an atomic counter per node), on the GPU each frame. Same build, 1080p, paused, mid-stride (`PVC_CHARANIM=stride:1,phase:0.5`), `PVC_HUMAN_STILL=1` → posed: render kernel unchanged (11.96 / 11.90 ms), wall 12.69 → 12.81 ms for the full figure and 12.56 → 12.84 for the face close-up. The refit keeps the standing build's tree, and a walking pose's traversal costs no more. Lesson: the first version spent 2.6 ms of host time a frame in `q.memcpy` of the bone matrices (10 KB) from a `std::vector`. A copy from pageable memory waits for the in-order queue to drain, which is all of the frame's GPU work (GPU busy dropped from 94% to 83%). Staging through `malloc_host` memory (a ring of 8) made it 0.03 ms. Every per-frame host-to-device copy here should go through pinned memory (main.cpp's `stage()` does).
- **MakeHuman villagers (2026-12-20):** the nearest villagers as MakeHuman bodies (each about 39,000 triangles), traced in the character pass. Same build, 1080p, paused, the market (`PVC_MARKET=1 PVC_DAY=12 PVC_TIME=10.5 PVC_CAM=-24,5.8,21,35,-10`), 14 villagers drawn. Render kernel / wall: figures (PVC_HUMAN=0) 11.99 / 13.09 ms; 6 bodies 12.03 / 13.38; 14 bodies 11.89 / 13.87. The render doesn't get dearer: a body's BVH costs about what its figure's grid march did, and their voxel bakes go (NPC bake 0.64 → 0.02 ms). The wall's rise is the posing (about 0.055 ms a body); 28 would be about +1.5 ms. Lessons:
  - Cull before transforming. The first version sent every `npcHit` ray into each body's BVH (a transform to its space and a root-box test): `npcHit` 0.56 → 1.84 ms for six. A bounding-sphere test per body in world space first (the standing bounds + 0.4 m for a pose's reach) brought it back to 0.60.
  - Batch the small launches. Posing each body on its own was five submissions a body (a copy, a memset, three or four kernels): +1.1 ms wall for six, mostly gaps between tiny kernels, and computing the bones on all cores didn't help (the CPU wasn't the cost). One copy of every body's bones, expression and buffer pointers, then four launches over all bodies (a work-item finds its body by range, as the NPC bake does): +0.3 ms wall.
  - Keep a new body off the main thread. Uploading a body cost 35–90 ms on the main thread (a hitch whenever a villager came near). Building the BVH there was half of it; the rest was copying from pageable memory, which waits for the frame in flight, and re-sending every texture (each new body adds 4–20 M texels). Now the worker builds the BVH and copies every array and the new texels into pinned memory; the main thread queues the copies, only the new texels are sent, and the texture buffer starts with room (1 GB). That makes about 1 ms per new body, plus 19 ms once at startup for the buffer.
- **MakeHuman people by default (2026-12-20):** every drawn villager (up to 28) a MakeHuman body, all 42 built ahead on the worker (6.0 s after the player's; about 0.14 s each once the textures are loaded). Same build, 1080p, paused, PVC_HUMAN=0 → on (`PVC_HUMAN_SYNC=1`). Market (14 drawn): render 11.99 → 11.89 ms, wall 13.09 → 13.89. Talk scene (`talk_save`, 10 drawn, the player close): render 12.96 → 11.81, wall 17.02 → 15.44, faster, because the close figures' voxel bakes (6 mm grids) go. No distance LOD needed: tracing a body costs less than its figure, and the cost that grows with the count is posing (about 0.055 ms a body).
- **Far villagers and the long way round (2026-12-21).** 1080p, paused, `PVC_HUMAN_SYNC=1`, two runs each.
  - Posing far villagers less often: past 20 m every 2nd frame, past 40 m every 4th (staggered; their place and turn still every frame; the MakeHuman body skinned only on those frames too). Village green (`PVC_CAM=-3,8.5,6,-48,-11`, 10 drawn, 5 posed a frame): wall 12.11/12.20 → 11.72/11.71 ms, GPU busy 89 → 92%; the paused image is identical. The market (14 drawn, all within 20 m) is unchanged, as it should be. `PVC_NPC_LOD=0` turns it off.
  - Where the crowd's CPU time goes: `buildCharacter` is 0.03-0.14 ms a figure in a loop on its own (any core), but 0.2-1.4 ms in the game, so the posing step took 1.8 ms for 14 on all cores. The cores clock down while the main thread waits for the GPU: the same loop with a 10 ms sleep between bursts is 0.15 ms a figure, with a 10 ms spin 0.04. This Xeon (56 cores, an engineering sample) runs `intel_pstate` in `powersave` with EPP `performance`, 800-3700 MHz, and nearly every core idles at 800. Posing on the main thread alone was 14.05 ms wall (GPU busy 85%) in some runs and 20.2 ms in others, against a steady 16.0 for the parallel loop: it depends on whether the main thread's core is still clocked up, so the parallel loop stays. A fixed task arena of 2, 4 or 8 threads was no better. Pinning to one thread per core didn't change it. Less CPU work per frame (the LOD above) helps whatever the clocks do. With the `performance` governor (`sudo cpupower frequency-set -g performance`; C6 still on; resets at reboot), the sleep-then-burst loop is 0.038 ms a figure, the same as spinning; market posing 1.8 → 0.61 ms, wall 16.07 → 14.07 ms, GPU busy 74 → 85%; the village green 11.72 → 11.62. Check `/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor` before comparing timings: numbers taken under `powersave` and `performance` don't compare.
  - Paths: A* on the 0.5 m grid with an octile guess expanded 46,555 cells (18.4 ms on the main thread, a hitch) for one 40 m walk round a bay in the morning rush. With landmarks (ALT: 8 cells at the edge of each village's grid, Dijkstra from each to every cell at startup, 30-60 ms a village on all cores, 8 MB each, shared by copies), the guess is the most any landmark's distances prove: 3,280 cells, 1.6 ms. The morning (6:30 to 9:30, 72 searches) went from 33.3 ms in all to 5.4 ms, the longest 18.4 → 1.6. About 4 ms of that was each grid's first search allocating its scratch (3 MB): now done at startup. The tables aren't redone when decks or your yard change the grid: the guess is a little off there, but the search still runs on the grid as it is.
  - Footpaths preferred (tried and dropped): grass cells cost 1.6 times a footpath's (the scene's `path` lines, 1 m either side), and the straightening kept to a path it was on. Over the same morning, the share of route cells on a footpath went from 4% to 6%, and among trips over 30 m it stayed at 0-12% either way: the paths run from the green to the orbs and the other villages (already walked as roads), not to the fields, woods and houses villagers go to. Searches expanded more cells (the straight-line guess is further under on grass), and the landmark tables had to be found twice at startup. Not worth it.
- **The walk (2026-12-20):** the old walk cycle advanced 2.1 rad a metre (a step every 1.5 m) and swung the thighs 0.55 rad times speed/5, so a villager at 1.3 m/s took about one step a second, 0.25 m long, while moving 1.5 m: a slow-motion shuffle on skates. Both knees also bent together (`side * side` where `side` was meant), and the hips stayed at standing height, so at full stride the feet floated about 12 cm up. Now the step rate and length come from people's (`gaitCadence`), the swing from the step length, and the hips from the reach of the longer leg. Only the goldens with people walking changed.
- **Villagers in the wardrobe's items (2026-12-20):** same build, 1080p, paused, market (14 drawn), `PVC_CATALOG` missing → present. With every everyday item allowed: render 11.90 → 12.58 ms, `npcHit` 0.55 → 1.06, `shadowNpc` 0.43 → 0.61, wall 13.89 → about 15.7, and the 42 bodies 1.78 M → 3.15 M triangles. A few items are far denser than a body (about 40k triangles): sandals at 92k, a tank top at 112k, curly hair at 120k; four villagers came to 135-182k triangles. Keeping villagers to items under 20k triangles (`kVillagerMaxTris`; 82 of 657 items over it; the player can still pick them): render 12.16, `npcHit` 0.72, `shadowNpc` 0.52, wall 14.36, 2.06 M triangles. What's left is the new beards, glasses and alpha-cut brows and lashes on many more people. `PVC_PROFILE` now logs each villager body's triangles and bounds.
- **Five villages (2026-12-17):** Heronwick, Brackenford and Ashcombe (7 people each) join the two villages there were: 37 grown villagers, up to 64 with children (`kMaxVillagers`). The bodies and commands are allocated per villager; the 8 MB character grids per drawn slot (`kMaxNpcs`, 28: the ray mask is 32 bits). Against the previous commit built in a worktree (its scene has two villages), 1080p, two runs each, paused, every view is 0.2-0.8 ms faster: customizer face 13.50 → 13.09 ms, game 13.02 → 12.55, green 11.15 → 10.70, house 7.98 → 7.45, night 11.64 → 11.19, wood 9.94 → 9.30, sunrise 10.91 → 10.15, home 10.09 → 9.89, yard 12.58 → 12.13, pets 12.84 → 12.19, wedding 11.95 → 11.47, kids 11.57 → 10.93, stones 12.14 → 11.42. It isn't a speedup: the island's children and the day-trippers are now spread over five villages, so fewer are near Oakhollow (the green view draws 10 characters instead of 13). Characters cost even where they're out of the frame (shadows, the NPC bounding sphere). On the CPU the crowd's tick goes from 0.02 to 0.07 ms a frame and posing from 0.83 to 1.07 ms, both alongside the GPU.
  - Finding sites and paths by hand doesn't work on this island: the straight line south climbs 1-in-0.6 slopes, and the north is cut off from Oakhollow by water. `PVC_SITES` scans for flat, dry, open greens (the old villages are shore villages: dry in the middle, water at the edge), `PVC_ROUTEFIND` finds the gentlest dry way (Dijkstra on a 10 m grid, steps over 1 in 2 and water ruled out, cost growing with the slope squared) and prints it as a `path` line, and `PVC_ROUTE` checks one.
  - Adding villagers shifts the children's indices (they're added after the grown ones), so saves now record `base` and a load moves later indices up (`shiftFrom`). New compass places go at the end of the scene file: a save's found places are bits in file order.
  - Wild things are placed by tree index, so the trees cleared for the new houses and paths moved every spot after them; the deadwood golden fixture moved with them. Markets: with five villages, taking turns would hold one at Oakhollow every fifth week. Now every other market is Oakhollow's and the others take turns between (with two villages, the old rule exactly).
  - Names: the first 12 of each list keep their order, so the first villages keep their names; 12 more each, and 13 more surnames (33: 7 steps through them all).
- **Growing old (2026-12-17):** one more item shape (scene.hpp 58, a remembrance stone: an arched slab, plinth and flowers behind a box test); the rest is host logic. Against the previous commit built in a worktree, 1080p, two runs each, paused: customizer face 13.47 → 13.49 ms, game 13.00 → 13.01, green 11.17 → 11.16, house 7.97 → 7.98, night 11.64 → 11.63, wood 9.95 → 9.94, sunrise 10.92 → 10.92, home 10.10 → 10.09, yard 12.53 → 12.58, pets 12.81 → 12.84, wedding 11.96 → 11.96, kids 11.57 → 11.58. Nine stones filling the view (`PVC_DAY=420`, the `remembrance` golden view): 12.01 → 12.15 ms.
  - Work out aging from day 0 instead of saving it. `settleAge` replays the jobs season by season from the startup villagers (their looks, ages, days and work kept as `look0`, `jobs0`, `jobPlace0`). Only the passings are saved, because the "elders pass on" option can change partway through. A load, a new game and `PVC_DAY` all go through the same function, so a save from before a passing brings that villager back (`setGone(false)` and the jobs set again).
  - Handing work on only when someone retires left most trades empty: every grown villager already works, and the children are still young at the time. Work with nobody to take it now waits for the next villager to come of age, so the island keeps its trades as the young grow up.
  - Leaving the departed out of the village took two lines in `villageCtx` (age -1 and village -1), not checks in each picker: needs, stories, callers, courting, neighbours and errand targets already left out children and other villages.
  - Hearing of a passing kept one counter per villager (`lossHeard`). With separate "close" and "anyone" lines, someone who mourned the second death but not the first skipped the first for good. One line that takes the passings in order fixed it (the unit test caught it: 36 of 39 told).
  - The passing's message came out at the same midnight as "WINTER HAS COME" and was overwritten at once. Passing news now waits until the screen is clear.
  - Villagers who have passed on keep their crowd slot (indices stay stable for saves), so they count against the 28 places. Over many in-game years the island empties unless newcomers arrive (ROADMAP).
- **Children (2026-12-17):** no new shapes or kernels. Children are villagers drawn with smaller proportions (`childAt` in character.hpp), and a baby is a carry pose. The island starts with up to 5 children, so where they're in view, the cost is five more small characters. Against the previous commit built in a worktree, 1080p, two runs each, paused: customizer face 13.48 → 13.47 ms, game 13.02 → 13.00, green 11.07 → 11.16, house 7.98 → 7.98, night 11.48 → 11.63, wood 9.94 → 9.94, sunrise 10.83 → 10.92, home 10.09 → 10.10, yard 12.50 → 12.53, pets 12.70 → 12.84, wedding 11.92 → 11.96. A parent carrying a baby with two children by the green (`PVC_BABY=2,-1,3`, the 103_children shot's camera): 11.33 → 11.57 ms.
  - `NpcCrowd` allocates its per-villager buffers for `kMaxNpcs` (28) at startup, and children join later with `addNpc`. Each villager's grid is about 8 MB, about 224 MB for all 28 on a 48 GB card, so nothing is reallocated while you play. On load or a new game, children are cut off (`truncate`) and added again in the order they started walking, so a villager's index never depends on the save.
  - A toddler following a parent with the `visit` routine made the parent stop and chat with the child the whole time, which blocked the parent's other scenes (the quarrel golden view lost its quarrel). Following is its own routine (`setFollow`): the child keeps 0.9 m behind, and the parent goes about their day.
  - A cone with equal radii at both ends is degenerate in the character SDF and draws nothing. The baby's head inside the bundle vanished until it got a short cone with slightly different ends.
  - The island has no married couples at the start, so "couples first" found no parents at all. Single parents aged 24-46 who share a house with a child count too, and `kidsBegun` is set only once there's a real couple, so births among villagers wait for one.
- **A pet of your own (2026-12-17):** three more item shapes (scene.hpp 55 dog, 56 cat, 57 the stick), the dog and cat one function (`petShape`) behind a box test, pushed with the animals (spot -6). Against the previous commit built in a worktree, 1080p, two runs each, paused: customizer face 13.44 → 13.47 ms, game 12.87 → 13.02 (the stray dog in view by the green), green 11.06 → 11.07, house 7.98 → 7.98, night 11.46 → 11.48, wood 9.93 → 9.95, sunrise 10.83 → 10.83, home 10.08 → 10.09, yard 12.50 → 12.51. The dog and cat 1.7 m in front of you on the green (`tests/golden/pet_save.txt`, `PVC_PET=both PVC_PETFRONT=1`): 12.28 → 12.70 ms.
  - The third-person camera hides whatever is straight ahead of you or straight behind you. A pet trailing right behind you, or fetching a stick thrown straight ahead, was out of sight the whole time (in one test it looked like the dog wasn't being drawn at all, but its shadow showed it was there). Pets now go round to sit 1.05 m to your side, and the stick is thrown 0.5 rad to one side of where you face, the other side each time.
  - Picking the side each frame from where the pet is makes it swap sides as it crosses behind you, so it never arrives (it stopped 0.26 m from the player). Choose the side once, when it sets off, and go round behind you if it's on the wrong side.
  - "Moving" can't mean "a move key is held": pushing against a wall would count. It means your footpath trail grew in the last 0.45 s.
  - A fixed following speed lets a pet fall 6-8 m behind at a walk. Its speed rises with the gap (0.6 + 2.2 m/s per metre behind, up to a run), so it keeps up without overshooting.
  - main.cpp's `frames` counter resets every second (it's the FPS count). For "after n frames" test aids, keep your own static counter.
  - A pet sitting at your side was within E's 1.3 m any-way-round reach, so it took E away from the fire, furniture and fishing. Pets now answer E only in front of you (or right at your feet), and only when nothing else is in reach.
  - The dog's pale belly band read as a diaper from the side, and its round pale muzzle, with the dark nose in the middle, read head-on as one big eye. Now there's a narrow bib down the chest, and the muzzle is only a shade lighter than the coat.
- **The wardrobe (2026-12-16):** one more item shape (scene.hpp 47, a cupboard behind its own box test) and one more character part (`kPartHat`). Against the previous commit built in a worktree, 1080p, two runs each, paused: customizer face 13.41 → 13.41 ms, game 12.85 → 12.87, green 11.06 → 11.07, house 7.97 → 7.98, night 11.48 → 11.48, wood 9.94 → 9.94, sunrise 10.82 → 10.83. Your home from the doorway (`home_save` fixture), with the wardrobe filling part of the view: 9.94 → 10.08 ms.
  - Hats had used the accent color, which also colors glasses frames, hoodie strings, a jacket's shirt and the winter scarf, so a red cap made red glasses. Hats now have their own part, falling back to the accent color (a straw hat to straw) unless the wardrobe colors them.
  - A worktree build needs every `third_party` subfolder linked into its own `third_party` (it already has `cgltf` and `stb` from git). With only those, `build.sh` silently builds without Embree and the language model, and that binary ran 0.2-0.3 ms slower in every view. Check `ldd` before trusting an A/B.
  - Scripted clicks: `tests/xinput.cpp` has `click X Y` (pointer motion, then press and release), so customizer buttons can be driven in a `PVC_DUMP_INPUT=1` run. Clicks that change the panel's height move every button under them; script one click per layout.
- **Shape sliders (2026-12-07):** new parameters default to the old shape exactly (e.g. the nose bridge's new midpoint lies on the old straight cone at 0), and `randomCharacter` draws them after everything else, so saves and seeds keep their looks.
  - Features placed at fixed head coordinates break when other sliders move the face: glasses rims fused with the skin when cheekbones or brows came forward. The rim depth is now the max of `faceZ` at 8 points around each rim (+1 cm), and the hinge moves out with the cheekbones.
  - Front-view sliders need bigger ranges than seems natural: the first brow-arch, eye-tilt and cheekbone ranges were invisible in the customizer view.
- **Bug pattern:** "no second color" was stored as part 0 (skin), and the split test ran past the cone's end, which showed skin at the top of the pelvis. Use an explicit sentinel (split = 1e9).

**Default scene file by resolution** (path tracing, 1 spp, denoiser, character, after the work-group fix below)

| Resolution | ms | fps |
|---|---|---|
| 1280x720 | 10.2 | about 98 |
| 1600x900 | 14.3 | about 70 |
| 1760x940 | 16.0 | about 62 |
| 1920x1080 | 19.7 | about 51 |
| 2560x1440 | 33.1 | about 30 |
| 3840x2160 | slower than 15 fps | |

Cost scales roughly with pixel count, hence temporal upscaling.

**Temporal upscaling** (default scene, game on, ms per frame)

| Window | Native | Scale 0.67 | Scale 0.5 |
|---|---|---|---|
| 1760x940 | 16.1 | 9.1 | 6.4 |
| 1920x1080 | 19.8 | 10.7 | 7.4 |
| 2560x1440 | 33.2 | 16.9 | 10.8 |
| 3840x2160 | over 66 | 35.1 | 21.3 |

**Upscaling quality:**
- With a static camera, scale 0.67 looks nearly identical to native and has cleaner edges (it doubles as anti-aliasing).
- While walking, there is no visible ghosting, and the result is less noisy than native, because the extra history smooths the path tracing noise.
- Sharpening is needed: without it the result is visibly soft.

**Lower bounds must never look like surfaces.** `march()` takes any distance under its
tolerance as a hit. A bound such as "height above this cell's tallest object" goes to 0 on an
invisible horizontal plane. In the first open-world build, rays stopped on those planes:
flat green rectangles at rock-top height on the grass, and speckled lines at tree-top
height against the sky.
- **Fix:** only return such a bound while it is clearly positive (> 0.5 m); otherwise evaluate the real shape.
- **Cap the hit tolerance** (0.0005 × distance, at most 0.3 m) below the smallest bound `scene()` can return away from a surface (`kObjMargin` = 0.6 m). Otherwise, far rays (beyond 1.2 km) hit cell borders.

**Single-scattering sky at the horizon:** integrating the full ~1000 km horizontal path takes out
too much blue and leaves an olive band above the horizon. Real skies stay whitish there through
multiple scattering. Capping the view integration at 120 km fixes the look cheaply.

**Launch shapes: give 2D image kernels an explicit nd_range.** With a plain `range<2>(h, w)`
the runtime picks the work-group shape from the image size. At exactly 1920x1080 the
denoiser took 13 ms, against 1.3–3.5 ms at 1072 or 1088 rows. Explicit 8x32 tiles
(padded, with a bounds check) brought 1080p to 3.2 ms. Watch for this in any new per-pixel kernel.

**SDF instance loops:** looping over collision-only instances in `scene()`, even just to skip them, cost about 2 ms per frame (13 → 10.7 ms with 11 instances). Keep the drawn instances contiguous and loop over only those.

**Baked props**
- fp16 distance and RGBA8 color saved 0.25 ms.
- Bounding-sphere culling barely helped: the cost is extra march steps near props plus grid-read latency.

**Register pressure**
- `sdfHit` spills slightly at SIMD32 but is still faster than SIMD16 (3.04 vs 3.57 ms; `PVC_SDF_SG`).
- **Force the small register file** (2026-12-08): `-ftarget-register-alloc-mode=pvc:small` in build.sh. By default the compiler picks per kernel, and it moved big kernels to the 256-register mode (half the threads per core). Forced small, frames are about 0.4 ms faster in the path tracer at 1080p in every view (meadow 16.77 → 16.36, game 20.86 → 20.52, gallery 9.29 → 8.92), and the raymarch preview mode is 35–48% faster (meadow 13.3 → 8.1 ms, game 16.5 → 10.3). Identical images.
- A few more live floats in the march loop can tip `sdfHit` into the large mode on its own: adding two ray-direction floats made it 7.2 → 10.6 ms although it took 15–40% fewer steps (see "Terrain ray cost"). If a small change to `scene()` makes `sdfHit` much slower, suspect this first; SIMD16 (`-DPVC_SDF_SG=16`) never switches and shows whether the change itself helps.

**Launch overhead**
- Not measurable: stage times add up to the frame time. SYCL graphs aren't needed yet.

**Denoiser tuning**
- Glossy surfaces must skip the wide passes and keep shorter history, or reflections smear.
- Mirrors (gloss above 0.85) get only pass 0; gloss above 0.4 stops after pass 2.

**glTF**
- Assets face +Z, and so does our camera, so they are rotated 180° by default.
- glTF normal maps' +Y points up in the image (towards −v).

**Terrain ray cost (open world, 720p)**
- Rays average about 45–54 march steps (primary 49–54, bounce 42, shadow 44–46). Measure with `EXTRA_FLAGS=-DPVC_STEPSTATS`.
- Per-tile slope bound (`slope1`) and empty-cell skip distance (`emptyR`): only about 5% faster (game view 12.6 → 12.0 ms, meadow 9.9 → 9.6).
- Over-relaxed sphere tracing (`-DPVC_OMEGA=1.4f`, Keinert et al.): 10–18% fewer steps but no faster (12.0 → 12.25 ms; 1.7 is worse). Left off by default (1.0).
- Lesson: frame time follows the slowest rays in each SIMD group (grazing rays along the ground), not the average step count. Next ideas: cap or skip grazing-ray work, or trace the heightfield analytically per tile instead of sphere tracing.
- **Ray-directional bounds: no gain** (2026-12-08, 1080p, path tracer). Along a known ray the gap to the ground closes only at (descent + G × horizontal travel), so the step can be dh / that rate instead of the sphere bound; the same for the max tiles (gap / descent, up to one tile sideways) and an exact step to the water plane. Steps dropped (primary 60 → 46, bounce 44 → 30, shadow 45 → 27 per ray), but every view got slower: +0.4 to +1 ms even with the small register file, and +3.4 ms without it (it pushed `sdfHit` into the large register mode). Removed.
- Where the march steps go (meadow, 1080p, `PVC_STEPSTATS`): the terrain is the nearest surface for 76% of steps, trees and rocks for 21%, water 2%. Removing trees and rocks entirely saves 2.2 ms; grass costs about 1.1 ms of `sdfHit`.
- **The "trees and rocks" steps were bounds, not trees** (2026-12-08). Split by which bound limited the step: 15% of all steps were the empty-cell bound (cell border + rings), 4% the height above a tree top, and only about 1% real leaf or bark surfaces. The clearance map (2 m texels: gap to other cells' object footprints, their highest top) replaced the border bound: meadow `sdfHit` + shadow marches 11.0 → 10.3 ms, tree view 16.3 → 14.6 ms, close to the ceiling of a free empty-cell bound (10.1, 14.4).
- **The terrain bound was invalid on steep ground** (2026-12-08). Two causes, found because the faster object bound changed images:
  - Erosion needles: many drops of a batch fill the same pit, each "at most dh". 5,275 one-metre spots stood more than 5 m above everything 3 m around, 18 more than 50 m (the dark spikes in the eroded valley, and "pines" in the trees view that were rock). Fixed by an opening after erosion (deposits only, keeps bumps under 1 m, so tree placement near the start is unchanged; the island gains about 18% trees where spiky deposits had failed the slope test). Clamping inside the batch loop instead changed every later drop and moved trees everywhere.
  - The long-range step `dh × 0.5` assumed slopes below 1.7; 37% of land tiles are steeper (mountains reach 15). Brute-force check (100k points, is any point within the bound below ground?): 14% violated. Sphere tracing then depends on step sizes: with a 0.5 m step cap as reference, 5% of rays from the meadow camera hit later (stepped through a ridge). Now each step length up to 4, 16, 64, 128 m uses the steepest slope it can reach: 0 violations, about 100 in 200k rays differ from the reference.
  - Correct terrain costs time: steps per ray drop (meadow primary 60 → 46, bounce 44 → 38, shadow 45 → 39) but each step costs more. Four separate slope arrays with `rsqrt` per step: meadow `sdfHit` 7.81 ms; packed into one half4 of step factors per 4 m tile: 7.34 ms.
  - Net at 1080p, whole frame (path tracer), old bounds vs all of the above: meadow 16.76 → 17.14 ms, village 15.86 → 16.16, trees view 22.04 → 22.13, lake 11.52 → 12.17.
- **Where terrain steps go now** (2026-12-08, sampled with `PVC_STEPSTATS`): 94% of terrain-limited steps use the 4 m slope level and 75–85% are over nearly flat ground (step > 0.7 × height); steep slopes (step < 0.3 × height) are only 10–18%. The cost is rays skimming flat ground, whose steps shrink geometrically, not steep terrain.
  - Hit tolerance 0.0005 → 0.001 × distance (about one pixel at the default 1080p render scale): frames meadow 16.53 → 16.02 ms, village 15.32 → 14.88, trees view 21.41 → 20.42, lake 12.25 → 11.90, game 19.83 → 19.43. Differences are sub-pixel edge shifts (1–4.7% of pixels over 8/255 in the golden views), no artifacts.
  - Birch crowns: the bounding sphere (radius 2.5 around y 5.7, in tree sizes) missed the lowest clusters, which are stretched 1/0.7 upward; now radius 3.1 around y 5.4. The CPU check finds no overestimate.
- Tools for this (removed again, easy to rebuild): a CPU copy of `objectSDF` to check each type's reach and overestimate (birch crowns overestimate by up to 0.45 m; the others are exact within sampling), a dump of cells and clearance map checked against sampled object surfaces, and GPU kernels marching 200k rays with different bounds and a step-capped reference.
- `PVC_STEPSTATS` counters now go to a shared USM buffer: the old `device_global` array was written through `const_cast` and always read 0.
- **The cooking fire: an item, 0.15 ms in play** (2026-12-08, 1080p, path tracer). The fire is item shape 13 (stones, logs, tripod, pot; 3.6x scale) plus a 40th sampled light. In the game view, where the plants already keep the item passes running, 19.57 → 19.72 ms: its big bounding sphere lets more rays into the item test. In views that had no items before, the passes start running: meadow 16.00 → 16.27, village 14.86 → 15.21 (`item` stage 0.26-0.36 ms). Culling items to a cone around the camera didn't change these views (the fire is in all of them) but skips the passes when nothing is in view.
- **Your home: furniture as items, no cost outside** (2026-12-08, 1080p, path tracer). The bed, stove and chest are item shapes 14-16 at `kFurnScale` 4.6 (modeled in meters and divided down, so a 2 m bed fits the item bounding sphere of 0.26 per unit scale). They're only in the item list while the house is yours and within 60 m, and the 66-degree cone culls them otherwise. Standard views are unchanged within noise: meadow 16.27 → 16.32, village 15.21 → 15.12, game 19.72 → 19.82 ms (the new house is in view). Inside the house: 11.17 ms, `item` 0.23 ms. Seen from the green with the furniture in the list: 17.49 ms, `item` 0.19 ms.
- **House interiors need their own light.** The house windows are dark, opaque glass, so a room is lit only through the doorway: at 11:00 the furnished room rendered almost black. The home has a lantern hanging from the ceiling, a light with `orb == -3` that `lightAt` doesn't scale by `sky.lamps`, so it's lit by day too (radius 0.06, emission 110 warm white). It's one more entry in the light loop, and at emission 0 (house not yours yet) `lightAt` skips it before any work.
- **A jump in the clock needs `resetHistory`, not only `resetAccum`.** Sleeping moves the hour from 22:00 to 7:00 and turns the windows' emission off, but 15 frames later the window still glowed: the denoiser's temporal history kept the night image. The `[` and `]` keys only reset accumulation, but their half-hour steps are small enough not to show it.
- **Villagers appearing under low tree crowns landed on top of them.** `npcWalk` puts a new target on the ground by marching down `collideDist` from 2.6 m above the host's terrain height, and tree crowns collide. A woodcutter's spot 0.8 m from the trunk put an appearing villager (`kNpcAppear`, e.g. `PVC_ATWORK`) on the canopy; walking villagers were fine, since they probe from their own height. The probe now starts 1.6 m above the terrain. It showed up when the new house blocked the straight line to the old tree and the woodcutter moved to a lower one.
- **The shelf and the wreath: one item each** (2026-12-08). Everything on the shelf is part of the shelf's own shape (shape 21, `amt` a bit mask), so putting things on show adds no items to the list or the item march; the wreath is one more small item, outside. Golden views unchanged except the new shelf view.
- **Clear windows at home: 11.0 → 14.2 ms inside, nothing outside** (2026-12-08, 1080p, path tracer). The house windows were opaque dark boxes (they glow at night), so from inside your home they were black. Your home's own copy of the glass material is now an alpha cutout that's never present (alpha 0, cutoff 0.5): rays and sunlight pass, while collision still stops you (the bake uses the house's original, opaque material). Same scene file both ways: village view 14.84 → 14.86, game view 19.16 → 19.14, inside the home from the doorway 11.01 → 14.15 ms. That's the price of seeing out: rays through the windows reach terrain, grass and sky, and sunlight now falls on the floor. Still cheaper than any outdoor view. (Since 2026-12-15 every house's glass is clear; see "Furnished houses".)
- **Lantern night: dark lights still cost every ray; skip them** (2026-12-08, 1080p, path tracer, at the fire at 20:30). Twelve paper lanterns as lamps, even dark (radius and emission 0), made the frame 15.75 → 15.91 ms: `lampsHit` and the light-picking loop still visit each one for every ray and bounce. They now come first in `lights`, and the kernels start at `WorldState::lamp0`, which main.cpp moves past them while all are out: 15.75 ms, same as before, on other nights, and 16.00 ms with all 12 lit. Order the lights so the ones that are often off sit together at one end, and move the loop bounds instead of testing per light.
- **Is the light transport right? The white furnace test** (2026-12-08). `PVC_FURNACE=1` makes the sky a uniform 1 in every direction, turns off the sun, lamps, fog and clouds, and makes every surface white and matte; it averages the raw radiance (no denoiser) over `PVC_FURNACE_FRAMES` frames, prints its distribution and, with `PVC_FURNACE_OUT`, writes a deviation map. A correct estimator gives exactly 1 everywhere (energy neither lost nor made), whatever the geometry. Results at 1280x720, 256 frames:
  - Outdoors (village, meadow): median 0.995, 92-94% of pixels within 5%. The losses are in concave places (doorways, grass), and the orbs are black (pure emitters, switched off). With 32 bounces: median 1.0000, 98.9% within 5%. So the Lambert sampling, the weights and Russian roulette conserve energy.
  - Inside the dark house: 0.06 with 4 bounces, 0.67 with 32, 0.93 with 200 (very long paths are noisy, and hit the 20-per-contribution firefly clamp). A white room needs dozens of bounces to find a window: that's the bounce cap, not the math.
  - Does the cap matter in the real scene? `PVC_FURNACE=2` only measures. Inside the house, 4 → 64 bounces: mean 0.0202 → 0.0203; the village 0.3280 both. Real surfaces absorb at every bounce, so 4 is plenty.
  - The sun: `lightCol` has Lambert's 1/pi folded in (irradiance = pi x lightCol), and the lamp formula `2(1 - cosMax) cos` matches a sphere light. The visible sun disk (40 x lightCol over 0.000314 sr) is about 250x dimmer than the light it gives surfaces: deliberate (a true disk swamps bloom), and only camera rays and mirrors see it.
  - The sky against the sun (the sky model, horizontal irradiance): the sky is 16% of the light at noon and 27% with the sun 27 degrees up, as on a real clear day (about 10-15% and 20-30%). The sky's sun is stronger (20 vs pi x 2.3), which makes up for the multiple scattering the model leaves out.
  - Cost of the hooks: 15.38 → 15.40 ms (noise).
- **Blue-noise sampling: tried, no gain** (2026-12-08). The idea: draw the camera ray's first-bounce samples (lobe, sun jitter, light pick, light cone, bounce direction) from a 64x64 void-and-cluster blue-noise texture, a fixed texture offset per dimension and a golden-ratio shift per frame, so the denoiser gets evenly spread error instead of clumps. Measured as the difference between two runs with different seeds (`PVC_SEED`), raw and denoised, at full resolution and after 4x and 8x box blurs (the blotch scale), in the village by day, the lamps at night and the dark house inside: 1-3% less noise at best. The reason: freezing every first-bounce decision to a constant only removes 7-17% of the noise. Most of it is the camera rays' random sub-pixel position (grass blades and edges change each frame; the temporal filter resolves that) and the later bounces. Removed again. Comparing against `PVC_BEAUTY` references didn't work either: the real-time frames differ from them systematically by more than the noise. Use two seeds instead.
- **Window-resolution surface color for upscaling: tried, not worth it** (2026-12-09). The idea: trace one camera ray per window pixel (hits and material only, no light), upscale only the denoiser's demodulated lighting (weighted toward the low-res samples on the pixel's own surface: plane distance and normal), multiply by the sharp albedo, add the fog, then run the usual history. 1080p, scale 0.67:
  - Cost: 15.4 -> 20.0 ms. The camera rays' `sdfHit` alone is 2.9 ms at 2 Mpixels; starting each march at 3/4 of the nearest low-res depth saved only 0.15 ms (the time goes near surfaces: grass, grazing ground, not in the travel) and the extra per-ray input slowed the main `sdfHit` by 0.25 ms.
  - Quality: crisper than today's upscaling (textures, the villagers' faces, roofs), but hardly better than plain upscaling at scale 0.8, which costs the same (19.6 ms; native is 26.9 ms). Both stay well short of native: in grass, the detail is the light between the blades (shadow and occlusion), which still comes from the low resolution, not the blades' color.
  - A narrower reconstruction filter (exp(-4.5 d^2) instead of exp(-2.29 d^2)) and double sharpening made no visible difference either.
  - Removed. If sharper is wanted, `PVC_RENDER_SCALE=0.8` is the honest trade (about 4 ms more at 1080p).
- **Black specks on the character indoors: the denoiser's normal stop was too strict** (2026-12-08). Indoors, most light comes in through the windows by bouncing, so many 1-spp samples are black; the a-trous filter averages them away, but only between neighbors facing the same way. With `pow(dot(N, N'), 64)`, a pixel on an arm, a hand or the head (small curved surfaces: neighbors two pixels apart face 15-20 degrees away, weight about 0.02) was left almost unfiltered, and a black sample stayed a black speck, most visibly while walking. Now `pow(dot, 16)`. Grass and foliage don't lose detail (it's in the albedo, which is never filtered); golden views changed by 1-3% of pixels and were updated. Making it depend on history length didn't work: the third-person camera follows the character, so its history stays long, while swaying grass is always young. And it's faster: village view 15.83 → 15.35 ms at 1080p (`pown` by 64 in a 125-tap loop).
- **Light picking doesn't see walls: black specks indoors** (2026-12-08). One light is picked per bounce, weighted by distance and brightness, not by visibility. In your home at night, the door lantern outside the wall is about as close as the lantern inside, so many samples went to a light the wall blocks: in the raw 1 spp image 15% of pixels were near black, and on a moving character (short denoiser history) some showed as black specks. `WorldState` now has your home's inside as a box (`homeC`, `homeSide`/`homeHW`, `homeOut`/`homeHD`, `homeH`, set once it's yours): a point inside picks only the home's lantern (and the sun or moon, through the windows), a point outside picks the home's lantern at a fifth of its weight. Near-black pixels 15% → 8%, and the wall by the lantern is clean. Cost: 15.76 → 15.83 ms in the village view at 1080p, even with the test switched off; it's in the code, not the work (an explicit branch and a narrowed loop range instead of a per-light test made no difference).
- **A coloured light needs a coloured bulb** (2026-12-08). The lanterns' warm paper colours came out cream white at any brightness: the bulb was shaded with the lamps' near-white frosted albedo, and the fire and the neighbouring lanterns lit it far brighter than its own tint. Pure green emission showed up fine, which ruled out the light itself. A bulb with `orb == -3` now takes its emission's hue, dimmed to 0.25, as albedo, The paper colours are also more saturated, and dim enough (emission 0.2) not to clip to white.
- **The workbench: 0.5 ms close up** (2026-12-08, 1080p, path tracer). Item shape 20 (top, legs, shelf, saw, hammer, a carved bird: 13 primitives behind a bounding box). Standing at it, the bench filling the lower half of the view: frame 10.24 ms, `item` 0.50 ms (the bed and chest seen from the doorway: 0.23 ms). Outside the house it costs nothing: furniture is only listed while the house is yours and within 60 m, and culled to the view cone.
- **A second queue doesn't run beside the render: pipeline its read-backs** (2026-12-09, 1080p, path tracer). `gameQ` was meant to keep the physics tick from waiting behind rendering, but on the Max 1100 a read-back on it waits for the work already queued on `q`: in the free-camera village view the NPC tick's read-back took 13.88 ms a frame (the whole previous render), and the GPU then idled while the CPU posed the NPCs and submitted the next frame (busy 89%, wall 16.06 ms for a 13.92 ms render). Each frame now uses the NPC walk queued the frame before (it ran ahead of that frame's render, so it's done) and queues the next: tick 0.01 ms, wall 15.24 ms, busy 94%; goldens unchanged. In game mode the player's read-back waits only 0.54 ms (the host is blocked about 11 ms a frame in Vulkan's `queuePresent` meanwhile, so the render is nearly done when it gets there); pipelining it too gave 19.62 → 19.13 ms but a frame more input latency, so it wasn't kept. The host's waits are in `PVC_PROFILE` (`host per frame`).
- **Tree crowns: baked into 3D grids, more detail for less time** (2026-12-09, 1080p, path tracer). Replacing the analytic oak and birch crowns with single spheres (an experiment build) showed what they cost: trees view 18.81 → 15.53 ms, meadow 15.03 → 13.78, game 18.08 → 16.96, village 14.05 → 13.46, lake 10.95 → 10.34. Of the 3.3 ms in the trees view, the sine bumps were 1.1 ms and the 6 clusters with smooth unions the rest. Step counts were almost the same either way (`PVC_STEPSTATS`: crowns are 6% of steps; primary 45 vs 43 steps per ray): the cost was per step, as with the first trees.
  - Baked crowns (crowns.hpp: 8 variants per type, leaf clumps on lobes, a trilinear lookup, 16.9 MB, 4 ms at startup), with wind sway and leaf texture: trees view 18.81 → 17.46 ms, meadow 15.03 → 14.58, game 18.08 → 17.83, village 14.05 → 13.93, lake 10.95 → 10.89. Steps per ray barely change (primary 46.6, shadow 62.6): what's left over single spheres is the lookups and the clumpier surfaces' extra steps.
  - The baked bumps made the field steeper than 1 (up to 1.45 along an axis, `PVC_CROWN_CHECK=1`), so the march needed a 0.8 factor. Lowering each voxel to at most a neighbor's value plus the spacing (24 passes, values only go down, so it stays a lower bound) brings it to 1.00, and the factor to 0.92: 0.08 ms.
  - Sway: 3 sines per evaluation for every tree cost 0.2-0.6 ms (`PVC_EXP_NOSWAY` build). A bound on the still tree (cylinders round crown and trunk, or the pine's cone) less the most the wind moves anything (`kSwayMax`), used while clearly positive, skips them away from trees and got 0.25 ms back.
  - A bound reaching 0 is drawn: an early "outside the branches' sphere" bound showed up as a brown ball under every oak until it was only used above 0.3 sizes (as with the other bounds).
  - Leaf texture as a bumpy shading normal didn't show: the G-buffer keeps the shape's normal and the denoiser smooths the lighting, so a pattern that only lives in the lighting is filtered away. In the albedo (never filtered), it shows. A 2D gradient noise over a projection made stripes on the crowns; 3D value noise doesn't.
  - Measuring sway by comparing two frames 1.5 s apart showed almost no change at first: the gust term had a lull near zero at that moment. Gusts now vary between 0.3 and 1.
- **Villagers' stories: four more item shapes, 0.08 ms in view** (2026-12-09, 1080p, path tracer). The boat, scarecrow, bench and flower bed (shapes 23-26) use the same bound-first pattern (a box around the shape; the flower bed evaluates only the flowers in the point's column and its neighbors). The bench view by the fire with both keepers' benches drawn (`PVC_STORYALL=1`): 15.07 → 15.15 ms, `item` 0.61 → 0.70 ms. Nothing is drawn until a story is done, so goldens are unchanged. Placing them adds nothing measurable at startup. Houses are props (kind 2) with a bounding sphere of about 5.5 m that covers the doorway, so a check for distance from props must skip the house a thing belongs beside.
- **The work to see: bound the shape, then evaluate only the nearest copies** (2026-12-08, 1080p, path tracer). Crop beds (6 cabbages of 6 ellipsoids each), a woodpile (up to 15 logs) and a fish rack, as item shapes 17-19. Written plainly (every plant and log at every march step), the item passes cost a lot: the village view with the woodpile 15.30 → 16.23 ms, four crop beds filling the screen 17.43 → 18.97 ms. A box around the whole shape first (far from it: the box distance, one evaluation), then only the log in the point's cell (logs on a 0.22 m grid, 0.2 m thick) and the two nearest plants: village 15.28 → 15.54, crops 17.43 → 18.00, game view 19.69 → 19.75. The item march starts at a bounding sphere of 1.2 m, so most of its steps are well outside the shape, where one box test is enough. Startup: putting each thing's keep-out area on the walk grid relabeled the whole 512x512 grid every time (5 → 44 ms for 11 things); relabeling once, at the next query, put it back to 5 ms.
- **Path finding: the GPU builds the walk grid, the CPU searches it** (2026-12-08). 512x512 cells of 0.5 m (256 m round the village), one work-item per cell (ground probe and room at waist height through `collideDist`): 6 ms at startup, 49% walkable on `assets/open.txt`. Region labels (a flood fill, host) make "no way there" free. A* searches, measured over a morning when the workers set out (`PVC_PATHDBG=1`): most under 0.1 ms (wandering on the green: a straight line, or a few hundred cells expanded), a 36 m trip 0.8 ms (8.7k cells), a 45 m trip round a lake 3.8–4.0 ms (27–30k cells). Weighting the heuristic by 1.5 cut short trips from about 1,000 expanded cells to under 100, but not the trip round the lake: everything in the lake's shadow gets expanded either way. Straightening the path is 0.03 ms at most. CPU tick with searching: 0.10–0.21 ms a frame. No render cost: `npcWalk` and the render kernels are unchanged.
- **Doorways at 45 degrees closed on a 0.5 m grid.** With a diagonal step needing a free cell beside it (the usual no-corner-cutting rule), the two houses whose doors face diagonally across the grid had sealed insides: the 1.2 m doorway, less 0.3 m of room on each side, leaves a 0.6 m band that holds no staircase of cells. Every free cell already has 0.3 m of room, so two free cells on opposite sides of a 0.25 m wall are 0.85 m apart, more than a diagonal step (0.71 m): diagonals need no side cell. Entering and leaving still go straight from the porch, because a path through cell centers can run 0.25 m off the door's axis, and the GPU's 0.7 m probes then hit the jamb.
- **Villagers at work: no new render cost** (2026-12-08, 1080p, path tracer). Work poses and tools are host posing plus 2-4 more primitives in the NPC bake; `characterSurface` got one more part test (metal). Meadow 16.00 → 15.99 ms, village 14.85 → 14.86, game 19.57 → 19.57. With a woodcutter at work 3 m from the camera: 21.26 ms against 20.20 with nobody near, the NPC bake 0.84 ms for 2.9 M voxels, the usual cost of any villager that close (the grid cap keeps a fishing rod's larger box from adding voxels; it coarsens them instead).
- **NPC walking is greedy: work spots need checked routes** (2026-12-08). Villagers steer straight at their target (±35°, ±75° when blocked), so a target behind a house traps them against its wall, with `blocked` never set (a free direction exists each step, but the step itself is refused). Three fixes: spots must have a walkable straight line from the green (sampled every 0.7 m on the host: dry, no step over 0.35 m, clear of props and houses); a lake behind the houses is reached by way of a point on the green's edge; and a walker that gets no closer for 4 s takes up to 3 detours (3.5-6.5 m aside, alternating sides) before giving the spot up. The open world's nearest "shore" was first a pond in a steep pit with a rock in it (the GPU refused it as a target): fishing spots now need water 6 m out and at most one steep side within 3 m.
- **Skirts: the thighs bulge out at the hips** (2026-12-08). The skirt's top is narrower than the thighs' top, so skin showed on the hips; the hanging hands hid it until work poses moved the arms forward. Skirt-wearers' thighs are now skirt-colored for their upper 60% (`cone2`), no geometry change.
- **Plants to pick: ray passes cost by the ray arrays they read** (2026-12-08, game view, 1080p). Up to 32 items near the player (the plants within 40 m): `itemRays` + `shadowItem` for camera rays and the first bounce took 0.31 ms (game view 19.42 → 19.74). Four passes over all rays, each reading the ray arrays, cost more than the 32 sphere tests per ray. Camera rays and their shadows only: 0.16 ms (19.57). Bounce light misses the plants, which is invisible at their size.
- **Errand item: code that never runs still costs** (2026-12-08, 1080p, path tracer, no item in the world). The item (8 small shapes, about 30 cm) first went into `scene()` behind an `on` flag and a bounding-sphere test: meadow 16.00 → 16.31 ms, village 14.85 → 15.14, all in `sdfHit` and `shadowSdf`. Moving it out of `scene()` into a per-ray test (bounding sphere, then a short march of the item alone) in `sdfHit` and `shadowSdf` cost the same: the shape code is what costs, not the step test. In kernels of its own (`itemRays`, `shadowItem`, launched only while an item lies in the world, first two bounces) and its color in `charSurface` (not `albedoOf`, which `shade` inlines): back to 15.99 / 14.84 with no item, and 0.15 ms for the item kernels with one.

**Grass (open world, 720p game view)**
- 12.0 → 13.9 ms with a 40 m radius: sdfHit +0.95 ms, shadowSdf +0.3 ms, the rest in shading and denoising.
- **Grass for camera rays only** (2026-12-08, 1080p, path tracer): grass cost 1.7 ms in the meadow and 2.6 ms in the game view (`PVC_GRASS=0`), almost all of it executing the walk (with a 1 m radius the code costs nothing). Only 31% of walks hit a blade; the rest walk about 12 columns (10 with blades tested) and end on the ground. Bounce rays now skip the walk: they land on ground whose color already blends toward grass, and the images match within 0.1/255 on average. Frames: meadow 17.14 → 16.50 ms, village 16.16 → 15.28, trees view 22.13 → 21.27, game 20.84 → 19.83.
  - Smaller: wind gust per column instead of per blade, `sincos`, and skipping the flower-patch noise for columns that can't flower: about 0.1 ms.
  - Measured but not kept (they change the look): 1 blade per column instead of 3 (−0.4 ms), at most 16 columns per walk (−0.4 ms), 2 blades or 24 columns (−0.2 ms). Skipping columns where the ray passes above every tip is exact but gained nothing.
- Grass is traced separately after the march (a 2D grid walk of the thin layer in front of a terrain hit) rather than in `scene()`. Blades as SDF geometry would shrink every near-ground step to blade size.
- The grass edge was visible as a lighter band; blending the terrain albedo toward the average grass color (`grassCover`) hides most of it.

**Clouds and weather (720p game view)**
- Clouds cost about 0.3 ms (13.9 → 14.2 ms): only sky-miss camera and mirror rays march. A baked coverage map plus one cheap 3D noise avoids per-sample fbm.
- Rain (streaks, wet ground, more fog) adds about 0.15 ms.
- Thick clouds rendered dark blue until the multiple-scattering term decayed far more slowly than single scattering and the ambient term was made grey.

**Sampled lights (orbs, lamps; 720p, free camera, `PVC_NOLIGHTS=1` for the A/B)**
- Open world by day: 11.54 → 12.06 ms. At night (6 lamps + 25 orbs): 11.27 → 12.13 ms. Gallery: 7.87 → 8.36 ms.
- Most of it is shadowSdf (+0.35 ms at night) and shade (+0.45 ms: the weight loop over 31 lights per diffuse bounce).
- Without a reach limit shadowSdf grew by 1.4 ms: a few percent of shadow rays aimed at orbs 40–150 m away, skimming the ground, and every SIMD group containing one waited for it. Fading each light's weight out below a small irradiance (smoothly, so there's no visible edge) brought it to +0.35 ms.
- One shadow ray per bounce, choosing between the sun and the lights, keeps the shadow queue the same size. Daytime noise is unchanged because lamps are off and orbs only win near themselves.
- In rain, the glossy wet coat reflects orbs and lamps as blurred discs on the ground. That's correct, not a bug.

**Trees (720p, free camera at the start)**
- Tiered pines, clustered oaks and birches: 12.06 → 14.86 ms. A/B builds put about 2.1 ms on the broadleaf crowns (6 clusters + core + branches per step near a crown), little on the pines (bounding cone).
- Step counts rose only 5%; the cost is per step. Marking `objectSDF` noinline made it far worse (14.9 → 19.6 ms: calls are expensive in SIMD code); `#pragma unroll 1` changed nothing.
- Cheap wins: one hash per cluster split into 10-bit fields instead of three hashes; leaf bumps faded out by 50 m (bumps cost about 1.1 ms when kept to 70 m).

**Terrain erosion (bake time)**
- 2M droplets x up to 96 steps on a 1024² grid, float atomics on PVC: about 32 ms (1M drops: 14 ms). Whole terrain bake 48 → 79 ms. No per-frame cost (720p start view 14.9 ms with or without).
- First tuning (capacity 3, erode 0.25, max speed 6) carved up to 205 m: spires, and pits below sea level that filled with water in the meadow. Final: capacity 1.2, erode 0.06, max speed 3, no erosion below sea level + 0.4 m: up to 56 m carved, 23 m deposited, mean change 1.4 m.
- Deposits cover most flat land thinly; tinting all of it made the meadows drab. Only thick sediment (2.5–8 m) is shown as gravel fans.

**Post effects (bloom, auto exposure, grading)**
- About 0.3 ms at 720p (14.85 → 15.1 ms in the open world). The mips are small; the reduction plus a single-task kernel avoids a host round trip.
- Tuning: a target of 0.22 brightened day scenes by 1.4x (washed out) and night by the full 2x. 0.16 keeps day at about 1.0; night is capped at 1.15x. The gallery comes out a stop darker than its old fixed exposure (factor 0.5), which removed its washed-out look.

**Ground detail (flowers, bushes, rocks, paths)**
- 720p start view: 15.1 → 14.85 ms, so no cost (paths clear a few trees near the start). Flower heads are one ray-sphere test on the first blade of flowering grass columns; bushes are 4 blobs behind a bounding sphere; rock facets are 5 plane cuts (`max` of distances keeps a valid bound).
- Flower heads first leaned and swayed with their blade, out of the 11 cm grass column. The grass walk only tests blades rooted in the columns the ray crosses, so heads came out sliced in half. Flower stems now stand straight near the column center.
- Path distance map: 2048² halfs (about 1 m), brute force over all segments at bake time; cheap for a few dozen segments. A grid of segments would be needed for hundreds.
- `leafy` bumps keep the field's slope bounded only while amplitude × frequency stays at about 0.7 or below (bush: 0.1 × 7).

**Water: depth color and shore foam**
- No marching under water: one refracted ray per water hit, intersected with the heightfield by a single refinement step (depth at the entry point, then at the estimated bottom point). The bottom is lit by sun (through the water, with a noise caustic shimmer and cloud shadow) and sky, and absorbed per meter (0.42, 0.075, 0.055): sand at the edge, teal in a few meters, the old deep color beyond.
- Cost: start view 14.84 → 14.95 ms; an aerial view over the shore 16.59 → 16.72 ms (shade +0.13 ms). The extra terrain lookups and `terrainAlbedo` only run on water hits.
- Foam is a diffuse white layer mixed into the mirror (metallic = 1 − foam): a line at the waterline plus bands moving shoreward (`sin(depth*9 + time*1.6)`), broken up by noise.
- `play.sh` rebuilds when sources changed; with a `timeout` around it, a profile run can be killed mid-build and print nothing. Run `./build.sh` first.

**Atmosphere: valley fog and light shafts**
- Fog pass between sdfHit and shade on camera rays: 12 jittered samples in the first 90 m (valley fog + thin haze, sun visibility from the shadow map), analytic exponential height fog beyond. It adds in-scattered light and dims the throughput, so shade needs no changes. The old aerial haze moved into the same pass.
- Sun shadow map: 512² texels over 200 m around the camera, orthographic along the light, one SDF march per texel from where its ray enters the world's top (at most 600 m away). Center snapped to whole texels so shafts don't crawl as the camera moves.
- Cost at 720p: start view 14.92 → 15.69 ms (sunShadow 0.53, fog 0.33, shade −0.06 for the haze it no longer does); dawn valley view 18.17 → 18.79 ms.
- *Bug: fog in the denoiser.* Fog light added to the radiance was divided by the surface albedo (demodulation), filtered, and multiplied back. Where the albedo is textured (leaf tips, dirt patches) the fog came back with that pattern: purple blotches and zebra stripes on trees. Fix: the fog pass also writes its light to a G-buffer `fog` channel; the denoiser subtracts it before demodulating and adds it back after remodulating, unfiltered. Its sample noise is then smoothed by the upscaler's history.

**Saves and the HUD**
- Saves are written to a temporary file and renamed, so a crash mid-write never leaves a broken save. Test runs (`PVC_DUMP`) never read or write saves unless `PVC_SAVE` names a file, so tests can't overwrite the player's game. Checked: a run that walked 39 m and collected an orb, then a second run, resumed at the same spot with the same orbs.
- UI text runs hold at most 80 characters (`UiText::s`); the longer help line was silently cut. Controls now take two lines at the bottom left.
- `PVC_LIST_OBJ=1` also prints the summit and a 64 m height map of the island (heights above sea level), used to place the points of interest.

**Holes in trees: three bugs found on the way**
- *Lipschitz:* the pine skirt's droop kept growing outside the skirt (`(r/R)^2` unclamped), making the field steeper than 1, and rays stepped through thin top tiers. Clamp deformations so their slope is bounded and scale by 1/L.
- *Concave creases:* a hard `min` of stacked cones leaves a knife-edge wedge under each skirt that grazing rays creep into. `smin` rounds it; the march now also counts "out of steps while hugging a surface" as a hit instead of sky.
- *The real white specks:* `openSolid` returned `fmax(d, coarseBound)`. The coarse bound only holds outside objects, so a hit that lands slightly inside a tree (the hit tolerance is 25 cm at 500 m) got a flat 0 field, a zero gradient and a NaN normal. The NaN bounce then reached `fmin(NaN, 20)` = 20: pure white. Fix: keep negative distances. Debugging tip: under `-ffast-math` NaN checks are unreliable; `syclex::printf` of the values was what found it.
- *Ray-cylinder precision:* the `b^2 - c` form gave false lamp-post hits for rays from hundreds of meters away. Solve via the point of closest approach instead.

**NaN normals and the denoiser (bug, fixed)**
- Symptom: large black areas in some views (e.g. `PVC_CAM=0,30,0,30,25`) from frame 2 on, only with the denoiser on.
- Cause: a NaN normal in the G-buffer (likely an SDF gradient of length 0). It makes the wavelet weights of every neighbor NaN, and 5 passes spread that over large regions.
- Under `-ffast-math`, `isfinite()` and NaN-aware `fmax` can't be trusted. A guard written as `w > eps ? 1/w : 0` silently returned 0, which is black. Branching around the division hid the bug but cost 1.4 ms (register pressure).
- Fix: sanitize at the source. The G-buffer normal is stored only if `dot(n, n) > 0.5`, otherwise (0, 1, 0); a plain compare fails for NaN at run time. Also a bit-level `finiteBits()` scrub after temporal accumulation.

**Sorting rays by material before `shade` is a net loss** (2026-12-07, `PVC_MATSORT=1`).
- The sort is a counting sort over 16 material bins, with work-group histograms in local memory. It costs 0.25 ms.
- `shade` got faster: 1.53 → 1.26 ms in the open world, 1.11 → 0.94 in the gallery.
- But the queues `shade` appends to (shadow rays, next bounce) come out in material order instead of screen order. The marches after it lose coherence: shadowSdf 2.50 → 2.83 and the next bounces' sdfHit 6.62 → 6.82.
- Net: 15.23 → 15.79 ms (open world, 720p), 8.74 → 9.47 ms (gallery). Off by default; the flag stays so it can be measured again if `shade` grows.

**Float atomics make results order-dependent** (2026-12-07).
- Terrain erosion added its height changes with float `fetch_add` on the live height grid, while other drops of the same batch read it. Every launch gave a slightly different island: 22% of pixels differed between two identical open-world dumps.
- Fix: drops read the heights as the batch started and add changes to a separate grid as fixed-point integers (2^20 per meter). Integer adds commute, so the sums don't depend on order. The deltas are applied after each batch.
- Now bit-identical images on every run. Erosion takes 38–40 ms at startup (about 30 before), with the same carve and deposit totals.

**Character ghosting and motion vectors** (2026-12-07, motion vectors 2026-12-09).
- Walking villagers with the denoiser and upscaler on (the default) show no visible trails: SVGF and TAAU reject the changed history.
- With `PVC_DENOISE=0` they smear: that mode is plain accumulation, with a blend floor of 0.2 while animation runs. It's a reference mode, so this was left as is.
- **Running player (12 m/s, `PVC_AUTOWALK=2`, third person):** without motion vectors the legs smeared into a darker double, since the history was looked up where the body is now. With rigid motion vectors (each character's position and facing last frame; `PVC_MOTION=0` turns them off) the legs and arms stay crisp. Cost: none measurable (15.39 vs 15.40 ms). All goldens unchanged (they are still frames).
- **NPC draw slots are re-sorted by distance every frame,** so last frame's transform is kept per NPC (npc.hpp), not per slot. A move of over 2 m in a frame (appearing at a door) counts as no motion.
- **Not a ghost: check against a still frame first.** A faded 'second head' beside the running player and a grey smear on the sand looked like trails, but a paused frame and a `PVC_BEAUTY` reference at the same spot have them too: darker sand on the dune. Two fixes for imagined ghosts were tried and removed, since they had nothing to fix: rejecting upscaler history where last frame's samples were all clearly nearer (disocclusion), and cutting denoiser history when a sample falls far outside the history's luminance spread (a moving shadow).
- Lesson: to judge ghosting, render the same place still (load the save written at the end of the moving run) and compare.
- **Orbs and lanterns don't need them** (2026-12-09). Motion vectors for lights (each orb or bulb pixel moved back by its light's motion since last frame) made no visible difference: rising festival lanterns differed by 0.02-0.13/255 on average, and even orbs bobbing 15 times faster and twice as high (up to about 15 m/s) stayed crisp with them off. The denoiser's and upscaler's history checks already reject the stale history of small bright objects. Removed again.

**Noise in motion: what play looks like vs test captures** (2026-12-23).
- **Paused captures flatter.** Paused (`PVC_PAUSE=1`, every golden and screenshot), the denoiser keeps up to 64 frames of history and the upscaler 32; in play both cap at 12. So the shots looked cleaner than the game: grainy in motion at full resolution, smudged fine lines when upscaled.
- **Method: measure unpaused, turning.** `PVC_AUTOTURN=0.3` turns the camera at 0.3 rad/s; `PVC_SHOWHIST=1` shows the denoiser's history length per pixel (red none, green full). xinput key taps no longer reach the game, so test aids are env vars.
- **The smudge comes from the upscaler,** also with the denoiser off. Full resolution is sharp but grainier. Render kernel at 1080p, turning, with MakeHuman villagers: render scale 0.67 → 11.97 ms, 0.8 → 14.2 ms, 1.0 → 18.22 ms. The new Settings menu lets the player pick (saved in `saves/settings.txt`).
- **Walking MakeHuman villagers kept no history:** motion vectors were rigid (body position and turn), so swinging limbs failed the same-surface test every frame. Now each skinned triangle keeps last frame's positions (`HumanGPU::keepPrev`, one memcpy per body) and the hit's barycentrics give the exact previous point. Cost: none measured (11.91 ms vs 11.90 ms with `PVC_MOTION=0`). Villagers went from red to green in the history view.
- **Grass lost all history on every camera move.** Each frame a pixel lands on another blade, whose normal points elsewhere, so the 0.9 normal test failed. A first fix gave grass the ground's up as its G-buffer normal: history kept, but the spatial filter then blurred across blades (paused meadows went soft). The fix that stuck tags grass pixels `who = -2`: only the history test uses the ground's up and skips the normal compare; the spatial filter keeps the blade normal. Paused meadows also lost their dark speckle (jittered samples now average across blades). Cost: none (1080p native, turning: 17.38 ms vs 17.39 ms with `PVC_GRASSUP=0`).
- **Variance clipping in the upscaler: tried, no gain.** Still camera, frames 200 vs 201: frame-to-frame change 2.43 → 2.44 with `PVC_VCLIP=1.25`, sharpness 14.37 → 12.83. Left off (`vclip = 0`).
- **Longer play history (48) barely helps while turning:** most pixels reproject to new samples anyway; it mainly adds lag on lighting changes.

**ReSTIR DI for night lights: tried, little gain** (2026-12-23). Temporal reuse on camera hits (`PVC_RESTIR=1`): each pixel keeps a reservoir (picked light, weight, frame count, whether its shadow ray got through), merged with last frame's at the reprojected pixel; the candidate pass is the existing one-pass pick over all near lights (already importance sampling by unshadowed irradiance).
- **Reuse works:** paused, by frame 29 most pixels stand for 11 frames (`PVC_RESTIR_DEBUG=1`). Grass needed the denoiser's trick: each frame lands on another blade, so the same-surface test uses the ground's plane and a wider reach.
- **The noise barely moved.** 960x540, 22:00, raw frames (`PVC_RAWOUT=1`) against a 256-frame reference: lamp meadow RMS 19.36 → 19.23; village with the campfire 27.65 → 26.24. Denoised, no better.
- **Why:** only 56% of picked lights pass their shadow ray, and on grass that is nearly random from frame to frame (a shadow ray starting among blades is often stopped by one), so a reservoir's "visible" doesn't last. The moon picks are noisy the same way. Light choice isn't what makes the night grainy here.
- **A slight brightening:** the village crop came out 2-3 levels brighter than with it off (reusing only reservoirs whose light was seen skews toward visible lights). Cost: none (1080p night: render kernel 19.1 vs 19.2 ms). Left off; the option stays for later scenes with many occluded lights (house interiors with several lamps).

**MakeHuman legs splayed, walking wide** (2026-12-23). MakeHuman's rest pose angles each leg about 6 degrees out (ankles 36 cm apart at 0.81 m legs), and the body's limbs are turned from its standing pose, so every step kept the splay. `humanStandPose` now brings the thighs to nearly vertical and the ankle under the knee (as it brings the arms down). Also, walking, the figure's legs lean in 3 cm at the ankle at full stride: feet land near one line under the body, but not so close that the shoes collide when passing.

**Frame-time graph (F3):** it has its own draw list and kernel. The UI kernel loops over every rectangle for each pixel in its list's bounding box. With 120 bars in the HUD list, that box would have stretched from the stats (top left) to the graph (top right), across the whole screen.

**Portraits: a small image costs its launches, not its rays (2026-12-21).** The book's villager portraits are traced by a second `WavefrontPT`. At 128x128 with 8 samples a frame, a frame of it cost **28 ms** (queue drained around it, `PVC_PORTRAIT_TIME`): 8 samples x up to 5 bounces x about ten kernels is several hundred launches, and on so few rays each is mostly fixed cost. Tracing 256x256 at 1 sample (2x2 averaged down, 4 samples a pixel) cost 4.2-5.2 ms, and 512x512 at 1 sample (4x4, 16 samples a pixel) 5.7-6.7 ms: four times the rays for about 1.3 ms more. So the portrait traces 512x512, one sample a frame for 8 frames, and averages 4x4 blocks: 128 samples a pixel, cleaner than the 48 the 28 ms version reached in 12 frames. In normal running (pipelined, `PVC_PORTRAIT_LOOP=1` retaking nonstop, `PVC_PROFILE` at 1080p) the render kernel went from 11.24 to **15.98 ms** a frame: about 4.7 ms for the 8 frames of a portrait, once per villager, while you talk. Lesson: for a small side image, trace more pixels and average down rather than more samples a pixel.

**Loading forgot everyone who joined after day 0 (2026-12-22).** `syncKids(true)` truncates the crowd to the base villagers and adds the children, newcomers and spirits back in order; each add called `village.resize(crowd->count())`, which shrinks `mem` too. So the first add cut the loaded memories to base + 1, and everyone after that came back as a stranger: friendship 0, no shared memories, and a spirit (or later child) sweetheart left you the next morning (`sweetNewDay`, friendship under `kSweetLeave`). Found writing a fixture with Sylva as sweetheart. Those adds only grow it now; `validate` trims after. Lesson: a resize while rebuilding must not shrink saved state; test a reload with someone past the base villagers.

**A glow through a spare channel costs nothing (2026-12-22).** The spirits' skin and hair glow (`CharacterParams::glow` → the human materials' `emissive`). A MakeHuman hit leaves `npcHit` with only albedo, metallic and roughness (`ca`, `huv`), so the glow rides in metallic as a negative number (skin isn't metallic), and shade turns it back into emission. No new per-ray buffer. 1080p, paused, the lake view with Marin in shot, `PVC_PROFILE`: render 11.88 → 11.89 ms, shade 2.29 → 2.30, `npcHit` 0.78 → 0.78. Emission = albedo x strength washed every color to pale: a dim night scene's exposure makes even 0.06 dominate, and the skin textures are peach whatever the tint (Ember's orange came from the firelight). Albedo squared x strength keeps the hue (peach to orange, pale green to green) at 0.2-0.3. Goldens draw the SDF figures, so only the new `spirit_glow` (`PVC_HUMAN=1`) shows it; `PVC_SPIRITGLOW` overrides the strength.

**Three more item shapes, and a mask in the display kernel (2026-12-22).** Outcrops (shape 61, about 530 on the hills), a music box (59) and a telescope (60) in `itemShape`, and the telescope's round eyepiece (`FrameParams::scope`, one branch in the display kernel, off unless looking). 1080p, paused, `PVC_PROFILE`, two runs each, before (e6eb751) → after. House (`furniture_save`, no inventions placed): render 10.42 → 10.46 ms, item 0.85 → 0.88. Hillside beside an ore outcrop (`mine_save`): render 12.88 → 12.89, item 0.46 → 0.51; sdfHit and shade unchanged. A bigger `itemShape` switch costs a little in every item pass even when nothing new is in view (the house); an outcrop in view costs about 0.05 ms of item time. The first outcrop was three rounded boxes with a sin-product rust pattern: it read as a cube with a checkerboard of orange spots, a block-game ore block. Smooth-merged ellipsoids with a low lump displacement, and veins as thin bands of two warped planes (|sin| under a threshold), read as boulders. The lumps steepen the field: scale the distance by 0.8. A bell (gramophone horn) as a hollow round cone: color by depth inside the outer cone (`outer < -t/2`) for the dark throat; testing the inner cone's sign marks the whole outside too.

**Files beside the save leak between test views (2026-12-21).** Portraits are kept in `<save>.portraits`. `tests/golden.sh` and `screenshots/render.sh` reuse one save path for every view, so a portrait taken in one view was loaded by the next: `upset` and `book` showed a portrait in a full run but not run alone. Both scripts now delete it with the save before each view. Anything else written beside the save needs the same.

**The UI pass: tiles, not a loop over everything (2026-12-21).** The new UI (Noto Sans text with a shadow, rounded panels with soft shadows, keycaps) has more items, and each text pixel now does a binary search and an atlas read. Looping over every item for every pixel of the UI's bounding box (nearly the whole screen: the HUD sits in the corners) cost 1.44 ms at 1080p with the book open (106 rects, 128 text runs) and 1.07 ms with the talk box (95, 49), against 0.55 and 0.34 ms for the old flat 5x7 UI. Sorting the items into 32x32 pixel tiles on the host (in the order added; `UiRenderer::bin`, well under 0.1 ms of CPU) brought them to **0.108 and 0.067 ms**: five times faster than the old UI with more on screen. Binned and unbinned frames (`PVC_UI_NOBIN=1`) are identical to the pixel. Two more costs gone: `begin()` no longer clears the whole list (only its counts), and only the used rects, texts and bins are uploaded; the main loop kept a full copy of the list every frame for its bounding box, now just the box.
- Lesson: an immediate-mode UI drawn per pixel needs binning once it has more than a few dozen items; the bounding box of a HUD is the whole screen.
- Text has to be drawn in order with the rects (`UiText::after`), or a message under a window shows through it: the old kernel drew all rects, then all text.

**Village houses** (2026-12-08).
- Five procedural houses (2,000 triangles each, traced with hardware RT, 128³ collision bakes of about 2 ms each at load) cost about 0.2 ms in the path tracer at 1080p (village view 16.38 vs 16.18 ms without them). (A first measurement said they made the view faster: that run used the default raymarch preview mode, not `PVC_MODE=pt`. Always pass `PVC_MODE=pt` for timings, as `play.sh` does.)
- **The bounding-box shortcut in `bakedDistance` blocked the doorways.** More than 2 voxels outside a model's bounds it returns the distance to the box, which is a valid lower bound for ray marching. But the box includes the air under the roof's eaves, so 0.6 m in front of a door `collideDist` said 0.17 m, and villagers (who need 0.3 m clear at waist height) stopped short. Collision-only instances now use the real grid out to 6 voxels; the bake pads its grid by about 6.8 voxels on every side, so that region is always inside it. Rendered props keep the 2-voxel test, so their images and cost are unchanged.
- **The parity bake needs non-overlapping pieces.** Inside/outside is decided by counting crossings, so two overlapping closed boxes read as "outside" where they overlap. `house.hpp` cuts each wall into columns and rows at the opening edges so pieces only touch. The chimney is the one overlap (it goes through the roof slab), and it's out of reach.

**Firelight and the carried lantern** (2026-12-09, 1080p).
- **Emitters need an albedo under SVGF.** The denoiser divides radiance by albedo and multiplies it back, so the first flames (albedo 0, emission only) came out black. The flame surface now has albedo = its color * 0.8.
- **Visible flame brightness is set apart from the light.** Drawn at the light's full radiance, the tongues were saturated white; their emission is scaled to 0.12 of it, from white-yellow at the base to red at the tips.
- **Sample the fire's light only after dark.** Sampled by day too, it cost 0.1-0.2 ms in day views for light nobody sees next to the sun. Now its light follows `sky.lamps` (the flames are still drawn by day); day views are within noise of before (meadow 14.64, village 13.98, trees 17.54, lake 10.93 ms).
- **The carried lantern** is one more sampled light, emission 0 by day (A/B with the slot removed: no cost). At night in the game view it costs 0.17 ms (18.25 vs 18.42 ms).

**Skimming rays: a ray-directional pre-march** (2026-12-09, 1080p, path tracer).
- Earlier, ray-directional bounds inside the march loop took fewer steps but were slower (register pressure). This time `terrainAlong` runs as a loop of its own before `march()`: heightfield and water only, step = 0.95 x gap / (descent + G x horizontal travel), with G per reach level as floats (`slopeG`: the half step factors lose small slopes; a G read back from them was garbage below about 0.05). Its result passes into `scene()` as one float, `along`, which raises the heightfield and water terms.
- **Camera and bounce rays: 40% fewer steps, no faster.** Main march steps per ray: meadow primary 43 → 26, bounce 38 → 21; game 41 → 26. But `sdfHit` didn't drop: a build that ran the pre-march and threw its result away showed it cost about 1.4 ms in `sdfHit` (0.5 ms in `shadowSdf`), as much as the main march saved. Limiting it to shallow rays (abs(rd.y) < 0.3), fewer pre-march steps or a looser tolerance gave a wash in every view (±0.15 ms).
- **Shadow rays: a clear gain.** Shadow rays start on a surface, where the sphere bound is about 0, so they creep away from it; the directional step sees a rising ray and leaves the ground at once. Limiting it to shallow shadow rays loses the gain, which shows it comes from leaving the ground, not from skimming. Frames with it on shadow rays only (`PVC_ALONG=0` to compare): meadow 14.67 → 14.46, village 14.01 → 13.72, trees 17.57 → 17.30, lake 10.96 → 10.77, game 17.94 → 17.60 ms; `shadowSdf` 0.2-0.36 ms faster, `sdfHit` unchanged. Adding bounce rays gained 0.1 ms more in three views but lost 0.2 ms at the lake.
- **The old march's false moon shadows on mountains.** Comparing each shadow ray with and without the pre-march found moon rays rising up steep slopes that used all 160 steps creeping beside the ground and were then counted as hits by the out-of-steps rule, while still 1-28 cm above it. The pre-march gets these rays away from the slope, so those mountainsides are now moonlit, and a few rays that the old march gave up on as clear now find their real hit.
- **Bug: shadow rays could stop on their own light.** A shadow ray to a sphere light stopped 2 cm short of it, but the hit tolerance is 0.001 x distance (2.1 cm at 21 m), so a ray could end on the orb's own SDF depending on where its last step landed; the pre-march's different steps flipped about 0.25% of orb shadow rays. The ray now stops 0.02 m + 0.2% of the distance short. With the fix, the image with and without the pre-march is the same (0.001% of pixels differ).
- **The denoiser magnified it.** With the fix, the firelight golden's house wall lost a warm glow (red 22.6 → 11.0 on its right half). With `PVC_DENOISE=0` (plain accumulation) the two builds are the same (10.7 vs 10.8): the glow was the denoiser spreading lamp light across the wall from the old noise pattern. Lesson: when a denoised golden changes more than the change explains, compare with `PVC_DENOISE=0` before judging it.

**Bounce rays: sun shadows from the map, a shorter range and a far field** (2026-12-09, 1080p, path tracer).
- **Sun shadows at bounces from the sun shadow map.** The map the light shafts use (512² texels over 200 m, 0.39 m each; terrain, trees, rocks, the player) now gives the sun/moon visibility for shadow rays from bounce 1 on, except on characters and items. Those rays skip `shadowSdf` (mesh, NPC and item passes still test them; fully shadowed: no ray). `shadowSdf` 0.5-0.9 ms faster: meadow 14.48 → 13.98, village 13.75 → 13.22, trees 17.33 → 16.44, game 17.65 → 17.00 ms.
  - **The fixed 0.3 m bias gave shadow acne.** Ground sloping away from a low sun shadowed itself (the neighbouring texels' depths differ by a texel x tan(angle)), and the customizer's face lost 5% of its fill light from the ground. A bias of 0.3 m + 1.5 texels x tan(angle to the light) fixed it: the face matches marched shadows with the denoiser off (no pixel off by more than 7/255).
  - Characters are excluded because they're a few texels wide and would shadow themselves (the map holds the player). Trees and rocks match marched shadows: trees view means within 0.05/255.
- **Bounce range 300 → 60 m, steps 128 → 64.** Bounce rays crossing open land for hundreds of metres held their SIMD groups back. 60 m alone: 0.7-1.1 ms; 64 steps another 0.5-0.7 ms (56 steps started to let rays escape to the sky in the house).
  - **But a miss is not sky.** Shaded walls and villagers came out 3-6% brighter and bluer: rays leaving a wall level with the ground reached the horizon sky instead of the darker land beyond 60 m. Even 200 m left 2.7%. So rays that reach the range now go to `farField`: a coarse heightfield march (`terrainAlong`, tolerance 1% of distance, 24 steps; a ray still well above the ground after them counts as sky) and simple shading (albedo by slope, height and shore; sun or moon with cloud shadows, no terrain shadows; sky light around the normal; haze). The walls are then within 1-2% of the 300 m reference and image means within 0.2/255. 12 steps: walls 3-5% too bright. `terrainAlbedo` made no difference there, and its noise cost 0.4 ms.
  - farField costs about 0.5 ms (0.2 ms of it the shading and its 3 launches).
  - **Mirror bounces keep the full range** (`MarchLimits::mirror*`: 300 m, 128 steps, chosen per ray by the path's `spec_` flag). Water reflected the far shore as the far field's stand-in (no trees, no orbs) until they did: the lake differed on 2.3% of pixels, now 0.001%. That costs 0.15-0.3 ms back in most views, 0.6 ms at the lake.
- **Net, all three:** meadow 14.46 → 13.01, village 13.72 → 12.19, trees 17.30 → 15.51, lake 10.77 → 10.39, game 17.60 → 15.90 ms. All goldens unchanged within their tolerance.
- **Method that worked: judge with the denoiser off.** For each change, 300 frames with `PVC_DENOISE=0` against a reference build (`PVC_BOUNCE_RANGE=300 PVC_BOUNCE_STEPS=128` are env switches for this), comparing region means (walls, a villager, the whole image) rather than counts of changed pixels. Noise-pattern changes give 1-5% changed pixels with unchanged means; the bias showed only in the region means.

**Fire smoke and sparks** (2026-12-09, 1080p).
- Sparks are 7 more analytic ellipsoids in the fire's branch of `lampsHit` (bounding sphere 1.25 m round the fire), smoke a few density samples in the fog pass for camera rays crossing a bounding cylinder over the fire. Together within noise: frames +0.0-0.07 ms, the fog pass unchanged at 0.34 ms.
- **Smoke lit like its background disappears.** At density 0.9/m it was there (an optical-depth debug image showed the column) but invisible: lit by the sky and sun it had the brightness of the mountain behind it by day and of the night sky at night. 2.5/m and the fire's light on it from below (it's a column of warm light at night) made it read; by day it stays faint, as thin wood smoke does.

**Dialogue model on the CPU** (2026-12-07; 56-core Xeon with AVX-512, llama.cpp CPU backend).

| Model | File | Prompt read (32 threads) | Generation (32 threads) | Quality for villager lines |
|---|---|---|---|---|
| BitNet b1.58 2B4T (ternary, bitnet.cpp fork) | 1.19 GB | 399 tokens/s | 23 tokens/s (flat from 16 threads) | poor: echoes the prompt, copies examples, gets directions wrong |
| Bonsai 8B (1-bit Q1_0, mainline llama.cpp) | 1.16 GB | 110 tokens/s | 34 tokens/s | good: 15–16 of 16 test lines pass the fact checks, in character |

Newer PrismML models, tried 2026-12-21 on typed dialogue (`tests/chat_try.sh`, three villagers, eight lines each, with the game's warm-up; 24 threads):

| Model | File | Typed lines passing | Time a reply | Verdict |
|---|---|---|---|---|
| Bonsai 8B, 1-bit (in use) | 1.16 GB | 22 of 24 | 2.0–2.5 s | stays |
| Ternary Bonsai 2, 9B (Q2_0) | 2.56 GB | 22 of 24 | 3.4 s | no better to read, a third slower |
| Bonsai 27B, 1-bit | 3.8 GB | 21 of 24 | 8–10 s | the richest lines (it brought up Anton's late father unasked), far too slow for a conversation; in the game it hadn't answered by frame 1500 |
| Ternary Bonsai 8B (Q2_0) | 2.18 GB | — | — | won't load ("failed to read tensor data"): a newer Q2_0 layout than our llama.cpp |

- **The Qwen3.5-based ones need a snapshot, not a trimmed cache.** Ternary Bonsai 2 and Bonsai 27B have recurrent layers, and `llama_memory_seq_rm` can't cut their memory back to a shared start: it returned false, our code ignored that, and the next `llama_decode` failed, so some replies came back empty. `llm.hpp` now checks it; on such a model it saves the state after the fixed start (`llama_state_seq_get_data`, about 75–80 MB for the 9B) and restores it for each line. Bonsai 8B is a plain transformer and never takes that path.
- **A line break no longer ends a reply, and a leading one no longer empties it.** The reader skipped a leading newline without feeding it back, so the model sampled the same newline until the token limit; and a mid-reply newline cut a line off ("The nearest one is"). A single break is now a space, a blank line ends the reply.

- **Use the CPU, not the PVC.** Rendering keeps the PVC 85–93% busy, and Level Zero can't prioritize the frame over another job. On the CPU the model costs no frame time: 22.3 ms with conversations running vs 23.1 ms with the model off, which is noise.
- **Generation stops scaling at about 16–32 threads.** Generation is bound by memory and synchronization, so 24 threads (`PVC_LLM_THREADS`) is about as fast as 56. Prompt reading keeps scaling.
- **Cache the fixed prompt.** The instructions and examples are about 450 tokens, which takes about 4 s to read. Keeping them in the cache (`llama_memory_seq_rm` after the common prefix) leaves about 60 new tokens per line, so replies take 0.7–1.5 s. A warm-up prompt at load means the first conversation is fast too.
- **Gotchas:**
  - BitNet's GGUF chat template is broken (an end token right after the assistant tag).
  - Its `<|eot_id|>` isn't flagged as end-of-generation, so the model rambled until we stopped at that text or a newline.
  - Bonsai is a Qwen3 model: an empty `<think>` block in the assistant turn switches reasoning off.
- **Typed dialogue (2026-12-20).** A typed line is answered in 1.2–2.0 s (the facts block adds about 80 tokens to read). In 16 test lines to Anton: the family, age, village and favourite gift came out right once they were in the prompt, follow-ups used the last exchange, and "are you an AI?" stayed in character. What the checks had to catch: a made-up way to the mountains ("to the west, past the old mill"), an age spelled out wrong ("thirty-seven" for 23; only digits were checked at first), a made-up village name before the village was in the prompt, and the model answering as the traveller ("Goodbye, Anton."). 1-bit Bonsai drifts more on open questions than on the fixed tasks, so the checks matter more here.
- **Typed dialogue: the talk so far as turns, not quotes (2026-12-21).** With the last two exchanges quoted inside the task ("earlier in this talk, the traveller said ... and you answered ..."), the model copied its last answer: to a compliment, then flirting, then an insult, one villager said "You're very kind. I like that." all three times. As real user/assistant turns before the new one (the facts with the first), with "something new: don't repeat yourself" and the tone note in the task, the copying stopped, and a check now refuses a reply that opens like one of the last two. `tests/chat_try.sh`: 22 of 24 pass, 2.0–2.3 s a reply; the two refused were right to be ("baking for 30 years", "the mountains are far to the north"). Recalling what you said the next day (2026-12-21): with "bring up what they said to you" the model spoke of the traveller in the third person ("They said I had lovely eyes?"); "remind them of what they said to you ... Speak to them directly, as you" fixed it, and an example phrase put in the task was copied word for word, so the task gives none. 4 of 4 recall lines pass in `tests/chat_try.sh`. An old check against `<think>` leaking ("think" anywhere) was also throwing out every "I think...": now only a reply that starts with it or has "/think".
- **The model and what villagers know of you (2026-12-21).** Asked "What should we do together sometime?", all four test villagers suggested "a walk by the lake" even with "What you know of the traveller's tastes: they love fishing" in the facts, and still did with "suggest what they love" added there. Put in the task instead ("You know they love fishing: if you suggest something to do, suggest fishing."), fishing, singing and woodwork came up for the three who knew them. But in the task on every line it leaked: a villager claimed to love singing herself, and an insult got an offer of a song. So it goes in the task only when the line asks what to do or about you (`chatAsksPlans`). `tests/chat_try.sh`: 39 of 40 pass, 2.4 s a reply. Same lesson as the heart note: the 1-bit model acts on the task, not the facts.
  - oneAPI's clang identifies as IntelLLVM, which bitnet.cpp's CMake rejects; GCC works for llama.cpp.
- **Never trust a small model with facts.** The game picks the topic and gives the facts; the model only words them. `npcCheck` caught a missing direction ("North Cape" contains "north", so place names are removed before checking) and "a few hundred meters" for an orb 23 m away.
- Try prompts outside the game with `tests/llm_try.sh`: 16 situations, the model's line next to the written one, and pass/fail; then errand memories and gossip.
- **Errands: the model swaps roles** (2026-12-08). Asked to offer an errand, Bonsai 8B sometimes has the villager accept it ("Give that book to Tomas? I'll do it."), thanks itself for a delivery ("You're welcome, traveler. Hugo made that jar of honey for you."), or talks about "the traveller" to the traveller's face. Fact checks can't see that. So the lines the player acts on (offers, reminders, thanks) are always written; the model words memories and gossip, with required words (names, item, place, "thank") and a list of role-swap phrases that send a reply back to the written line. 12 of 16 of those pass; one wrong-way-round line in 16 still slipped through.


- **Rebuilding the home at runtime costs about 55 ms (2026-12-24).** That's for the home designer, with 60,774 traced triangles in the scene. The time goes to the home's mesh, its 128^3 SDF bake, a full BVH rebuild, the Embree scene, the furniture layout and the walk grid round the house. The preview waits 8 frames after the last key press, so holding A/D doesn't rebuild every frame. Two things went wrong with a bigger house on the old pad:
  - Grass blades grew up through the floor.
  - The ground poked above the floor along the new walls: paths and pads are sunk 12 cm (the trough), and only the old footprint was.

  The fix doesn't rebuild the terrain (too slow for a live preview). Instead the home's pad is levelled and sunk at startup for the largest design (`TerrainPad::lx, lz`), and `inHomeFoot` (scene.hpp) keeps grass and green out of the home's box. The default home's surroundings changed slightly: the levelled ring is wider and its stone footing shows a few cm more. The two `inHomeFoot` checks cost nothing measurable: 11.38 ms against 11.37 ms a frame (1080p, the view of the home, shade 1.31 against 1.29 ms), alternating runs of each build.
- **A wing and a porch (house stage 2, 2026-12-24).** The parity baker needs pieces that never overlap, so:
  - The main roof is cut into slabs along x. There's no overhang on the wing's side, where the wing's roof starts at the wall. Over a porch there's no front overhang, and its lean-to starts 2 cm under the wall's top.
  - The wing's roof and its far gable stay outside the house's side wall.
  - `tests/house_test.sh` sweeps designs and checks the mesh stays on the levelled ground.

  The nearest neighbour is 13.4 m from the home's middle, on its right. So a design may reach 6.6 m to either side and 5 m to the front (`kHomeReachX`, `kHomeReachZ`), which leaves about 2 m between a full right wing and that house. The levelled pad grew to match: the views near the home moved again, by a few cm. The extra box tests (the wing's and the porch's) cost nothing: 11.31 ms against 11.38 ms a frame at 1080p, alternating runs. The new build is a little faster in that view, likely because the bigger clearing round the home has fewer trees.
- **Inner walls and rooms (house stage 3, 2026-12-24).** No kernel change: the walls are more triangles of the home's mesh, in its baked SDF like the rest.
  - Each wall stops at the outer walls' inside faces and its gable top meets the roof's underside without entering it (the parity baker).
  - Rooms abut at an inner wall's middle for "is this inside?" (`HomeRoom::ex0/ex1`): with the rooms only to the walls' faces, a doorway's 12 cm would belong to no room, and a pet or you standing in it would count as outdoors. Placing a piece still keeps to the faces.
  - The inner doorways are 0.9 m. The GPU steering's 0.7 m probes can catch a jamb, so a guest may stall there; after 3 s without getting closer they're put at their next point (the fallback guests already had), a small hop rather than a stuck guest.
  - From above, the roof hides inner walls, so the designer looks from inside, high by the front wall, for the floor and room rows.

- **An upper floor and stairs (house stage 4, 2026-12-24).**
  - Climbing: the player is three 0.3 m spheres pushed out of the SDF. A 21 cm riser meets the lowest sphere at a normal about 70 degrees from up, so it isn't ground and the push is mostly backwards. Rather than step-up logic, the stairs get an invisible slope (`rampDist`) through the steps' front edges, 0.88 or less (41 degrees), whose normal counts as ground. With `PVC_AUTOWALK` the player walks from the foot to the landing in under 30 frames and back down.
  - The upper floor's lantern: the light picking inside the home sampled only the home's lantern. A second lantern sampled from both storeys would waste about half the samples downstairs on a light the floor hides (its unshadowed weight is high: it's 2 m up). So the pick goes by height: above `homeUpY` the upstairs lantern, below it the one downstairs.
  - Perf at 1080p (`PVC_GAME=0`, village view; the CPU governor was on powersave, old and new alternated): render kernel 9.30, 8.91, 9.22, 9.18, 9.23 ms before, 9.00, 8.59, 8.86, 8.84, 8.97 after, the same in three runs each. No cost; the 0.3 ms gain is more likely the compiler laying the kernel out differently than the change.
  - "The floor" was the bed's height (`furn[0].p.y`) in eight places (pieces, seats, the carried piece). With the bed upstairs that became `homeC.y`.
  - The pets' beds were set once at startup, so a rebuilt home left the dog sleeping where the stove had been; they're set again after each rebuild now.

- **A new house for newcomers (house stage 5, 2026-12-24).**
  - Houses of one style share a bake, so rebuilding the plot in place would have reshaped every house of its style's collision. The plot has a style of its own (9).
  - Saves keep houses by index, so the plot's line goes at the end of `assets/open.txt`: put earlier, it would renumber every house after it in existing saves.
  - The home and the plot are both rebuilt in place in `tracedTris`. Rebuilding one changes its triangle count, so the other's start shifts if it lies after it (`Rebuildable` keeps both).
  - The designer previews when the design differs from what stands. The plot stands as stakes before it's designed, with the same default design, so opening the designer previewed nothing until it also compared the stage.
  - In main.cpp, a lambda parameter named `stage` hid the `stage()` upload helper (the ring buffer), and the compiler error reads "called object type 'int' is not a function".
  - Farmers' fields go anywhere 15-45 m from their green, clear of houses and trees. A plot within that distance moved a farmer's field elsewhere (and cleared trees that other tries might find). A field is only moved if the plot covers where it was accepted (earlier tries were rejected anyway), so the plot just has to miss the fields as they are.
  - Its first rebuild (from the house the island builds to the stakes) ran on frame 1 and restarted the picture's accumulation, which changed 24 goldens slightly. It runs before the first frame now.
  - Forage numbers deadwood by tree (`terrain->hostCells`), and saves keep picked spots by number. A second site 60 m south cleared a few trees, which renumbered deadwood across the island (the chopping golden lost its branch, and saves' picked spots would have shifted). The plot is at (-24, -16), behind the south house, where no tree or rock is within 11 m. Its forage count is the same as before (3914).
  - `PVC_HGRID=x0,z0,x1,z1,step` prints the ground's height on a grid (`~` wet, `^` steep, `t` a tree or rock within 11 m), for finding a site that clears nothing.
  - No kernel change. The stakes add a few dozen triangles and the finished cottage about 2000, so no perf A/B was run.

- **More figure sliders (2026-12-24).**
  - MakeHuman's breast firmness (`kHcFirm`, the `macro_fembreast` blends) was in the pack but always left at 0.5, so the cup slider alone set both size and how the bust sits. It's the LIFT slider now. Spacing, height, shape, upper fullness, pectorals, V taper, buttocks, upper arms, calves and knee stance are MakeHuman detail targets (`breast/`, `torso/`, `measure/`, `armslegs/l-leg-valgus`, mirrored to the right side).
  - The villagers' values for them are drawn after every earlier draw in `randomCharacter`, so their other looks stay as they were; old saves load them neutral. Scenes with villagers changed a little.
  - No kernel change.
- **Sliders and items that did nothing on MakeHuman people (2026-12-24).** `tests/body_test.sh` blends a man and a woman at each slider's two ends (read from customizer.hpp) and reports any that move no vertex.
  - BROWS, BROW ARC, FRECKLES, BLUSH and MARK only drove the simple figures' shader. Now BROW ARC is MakeHuman's `eyebrows-angle` target. BROWS colors the brow item (sparse fades toward the skin, dense goes darker than the hair) and thickens it. Freckles, blush and the beauty mark are painted into a copy of the skin texture (`paintedSkin`): spots are placed on the body in 3D about the eyes and painted through the mesh's UVs. Copies are cached per skin and rounded detail.
  - SMILE moved the mouth corners 3.6 mm end to end; now 8.5 mm. NOSE WIDTH went from 0.6 to 0.7 cm.
  - Tails, wings and horns are proxies. Each vertex took its bone weights from the three nearest body vertices, so a tail's base followed the thighs: walking tore the cat tail into a tangle and swung the devil tail with the back leg. Body-slot items now move as one piece (`attachRigid`): the bone weights of their closest-fitting vertex, with the limbs left out, so they follow the pelvis, the spine or the head.
  - Items with no texture took white; now they take their material's `diffuseColor`, and white or grey horns take horn ivory.
  - Comparing fitted items with their own .obj files flags 360 of 581: items are made on other bodies than MakeHuman's default. The test checks only that every item lands on the body; `-v` prints the comparison as a hint.
  - No kernel change.
- **Sliders by body area, with more range (2026-12-24).** The customizer's body and face sliders are split over seven tabs by area (BODY, HEAD, EYES, NOSE+LIP, TORSO, ARMS, LEGS). There are 14 new MakeHuman sliders (head shape, cheek fullness, chin length, ears out, pointed ear tips, eye height, eye bags, brow height, nostrils, cupid's bow, back, forearms, fingers, ankles).
  - Range: `HumanShape::add` capped a detail target at weight 1, MakeHuman's own end. It now goes to 1.5 (the target carried on), and the sliders reach about half as far again. At the low ends the lips turned inside out and the eyes vanished, so lips, eye size and lids stop near -1.1.
  - The simple figures were made for the old ranges: `figureRange` holds their values there.
  - **Floating bodies:** MakeHuman's leg-length and foot targets lift the soles off the pack's floor (the default body's). At the old shortest legs, the soles were 19 cm in the air. Each body is now raised or lowered to stand on its lowest skin point (`HumanBody::floor`); ordinary bodies move under a centimetre.
  - Villagers draw the new values after everything else, so their other looks stay; old saves load them neutral.
  - No kernel change.
- **Catalogue items in their places (2026-12-24).** The WEAR tab is gone: each catalogue slot sits on the tab of its body area (beards, brows and lashes, skins, hair, glasses, nails) and clothes on a MORE CLOTHES page of CLOTHES. The catalogue's "body" items are split by name into new HORNS, WINGS and TAIL slots (appended to `WearSlot`, so older slots keep their numbers) on FEATURES, so all three can be worn at once; an old save's `wear_body` line loads into the right one. At 1600x850 the WEAR tab's 18 rows put BODY low in a long list. `PVC_CUSTOMIZE_TAB=4` now opens MORE CLOTHES.

- **Items that do things, stage 1 (2026-12-24).** `itemUse` (wardrobe.hpp) maps catalogue names to a use. main.cpp turns what you have on into `Village::gear` bits each frame (errand.hpp has no wardrobe, so the bits are its own). `kBagMax` became `Village::bagMax()` (12 with a bag). Saves load against the big bag, `kBagBig`, since the gear isn't set yet while loading. I uses what's in your hands; music reuses the crowd's dance emote (`playerEmote`, festive), so villagers about dance to it. No kernel change.
- **Asking who's courting (2026-12-24).** The answer skipped married couples, so the married (including a family's own pair, who were never in `couples`) said nobody was courting. It now asks `partnerOf`, which knows both, and says courting, engaged or married; and married to you.
- **Items stage 2: tennis, tending, swimming and diving (2026-12-24).** Swimming is in `stepPlayer` (game.hpp): `GameInput::water` and `swim` (1 floats you with the feet `kSwimDepth` = 1.25 m under, 2 dives: C and SPACE move you, and you hang still in between). main.cpp keeps the breath and the lake-bed searches (a 4 m cell, once a day, not saved). The underwater look is one more step in the display grade (`FrameParams::underwater`, from the camera below the water over the lake): the path tracer lights the bed dimly through the surface, so the grade brightens with a soft curve (2.1x/(1+0.9x)) before the green-blue tint and vignette. Without that the bed was near black. C opens charms, except while swimming with dive gear. Test aids: `PVC_AUTODIVE=1` warps to the nearest water 3 m deep, dives and searches; worn items via `PVC_CHARSET=wear_extra:punkduck_diver_scuba_rig`. `Village::tend` handles the healer's I (unit tested in errand_test).
- **Items stage 3: hunting and wolves (2026-12-24).** Wolves are a fourth creature kind (creatures.hpp kWolf) drawn with the fox's shape at 1.5x (`kWolfScale`: item spot -7 sets the scale, and the bound grows to match; scene.hpp colors a fox item grey when its scale is over 1.2x kFurnScale). So there's no new item shape, and the item kernel only gained one material branch. They have their own update (`Creatures::wolf`): roam, then stalk (circle at `kWolfCircle` 7 m, closing in), then a lunge by one of the pack at a time. A reach counts `bites`, and main.cpp takes food from the bag. They're kept out of the village by `kWolfFromHouses` (70 m from any house, enforced in their steps too) and by `Creatures::safe` (flying, swimming). `Creatures::hunt` is a ray along your view with a cone (wider up close, for the body). A hit animal goes `out = false` and comes back home out of sight through the usual coming-out rule. Meat dishes are a third dish range (kItemDish3, recipes kDishMeat on), left out of villagers' meal requests. `PVC_PAUSE=0` now means not paused (any value used to pause the animals). Test aid: `PVC_WOLVES=1` (with `PVC_TIME` at night) warps you near a pack and prints where they are each second. Perf at 1080p (`PVC_GAME=0`, village view, the old and new builds alternated): render kernel 11.44, 11.46, 11.44 ms before and 11.45, 11.46, 11.47 ms after. The wolf's material branch costs nothing measurable.
- **Women's hair on men (2026-12-24).** A bearded villager (Emil) had a woman's hairstyle. The catalogue's sex hint comes from item names, and 67 of the 70 hair styles say nothing, so they were "anyone's". 30% of men were getting a random one, most often a bob, braid, bun or long hair. `tools/makehuman_catalog.py` now marks hair as women's unless it's on a short list that suits men too (`HAIR_ANYONE`, picked from a contact sheet of the thumbnails). It also marks a few untagged women's tops, trousers and made-up skins (`WOMENS`), and two costume-piece hairs as unusual. Re-run the tool (as `tools/get_makehuman.sh` does) after pulling. Item order is unchanged, so saves keep their items; villagers' random picks shift.
- **Per-save options (2026-12-24).** Wolf attacks and unlimited magic are `Village::noWolves` and `freeMagic`, saved as an `options` line in the game save (only when set). They sit on the settings screen under the display settings, which live in `saves/settings.txt`. Wolves off is just `Creatures::safe`. Unlimited magic skips the power check and the spending in `canCast`, `spend` and `canEnchant`/`enchant`, so the menus say POWER UNLIMITED. Test aid: `PVC_INGAME=1` with `PVC_MENU=settings` (the menu as opened from a game; golden menu_options).
- **Deeper talks (2026-12-24).** Four more social acts (kSocFlirt, kSocSecret, kSocGossip, kSocDeep) take kSocKinds to 20 (`NpcMemory::socialTimes` is now 24 long) and the social menu to three pages (`kSocPages`; 9 turns the page, BACK on the last). The per-act tables in `Village::social` must list every act: a missing entry is 0, which for `kMemOf` means a real memory kind, so the unused ones are -1. The spark from flirting (`NpcMemory::spark`, `sparkOf`) isn't saved (it fades in days anyway). It adds to the friendship `romanceCan` checks. Flirting counts for jealousy like a hug. Test aid: `PVC_AUTOSOCIAL=24` opens the third page without choosing (golden social_deep).
- **Dates (2026-12-24).** kSocDate (act 20) opens a place menu instead of `doSocial`; the logic is in `Village` (`dateCan`, `dateAsk`, `dateMoment`, `dateEnd`), the flow in main.cpp (`dateWho`/`dateStage`: 1 going with `setCompanion`, 2 a moment's choice, 3 their reaction). Companions are thought of before the bedtime check in `NpcCrowd::think`, so one stays out past bed on a date; at the place they're switched to `setActivity` (sitting for the stars) so they stand facing you. The talk box reads "  E: LEAVE" at a heading's end like "  E: BACK" (a keycap); each hint measures its own width, so the old boxes keep their size. The date's matchmaking-evening constants were already called kDateFrom/kDateTo: the outing hours are kOutFrom/kOutTo. Test aids: `PVC_AUTODATE=n` (place 1-4), `PVC_DATEHERE=1` (the place is where you stand), `PVC_DATECHOICE=123` (golden date_moment).
- **Romance (2026-12-24).** Five more acts (kSocHands..kSocNight, `socIntimate`) take kSocKinds to 26, so `NpcMemory::socialTimes` is 32 long (not saved: no format change) and the social menu has four pages. Pages can now be empty for someone (the romance acts show only for your sweetheart), so 9 skips to the last page that has something (`socLast`) and BACK shows there. New gestures (kGestKiss, kGestCuddle, kGestSlow, kGestHoldL/R) go in character.hpp's gesture switch only: MakeHuman bodies follow the SDF rig's joints, so one pose serves both. Character space +x is the figure's right (the same as the camera's right for its facing), which picks the holding hand: the one on the companion's side (`companionRight`). Holding hands is the walk with `setCompanionGap(0.56)` (level with you, not half a step behind), and the poses are re-sent each frame while they're within 1.2 m; `socialWho` stays -1 or the player would turn to face them. Villagers can't move in paused test runs (`PVC_PAUSE=1` freezes their steps), so cuddles and slow dances that place the villager need `PVC_PAUSE=0` (screenshots: `NOPAUSE=1`). Golden romance_kiss uses `PVC_SWEET=1 PVC_AUTOSOCIAL=23`.
- **Drama (2026-12-24).** ARGUE and SHOVE (kSocArgue, kSocShove; `socDrama`) take kSocKinds to 28, still under `socialTimes`' 32. `Village::dramaNewDay` runs after `sweetNewDay`, so the old rule (a courting sweetheart under friendship 55 ends it) can fire first: in the unit test the sweetheart is kept at 64 and seen too little (`lastTalkDay` 4 days back) so the rival in love is what ends it. Villagers also pair off on their own each day (`romanceNewDay`), which can take a would-be rival in love out of the running; the test clears `couples` each day. The settings screen has a sixth row (Drama), so the menu goldens moved. New save lines: `rival i kind day`, `loverival who day lowdays`, and a third `options` field (older saves read it as 0: drama on). Notes from overnight go through `Village::dramaNews` (main.cpp shows one at a time when no other note is up). Golden drama_rival (`tests/golden/rival_save.txt`: Hugo already a rival) shoves him.
- **Things to do together (2026-12-24).** Six more acts (kSocGame..kSocPrank) take kSocKinds to 34, so `NpcMemory::socialTimes` grew to 48 (a static_assert guards it; not saved). Two had to know where you stand, so `VillageCtx` gained `byFire` (within 4.5 m of a cooking fire, or by your stove) and `byGarden` (within 9 m of a bed of your garden); main fills them each frame like the other context, and `socialCan` answers 13/14 when you aren't there (15 nothing to water, 16 nobody to prank). Testing a timed act needs it to go well: `PVC_SOCGOOD` (`Village::socAlwaysGood`, set only by the auto-social test path) makes the roll land, so goldens and shots don't hang on a villager's tastes (Hugo, shy, always refuses a spar). The new poses are CPU-side gesture targets, so no kernel changed and there is nothing to re-measure.
- **Their lives (2026-12-25).** What villagers come to you with is not a kSoc act: they're `kAsk*` values from 100 up (`isLifeAsk`), so none of the per-act tables (`kBase`, `socialTimes`...) grow, and main's yes/no box asks `Village::lifeAskOpts` for the choices (advice has four). `propose` stays const: the advice problem is recomputed from the day's hash when you answer (`adviceProblem` is stable within a day). A save key clash cost a test run: `life` was already the life-goal stats line, read first, so the new per-villager line silently never loaded; it's `lives` now. Before adding a key, grep savegame.hpp for `"key"`. The supper reuses the night's fade (`nightKind` 1: two hours on, no warp, no save). Unit tests that greet a villager several times can now meet a birthday line first: allow one more greeting.
- **Spells on someone you pick (2026-12-25).** Charm, prank and body swap used to hit the nearest villager in 8 m, and come hither the one you faced: in a crowd that's rarely the one you meant. Now the cast stops at an "on whom?" list (`spellAim`, `aimList`: those in reach, the one you face first, then by distance); the pick sets `aimTarget` and re-enters the same cast path with `spellPick`, so the power, messages and reactions are unchanged. M while talking casts on that person (`spellOn`). Come hither leaves out anyone within 3 m (you can't call someone beside you): without that, the person next to you sorted first and the cast failed. Goldens spell_prank and spell_swap changed target (the one in front now, not the nearest), as intended.
- **Bonds (2026-12-25).** Three menu acts (kSocBestAsk, kSocMentor, kSocMoveIn; `socBond`) take kSocKinds to 37; they dispatch to `bondAct` before the generic tables, which zero-fill past their initializers (so `kMemOf` reads 0, kMemPicnic, for them: never reached, but a trap if a new act ever falls through). `SocialResult::toast` carries a word on screen out of `social` so main needn't know each act. The housemate moves in through the same per-frame house loop as a married partner (`crowd->setHouse(i, homeIdx)`, and back to `npcHouse0` when it ends). Trade bonuses roll a counter-hashed die (`skillRolls`) because `landFish` and `gardenAct` have no day or seed. `lendDone` got a wrapper (`lendDoneWork` plus the lesson) so every return path, the keeper's and the full bag's too, counts the lesson.
- **Deeper romance (2026-12-25).** Three more sweetheart acts (kSocLoveYou, kSocLoveNote, kSocVows; `socLove`) take kSocKinds to 40. Couples already engaged or married in older saves have never said "I love you" in words, so their partner said it for the first time out of the blue (a unit test caught it on a long-married pair): `loveNewDay` now counts it as said once you're engaged. Letters are free text, saved one per line (`letter from day text`) and read back from after the two numbers to the end of the line. The villager book wraps an item itself: hand it the whole letter (pre-splitting it into 64-character pieces wrapped them twice). `tests/golden.sh` takes `GOLDEN_SIZE=WxH` per view: at 640x360 the book is one column and the letter falls off the bottom.
- **Villagers' love lives (2026-12-25).** All CPU-side (Village::lovesNewDay, coupleDate, lovesLine; main's couple-date
  block), so no re-measure. Two lessons. A triangle that settled in the morning could be replaced by a new one the
  same morning (with the same couple), which read as nonsense; new triangles now wait a day after one settles, and a
  heartbroken villager isn't a rival for a season. And the shot fixture's couple (2 4) turned out to be Signe and
  Rosa, while the couple logged first, Jonas and Edda, had formed on their own in another village: log the date spot
  (`PVC_LOVELOG`) before framing a shot. The date couple stands 0.9 m apart (0.7 kept flipping in and out of `atDate`'s
  0.8 m as they swayed). Saved: `triangle`, `rivalsyou`, `broke`.
- **Talking and reactions (2026-12-25).** CPU-side only (no re-measure). The question is a life ask
  (kAskQuestion) so it reuses the numbered answer box; the question is re-derived from state
  (questionFor) for the box and the answer, as advice does, so nothing needs storing between them.
  Three test pitfalls: `run.sh`'s `PVC_CHAR_SEED` replaces the loaded character (so worn wings or a
  carried guitar never reach `villageCtx`; run without it to check), `PVC_HUMAN=0` leaves the
  wardrobe empty, and the key-row splitter in the talk box needs exactly four spaces between
  entries (more and the row falls back to plain text). Saved: `youans`, `talkq`.
- **Group moments (2026-12-25).** CPU-side only (no re-measure). A picnic with friends is a
  picnic: after `social()` it becomes kSocPicnic for the together code (blanket, sitting, timer),
  with the extras placed and released alongside. `social()` clears `socTopic` before group acts
  run, so the speech's choice is copied first (`groupPick`). `VillageCtx` gains `nearYou` (known
  villagers within 15 m, nearest first), `nearFree` and `gathering`; test aids `PVC_GATHER`
  (always a gathering) and `PVC_WAVEOVER` (every chatting pair waves); `PVC_MEET=a,b` stages a chat
  to join. Not saved: the joined pair, today's introduction and speech.
- **Being a parent (2026-12-25).** CPU-side only (no re-measure). A child's nature now comes from
  `childNature` (a parent's, often) through an override in npc.hpp (`setTrait`), for children born
  in the game only: the island's own young keep their hashed trait, so goldens and old dialogue
  don't shift. Note this also changes the nature of children born in older saves. Reading reuses
  the stories pose and catch the catch game (`Together::orig` keeps the act for the toasts);
  doSocial logs the act's name taken before `social()`, since holding the baby renames its menu
  entry. Saved: six numbers at the end of each `child` line (skills, milestones, care); older
  saves read without them. Test aids: `PVC_BABYNEAR`, `PVC_TALKTO`.
- **Growing up (2026-12-25).** CPU-side only (no re-measure). The children's games drive villagers
  with the existing activity (`setActivity`) plus a run flag (`setActRun`: 2.6 times their walk);
  one game at a time, re-targeted every 1.3 s for tag. Pitfalls: a year is 7 days, so a teen is a
  teen for five weeks (count moody days across many teens, not many days); a saved child needs two
  parents (`pb` -1 is dropped at load); villager indices of children follow their walking day, not
  the save's order; children are small at the third-person camera's distance, so the forced test
  game (`PVC_KIDGAME`) is placed a few metres ahead and to the side. Saved: the crush (three more
  numbers on `child`).
- **Family events (2026-12-25).** CPU-side only (no re-measure). A child's birthday is every 7
  days (a year a season), so an adopted child's birth day is set 1 to 5 days past one: otherwise
  every adoption lands on a birthday. `NpcCrowd::placeAt` now also sends the GPU an appear
  command: villager positions live on the device, and setting only the host copy was undone the
  next frame (the old caller, `PVC_BABYNEAR`, ran before the first upload, so it never showed).
  Measure distances to the spot you placed someone at, not their body position, which lags by a
  frame. A neighbour with a broken window comes over only when free (not at work), so in a test
  use `PVC_APPROACH`. Saved: pending adoptions (`adopt` lines); scrapes last one day and aren't
  saved. Test aid: `PVC_SCRAPE`.
- **Chemistry and first impressions (2026-12-25).** CPU-side only (no re-measure). Your chemistry
  with a villager is a hash of the world seed, a per-game `chemSeed` (drawn on a new game, saved;
  0 in older saves and fixtures, so goldens stay put) and the villager. Villager pairs reuse the
  hash behind `relBase`, so a spark pair already started out closer. Chemistry scales only small
  `relAdd` changes (10 or less): tests and story beats that set a relationship with one big
  change keep working. First meetings take over the first E press with a stranger. Ten goldens
  test other things by talking to a stranger and now set `PVC_NOINTRO`; fixtures that make
  someone your sweetheart without a talk count shouldn't count as strangers, so a stranger also
  needs no friendship, no talk day and no bond. Saved: `chemseed`, `impress` lines. Test aids:
  `PVC_CHEM`, `PVC_NOINTRO`.
- **Reputation (2026-12-25).** CPU-side only (no re-measure). `Village::social` is now a thin
  wrapper round the old body (`socialRun`), so reputation from every social act (whichever of
  the many sub-acts handles it) is added in one place after the result is known; breaking up
  returns 1, not 0, so check "was your sweetheart and isn't now" rather than the result.
  Reputation per village is 7 floats, saved only when non-zero, so fixtures and goldens without
  it are unchanged. Word spreads each morning toward 60% of the best village's figure. Deeds
  older than 14 days aren't news. Saved: `rep`, `deed`, `repheard` lines. Test aid: `PVC_REP`.
- **Secrets and favours (2026-12-25).** CPU-side only. Reputation grew to 9 kinds (gossip,
  trustworthy); the `rep` loader stops at the first missing number, so 7-value saves still
  load. Favours owed are derived (`helped - calledIn`), not a second counter, so the existing
  lend-a-hand bookkeeping feeds it. Life asks past 32 hash bits: `lifeInvite`'s `want()` used
  `h >> k`, which wraps for k >= 32 on the new asks, so those use a re-hash instead. A
  told-secret upset reuses the per-villager "why" (`kWhySecret`) so the cold line and the book's
  "upset because" come for free. `shiftFrom` (removing a villager) now also renumbers deeds,
  secrets, covers and the side ask. Saved: `secret`, `cover`, `favour` lines.
- **Hosting parties (2026-12-25).** CPU-side only. Built on the existing party, not beside it.
  The kind is chosen once per evening: `partyPlan` sets `partyDay` up front, so `partyPlanned` is
  just `partyDay >= day`. An evening where everyone said no now ends "NOBODY COULD COME" rather
  than "NOBODY WAS ASKED" (the per-villager `partyAsked` tells them apart). An older bug: `partyFed`
  was cleared at the end of the party, before the next day's "I could have eaten a horse" check
  read it, so every so-so guest said it. It is now reset as each guest arrives. Mingling is one
  pair per half hour, each pair once, two at odds first. Its `relAdd(10)` stays inside the
  chemistry-scaled range (|d| <= 10). `lifeInvite` is const, so the kind a host offers is a `mutable` field.
  The `party` save line gained two numbers (kind, last kind); old 2-number lines still load.
  Test aids: `PVC_PARTYKIND`, `PVC_LIFEASK=13`.
- **Growing old together (2026-12-26).** CPU-side only. The social menu is now full: REMINISCE
  and LOOK AFTER THEM bring `kSocKinds` to 56, the size of `NpcMemory::socialTimes`. Another act
  means growing that array (and its save line). Your partner being poorly goes through the
  existing `ailing()`, so it gets the UNWELL mood, "keeping close to home" and gentler greetings for
  free. Two ordering traps: habit lines first went ahead of `sweetLine`, which hid the "you forgot
  our anniversary" and "two days I've not seen you" lines (now they're inside `sweetLine`, after
  those); and `togetherNewDay` ran after `romanceNewDay`, so a partner falling poorly that morning
  still left flowers at the door. `NpcMemory` already had a `comfortDay` (heartbreak), so the
  mourning visit uses `griefDay`. Saved: `together`, `togetherm` lines. Test aids: `PVC_POORLY`,
  `PVC_LIFEASK=14`.
- **Settings in pages (2026-12-26).** CPU-side only. Friendship pace isn't threaded through the
  many places that raise friendship. `Village::paceTick`, called every frame, scales whatever was
  gained since the last frame and carries the fraction. The cache isn't saved, so a load
  resyncs it instead of reading the jump as a gain. Unit tests that call the village directly
  never tick, so they see normal pace. The day length is recomputed at the top of each frame
  (`PVC_DAY_MINUTES` still wins; an empty or zero value now means "use the setting", where it used
  to mean one-minute days). The `options` save line grew from 3 numbers to 9; shorter lines still
  load. Settings pages are a list of rows (name, choices, good side and cost of each, a setter),
  so the next stages only add rows.
- **Creative and challenge options (2026-12-26).** CPU-side only. Creative mode is two checks
  in `Village::canMake` and `use`, which every recipe goes through (cooking, brewing, the
  workbench, the home designer), plus the few costs that don't use a recipe (sewing, dyeing,
  forging, village projects through `projTake`). Worn-out tools are taken out of `village.gear`
  where main.cpp sets it each frame (`gearHeld & ~wornMask()`), so no gear effect needed
  touching. Wear counts days carried, not uses, since the uses are spread across many places.
  Bold wolves needed the coming-out hours, the reach and the distance from the houses changed in
  `creatures.hpp`; a wolf only comes out or goes in more than 80 m from you, so a test has to
  start with the pack already out. (A four-line save fixture lost its village options on
  load; one copied from a full fixture kept them. Not looked into.) The orb hunt switch hides the count, the
  compass ticks and orb errands but leaves the GPU's orb state alone, so the orbs still glow and
  turning it back on loses nothing.
- **Open-play options: Supplies and Learning (2026-12-27).** CPU-side only. Unlimited supplies is
  `Village::stockUp()`, called once a frame: it raises every item kind (not the letter) to 20, so
  nothing that takes from the bag needed changing, and counts above 20 are never lowered. All known
  is one check at the top of `spellKnown`, `brewKnown`, `inventKnown`, `enchantKnown` and
  `magicAwake`. With every kind in the bag there are more than the 9 slots the HUD shows, so the bag
  now has pages (0 turns them, also while giving or swapping). Lesson: the bag strip overflowed at
  960 wide once it held many kinds; it now fits itself to the screen, first by dropping trailing slots
  (down to 5, keeping the counts), then the counts, so check HUD strips at the smallest size as well as at 1080p.
- **Controls: rebinding and the field of view (2026-12-26).** Rebinding is one translation of the
  keysym where key presses arrive (after the menu, typing and pet-naming branches), built as a
  permutation: the key you chose gives the action's default key, and whatever key gave that default
  before takes your key's old meaning. So none of the hundreds of `ks == XK_e` tests changed, no key
  is lost, and one binding never breaks another (a unit test checks the map stays one-to-one).
  Keycaps go the other way, in `UiList::keycap` (a label hook main.cpp sets, off in menus), so the
  hints in `say()` lines and the HUD follow without editing their strings. Checked with scripted X
  key events (`tests/xinput.cpp`): with the arrows bound, Up walked the player 37 m and W (now
  the old Up) didn't walk.
  The field of view is `Camera::focalAdj` (the focal length less 1.5), so `{pos, yaw, pitch}`
  initializers and value-initialized cameras keep the old view exactly. That touched four
  kernels (primary rays, the denoiser's and upscaler's reprojection, ReSTIR's previous-frame
  lookup) and the waypoint markers. A/B against the previous commit in a worktree, game view at
  1080p, two runs each: render kernel 11.44 / 11.44 ms before, 11.44 / 11.43 after. At 55 degrees
  11.41 ms, at 95 degrees 11.13 ms (more sky).
  - **A camera declared without an initializer broke a golden.** `PortraitStudio::framing`
    declared `Camera c;` and set three fields, so the new `focalAdj` was garbage and the talk
    portrait came out wrong (`human_talk` 0.08% to 0.76% of pixels). Now `Camera c{}`. When adding
    a field to a struct copied into kernels, grep for declarations without `{}`.
- **Interface settings (2026-12-26).** CPU-side only. The UI unit (`uiUnit`) was a constant; it is
  now set each frame from the text size, capped at what fits the settings panel (`(H - 20) / 200`),
  since the panels are drawn in whole units: at 640x360 even the usual unit (2) is a little too tall
  for the settings panel, so Large can't grow there. The dialogue model is started and stopped
  from the setting (`startLlm`); stopping joins its thread, so turning it off mid-reply waits for
  that reply, and a talk waiting on it gets its written line. `PVC_LLM`, when set, still wins, so
  the tests (which set `PVC_LLM=0`) don't depend on the player's settings. Test runs read no
  settings file unless `PVC_SETTINGS` names one; the new goldens use small settings fixtures.
- **Rigged glTF characters as your body (2026-12-26).** No kernel change: the model goes through the
  MakeHuman path (`HumanGPU`: skinning, triangle rebuild, BVH refit), so it is traced in the same
  character pass. Render kernel in the talk save at 1920x1080 (`PVC_PROFILE`): 12.13 / 11.89 ms with
  the MakeHuman body, 12.17 / 11.95 ms with the Knight (4712 triangles, 98 bones), the same within
  noise. Loading takes 30 ms (Knight, 76 clips, one small texture) and 10 ms (robot); the clips are
  sampled on the host each frame (a few dozen nodes: negligible).
  - **Every node is a bone.** The robot is mostly rigid meshes parented to bones, with two skinned
    hands. Making bones `[0, nodes)` each node's own world transform, followed by one per skin joint
    (world times inverse bind), lets rigid and skinned parts share `humanSkinVert` unchanged: a rigid
    vertex is one bone at weight 1. The 3x4 bone matrix also carries the fit (scale to your height,
    feet at 0), so the vertices stay in the model's own units.
  - **Walk speed.** The game walks at 5 m/s and runs at 12, far faster than a walk clip's own pace
    (about 1.4). With the clip's speed taken as 1.4 the 5 m/s walk picked the run clip; the defaults
    are now 3 and 8 m/s (the walk at 1.67x its pace, the run at 1.5x), and the side file can change them.
  - **Clip names** vary (`Walking_A`, `WalkJump`, `Sit_Chair_Down`): the exact word, else the
    shortest name holding it, skipping names that hold another action's word or a direction or a
    transition (start, land, down). That picks the right five for both test models.
  - **Root motion** is taken out at the top animated node: the straight line from the clip's first to
    last key, so in-place clips keep their sway.
  - Hand props (the Knight's swords and shields) hang from `handslot` bones and must be hidden by the
    side file; nothing the SDF figure holds is drawn on a glTF body yet (its hands are elsewhere).
- **glTF villagers and held things (stage 2, 2026-12-26).** Villagers drawn as the glTF models go
  through the batched `HumanPoser` with the MakeHuman ones (empty expression weights: no face pass).
  The market at 1920x1080 with every villager a model: render kernel 11.83 / 11.78 ms against 12.16 /
  12.05 ms as MakeHuman people, bone posing on the host 0.19 ms against 0.22 ms (14 drawn): the
  models have fewer triangles (4.7k and 3.2k against MakeHuman's dressed bodies). Their upload needs no
  worker: one model's BVH (a ms or two) and copies, one villager a frame.
  - **One model, many sizes.** A body `h` tall is the model fitted at `fitH` scaled by `h / fitH` (feet
    at 0 and centred, so the offset scales too). The size lives in each body's `GltfPlay` (with its
    clips' times), the model is shared and read-only while posing, so the villagers' bones are made on
    all cores; the view's bounds are the mesh's scaled by the same factor.
  - **Held things** are the SDF figure's prop primitives moved by the difference between the figure's
    hand and the model's (each piece with its nearest hand; a round cone's both ends). The villagers'
    use the model's hands from their last pose (a frame behind, set from the posing threads before the
    next bake). Not turned with the hand: a tool keeps the figure's angle.
  - A skinned mesh's own node isn't where it's drawn (the robot's `Hand.R` mesh node sits at the
    origin, scale 100): the hand search skips mesh nodes and found `Palm2`.
  - Clip names as words: `run` as a prefix needs care (`Running` yes, `runtime` would too), so only
    one- and two-letter words (`no`, `t`) must match whole.
- **Shared animations, vertex colors, reload (2026-12-26).** Host-side only.
  - **Retargeting by bone name.** Rotations as a turn from each bone's own rest (`rest_model *
    rest_anim^-1 * key`), translations as the movement from the other's rest scaled by the two bones'
    lengths. A first version kept only the top bone's movement (the usual "hips only" rule), and the
    Knight's clips put back onto itself were 29 cm off: KayKit moves the hips under a still root, so
    sitting lost its drop. Moving every bone by its change from rest keeps proportions anyway (a still
    bone has no change) and puts the Knight's clips back onto itself exactly (0.0000 m).
  - **Half the moving bones must match**, or it's another skeleton: the robot shares `Hips` and `Head`
    with the Knight (12 of the Knight clips' 41 bones) and took 76 broken clips before the check.
  - Vertex colors become materials: each triangle's average color, to 1/32 a channel, times its
    material (the triangle has no per-vertex color in the tracer).
  - **A dangling string on the settings page.** The rows are built more than once a frame and copied; a
    row's text pointed into a static `std::string` that was assigned again (a move from a temporary
    frees the old buffer), so the copy drawn showed garbage (a heart, `n *<`). Now assigned only when
    the text changes; the file list behind the Your body row, too.
- **Shaping the baby, stage 3 (2026-12-27).** Host-side; colours and the nature only change the
  child's grown look and trait, set once at birth. Lessons:
  - A child's age counts one season (7 days) as a year (`childAgeAt`), so a fixture child born 170
    days back was 24 and had left home. Born 42 days back is six.
  - `PVC_LIST_KIDS` now prints each child's grown hair and eye colours, so a choice can be checked
    without finding the child on screen (children wander; `PVC_TALKTO=-1` talks to them wherever they are).
  - The nine-key panel had no room for four more rows, so shaping is a second page (`labPage`), with E
    going back a page before closing.
  - Follow-up: at the goldens' 640x360 the seven-row panel ran off the top of the screen. The talk box
    now never goes above the top (it covers the controls instead; the portrait already shrank to stay
    on screen), for every dialog, and a baby in the tank lists only the rows that apply
    (`labCareOpts`: main.cpp's keys pick from it).
  - Follow-up: "heard the news" was marked by the due day, so a villager who heard before the shaping
    never gave a view on it, and choosing a slower pace (a later due day) made everyone tell the news
    again. The view on shaping has its own marker (`NpcMemory::shapeHeard`, saved in `kidnews`), and a
    change of pace moves the news markers with the due day.
- **The lab's help having a baby, stage 2 (2026-12-27).** Host-side; the baby in the tank reuses the clone's
  shape (`cloneTank`), so no kernel change. Lessons:
  - Who carries had been worked out from the parents' sexes every time. A surrogate or the tank needed it
    stored, so `Expecting::bearer` overrides that when set; -3 (the default, and what older saves load as)
    keeps the old rule, so nothing already saved changes.
  - A baby that's yours alone (`a = b = kYou`) broke three assumptions that a parent is a villager: the
    village's gossip indexed the names with it, births skipped it, and the load-time check that drops
    babies with unknown parents dropped it. Clone children were already `kYou`'s alone but carried
    `kFirstClone`; the new `kFirstLab` lets the same checks through.
  - `birthNote` indexed the carrier's name with -1 when a clone was moved to the tank. It now handles the
    tank first.
- **The lab's choices, stage 1 (2026-12-27).** Host-side; no kernel change. Twins and the belly's
  "a little" setting change only the number `CharacterParams::bump` is set to (`Village::carryShow`).
  Lessons:
  - Babies born together each need their own hash, and the first must keep the old one: the check-up
    tells the sex from it, and old saves and goldens would change otherwise. The others are hashed from
    the day of the news, not the due day, so a later change of pace doesn't change who's born.
  - Two births in one morning exposed a latent bug: each birth started the naming prompt and the last
    one won, so a twin kept the default name. Names now go through a queue (`nameQueue`).
  - Only one social act slot was left (`kSocKinds` must stay at or under 64, `NpcMemory::socialTimes`),
    so all of the lab's baby care is one act that opens its own choices; stages 2 and 3 add to that
    panel instead of adding acts.
- **Carrying a baby, cloning stage 4 (2026-12-27).** No kernel change: the belly is a body shape (`CharacterParams::bump`),
  so it costs a body rebuild when it changes, not render time. It's set in sixteenths of the way along (about every 9 game
  hours over 6 days), not each frame: a MakeHuman body rebuild is far too slow to redo continuously. Lessons:
  - Who carries is worked out from the two people's sexes rather than saved, so it follows the player's character. The
    screenshot script runs with your own character unless told otherwise, and with a woman as the player the wife in the
    fixture didn't carry: you did. The script now pins `PVC_CHAR_SEED=1`, as the goldens do.
  - `greetingLine` takes the first line that has something to say, so a new kind of line has to go in the right place: below
    the lab's small talk it never showed for the staff, and below a sweetheart's "Good morning, love" never for a wife. It
    sits just above the sweetheart lines now.
  - The save's `expect` line grew eight fields at its end; older saves (four) still load, since the parse needs only four.
- **Clones, cloning stage 3 (2026-12-27).** The only kernel change is the figure in the middle tank: `itemGlow` for shape 71
  darkens the liquid's glow inside a 2D silhouette (a few circles and boxes in the tank's x, y), driven by the item's `amt`.
  It costs nothing measurable: 1080p, paused, in the lab facing the tanks, a clone in the tank 11.90 and 11.91 ms against
  11.90 and 11.91 without (item pass 2.28 both). A silhouette on the glow rather than a solid figure in the liquid: the
  liquid is an opaque SDF solid, so anything inside it would never be hit; the glow only needs the shape from the front.
  Lessons from wiring it up:
  - A clone needs no new save fields on children or newcomers: it's found by its looks seed (`CloneMade::seed`), which
    both already save. Child indices aren't stable (a new game puts the island's own young first; a save keeps only yours),
    so an index would have broken on a load.
  - `kidsNewDay` clears the day's `births` first, so the clone step that adds a birth must run after it.
  - A baby clone has both parents `kYou` (you alone); `syncKids`'s check that a child's first parent is a villager had to
    allow that for clones, or the child was dropped on a load.
  - Newcomers get "came over on the boat" greetings, village news and a welcome errand; a grown clone skips all three.
  - `PVC_CAM` is ignored once a save loads (the save's `pos` and `view` win): set those in the fixture instead.
- **Hair samples, cloning stage 2 (2026-12-27).** Host-side; no render cost. Two lessons from staging it:
  - `settleAge` (on a load and each new season) clears the work of everyone without a trade, so a job set once when a
    villager joins is lost. The lab's staff kept theirs in a new game only by the order things happened to run; on a
    loaded save they stood idle at the door. Their work is now set again in `applySeason`, like the tinker's.
  - The grass clearing round an item is a circle (`rt` in the item pass's trample mask): for a box-shaped building it
    must reach the corners (the lab's 3.6 m left grass through its floor in the corners; 4.3 now).
  - The social menu was at its limit (`NpcMemory::socialTimes[56]`, per day, not saved): raised to 64.
- **The lab, cloning stage 1 (2026-12-26).** Item shape 71 (a white shell with a doorway, glass bands, a canopy, a dome,
  three tanks, a console, ceiling panels) and its three staff as villagers. 1080p, paused, `PVC_LABAT=900,900` (the lab and its
  staff out of sight) as the A/B: the lab filling a third of the view 11.81 against 11.00 ms, of which the item pass 0.52
  against 0.41 and the rest the three staff in view (npcHit 0.12 → 0.66, shadowNpc 0.07 → 0.46: what any three villagers
  at 12 m cost). The village green, with the staff at work out of sight: 10.75 against 10.73 (no cost).
  - Its staff are villagers, so they must exist before a save loads: their indices are keys in the save (memories,
    relationships). The lab is placed before `loadGame` and joins on `labJoin` in `syncKids`'s order, after the spirits.
    A game-only hook (set while playing) missed `PVC_GAME=0` runs and would have joined them after a save's own villagers
    were already indexed.
  - Three more villagers move every pick made `% names.size()`: the broken-window scrape fell on a different neighbour
    (who was busy, so the scrape golden showed a different visit). The scrape now picks among everyone but the staff
    (no window of their own), which keeps the old picks. Other goldens changed in who turns up (party and wedding
    guests): accepted.
  - The inside of a dark interior lit only through a doorway came out yellow-green from the sunlit grass's bounce
    light. Ceiling light panels, even at emit 9, barely changed it: a glowing part lights its surroundings only through
    bounce rays that happen to hit it, few at 1 spp. A faint glow on the ceiling itself (itemGlow, part 0 above 2.6 m
    inside) fixed how it looks at no cost.
- **A crash clicking a settings tab (2026-12-26).** The settings page makes this tab's rows, draws the tab buttons,
  then draws the rows; a click on a tab changed it in between, so clicking from Display (no rows: its own three)
  to another drew the other tab's rows from Display's empty list (a segfault at 0x58, found from the kernel log's
  address in a rebuilt copy of that binary). A click now changes the tab at the start of the next frame. The rule:
  don't change what a frame's drawing depends on in the middle of drawing it. `PVC_SETCYCLE=N` (test) steps
  through the tabs every N frames.
- **VRM avatars (2026-12-26).** Host-side; no render cost (the market with VRoid, Knight and robot villagers:
  12.10 ms against 12.18 with MakeHuman ones).
  - **Bones: 625 to 113.** VRoid's three skins list the same 155 joints, and every node got a bone of its own
    (160): 625, over the poser's 256 a body. Joints with the same node and inverse bind are now kept once, only
    the bones the mesh uses go to the GPU (a node's own only for rigid parts), and the hands get theirs after.
  - **Retargeting by role, in the world.** Matching by bone name fails across rigs (KayKit's `upperarm.l`,
    VRoid's `J_Bip_L_UpperArm`), and a bone's local turn means nothing on another rig, whose bone axes differ
    (VRoid's are all identity, KayKit's aren't). Each bone's world turn from its rest is carried over instead,
    the clips sampled at 30 a second; the Knight's clips put onto itself this way come back exact (0.0000).
    Only the hips' movement is carried over: KayKit also moves its leg bones a little (2-4 cm), which on
    another body would bend its proportions.
  - **The Knight holds its arms out** (its body is wide), so a slim avatar borrowing its clips did too: the upper
    arms are turned down 35 degrees towards hanging (never past).
  - **Sparse shape keys.** Seed-san's (VRM 1.0) morph targets are sparse accessors, which
    `cgltf_accessor_read_float` doesn't read: it left the stack's last values, so every expression moved the face
    by the same unit vector (its head flew off with any expression). `cgltf_accessor_unpack_floats` applies them.
  - A build that seemed not to take the fix showed the old flying head once more; re-rendered after a clean
    build it was gone. Check the binary's time against the sources' when a fix seems not to work.
- **glTF stage 3: faces, the Body row, paints (2026-12-26).** Host-side; no render cost.
  - Shape keys reuse the MakeHuman face path: each key named for an expression is stored as one of the
    18 face units' vertex moves (`faceVerts`/`faceD`), so the GPU blends them with the weights the
    expressions already make (`humanUnitWeights`). Both-sided keys (`Smile`) go to the left unit only,
    or they'd count twice. The robot's three primitives each carry the same three keys: named once.
  - Recolouring is per material, not per vertex: a copy of the material with the tint as its base color
    (times the texture), and the body's triangles remapped and uploaded again (once per change, as the
    MakeHuman body does on a slider). The copies are cached by (material, color), so picking colors
    back and forth doesn't grow the material set.
  - **Freed names.** The paints were picked after `cgltf_free`, and the material names read from
    freed memory (garbage, or empty and so `Colour 1`): copied while the file is open. And a label must
    point at text that lives until the panel is drawn (the caller's strings, not a loop's local).

`PVC_DUMP` runs ignore keyboard and mouse. Before that, the user moving the camera in the
live window made "identical" comparison runs show different views.

Numbers above, except the "default scene file" row, were measured on the old single-model
setup. To compare against them, add `PVC_MODEL=knot` (or `PVC_KNOT_DETAIL=k`) so
`assets/scene.txt` isn't used.

**Repeatable images:**
- `PVC_DUMP_FRAMES=n` dumps after n frames instead of after some seconds, and uses a fixed time step (1/30 s), so the simulation doesn't depend on wall time.
- With `PVC_PAUSE=1`, two runs give bit-identical images, including the open world (after the erosion fix) and the game HUD.
- `PVC_BEAUTY=n`: n frames of plain accumulation at native resolution (no denoiser, no upscaler, paused), saved to `beauty.ppm` unless `PVC_DUMP` is set. For screenshots that should be noise-free rather than real-time.

**Golden images:** `tests/golden.sh` renders 67 views (among them gallery, terrain, lake, night, rain, fog shafts, villagers, game HUD, customizer, talk, gift, forage, the cooking menu, a woodcutter at work, your home from the doorway, its chest open, the workbench menu, the shelf, the fire and lantern at night, your garden, the village in winter with snowfall, the frozen lake, the harvest feast, the midwinter night, fishing in summer and through the ice, furniture you made placed in your house, a table carried where it won't fit, and the seasons' work: the harvest basket, the farmer at the woodpile in winter, the keepers' leaf heaps, a fisher's float in the ice; footprints in the snow, villagers with lanterns on the green, a guest sitting at your table, you sitting across from them over a bowl of soup, a friend out walking with you by the lake, the woodcutter's signpost, the second stories' well and carved bear, the fisher on their jetty, a villager's house lit at night, its table seen through a window, two villagers sitting at it in the evening, you lending the woodcutter a hand, the villager book with three errands held, following a villager, splitting deadwood with the axe, and your clothes at the wardrobe) at 640x360 and compares them with `tests/golden/*.png`. It takes about a minute.
- `NOPAUSE=1` in a view's settings lets time run (the feast and midwinter views: 900 frames for the villagers to gather). Still a fixed 1/30 s step, so these match exactly too.
- `tests/golden.sh --update` replaces the references after an intended change. Look at them before committing.
- `tests/golden.sh night` runs only the views whose name contains "night".
- Failing views write an amplified difference image to `tests/golden/diff/`.
- The tolerance (0.5% of pixels over 8/255) only allows for driver or compiler drift. On this machine, runs match exactly.
- It uses a scratch save file and `PVC_CHAR_SEED=1`, so it never touches `saves/` and doesn't depend on the player's character.

```bash
# repeatable image (no game input, animation paused)
PVC_GAME=0 PVC_MODE=pt PVC_PAUSE=1 PVC_DUMP=/tmp/x.ppm PVC_DUMP_AFTER=2 ./pvcgame
# per-stage GPU timings, printed every 120 frames
PVC_GAME=0 PVC_MODE=pt PVC_PAUSE=1 PVC_PROFILE=1 PVC_DUMP=/dev/null PVC_DUMP_AFTER=5 ./pvcgame
# A/B experiment build without touching the main binary (quote paths: the project path has spaces)
EXTRA_FLAGS="-DPVC_SDF_SG=16" OUT="/tmp/exp" ./build.sh
# list trees, bushes and rocks within 40 m of the origin (to aim PVC_CAM at one)
PVC_LIST_OBJ=1 PVC_DUMP=/dev/null PVC_DUMP_AFTER=1 ./play.sh open | grep ^obj
# where fetch errands would put their items (3 tries per villager), then look at one
PVC_LIST_OBJ=1 PVC_DUMP=/dev/null PVC_DUMP_AFTER=1 ./play.sh open | grep ^fetch
PVC_ITEM=2,188.1,-252.2 PVC_CAM=188.1,191.2,-255.4,0,-30 PVC_GAME=0 PVC_PAUSE=1 PVC_DUMP=/tmp/x.ppm PVC_DUMP_FRAMES=40 ./play.sh open
# scripted conversation: press E every 45 frames and print the lines (start beside an NPC with a save, as in tests/golden/talk_save.txt)
PVC_AUTOTALK=1 PVC_SAVE=/tmp/talk.txt PVC_PAUSE=1 PVC_DUMP=/dev/null PVC_DUMP_FRAMES=250 ./play.sh open | grep ^talk
# villagers' jobs and work spots, then everyone at work (work poses), looking at one
PVC_LIST_OBJ=1 PVC_DUMP=/dev/null PVC_DUMP_AFTER=1 ./play.sh open | grep ^job
PVC_ATWORK=1 PVC_GAME=0 PVC_PAUSE=1 PVC_CAM=13.81,4.20,41.09,-35.0,-10.4 PVC_DUMP=/tmp/x.ppm PVC_DUMP_FRAMES=90 ./play.sh open
# scripted physics check
PVC_AUTOWALK=1 PVC_DUMP=/dev/null PVC_DUMP_AFTER=4 ./pvcgame | grep player
```

Compile-time switches for experiments:
- `PVC_SDF_SG`: SDF kernels' sub-group size.
- `PVC_MESH_SG`: mesh kernels' sub-group size.
- `PVC_SHADE_SG`: pin shade's sub-group size (unset: the compiler picks; it picks 16).
- `PVC_MAX_BOUNCES`: path length (default 3).
- `PVC_WG_SHADE`: shade work-group size.
- `PVC_BVH_STACK`: BVH traversal stack depth.
- `PVC_NOCHAR`: drop the character from rendering.
- `PVC_NOREFINE`: skip the exact-surface refinement of camera hits on characters (A/B).
- `PVC_NO_NORMALMAP`: disable normal maps.
