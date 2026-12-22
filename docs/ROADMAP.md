# Roadmap

## Done

**Rendering**
- SDF raymarcher.
- Wavefront path tracer: diffuse, metal, emissive, sun NEE, 3 bounces.
- Vulkan zero-copy presentation on the 5070.

**Meshes**
- Triangle meshes: OBJ, our GPU BVH, and Embree hardware RT.
- glTF 2.0 with PBR textures, normal maps and alpha cutouts.
- Mesh → SDF baking on the GPU, with instanced copies that collide.
- Scene files with several models: traced `model`s and baked `prop`s (`assets/scene.txt`).

**Denoiser**
- SVGF-style, so 1 spp is clean, including while moving.

**Game**
- GPU player physics against SDFs and baked meshes.
- 25 collectible orbs with a timer.
- Bitmap-font HUD.

**Character**
- Parametric SDF character with a walk/idle/jump animation and a third-person camera.
- K randomizes its look.
- Character customizer (Tab), with a live path-traced preview, saved to `saves/character.txt`. Four tabs:
  - **Body:** six body types (slim, average, fit, curvy, heavy, stocky), weight, proportions.
  - **Face:** eyes, brows, mouth and smile, jaw, chin, facial hair; the camera zooms in.
  - **Looks:** skin tone, freckles, blush, a beauty mark; 8 hair styles, hats, glasses.
  - **Clothes:** tops, bottoms, shoes.
- Detailed SDF character: eyes with irises, pupils and blinking lids, lips and a carved mouth, fingers and thumbs, shoe soles, clean clothing lines.
- Expressions (8) and gestures (11) for everyone: face values eased per expression, arm targets per gesture, the head nodded and the upper body bowed by turning their shapes (ellipsoids pitch too).
- GPU-drawn UI system: rects, text and immediate-mode widgets.

**Open world** (`./play.sh open`)
- 2 km procedural island: a GPU-baked heightfield with mountains, lakes, beaches and snow.
- About 7,000 pines, oaks, birches and rocks on an O(1) jittered cell grid; tiered pines, clustered oak crowns, autumn trees.
- Coarse max tiles for long empty-space steps.
- Water with Fresnel reflections and ripples.
- Physically based sky table, recomputed per frame; day/night cycle with sun, moon and stars, fog.
- Orbs and models placed on the ground.

**Performance**
- Temporal upscaling (TAAU) from a 67% internal resolution, with sharpening: 1080p at about 94 fps instead of 51 (U toggles, `PVC_RENDER_SCALE`).

## Next

Agreed order (2026-12-06): make the open world feel alive, then give it gameplay.
More character detail comes later.

1. **Faster terrain rays** (partly done, paused)
   - Done: per-tile slope bound and empty-cell skip distance, about 5% faster. Over-relaxed stepping is available but no faster (see FINDINGS.md).
   - Tried (2026-12-08): ray-directional step bounds for terrain, max tiles and water. 15–40% fewer steps but slower: the march loop is short of registers (FINDINGS.md). Forcing the small register file for all kernels gained about 0.4 ms instead.
   - Done (2026-12-08): trees and rocks. Their steps were mostly the conservative empty-cell bound; a clearance map fixed that (about 0.7 ms meadow, 1.7 ms trees view). Doing it showed the terrain bound was invalid on steep ground (erosion needles up to 100 m, and a x0.5 step that assumed gentle slopes); both are fixed, and correct steep terrain costs about what the trees saved (FINDINGS.md).
   - Done (2026-12-08): grass for camera rays only, 0.6–1.0 ms per frame (FINDINGS.md).
   - Done (2026-12-08): birch bound fixed; one-pixel hit tolerance (0.4–1 ms). Steep slopes turned out to be a small share: the remaining cost is rays skimming flat ground.
   - Done (2026-12-09): a ray-directional terrain pre-march (`terrainAlong`) before the shadow march, 0.2-0.35 ms per frame. Before camera and bounce rays it cut their steps by 40% but cost as much as it saved (FINDINGS.md, "Skimming rays").
   - Done (2026-12-09): bounce rays. Sun shadows from the sun shadow map, a 60 m range with a far-field stand-in for the land beyond (mirror bounces keep 300 m): 0.4-1.8 ms per frame (FINDINGS.md "Bounce rays").
   - Remaining: camera rays skimming flat ground. The pre-march needs to be cheaper per ray, or exact per heightfield cell, to pay off there.
2. **Grass, clouds and weather** (done)
   - **Grass:** done. Blades within 40 m of the camera, swaying in the wind, about 1.9 ms at 720p.
   - **Volumetric clouds:** done. Ray-marched, drifting, casting shadows, lit by sun and moon; about 0.3 ms.
   - **Weather:** done. G cycles clear / fair / cloudy / overcast; overcast brings rain, wet ground and thicker haze. Later: lightning, puddles, height-varying fog banks.
3. **Night lighting** (done)
   - Sampled sphere lights: orbs, the gallery's red sphere, and `lamp` lines in scene files (bulbs on posts that switch on at dusk). One shadow ray per bounce picks the sun/moon or a light by reservoir sampling; about 0.5–0.9 ms at 720p.
   - Fire smoke and sparks: done (2026-12-09). A smoke column lit from below at night, sparks rising over the flames; no measurable cost.
   - Firelight: done (2026-12-09). The cooking fire's flames are drawn as three flickering tongues and its light flickers and wanders after dark; you carry a lantern in your right hand at night (its own sampled light, 0.17 ms).
   - Later: light the Lantern model's glass, a light grid if there are hundreds of lights.
4. **Environment looks** (done 2026-12-07, in the user's order)
   - Better trees: first pass done (tiered pines, clustered oaks, birches, autumn colors; about +2.8 ms at 720p). The user wants to come back to trees later (more realistic crowns, cheaper broadleaf crowns, wind sway). Second pass done (2026-12-09): oak and birch crowns baked into 3D distance grids (leaf clumps with crevices, a shade grid, leaf texture up close), wind sway for all trees, bark furrows; 0.3-1.4 ms faster at 1080p.
   - Terrain erosion: done. 2M GPU droplets on a 1024² grid at bake time (about 30 ms); carved channels, sediment-filled valleys, wear-driven materials. No per-frame cost.
   - Bloom, auto exposure, grading: done (post.hpp, about 0.3 ms).
   - Ground detail: done. Flower patches in the grass, bushes, faceted mossy rocks, and `path` lines in scene files (sunken dirt tracks kept clear of trees). No measurable frame cost.
   - Water: done. Depth color (the bottom seen through the water, absorbed red-first, with a caustic shimmer) and shore foam rolling in. About +0.1 ms.
   - Atmosphere: done. Valley fog (morning mist, some at night and in rain) and light shafts from a per-frame sun shadow map. About +0.7 ms at 720p.
   - Environment looks are complete for now; trees will be revisited later.
5. **Gameplay**
   - Saving and loading game state: done (2026-12-07). F5/F9, saved on quit, continued at start; text file per scene.
   - Points of interest and a compass to the orbs: done. `poi` scene lines (7 landmarks on the island), discovered within 12 m.
   - NPCs: done (2026-12-07). `npc` scene lines; random characters who wander, avoid obstacles and each other, and stop to face the player; moved on the GPU, baked in one batched kernel, ray-traced in their own passes. About +0.75 ms for 10 in view.
   - NPC talking and daily routines: done (2026-12-07). E to talk: names, greetings, hints toward orbs and undiscovered places, small talk by time, weather and age. Routines: wake and bed hours, evening gatherings under the green's lamps, home to their door and indoors at night. The routine is a CPU script; walking stays on the GPU.
   - Villagers' lines from a language model: done (2026-12-07). Bonsai 8B (1-bit) on the CPU via llama.cpp, about 1 s per line, no frame cost; the game supplies the facts and checks the replies (GUIDE: "Talking villagers").
   - Dialogue, next: let the player type a question; let the model word errand lines once it keeps roles straight (a bigger or better-prompted model).
   - Village houses: done (2026-12-08). `house` scene lines; procedural meshes (timber frame, tiled roof, windows, open doorway, door lantern) on leveled ground. Villagers walk in through their door at bedtime and out in the morning; windows glow while they're up. About 0.2 ms at 1080p.
   - Furnished houses with clear windows: done (2026-12-15). Every house's panes are clear; the villagers' houses have a bed, a stove, a table and a chair (drawn as items, the nearest three houses), and the evening light is a lantern inside, seen through the windows and the door. 0.1-0.3 ms at 1080p.
   - Villagers at home in the evening: done (2026-12-15). After going in at bedtime they sit at their table by the lantern for an hour and a half, and have breakfast there before going out; you can watch through the window or walk in and be welcomed. 0.6 ms only while you look at two of them through a window.
   - Lending a hand: done (2026-12-15). Talk to anyone at work and choose 6: you work beside them with a spare tool for 15 s, then take some of the work home (firewood, vegetables, a fish) and they like you a little more. Once a day each, at any friendship, so firewood doesn't wait on the woodcutter's friendship.
   - The villager book and waypoints: done (2026-12-15). J opens a book of your errands and everyone you've met (friendship to the next level, likes, story chapters, today's doings, who wants a hand). Up to three errands held at once; choose the one to follow, or follow a villager; an arrow in the view marks where.
   - Villager profiles and a refined UI: done (2026-12-21). The book is a window: the list down the left (hearts for friendship, marks for upset, wanting a hand, sweetheart, followed; Q orders it by friendship, who needs you, not seen lately or name), the chosen villager's profile on the right (about them as far as you've learned, with ? and how to find out; their family with your hearts for each; friends and rivals; you two; where they are now and why they're upset). The UI is set in Noto Sans (anti-aliased, lower case, bold) with keycaps for keys, rounded panels with soft shadows, a talk box with a name header and mood tag, and the game's capital-letter lines in sentence case. The UI pass draws in the order added and is binned into tiles: 0.1 ms with the book open at 1080p (0.55 ms before). Next: a family tree view, the customizer's labels for the MakeHuman shapes in plain words.
   - Villager portraits: done (2026-12-21). Talk with a villager and the game takes their picture, path traced on the GPU (512x512 averaged down to 128x128, 128 samples a pixel, over 8 frames), for the book's list and profile, in a ring of their favorite color. Retaken when their looks change. Shown at the top of the talk box too, and kept beside the save. Next: a portrait whose expression shows how they feel about you.
   - Your own axe and deadwood: done (2026-12-15). The woodcutter lets you keep the axe the first time you lend them a hand (or gives it once you're FRIENDLY); fallen branches by the trees (1,138 on the island, driftwood on the shores among them) split into firewood in six seconds and come back after four days. No measurable cost.
   - Errands and memory: done (2026-12-08). Villagers ask favors (deliver an item to another villager, visit a place and report back, find more orbs and show them), one at a time, shown under the compass with a marker; they remember the orb or place they pointed you to and your help, and gossip about finished errands. Saved with the game.
   - Fetch errands: done (2026-12-08). A villager left something (honey, eggs, a book...) at a place near them; it lies on clear ground a few meters from the landmark, drawn as a small object with the grass trampled around it; walk up to it to pick it up and bring it back.
   - Villagers' needs: done (2026-12-08). Each day some villagers need something (a gift for a friend, a friend they miss, food from a neighbor, a lost thing, herbs while ill, a place to hear about, orbs); errands come from those needs, the ill keep to their door, a friend who gets a letter spends the day with the sender, and others hint at who needs help. A day counter on the HUD.
   - Friendship, gifts and a bag: done (2026-12-08). Friendship per villager (talks, help, gifts; fades when you stay away), shown in the talk prompt; rewards and close friends' presents go in a bag; give with 1-9 while talking; liked and disliked gifts, hinted by others; borrowed food or herbs from the bag meet a need at once.
   - Gathering: done (2026-12-08). Mushrooms, berries, herbs and wildflowers grow around the island; walk over one to pick it; they regrow; gather errands; drawn as items (the nearest 32) in their own ray passes for 0.15 ms.
   - Villagers at work: done (2026-12-08). Fisher, farmer, woodcutter and keeper of the green, with work spots found from the terrain, working hours, work poses with a tool (rod, hoe, axe, broom), work talk and products (fish, vegetables, firewood) as gifts. No rendering cost beyond a villager close by.
   - Cooking: done (2026-12-08). A cooking fire on the green, five recipes from gathered and worked things, dishes as gifts everyone loves, and a meal need (cook for someone too tired to).
   - A place of your own: done (2026-12-08). An empty house by the path (`home` scene line) that the village gives you once you're friendly with three villagers. Inside: a bed (sleep from 8 pm till morning; the game saves), a stove (cooks like the fire), a chest (storage beyond the bag; putting kinds away also brings the 10th and later kinds in the bag within reach of 1-9) and a lantern. Friends call on you some afternoons with a housewarming present. Furniture is drawn as items: no cost outside the house.
   - Path finding: done (2026-12-08). A 0.5 m walk grid of the 256 m around the village, built on the GPU in 6 ms (one work-item per cell), with connected regions labeled; villagers get an A* path to each target, straightened into a few waypoints that the GPU walks one after another. Replaces the work route's waypoint; work spots only need to be reachable, not in a straight line, so the woodcutter is back at the nearest tree behind the new house. Usually under 0.1 ms a search; 4 ms at worst (a long way round a lake).
   - The work made visible: done (2026-12-08). Crop beds beside each farmer's furrow (cabbages ripening over 2.5 days, harvested and sown again by the farmer's next spell there), a woodpile by the fire (the woodcutter's spells add logs; the night and each dish burn some) and a fish drying rack up the fisher's bank (a fish a spell, empty each morning), all saved. Item shapes 17-19 with an amount; 0.06 ms in the game view, 0.26 ms with the woodpile in view.
   - Crafting at home: done (2026-12-08). A workbench in your house (item shape 20) makes a flower wreath, a herb sachet, a carved wooden bird and a wooden spoon from gathered things and firewood; anything you made is a gift every villager likes (`kFriendCraft`, a little under a dish).
   - Things on show: done (2026-12-08). A shelf in your house for what you made, and the wreath on your front door; villagers notice the wreath and visiting friends admire the shelf. Your home's windows are now clear glass (you see out, sunlight comes in), and the test props (helmet, boombox) are gone from the island.
   - Lantern night: done (2026-12-08). Every fifth evening the villagers gather in a ring round the fire on the green under twelve paper lanterns, which are let go at ten and rise into the sky; invitations the day before and that day, and a welcome on the night. The lanterns are sampled lights while lit and skipped entirely otherwise (`lamp0`): no cost on other nights, 0.25 ms on the night.
   - Villagers' own stories: done (2026-12-09). Once FRIENDLY, the fisher, farmer, keeper of the green and the retired each have a three-chapter story, one chapter a day (bring firewood, ask someone for something, cook a meal, visit a place, deliver a letter); the end leaves a boat on the lake, a scarecrow by the crops, a bench by the fire or flowers by the door, a present and a closer friend.
   - NPCs, next: more of them with cheaper far LODs (re-bake far ones every few frames); paths for the long way round in under a millisecond (a landmark heuristic, or searching on a worker thread); villagers preferring the footpaths.
   - Life-sim ideas, next:
     - Outside suggestions still open (a review of the life sim, 2026-12-18; done since: shared memories, generations and newcomers, close bonds, tastes, hearts, livelier faces, body types, the MakeHuman wardrobe, typed dialogue, the book as a relationship view, and personality in relationships: hearts (steady, slow, bold, friends-only) taking flirting their own way, and how much company each wants, done 2026-12-21; jealousy by heart, gossip and the not-jealous few; villagers noticing their own work by name and their color day to day, done 2026-12-21): cheaper far villagers and long-way-round paths (below). Typed dialogue done 2026-12-20: 9 ASK ABOUT, 6 SAY SOMETHING (dialogue.hpp chatTask); what you say has effects since 2026-12-21 (kind, rude and flirty words; help, sorry and goodbye to the menu's choices); villagers remember what you said across days since 2026-12-21 (ChatNote, the book, their own word about it the next day); next for it: the model judging tone where the word lists miss it, what you tell them shaping what they do, done 2026-12-21 (interests you say you love: invitations, presents, a worker's lend-a-hand, spread to friends and kin); next: interests from what you do (seen fishing often), and dislikes.
     - Life goals: done (2026-12-16). The orbs are no longer the only quest: six goals (Friend to all, Homemaker, Cook, Naturalist, Tailor, Explorer) of five milestones each, chosen in the book; the top line follows the chosen one; milestones give rewards and friends talk about a goal you finish. Next: bigger quests that plug in as goals, such as a village project everyone works on (a bridge, a mill) or a small mystery.
     - The village project: a bridge (2026-12-16). Brought up by the woodcutter once you're friendly; built in three stages (posts, deck, railings) from firewood and herbs you bring to its site, worked on by day by two villagers, one from each village, and by you when you lend a hand. You can walk on it once the deck is laid, and when it's finished the road between the villages goes over it. A seventh life goal, Builder. Next: other projects on the same pattern (a mill on the stream, a well-house, a new house for a newcomer), chosen by the village.
     - Your yard (2026-12-16). The workbench's second page makes things for outside: picket fences, a gate that swings open as you or a villager come near, a garden bench to sit on, lamp posts lit at dusk, planters and a flowered arbor. They go anywhere on the ground round your house, not on a grid; fences and gates snap end to end. Fences, gates, lamp posts and the arbor's sides are solid to you and to the villagers' paths. Friendly villagers remark on each new kind of thing. An eighth life goal, Homesteader. Next: more pieces (a well, a shed, stepping stones, a swing), paths you lay, and flowers you plant in the planters yourself.
     - A pet of your own (2026-12-17). A stray dog by the green and a stray cat about the houses; feed one on three days and it's yours, named as you like. It follows in your footsteps (through doors, round what you went round, cutting across open ground), sits at your side when you stop, lies down and falls asleep, waits at the shore, and at night at home sleeps before the stove or on your bed. Pet it, feed it, throw a stick for the dog or wave a grass stalk for the cat to pounce on; tell it to stay or go home. A mood from the day's care (lonely, then sulking, if it's left alone). Coat, markings and ears to choose. Villagers meet it by name. A ninth life goal, Animal friend. Next: more kinds (a goat, chickens in the yard), a pet bed and bowl to make, tricks to teach, pets that find things while foraging.
     - Families and sweethearts (2026-12-17). Every villager has a family worked out from who shares a house and their ages (partners, parents and grown children, siblings, cousins, in-laws, a surname each; relatives in the city or long gone), told a little at a time and shown in the book; kin get on better. Single villagers court, get engaged and marry on the green under a flowered arbor with the village gathered round; the younger moves in with the other. A villager may confide a secret crush: find out what their sweetheart likes, bring it, carry the note, and see whether the answer by the fire that evening is yes. A tenth life goal, Matchmaker. Next: children born to married couples (growing up over seasons), anniversaries, a family tree page drawn as a tree, rivals for the same sweetheart.
     - Your own sweetheart, optional (2026-12-17). Ask a close friend out (or say yes or no when one asks you), court, propose once you have a home, and marry under the arbor with the village round you; your partner moves in. Every step is your choice, a no is gentle (only a rare bold villager asks again, twice at most), and you can end it kindly. Next: dates you plan (a picnic, a walk at dusk), anniversaries.
     - Children (2026-12-17). The island has young ones of its own, and married couples have babies: news a few days ahead, a parent carrying the baby for its first year, toddlers keeping near a parent, children growing a year a season and talking as children do. Optionally your own, with your partner, named by you and living in your house. Next: children playing together (tag, hide and seek), birthdays, family days out.
     - Growing old (2026-12-17). Everyone ages a year a season (greyer, slower, earlier to bed). Workers retire at 66 and hand their work to a grown child (or kin, or the next to grow up); elders tell of the old days; the very old pass on, rarely, remembered at the fire that evening and with a stone by the green; family and friends grieve and remember. Options: you age too, and elders pass on or live on. Next: playing on as your grown child.
     - Asking about (2026-12-17). A talk choice, 9 ASK ABOUT..., to ask a villager straight out about their family (everyone, the lost and the absent too), themselves (age, work, village, nature), their friends (and, once you're friendly, who they don't get on with), what they make of you, and who's courting who in their village. Next: asking about someone else by name (what they think of them), and how two villagers are related.
     - Homes, moving out and newcomers (2026-12-18). An empty house in each village. At the turn of a season a grown child may move out into one, and a house long empty may draw newcomers from over the water (one person or a couple, a new surname), welcomed with a loaf from a neighbour; they age, work and can have a family like everyone else. Next: building a new house as a village project when there's none free, newcomers' own stories, a boat bringing them in.
     - Close bonds (2026-12-19). Close friends and your sweetheart cheer as you pass, greet you by their nature, miss you after a few days apart (and come looking for you), ask to do again what you did together, and see you off when you say goodbye; villagers recognize clothes another villager made you. Next: friends' quarrels with you and making up, a best friend, anniversaries.
     - Tastes, falling out and making up (2026-12-19). Each villager loves one thing to do with you and can't abide another (by nature, their own pick); what hurts them adds up to their being upset with you (cold hellos, no activities, the village hears), until you say sorry (forgiven at their nature's pace, sooner with a gift they like) or they let it go. Next: romance by nature (the slow and the bold, some who'd rather stay friends), jealousy, and making it up with a grand gesture.
     - Hearts and jealousy (2026-12-20). Each villager's heart goes its own way: steady, slow to warm, bold, or they'd rather stay friends with everyone; it sets when they'll say yes, whether they ask first, how soon they'd marry, and whether they court at all, you or each other. Your sweetheart is jealous of compliments, hugs and dances with others where they can see. Next: making it up with a grand gesture, rivals for the same villager, anniversaries.
     - Livelier faces (2026-12-20). Eyes that look at you while you talk (and when you're close in front), flicking about a face and glancing away by mood; irregular blinks; mouths that move while a line is new; bigger irises, shallow eye sockets (no dark ring), natural lips, a dark mouth with teeth when it opens, cheeks that lift with a smile. Next: more hair styles and clothing shapes, villagers looking at each other as they chat.
     - MakeHuman bodies, a prototype (2026-12-20, `PVC_HUMAN=1`): your character as a MakeHuman person (CC0 assets: base mesh and shape targets driven by your sliders, fitted clothes and shoes, mesh hair, brows and lashes, textured eyes and skin), traced as triangles in the character pass, standing. Then (stage 1): clothes tinted to your colors (logo prints painted out), an outfit for each top and bottom, a hat, hair greying with age, and every face and body slider driving MakeHuman's detail targets. Stage 2, animation (2026-12-20): posed every frame from the SDF figure's own animation (walking, sitting, work and its tools, carrying, the lantern, gestures, fists when gripping), expressions from the CC0 face units (smile, frown, open mouth and talking, wide or squinting eyes, brows, blinks) and the gaze; skinned and the BVH refitted on the GPU (about 0.2 ms a frame). Tops and bottoms are now separate (any top with any bottom), with pieces from the CC0 packs (a sweater, a camisole, jeans shorts, two skirts, a beanie-like cloche and a cap) and Hair 02's braid bun (CC-BY). Known then, since fixed: the upper teeth looked blue-grey in an open mouth (now a mouth cup and the tongue on the jaw), the hand's twist wasn't followed (now rolled to the figure's knuckle line, 2026-12-20), no beards (now the wardrobe's). Stage 3, villagers (2026-12-20): the nearest six (`PVC_HUMAN_NPCS`, up to 15) as MakeHuman people with their own looks, built on a worker thread (no hitch when someone comes near), posed together in one batch; about +0.3 ms a frame for six, +0.8 ms for fourteen, the render itself no dearer (their figures' voxel bakes go). Skin tints now use each texture's measured mean (a brown villager had come out orange). On by default (2026-12-20) when the data is fetched, for every villager drawn: everyone's body built ahead in the background (6 s for 42), +0.8 ms at the market (14 drawn) and 1.6 ms faster in a talk (no figure bakes up close). A cheaper body far off wasn't needed: a body's BVH costs less to trace than its figure's grid, and posing is about 0.055 ms a body. Every MakeHuman asset pack (2026-12-20): all 63 packs fetched (about 650 items, CC0 and CC-BY, credited in CREDITS.md), a wardrobe catalogue of 18 slots, the customizer's WEAR tab to pick any of them, beards and glasses on MakeHuman people, and villagers dressed from the catalogue (an unusual piece, horns or wings or a costume, about one in twenty; children sometimes take after a parent). Shape targets (2026-12-20): the packs' 67 targets in a FEATURES tab with a strength each (animal heads, ears and muzzles, noses, cheeks, a four-legged body for the player, arm and hand detail); villagers rarely. The mouth's inside (2026-12-20): a dark cup behind the teeth and the tongue lying on the lower jaw. Next: the hand's twist.
     - Softer skin and body types (2026-12-20). Skin shaded soft and warm (a wider normal on skin: no hard creases), freckles, blush and a beauty mark; six quick body types and a weight slider in the customizer; villagers come in all shapes.
     - Anniversaries (2026-12-20). Each year after your wedding your partner marks the day: a note the day before and on the day, and their greeting asks you to do something together; doing so (they'll say yes to anything but what they can't abide) or a present marks it, with thanks and a memory. Forget it and the next morning they're sad, a hurt that can tip into upset. Greetings change with the years married; the book shows the years and the day; village couples mention their own anniversaries. Next: a grand gesture to make up, rivals.
     - Shared memories (2026-12-18). Villagers remember what you did together (picnics, catch, songs, dances, a hug when it mattered, gifts worth keeping, a hand at work, favors, walks, weddings, matchmaking) and bring it up now and then once you're friendly; the villager book lists them. Next: close friends and partners leaning on them more (their own lines, seeking you out), anniversaries, villagers remembering moments among themselves.
     - Moods, faces and doing things together: done (2026-12-16). Each villager has a mood from their nature, their day and what you've done (happy, in high spirits, sad, cross, tired, unwell), shown on their face (smiles, frowns, knitted or raised brows, an open-mouthed laugh, drooping lids, the head hung) and beside their name. Talk choice 8: chat, joke, compliment, hug, dance, cheer up, ask how they are, tease; how it goes depends on friendship, mood, nature and repeats, and both of you act it out (gestures: wave, cheer, bow, hug, dance, shrug, laugh, clap, pat, nod, think). Friends wave hello; villagers laugh and shrug together, and dance at gatherings. Next, toward "sims meets minecraft": a wardrobe (clothes found, made and swapped, changed at home), and building on your own plot (not with blocks: made pieces, placed freely).
     - Activities, villagers among themselves, and coming to you: done (2026-12-16). A second page of things to do together: high five, a game of catch (a ball thrown between you), a song by the fire (friends join in), a picnic on a blanket (sharing something from your bag), and making peace between two who've fallen out. Villagers come over to you now and then with something in mind (chat, their joke, catch, a picnic on them, a song, a dance at a gathering, a hug when they're low): yes or no thanks. Emotes on Z (wave, cheer, dance, clap, laugh, bow, shrug, think), which villagers about answer or join. Villagers get on with each other well or badly (chance, the same village, their natures): friends seek each other out for a chat, which now and then ends in a quarrel (cross faces, jabbing fingers, gossip) until they make up; the villager book shows friends and quarrels. Next: introducing villagers to each other, romance (not chosen yet), a wardrobe, building.
     - The work through the seasons: done (2026-12-11). Sowing, hoeing, the harvest basket; the farmer splitting logs at the woodpile in winter; the keeper's leaf and snow heaps; the fishers' floats and ice holes; seasonal talk and gifts.
     - Animals: done (2026-12-15). Deer herds by the woods, foxes (out from late afternoon through the night) and rabbits in the meadows, most within a few hundred meters of the village. They graze and wander, lift their heads to watch you, and bolt when you come close (from further if you run); a herd runs together, rabbits zigzag. Simulated on the host, drawn as items; no cost in ordinary views, about 1.1 ms with a herd filling the screen. Next: birds, fish jumping in the lake, villagers remarking on the animals, tracks in the snow.
     - A second village: done (2026-12-16). Willowmere, a hamlet of six up the lake shore (a 450 m footpath from the end of the lamps), with its own walk grid, jobs, green, fire and gatherings; its people welcome you as a visitor from Oakhollow, and now and then an Oakhollow villager sends a present there. About 0.1-0.17 ms everywhere (its lights). Days out: done (2026-12-16): most days one villager from each village walks the shore road to the other's green for a few hours (along the road's points, jumping ahead where nobody can see), and says so when you talk to them. The light list is culled per frame: lights more than 230 m off or dark aren't sampled (0.1-0.25 ms back). Market day: done (2026-12-16): every seventh morning, at each village in turn, the workers of both set out stalls on its green and swap their goods for what you bring (two for what they like, or what you cooked, grew or made); the far village walks over for it. Next: Willowmere's own stories, its people coming to lantern night. More villages: done (2026-12-17): Heronwick, Brackenford and Ashcombe, seven people each, with paths found by `PVC_ROUTEFIND`; up to 64 villagers live on the island (the nearest 28 drawn).
     - More of the work to see: done (2026-12-16). The fisher out in their boat two mornings in three once it's built: they wade out to it, row out onto the open lake along a way found over the water (lake.hpp), fish over the stern, row back and carry the catch home; the jetty reaches the boat where the beach allows. The workers carry the day's work to their door (logs on the shoulder, a basket of vegetables, a string of fish), and their goods to the market. No cost in ordinary views. Next: boarding from the jetty when there is one, the fisher's catch on the racks, a second boat.
     - Out on the jetty: done (2026-12-15). Once it's built you and the villagers walk on the fisher's jetty (a deck in the collision world, game.hpp `Deck`); the fisher works at its end some mornings, and you can fish from it (big ones twice as often). Villagers can stand over water there now, which the boat would build on.
     - Seasons: done (2026-12-09). Four seasons of a week each: the grass, leaves, flowers and snow follow the year (six tints in `SkyState`, about 0.15 ms), what grows wild follows it too, and autumn ends with a harvest feast at tables by the fire, where a dish you bring is shared.
     - Your garden: done (2026-12-09). Three beds by your house; plant the season's crop, water it daily (rain helps), harvest after three watered days; cooks as vegetables, makes a present.
     - Winter: done (2026-12-09). Snow falls instead of rain, villagers wear winter clothes and scarves, the lake freezes at its edges, and midwinter night gathers the village at the fire for presents.
     - Fishing: done (2026-12-10). The fisher gives you their old rod once you're friendly; cast where you look, pull when the float dips (a big one now and then), through a hole in the ice in winter.
     - Footprints in the snow and the villagers' own lanterns: done (2026-12-13). Everyone walking on snow leaves prints, which fill in over a day and a half (faster while it snows); after dark the villagers carry lit lanterns, the four nearest as lights. (The player's own winter clothes: done, 2026-12-10; the work changing with the seasons: done, 2026-12-11.)
     - Furniture: done (2026-12-10). Chairs, tables and rugs made at the workbench, carried and put down anywhere in your house, picked up again to move them.
     - Guests: done (2026-12-13). A friend calling on you comes in after their hello and sits on one of your chairs (at your table if one is near) for two hours, then leaves; villagers can sit (character.hpp `sitAmt`).
     - A meal together: done (2026-12-14). You can sit on your chairs (E; Q picks a chair up). Sitting across the table from your guest, 1-5 serves a dish you cooked: a serving dish and two plates on the table (scene.hpp shape 34) are eaten over 40 s while you both sit, then the guest thanks you (`kFriendMeal`, 14). Guests remark on your furniture once they've sat down.
     - Decorating, more: more kinds (a lamp, a cupboard, curtains, a plant pot); colors to choose; two guests at once; an eating motion (hands to the mouth) during a meal.
     - A walk with a close friend: done (2026-12-14). Talk choice 6 at CLOSE FRIEND: they follow beside you at your pace (npc.hpp `setCompanion`), remark on places, passers-by, the view, weather, season and hour, now and then find you something growing wild, and go home when you send them, go indoors or it's dark (`kFriendWalk`).
     - The woodcutter's story: done (2026-12-14). "The signpost": walk out to a place to check the way, ask a neighbour for paint, brew herb tea while it dries; a signpost by the path near the green, its arms pointing to three of the island's places (scene.hpp shape 35).
     - Second stories: done (2026-12-15). A few days after the first, at FRIEND: the fisher's jetty, the farmer's bees, the keeper's well on the green, the retired villager's bird table and the woodcutter's carved bear (scene.hpp shapes 36-40). Story chapters that need something out of season now wait for it instead of being skipped.
     - Deeper friendships, more: a walk to somewhere the friend wants to show you; companions who sit with you on a bench.
     - Paging in the bag and the chest, if more kinds of things arrive (the number keys reach 9).
6. **Character detail, more**
   - Realistic SDF characters: done (2026-12-07). Real proportions, sculpted face (ellipsoids, sockets, lids), sex and age sliders, natural skin/hair/eye colors, everyday outfits.
   - Polished: painted brows, cleaner glasses, a tapered hairline, an A-line skirt.
   - Detail (2026-12-16): painted irises, lashes, hair strands and cloth (hems, seams, buttons, pockets) on exact hits; garment shapes (hems, cuffs, collars, a jacket, a dress, a straw hat) and fuller hair. Wardrobe: done (2026-12-16). Clothes you own, changed at a wardrobe at home; sewn from herbs (a straw hat from wildflowers), dyed with what grows (8 colors), and given by friends in their favorite color. Villagers remark on what's new and like their color on you. Hats have their own color.
   - More shape controls: done (2026-12-07). 9 body sliders (muscle, chest, waist, thighs, torso length, neck thickness and length, hands, feet) and 9 face sliders (eye tilt, lids, brow arch, forehead, cheekbones, nose bridge, width and tip, lips), saved by name and varied by `randomCharacter`. No frame cost.
   - Still to do: less mannequin-like faces (skin detail, eyes), smoother glasses arms.
   - Finer hands, more clothing, accessories, expressions.
7. **Imported skinned glTF characters (realistic look)**
   - Alongside the SDF characters, not replacing them: SDF for stylized or custom characters, skinned meshes for realistic ones.
   - **Loading:** glTF skins (joints, inverse bind matrices, JOINTS_0/WEIGHTS_0), animation clips (keyframes, interpolation), morph targets.
   - **Per frame:**
     - Evaluate the animation, on the host (a few hundred joints).
     - A GPU skinning kernel transforms the vertices, one work-item per vertex. That's massively parallel and suits the PVC well.
     - Refit our BVH: same topology, bounds recomputed bottom-up on the GPU.
     - Rebuild or refit the Embree geometry: `rtcCommitGeometry` on updated vertex buffers. Embree's BVH build runs on the CPU, so measure it, and keep characters in their own geometry/instance so the static world isn't rebuilt.
     - Re-bake the collision SDF only if needed; a capsule proxy is usually enough for characters.
   - **Customization:**
     - Swap mesh parts (hair, clothes) and blend morph targets (face and body shape).
     - Tint materials.
     - What's possible depends on how the art was made.
   - **Assets needed:** rigged, animated characters (made in Blender, or free sources such as Mixamo-rigged models), exported as glTF.
   - **Watch for:** the characters' motion vectors are rigid (body position and facing). Skinned meshes would want per-vertex motion.
8. **Scenes, next steps**
   - Embree instancing, so model copies don't duplicate triangles.
   - Moving models.
   - An in-game placement/editor mode that writes the scene file.
9. **Bigger worlds**
   - Stream heightfield tiles around the player (a clipmap) instead of one fixed 2 km grid. The bake is fast enough (about 50 ms for 16M samples) to regenerate tiles on the fly.
   - Caves and overhangs: a sparse 3D SDF brick layer on top of the heightfield.
   - More tree species.
10. **More GPUs (future hardware)**
   - The user owns a Max 1550 (OAM module: 128 Xe cores, 128 GB HBM2e, up to about 600 W, passively cooled). Not installed yet: it needs an OAM-to-PCIe carrier, power and cooling. A second Max 1100 with an Xe Link bridge is the other option.
   - First step, either way: a device-selection option (which Level Zero device renders), so the current single-device renderer can run and be measured on the new card. The 1550 shows up as two devices (one per stack) in the driver's default flat mode.
   - Split-frame path tracing: every device traces interleaved tiles of each frame with its own copy of the world (terrain, bakes, BVH, per-frame `gWorld`); one device gathers the halves and runs denoise, upscale and post. A half frame is a few MB, fine over PCIe; Xe Link (or the 1550's stack link) matters once more is exchanged (denoiser halos per pass, shared NPC bakes). Expect about 1.7-1.9x on the path-tracing stages; alternate-frame rendering would break the temporal history.
   - A device of its own for the rest: the language model (much faster than the CPU's ~1 s a line, and room for a bigger model), NPC bakes, the walk grid and path searches.

## Known limitations and ideas

**Characters**
- No skinned or animated glTF meshes yet (see Next #6).

**Assets**
- No Draco/meshopt or KTX2/WebP, and no `KHR_texture_transform`.
- BLEND is a 50% cutout, not real transparency (that would need stochastic or ordered continuation rays).

**Rendering**
- One sun, no sky model.
- Emissive *mesh* materials (e.g. the Lantern model's glass) light the scene only through path hits, so they are noisy; SDF lights (orbs, lamps) are sampled.
- Lamp posts don't cast shadows or collide.
- The denoiser may ghost slightly on fast-moving lighting (a moving shadow on still ground keeps its history). Not seen in tests so far.

**Upscaling**
- Ideas:
  - Motion vectors for the other moving things (orbs bobbing, lanterns rising): tried, not needed (FINDINGS.md, "Character ghosting and motion vectors").
  - Dynamic render scale to hold a target frame rate.

**Performance**
- The character costs about 3 ms at 720p in third person. Options: per-limb sub-grids, or a coarser grid for shadow rays.
- Baked props cost about 0.5 ms each; a shared sparse brick atlas could cut that.
- Possible: run the mesh and SDF kernels concurrently (different queues) to overlap memory-bound and ALU-bound work.
- The GPU was busy about 86% of the frame (1080p village view, 2026-12-09). Done: the NPC walk is pipelined, 16.06 → 15.24 ms wall in the village view (94% busy). Left: the player's tick waits 0.5 ms behind the render in game mode; pipelining it too gave 19.62 → 19.13 ms but adds a frame of movement latency and a camera that lags mouse turns, so it wasn't kept (it would need the third-person camera recomputed on the host from the current yaw).

**Customizer**
- Ideas: more hair styles, clothing pieces (hats, jackets as extra primitives), free color pickers (HSV) beside the palettes, several save slots, studio lighting/backdrop for the preview.

**Game**
- The bobbing and orbiting spheres push the player around; they could be made kinematic platforms instead.
