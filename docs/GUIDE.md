# Player and modder guide

Everything about running and playing the game, its options, building scenes, importing
models and the village systems. The overview with pictures is the [README](../README.md);
how it works inside is in [ARCHITECTURE.md](ARCHITECTURE.md).

## Run it

```bash
./play.sh              # builds if needed (about a minute), then starts, path traced, 1280x720
./play.sh 960 720      # choose the window size (width height)
./play.sh open         # the open world: a 2 km island (any size works too: ./play.sh open 1760 940)
```

**People:** run `tools/get_makehuman.sh` once (it fetches MakeHuman's free CC0 and CC-BY data, about 1 GB
to fetch and 2 GB on disk, into `third_party/`) and you and every villager are drawn as MakeHuman people. Without it,
or with `PVC_HUMAN=0`, people are the game's own rounded figures.

`play.sh` is `./build.sh` plus `PVC_MODE=pt ./pvcgame [width height]`. You
can also run those yourself after `source /opt/intel/oneapi/setvars.sh`.

Pick a window that fits your screen (the title bar needs some room too).

**Temporal upscaling** is on automatically for windows above about 1.3 megapixels:
- The path tracer renders at 67% of the window's width and height. The upscaler rebuilds full resolution over several frames from sub-pixel-jittered samples, then sharpens lightly.
- Standing still it looks nearly identical to native and smooths jagged edges, at about half the cost. While the camera moves, fine detail (grass, roof tiles, faces) goes soft and smudgy.
- **Settings** (in the title and pause menus; W/S choose a row, A/D change it). Each choice says what it gains and costs. All are kept in `saves/settings.txt` (test runs with `PVC_DUMP` ignore that file unless `PVC_SETTINGS` names one).
  - **Render resolution:** 50%, 67% or 80% with upscaling, or 100% (no upscaling), with how many pixels it traces and how fast play just ran. Applies at once (`PVC_AUTOSCALE=n` picks the next choice on frame n).
  - **Game resolution:** 1280x720, 1600x900, 1920x1080, 2560x1440, or fit the screen (its own size). Applies the next time you start the game. A size on the command line (`./play.sh open 1600 850`) wins over it; start without one to use the setting.
  - **Display:** windowed or fullscreen, at once. Either way the picture scales to fit the window, its shape kept (black bars where the shapes differ), so you can resize the window freely. On a remote desktop the displayed frame rate drops with the window's size (FINDINGS.md "Display path").
  - **Interface** (for every game, in settings.txt): **Text size** (small, normal, large, larger; never bigger than the settings panel fits the window, so in a small window large stays normal), **Message time** (how long messages stay: short, normal, long, very long), **Key hints** (the keys along the bottom, on or off), **Minimal HUD** (just the picture: no goal line, clock, compass, markers or bag; talking, menus and messages still show), **Talking villagers** (the language model on or off, at once; on, a reply takes 2 seconds or so and uses the CPU while it thinks; it needs the model, see "Talking villagers" below; `PVC_LLM`, when set, wins for that run), **Autosave** (off, each morning as before, or every 5, 10 or 20 minutes of play, saying "Saved"), **Your body** (your own MakeHuman look, or a rigged glTF character: see "Your own character" below), **Villagers' bodies** (none, a few, half or all of the villagers drawn as the glTF characters in the folders).
  - **Controls** (for every game, in settings.txt): **Mouse sensitivity** (seven steps from very slow to very fast), **Invert Y** (drag up to look down), **Field of view** (55 to 95 degrees top to bottom; the usual is 67, and a wider view costs no more to draw), and a row for each action you can rebind: move forward, back, left and right, run, jump, charms and diving, talk, pick up, use what you hold, fly, camera view, your character, your book, emotes and magic. Choose a row, press Enter (or A, D), then the key you want: Esc keeps the old one, Backspace puts back the usual one. A key another action uses swaps with it (the page says which moved where). Fixed shortcuts (the number keys, F-keys, the time, weather, a new game and the display keys) can't be used. The hints on screen and the Controls list show your keys (all four arrows for moving show as ARROWS); the game menu keeps its own keys (W S, A D, Enter, Esc). **Reset all keys** puts every key back.
  - The screen has pages: TAB (or Q and R, or a click) moves between them. **Display** holds the three above, **Controls** the mouse and keys and **Interface** the screen and saving, all kept for every game. The other four pages are **this game's options**, kept with each save (not in settings.txt) and set from the pause menu's Settings, so one game can be cozy and another not:
    - **Pace:** **Day length** (10, 20, 40 minutes or an hour of play a day; `PVC_DAY_MINUTES` overrides it), **Friendship pace** (slow: half the friendship you'd gain; fast: double; losses as they are), **Villagers' requests** (rarely, normal, often: how often villagers need things and come to you).
    - **Life:** **Romance** (on; not for me: nobody courts you and you can't court, though villagers still do and a sweetheart you have stays; off: no new couples at all), **Babies and newcomers** (off: no babies born in the village and no newcomers; your own family still can), **Illness** (off: nobody falls ill, your partner neither), **Elders** (pass on or live on) and **You age** (no, or a year a season from the age you set). The last two used to be in the customizer.
    - **Play style:** **Wolf attacks** on or off (off: wolves never come for you), **Magic**, daily power or unlimited (unlimited: spells and enchanting need no power), and **Drama** on or off (off: no arguing or shoving, no rivals, no rival in love, and nobody leaves you for being unhappy; falling out with you, jealousy and a neglected sweetheart ending it still happen). **Creative mode** (on: building, crafting, cooking, brewing, sewing, dyeing, forging and village projects cost nothing, every recipe, brew and invention is known, and the bag holds 99 of each) and **Orb hunt** (off: the orbs still glow at night, but there's no count on screen, no compass ticks, no orb errands and no win; orbs you pick up still count). **Supplies**, gathered or unlimited (unlimited: every kind of item is in your bag, 20 of each, and it's topped up as you use or give it), and **Learning**, as you go or all known (all known: every spell, brew, enchantment and invention is known and your magic is awake from the start).
    - **Challenge:** **Things wear out** (a tool or piece of gear that helps stops helping after a week of carrying it, and the morning news says so; M at your workbench mends them all, 2 firewood each; an invention wears out after 25 uses, and E mends it for 2 firewood), **Food spoils** (fish and meat keep 2 days in the bag, flowers, berries and dishes 3, mushrooms 4, vegetables 6, a pumpkin 12, and twice as long in the chest; past that, half the stack goes off), **Friends drift** (friends you stay away from miss you a day sooner and drift twice as fast; best friends and housemates still don't), **Winter wolves** (in winter wolves come out from 5 pm until 7:30 am, hunt 25 m nearer the village, and notice you from 40% further; Wolf attacks must be on).
- Press U to compare with native.
- `PVC_RENDER_SCALE` overrides the setting: `0.5` is faster, `1` turns upscaling off.

| Window | Native | Upscaled 0.67 (default) | Upscaled 0.5 |
|---|---|---|---|
| `1280 720` | 101 fps | (native by default) | |
| `1760 940` (fits a 1920x995 screen) | 67 fps | 107 fps | 136 fps |
| `1920 1080` | 55 fps | 94 fps | 123 fps |
| `2560 1440` | 33 fps | 61 fps | 88 fps |
| `3840 2160` | 15 fps | 28 fps | 43 fps |

## The open world

`./play.sh open` loads [assets/open.txt](../assets/open.txt): a procedural 2 km island with meadows, forests, lakes, beaches and snowy mountains, generated on the GPU at startup (about 50 ms).
- **Day and night:** a full day takes 12 real minutes. The sky is a physically based atmosphere, so you get sunrise and sunset colors, a moon, and stars at night.
- **Goals:** a life goal of your choosing (see "Life goals" below). The 25 orbs, spread over about 160x160 m in front of the start, are one of them (Explorer).
- **Speed:** depends on the view: in the game view on the village green about 68 fps at 1280x720, 74 at 1760x940 and 65 at 1920x1080 (both upscaled); by the lake 105, 110 and 99.
- **Villages:** five. Oakhollow, the green beside the start; Willowmere, a hamlet up the lake shore 360 m north-east (the footpath from the end of the lamps follows the shore there, about 450 m); Heronwick, on the sands north of Willowmere (a path on from Willowmere, about 290 m); Brackenford, on the far shore 460 m south, over the hills (a path from the start of the lamps, about 740 m); and Ashcombe, in a green valley 600 m east (a path off the Willowmere road at the bay, about 470 m). Each has its green, fire, lamps, houses and people (37 grown villagers in all, and their children), and its place on the compass. Most days someone from each village walks to another's green for a few hours from mid-morning (they'll tell you where they're from). Every seventh morning is market day: every other one at Oakhollow, and between them at the other villages in turn.
- **Seed:** change `terrain 7` in the file for a different island.

## Controls

The usual keys; Settings, the Controls page, changes them (and the mouse and field of view).

| Key | Action |
|---|---|
| W A S D | walk (the character turns to face where it goes) |
| Mouse drag | orbit the camera (look around, in first person) |
| Space | jump (in fly mode: up) |
| C | down (fly mode) |
| Shift | run (open world); fly fast (40 m/s) in fly mode |
| F | fly mode on/off |
| V | third / first person |
| Tab | character customizer (game pauses) |
| K | random new look for the character |
| R | new game: all orbs back, timer and discoveries reset (not in the open world, which has the game menu's New game) |
| J | the villager book: your errands and everyone you've met down the left, the one chosen in full on the right (W/S or the arrows choose, E follows the one chosen on the compass, Q changes the order, J closes); A/D turn to your life goals (W/S choose, E pursues the one chosen) |
| Q | beside a piece of furniture or a yard piece you made: pick it up (the only way to pick up a chair or garden bench, since E sits on it) |
| E | talk to the villager in front of you (again: any news); beside the fire or your stove: recipes; at home: sleep in the bed, open the chest, work at the bench, your shelf, your wardrobe, sit on a chair or garden bench you made (E again, or a move key: stand up), pick up a table, rug or yard piece you made (carrying one: put it down); at a garden bed: plant, water, harvest; with the fisher's rod, looking at the water from the shore: fish, and pull when the float dips; a dog or cat in front of you (nothing else in reach): what you can do with it (see "Pets" below) |
| 1-5, 8 | while talking: 1 what did you need, 2 any news, 3 what do you like, 4 give a gift (then 1-9 give that bag slot, 0 the next page of the bag; E back), 5 goodbye, 8 do something together (then 1-8 choose, 9 the other page; E back); when a villager has come over to ask you something: 1 yes, 2 no thanks |
| Z | emote: then 1 wave, 2 cheer, 3 dance, 4 clap, 5 laugh, 6 bow, 7 shrug, 8 think; 9 more: 1 blow a kiss, 2 beckon over, 3 nod, 4 shake a fist, 5 sing (Z again closes). Villagers nearby look over; those who know you answer it or join in |
| I | use what's in your hands (MakeHuman people): a hammer hammers away, a guitar or microphone plays a tune that villagers nearby dance to (at your party too), a sceptre opens your spells, a stethoscope, head mirror or plague mask tends whoever you're by, a bow shoots the deer or rabbit you're looking at, a blade, war hammer or claws drives wolves off. Worn and carried items help too: see "Items that do things" below |
| 1-9 | near a villager (not talking): give that bag slot (0 turns the bag's page when it holds more than 9 kinds); recipes open: cook; workbench open: make (5-7: furniture; 0 turns to the yard's page, where 1-6 make yard pieces, then to the inventions, 1-2); H at the workbench: design your home (W/S, A/D, Q/E, Enter, Esc); shelf open: put up or take down; chest open: put one of that bag slot in (Shift+1-9: take one of that chest slot out); a pet's menu open: 1 pet, 2 feed, 3 play, 4 stay / come along, 5 go home, 6 its looks, 7 its name |
| F3 | frame-time graph (last 120 frames; lines at 60 and 30 fps) |
| F5 / F9 | save / load the game (it is also saved when you quit, when you sleep, and each morning or as often as Settings, Interface, Autosave says) |
| P | path tracing / fast raymarch preview |
| N | denoiser on/off |
| U | temporal upscaling on/off (compare with native) |
| X | post effects on/off: bloom, auto exposure, color grading |
| [ / ] | open world: time of day back / forward half an hour |
| L | open world: stop / restart the day cycle |
| G | open world: weather: clear, fair, cloudy, overcast with rain (changes over about 20 s; each morning brings a new day's) |
| B | mesh ray tracing: Embree hardware RT / our own BVH |
| O | path tracer: wavefront / legacy megakernel |
| T | pause/resume animation (paused + denoiser = converges to a clean image) |
| = / - | more / fewer samples per pixel (default 1) |
| Esc | the open world: closes what's open (the customizer, the book, a menu), else pauses with the game menu (below); elsewhere: quit (saves the game) |

**HUD:** your life goal's next step top left (in the open world; the orb count and timer elsewhere), controls bottom left. The compass at the top shows the half circle ahead: N/E/S/W, green ticks for orbs still out there (the nearest one larger, with its distance below), and squares for points of interest (grey, yellow once discovered). Face one to see its name and distance. Walk within 12 m of one to discover it. Elsewhere than the open world, saves go to `saves/game_<scene>.txt` (delete it to start over).

**The game menu (open world):** the game starts at a title screen over the village green:
- **Continue** plays your most recent save (its name, season and day are shown under it).
- **New game** asks your name (villagers use it: you tell them at your first hello, "Nice to meet you, Ada", and after that it comes up in about three hellos in five; the language model is told it too), then opens the customizer to make your character. Tab (or Esc) when you're done starts the game, and it is saved at once.
- **Load game** lists your saves, the latest first, with the season, day and time in each, and when you last played it. W/S or the mouse choose, Enter loads, Del (or X) deletes after asking (Y deletes, N keeps it).
- **Controls** lists the keys. **Quit** ends the game.

Esc in play pauses the world with Resume, Save, Your name (change what villagers call you), Load game, Controls, Main menu (saves, then back to the title) and Quit (saves). Loading a save that has no name yet (one from before names, like "Your first game") asks for one first; Esc plays on without. The game also saves itself each morning, when you sleep and when you quit.

Each save is a folder, `saves/<world>/<name>-<n>/` (for the island, `saves/open/`): `game.txt` (the world), `character.txt` (your look) and `game.txt.portraits` (the villagers' faces). The first time the menu runs, a save from before it (`saves/game_open.txt` and `saves/character.txt`) is copied in as "Your first game"; the old files are left where they were.

**Character customizer (Tab):**
Ten tabs, in three rows: the body by area (BODY, HEAD, EYES, NOSE+LIP, TORSO, ARMS, LEGS), then LOOKS, CLOTHES and FEATURES. On MakeHuman people the sliders reach about half as far again as MakeHuman's own (its detail targets carried on past their ends); the simple figures keep to the ranges they were made for.
- **BODY:** six quick body types at the top (SLIM, AVERAGE, FIT, CURVY, HEAVY, STOCKY: each sets build, weight, muscle, shoulders, chest, waist, belly, hips, thighs and neck, and you can fine-tune from there); then sex (male to female), age, height, build, weight (fuller all over: body, belly, limbs, neck, cheeks and a soft chin) and muscle.
- **HEAD:** size, SHAPE (round to square), forehead height, cheekbones, CHEEKS (hollow to full), jaw, chin, CHIN LENGTH, ears, EARS OUT (flat to sticking out), EAR TIPS (pointed), neck thickness and length; facial hair (mustache, beard, goatee: on MakeHuman people, a moustache, a full beard and a faun's goatee from the packs).
- **EYES:** size, spacing, height, tilt, lids (hooded to wide), BAGS, eye color; brow thickness (sparse and pale to thick and dark), arch and height.
- **NOSE+LIP:** nose size, bridge (flat to aquiline), width, tip (down to upturned), NOSTRILS (narrow to flared); mouth width, lip fullness, CUPID BOW, smile (or frown).
- **TORSO:** shoulders, torso length, V taper (straight to a broad back over a narrow waist), BACK (back muscles), bust or chest size, and on a female body the bust's own: LIFT (low and soft to high and firm, whatever the size), SPACING (close to wide set), SET HIGH (low to high on the chest), SHAPE (round to pointed) and FULL ABOVE (fuller below to fuller above); then pectorals, waist and belly. On MakeHuman people these are MakeHuman's own breast firmness and detail targets; the simple figures show lift, set and spacing. Villagers vary in all of them (a bust's lift goes its own way, not by its size, a little lower with age).
- **ARMS:** length, upper arms, FOREARMS, hands, FINGERS (short to long).
- **LEGS:** length, hips, SEAT (the buttocks, on top of the thighs' share), thighs, KNEES (bowed to knock-kneed), calves, ANKLES, feet.
- The camera zooms in on the face for HEAD, EYES, NOSE+LIP and LOOKS. Every body stands on its soles, however short its legs or small its feet.
- **LOOKS:** skin tone, freckles (none to a full spread over nose and cheeks), blush (pale to rosy cheeks), and a beauty mark (cheek, lip or chin); hair: 8 styles (none, short, long, bun, ponytail, afro, mohawk, buzz) and color; hats (beanie, cap, straw); glasses (round, shades); an accent color for hats, frames and hoodie strings.
- **CLOTHES:** top (tee, button-up long sleeves, tank, hoodie, jacket over a shirt in the accent color), bottom (trousers, shorts, skirt, dress: a long skirt in the top's color), shoes (sneakers, boots, barefoot), each with its color.
- **Items from MakeHuman's asset packs** (MakeHuman people; about 650): each in its place, a row with `<` and `>` to step through them and the name to click back to BASIC (the choice above it) or NONE. A `MORE` row sits under the basic choice it adds to: beards on HEAD; brow styles and lashes on EYES; skins, hair, glasses and nails on LOOKS; on CLOTHES, its MORE CLOTHES page (beside YOUR CLOTHES, or BASIC) holds tops, bottoms, a whole outfit (over top and bottom), shoes, hats, masks, gloves, something carried, an extra (a bag, an apron) and underwear, with COLORS: YOUR COLORS tints them to the shirt, trousers, shoe and hat colors, AS MADE keeps their own colors and prints. A hat or shoes show when you have a hat or shoes on (they're how those look). Items are saved by name. Villagers wear these too: everyday pieces fairly often, and about one in twenty something unusual (horns, wings, a tail, a costume, an odd skin); children sometimes take after a parent's. The heaviest items (over 20k triangles) are yours only, as are firearms, underwear and nude skins.
- **FEATURES** (MakeHuman people): HORNS, WINGS and a TAIL (each its own row, so you can wear all three; they move as one piece with the body, not bending with the legs; the camera stands back for wings and tails); then the packs' shape targets, each with an AMOUNT slider: HEAD (an animal's head or a faun's face: bear, cat, fox, lion, wolf, cow, rabbit...), EARS (cat, rabbit, dog or dropped ears, or a person's flap and shape), NOSE (a piggy nose, or a bulbous, Greek, wider or upturned one and nostril shapes), MOUTH (a feline, canine or reptile muzzle, a shark's mouth), CHEEKS (chipmunk, chubby, jowls, sunken), BODY (a four-legged animal's body: yours only, the walk is still a person's), ARMS and HANDS (muscle and knuckle detail). Villagers have a person's small differences now and then and, about one in fifty, something of an animal (ears most often); children sometimes take after a parent.
- **Items that do things.** What a piece is good for shows under its row in blue. A hammer: lending a hand and work at the village project go quicker. A handbag, shopping bag, sling purse or suitcase: the bag holds 12 of each instead of 9. An apron or a chef's hat: an extra dish every other time you cook. Gloves: now and then you pick two. A fishing hat: fish bite sooner. A magic sceptre: the dearer spells cost one less. A wizard's or witch's hat: one more spell a day. A hat counts only while you have a hat on. A tennis racket: talk to a friend and choose PLAY TENNIS (a game of catch, further apart). A stethoscope, head mirror or plague doctor's mask: I by a villager sees to them, and cures the unwell without herbs (a favor done, and they remember it). Everyone swims in deep water (slower, head above the surface). Goggles (or the diving rig) take you under: C dives, SPACE rises, and you hang where you stop. Goggles last a breath, about 30 seconds (AIR in the hint bar), then up you come; the rig has no limit. Down on the lake bed, E searches the silt, once a day for each spot: a pearl now and then (five a day at most), sometimes a stone. A pearl is a gift everyone treasures. A bow (I): shoots along your view, up to about 38 m, at a deer (2 meat and a hide) or a rabbit (meat). The herd runs, and the animal comes back to its home later, out of your sight. A sword, dagger, stick, war hammer or claws (I): drives off any wolves within about 14 m (the whole pack runs and stays away a good while), or takes a deer or rabbit within arm's reach (they rarely let you that close). Meat cooks into venison stew (meat, vegetables, herbs) or a roast (meat, firewood); the recipes show once you've hunted. Guns are for looks.
- **Wolves.** Packs of two or three live deep in the woods and come out at night (about 20:30 to 5:30). Out in the wilds at night they come for you: the pack circles ("Wolves are circling you"), closing in, and after a while one lunges. If it reaches you it snatches food from your bag (meat first, then fish, then a dish) and the pack slinks off. They never come within about 70 m of a house, so the village and your home are safe, and so are flying and swimming. Running for the village, or I with a blade, sends them off. The forest spirit's friend, walking, is left alone (the same calm that keeps the animals from running).

In the open world, clothes are things you own (see "Your wardrobe" below): the CLOTHES tab lists them and the LOOKS tab has no hat row. You change at your wardrobe at home; opened with Tab anywhere else, the tab shows what you own but you can't change.

The character blinks, and walks, jumps and swings its arms in the game. In the character screen it looks out at you.
- **Preview:** drag outside the panel to turn the character.
- **RANDOM:** a random look across all options (K does the same in the game).
- **Saving:** SAVE writes `saves/character.txt`, and DONE saves and returns to the game. The saved character loads automatically at startup. The file is plain text, so you can edit it by hand.

**Goal:** collect all 25 glowing orbs. The timer stops when you have them all; press R to play again. In the open world this is one of the life goals.

**Life goals (open world).** Press J, then D, to choose what to make of your life here. Each goal has five milestones, done in order; the top line shows your chosen goal's next one, with how far along you are. Progress counts for every goal, whichever you're pursuing, and you can switch any time (E on the goals page).
- **Friend to all:** be friendly with 3 villagers, friends with 2, help two who've quarreled make peace, make a friend in another village, close friends with 3.
- **Homemaker:** get a house, make and place 2 pieces of furniture, put 3 things on show, have a friend call on you, share a meal at your table.
- **Cook:** cook a dish, give one as a gift, cook 10, cook every recipe, bring a dish to the harvest feast.
- **Naturalist:** gather 4 kinds of wild plants, catch a fish, harvest your garden, catch 10 fish, catch fish in every season.
- **Tailor:** sew something, dye something, wear something a friend made you, own 10 pieces of clothing, dye with every color.
- **Explorer:** find 5 orbs, discover 5 places, meet someone from another village, find 15 orbs, find every orb.
- **Builder:** hear about the bridge, see its posts put in, lend a hand at it, see its deck laid, finish it (see "The village project" below).
- **Homesteader:** build something for your yard, light a lamp post, have a villager admire your yard, put up 8 fences or gates, make your yard 15 pieces (see "Your yard" below).
- **Animal friend:** take in a stray, feed your pet on 3 days, play with it 5 times, introduce it to 4 villagers, make it overjoyed (see "Pets" below).
- **Matchmaker:** talk to every member of a family (of 3 or more), hear someone's secret, help someone ask their sweetheart out, see your matchmaking come good (a yes), go to a wedding (see "Families and sweethearts" below).

Each milestone puts a reward in your bag (shown on the goals page), announced at the top of the screen. When you finish a goal, friends talk about it the next time you meet. Loading an older save marks the milestones you've already reached, without rewards.

The window title shows render fps and display fps.

## Options (environment variables)

Set them in front of the command, e.g. `PVC_MODEL=assets/DamagedHelmet.glb ./play.sh`.

| Variable | Default | Meaning |
|---|---|---|
| `PVC_MODE` | `rm` (`pt` in play.sh) | `rm` raymarch preview, `pt` wavefront path tracer, `ptmega` legacy megakernel path tracer |
| `PVC_SCENE` | `assets/scene.txt` | scene file to load (see "Building a scene") |
| `PVC_MODEL` | none | load just this one model (old setup: hovering in front + 5 baked copies), ignoring the scene file; `none` = no models |
| `PVC_MODEL_SIZE` | `2.6` | with `PVC_MODEL`: the model's largest dimension, in meters |
| `PVC_MODEL_YAW` | `180` for glTF, else `0` | with `PVC_MODEL`: rotation in degrees |
| `PVC_KNOT_DETAIL` | off | benchmark: the old knot setup with k² times the triangles (8 gives about 4M) |
| `PVC_BAKE` | `128` | SDF bake resolution per model; `0` turns baking off (no props, no model collision) |
| `PVC_MESH_BACKEND` | `embree` | `bvh` starts on our own BVH instead of hardware RT |
| `PVC_DENOISE` | `1` | `0` starts with the denoiser off |
| `PVC_RENDER_SCALE` | the Settings choice, else `0.67` above ~1.3 Mpixels, else `1` | internal render resolution as a fraction of the window (0.4–1); below 1 turns on temporal upscaling |
| `PVC_AUTOTURN` | off | test: the camera turns at this many radians a second, to see noise in motion (paused test images average many frames and hide it) |
| `PVC_SHOWHIST` | off | test: the denoiser shows each pixel's history instead of the image (red none, green full) |
| `PVC_MAXHIST`, `PVC_UPHIST` | `12` | test: frames the denoiser and the upscaler average while the game runs (paused: 64 and 32) |
| `PVC_MOTION` | `1` | `0`: no motion vectors for characters (their history from where the body is now) |
| `PVC_GRASSUP` | `1` | `0`: the denoiser's history test uses each grass blade's own normal (history lost on every camera move) |
| `PVC_WINDOW` | off | test: `WxH` opens the window at another size than the game's (the picture scales to fit) |
| `PVC_SETROW` | off | test: with `PVC_MENU=settings`, the row selected on the page; `PVC_SETTAB=n` picks the page (0 Display, 1 Controls, 2 Interface, 3 Pace, 4 Life, 5 Play style, 6 Challenge); `PVC_SETTINGS=file` reads and writes that settings file instead of saves/settings.txt (test runs otherwise use none); `PVC_INGAME=1` shows it as from a game (this save's options) |
| `PVC_RESTIR` | `0` | `1`: temporal light reuse (ReSTIR DI) on camera hits; off by default (measured little gain at night, a slight brightening) |
| `PVC_RESTIR_M` | `10` | with `PVC_RESTIR=1`: how many frames a pixel's light reservoir can stand for |
| `PVC_RESTIR_DEBUG` | off | test: print the reservoirs' frame counts and what they hold each frame |
| `PVC_RAWOUT` | off | test: show each frame's samples unfiltered (the denoiser still runs; for noise measurements) |
| `PVC_VCLIP` | `0` | upscaler variance clipping width (e.g. `1.25`); off by default (no less flicker, softer) |
| `PVC_GI` | `probe0` in the open world | bounce light from a grid of light probes instead of tracing diffuse bounces (faster in the woods and by buildings, see FINDINGS); `off` traces every bounce as before; `probe1` takes the probes' light only from the second bounce on (slower) |
| `PVC_GAME` | `1` | `0`: no game, free-flying camera (used for benchmarks) |
| `PVC_SPP` | `1` | samples per pixel per frame |
| `PVC_PAUSE` | off | `1` starts with animation paused |
| `PVC_VSYNC` | off | `1` caps the display to the monitor refresh rate |
| `PVC_PRESENT` | Vulkan | `x11` uses the old, slower XPutImage display path |
| `PVC_PROFILE` | off | prints GPU time per frame and per pipeline stage every 120 frames |
| `PVC_DUMP` | off | file name: after `PVC_DUMP_AFTER` seconds (default 3), save the frame as a .ppm and quit. Keyboard and mouse are ignored in this mode, so test images are repeatable |
| `PVC_DUMP_FRAMES` | off | with `PVC_DUMP`: save after this many frames instead, with a fixed 1/30 s time step (repeatable) |
| `PVC_BEAUTY` | off | number of frames: accumulate that many at native resolution (no denoiser, paused) and save `beauty.ppm` (or `PVC_DUMP`) |
| `PVC_GRAPH` | off | `1` starts with the frame-time graph on (F3) |
| `PVC_DUMP_INPUT` | off | test aid: `PVC_DUMP` runs take keyboard and mouse after all, for scripted input (`tests/xinput.cpp`) |
| `PVC_TRACE` | off | test aid: print the player's position and the camera every frame |
| `PVC_TICK_EARLY` | `1` | `0`: queue the game step after the whole frame (the old order, for A/B timing) |
| `PVC_BOUNCE_RANGE`, `PVC_BOUNCE_STEPS` | `60`, `64` | open world: how far and how many steps bounce rays march (references for image tests: `300`, `128`) |
| `PVC_PRIMARY_RANGE`, `PVC_SHADOW_RANGE`, `PVC_SHADOW_STEPS` | `4000`, `400`, `160` | open world: how far camera rays and shadow rays march, and shadow rays' steps (experiments; a far-shadow reference: `PVC_MAP_NEAR=0 PVC_FARSHADOW=0 PVC_SHADOW_RANGE=1500 PVC_SHADOW_STEPS=800`) |
| `PVC_MAP_NEAR` | `20` | open world: sun and moon shadow rays from camera hits march this many meters, the sun shadow maps answer beyond (`0`: march all the way) |
| `PVC_FARSHADOW` | `1` | open world: `0` turns off the far sun shadow map (1.2 km, baked over 32 frames) |
| `PVC_MATSORT` | off | `1` sorts rays by material before shading (an experiment: slower, see FINDINGS) |
| `PVC_LLM` | the setting | `0`: villagers use their written lines instead of the language model; `1`: the model (if built and found). Unset: Settings, Interface, Talking villagers decides |
| `PVC_LLM_MODEL` | `third_party/models/bonsai-8b/Bonsai-8B-Q1_0.gguf` | dialogue model file (any llama.cpp GGUF in the same chat format) |
| `PVC_LLM_THREADS` | `24` | CPU threads for the dialogue model |
| `PVC_LLM_WAIT` | `5` | seconds to wait for the model's reply before the written line (a bigger model needs longer) |
| `PVC_LLM_TOKLOG` | off | print prompt sizes, cache snapshots and every generated token to stderr (test aid) |
| `PVC_NPCLOG` | off | `1`: print every villager's routine (phase, house, position, target, distance from their door, ill, visiting) every 2 s of game time |
| `PVC_AUTOGIVE` | off | `n` with `PVC_AUTOTALK`: give bag slot n (1-9) after the first line (test aid) |
| `PVC_AUTOASK` | off | `n` with `PVC_AUTOTALK`: choose n (1-7) after the first line (test aid) |
| `PVC_AUTOSWAP` | off | `n` with `PVC_AUTOASK=6` or `7` at a stall: then swap bag slot n (test aid) |
| `PVC_AUTOSOCIAL` | off | `n` with `PVC_AUTOTALK`: after the first line, do something together (1-56: the social act + 1, every page of the menu in order; test aid) |
| `PVC_SOCMENU` | unset | test aid: with `PVC_AUTOTALK`, open the social menu at page n (1: the first) |
| `PVC_LIFEASK` | unset | test aid: with `PVC_APPROACH`, they come with this (0 advice, 1 supper, 2 a birthday party, 3 best friend, 4 godparent, 5 a question, ... 10 a secret, 11 a favour, 13 their party, 14 comfort when you're mourning) when they can |
| `PVC_QUESTION` | unset | test aid: with `PVC_LIFEASK=5`, the question (0 where you came from, 1 your season, 2 your hopes, 3 cats or dogs, 4 the spirits, 5 what you make of someone) |
| `PVC_SOCTOPIC` | off | `n` with `PVC_AUTOSOCIAL` on a compliment or a tease: the topic (1 looks, 2 cooking, 3 work, 4 magic; test aid) |
| `PVC_EMOTEPAGE` | off | `1` with `PVC_AUTOTALK`: the emote menu open at its second page on frame 60 (test view) |
| `PVC_WAVEBACK` | off | `n`: answer the first villager who waves at you with emote n (as `PVC_EMOTE`; test aid) |
| `PVC_SOCGOOD` | unset | test aid: with `PVC_AUTOSOCIAL`, the act always goes well |
| `PVC_BYFIRE` | unset | test aid: count as by a fire (COOK TOGETHER) |
| `PVC_AUTOSAY` | off | `text` with `PVC_AUTOTALK`: type this to them after the first line, once the model is ready (`\|` between lines: the next once they answer; `:` for a space; test aid) |
| `PVC_TYPEBOX` | off | `text` with `PVC_AUTOTALK`: open the typing line with this typed, no model needed (`:` for a space; test view) |
| `PVC_PROMPTLOG` | off | print the last turn of every prompt sent to the language model (test aid) |
| `PVC_AUTOABOUT` | off | `n` with `PVC_AUTOTALK`: after the first line, ask about (1-5, the ASK ABOUT... page in order; 9 only opens the page; test aid) |
| `PVC_APPROACH` | off | `n` with `PVC_AUTOTALK`: villager n comes over to you with something in mind, on frame 30 (test aid; `PVC_AUTOTALK_N=0` counts frames without pressing E) |
| `PVC_AUTOPROPOSE` | off | `1` or `2`: answer a villager who came over, yes or no thanks, 1.5 s after they ask (test aid) |
| `PVC_EMOTE` | off | `n` with `PVC_AUTOTALK`: emote n (1-8, the Z menu's order; 9-13 its second page) on frame 60 (test aid) |
| `PVC_AUTOUSE` | off | `n` with `PVC_AUTOTALK`: press I (use what's in your hands) on frame n (test aid) |
| `PVC_MEET` | off | `a,b`: villager a appears beside villager b and they stop to talk (test aid; game only) |
| `PVC_QUARREL` | off | `1`: every chat between villagers ends in a quarrel (test aid) |
| `PVC_TALKLOG` | off | `1`: print each villager line to the terminal, and whether it came from the model (with its time) or the written lines; and whether your sweetheart saw you being sweet on someone, or who'll tell them |
| `PVC_CUSTOMIZE` | off | `1` starts in the character customizer |
| `PVC_CUSTOMIZE_TAB` | `0` | customizer tab to open: 0 body, 1 head, 2 looks, 3 clothes, 4 more clothes, 5 features, 6 torso, 7 eyes, 8 nose and lips, 9 arms, 10 legs |
| `PVC_WARDROBE` | off | `1` with `PVC_CUSTOMIZE`: open it as at your wardrobe, so clothes can be changed (test aid) |
| `PVC_CHARACTER` | `saves/character.txt` | character file to load (and to SAVE to) |
| `PVC_NPCS` | on | `0`: no NPCs (ignore `npc` lines) |
| `PVC_CHAR_SEED` | unset | number: use a random character from this seed (repeatable) instead of the saved one |
| `PVC_BODYTYPE` | unset | 0-5: give your character that body type (slim, average, fit, curvy, heavy, stocky); test views |
| `PVC_CHARSET` | unset | `key value;key value` or `key:value,key:value`: set character-file keys (e.g. `weight:1,freckles:0.8,mole:1`); test views |
| `PVC_CHAR_VOXEL` | `0.006` | character bake voxel size in meters |
| `PVC_NEWGAME` | unset | `1`: don't continue the saved game at start |
| `PVC_NOMENU` | unset | `1`: no game menu in the open world: straight into `saves/game_open.txt`, as before the menu (Esc quits) |
| `PVC_MENU` | unset | test aid: show one of the game menu's screens in a test run: `title`, `load`, `name`, `rename` (naming a save that has none), `pause` or `controls` (with `PVC_SAVE` set, and `PVC_SAVES` for the saves listed) |
| `PVC_SAVES` | `saves/<world>` | the folder of the game menu's saves (tests: `tests/golden/menu_saves`) |
| `PVC_NOW` | unset | test aid: the time (Unix seconds) the save list counts "today" and "yesterday" from |
| `PVC_SAVE` | `saves/game_<scene>.txt` | save file to use; also enables saving in test runs (`PVC_DUMP`), which otherwise never touch saves |
| `PVC_TIME` | `9.5` | open world: starting hour (0–24) |
| `PVC_DAY_MINUTES` | the Day length setting (20) | real minutes per game day, over the setting (the golden tests and screenshots use 12, the old length; empty or 0: the setting) |
| `PVC_GRASS` | `40` | open world: grass radius around the camera in meters (`0` = no grass) |
| `PVC_CLOUDS` | (fair) | open world: fixed cloud cover 0–1 (`0` = clear, above `0.85` = rain) |
| `PVC_POST` | `1` | `0` starts with bloom, auto exposure and grading off (X toggles) |
| `PVC_AUTOEXPO` | `1` | `0`: bloom and grading but a fixed exposure |
| `PVC_EROSION` | `2` | open world: raindrops for terrain erosion, in millions (`0` = none) |
| `PVC_ATMO` | `1` | open world: `0` turns off valley fog and light shafts |
| `PVC_VALLEYFOG` | `1` | open world: scales the valley fog (morning mist is thickest around 6–9 h) |
| `PVC_LIST_OBJ` | unset | open world: print the trees, bushes and rocks within 40 m of the origin (for aiming test views) |
| `PVC_CROWN_CHECK` | unset | `1`: print the baked crowns' mean and steepest slope near the surface (must stay at most 1 along an axis) |
| `PVC_STEPS` | `320` | open world: max march steps for camera rays (experiments) |
| `PVC_NOLIGHTS` | off | `1`: no light sampling for orbs and lamps (A/B tests); lamps aren't drawn |
| `PVC_CAM` | off | `x,y,z,yaw,pitch` (degrees): start pose of the free camera with `PVC_GAME=0`, for repeatable test views |
| `PVC_ITEM` | off | `kind,x,z[,yaw[,amt]]`, several separated by `;`: puts item shape `kind` on the ground there, for test views (0-8: honey, letter, eggs, bread, scarf, apples, jam, book, herbs bundle; 9-12: mushrooms, wildflowers, berries, herbs growing; 23-26: boat, scarecrow, bench, flower bed; 42-44: deer, fox, rabbit, with `amt` their pose: gait phase 0-1 + 2×gait (0 stand, 1 walk, 2 run) + 8×head height 0-7) |
| `PVC_CREATURES` | `1` | `0`: no animals (deer, foxes, rabbits) in the open world |
| `PVC_FORAGE` | `1` | `0`: nothing grows wild to pick (for timing) |
| `PVC_PATHCHECK` | off | `1`: print each footpath leg's lowest point above the water and steepest slope (marked WET or STEEP), for laying out `path` lines |
| `PVC_WALKDUMP` | off | `x,z,r`: print the villagers' walk grid within r m of (x, z) at startup, and again with your yard in it (`.` reachable from the green, `o` cut off, `#` blocked) |
| `PVC_HOUSELIT` | off | `1`: the lantern inside every villager's house lit, at any hour (test views) |
| `PVC_BOOK` | off | `1`: the villager book open at the start; `PVC_BOOKSEL=n` chooses row n; `PVC_BOOKSORT=n` lists the villagers in order n (0 by friendship, 1 who needs you, 2 not seen lately, 3 by name); `PVC_BOOKPAGE=1` opens it at the life goals (2: reputation), `PVC_GOALSEL=n` chooses goal n there (test views) |
| `PVC_PORTRAITS` | on | `0`: no villager portraits in the book (their initials instead) |
| `PVC_PORTRAIT_ALL` | off | `1`: take a portrait of every villager not indoors, one after another as they stand (test view) |
| `PVC_PORTRAIT_LOOP` | off | `1`: retake the portrait of the villager you're talking to nonstop (for timing with `PVC_PROFILE`) |
| `PVC_PORTRAIT_TIME` | off | `1`: print each portrait frame's GPU time, the queue drained around it (test) |
| `PVC_PORTRAIT_DUMP` | off | `file`: write each portrait taken as a 128x128 PPM (test) |
| `PVC_BOOK_AT` | off | `n` with `PVC_AUTOTALK`: end the conversation and open the book on frame n (test view) |
| `PVC_UI_NOBIN` | off | `1`: the UI pass without its tiles (every pixel visits every rect and text run): for checking the tiled pass draws the same |
| `PVC_GOAL` | unset | `n`: pursue life goal n (0 Friend to all .. 5 Explorer, 6 Builder, 7 Homesteader, 8 Animal friend, 9 Matchmaker; test aid) |
| `PVC_PROJECT` | unset | `n`: the village project (the bridge) at stage n: -1 not begun, 0 the posts, 1 the deck, 2 the railings, 3 finished; `n.f` (e.g. `1.5`): with that stage's materials in and f of its work done (test views) |
| `PVC_AUTOSITE` | off | test aid: press E at the bridge's building site every 90 frames (bring what it wants, then lend a hand) |
| `PVC_CRAFTYARD` | unset | test aid: the workbench opens at the yard's page; `n` (1-6): make yard piece n a moment after |
| `PVC_CRAFTTINKER` | unset | test aid: the workbench opens at the inventions page; `n` (1-2): make invention n a moment after |
| `PVC_HOMEDESIGN` | unset | test aid: your home rebuilt on the second frame from a design, `w,d,h,rise,doorX,winFront,winBack,winSide,chimney,floor,wallCol,woodCol,roofCol[,wing,wingW,wingD,porch,porchD[,inner,bedW,workW[,upper]]]` (`inner`: 1 a bedroom, 2 a workroom, 3 both; `upper` 1: an upper floor) (the save's `homedesign` line) |
| `PVC_DESIGNER` | unset | test aid: the home designer open, row `n` chosen (with `PVC_HOMEDESIGN`: that design in it, shown, unbuilt) |
| `PVC_DESIGNBUILD` | unset | test aid: the designer's design built (ENTER) on frame 20, and the game saved |
| `PVC_PICK` | unset | test aid: the tinker's pick is yours; `n`: what they've taught, in bits (1 the music box, 2 the telescope, 4 the clock, 8 the weathervane, 16 the cart; 31 all) |
| `PVC_AUTOINVENT` | off | test aid: press E at the invention in reach on frame 40 (plays the music box, looks through the telescope, sets the clock, reads the weathervane, gazes into the crystal ball, asks the mirror) |
| `PVC_SHOP` | unset | test aid: the tinker's workshop up already (once the mill's done) |
| `PVC_AUTOPUMP` | unset | test aid: press E at the village pump on frame 30 (waters your garden) |
| `PVC_ATPUMP` | unset | test aid: three of the first green's villagers round the pump at once, once it's up |
| `PVC_AUTOFORGE` | unset | test aid: press E at the forge on frame 30 (forges the next iron tool) |
| `PVC_AUTOLAMPS` | unset | test aid: press E at the tinker's workshop on frame 30 (the path lamps asked for: hand over the ore and firewood) |
| `PVC_WEATHER_FIXED` | unset | test aid: the weather stays as it is from day to day (no new day's weather each morning) |
| `PVC_MILL` | unset | test aid: the mill at stage `n` (-1 to 3); `n.`: with that stage's materials in (it stands the next morning) |
| `PVC_AUTOMILL` | off | test aid: press E at the mill's site on frame 30 |
| `PVC_HGRID` | unset | test aid: `x0,z0,x1,z1,step`: the ground's height above the water on a grid, printed (`~` wet, `^` steep, `t` a tree or rock within 11 m) |
| `PVC_AUTOPLOT` | off | test aid: press E at the new house's board on frame 30 |
| `PVC_DESIGNPLOT` | off | test aid: with `PVC_DESIGNER`, the designer opens on the new house's plot instead of your home |
| `PVC_ENCHANT` | unset | test aid: `0` opens the enchanting page on frame 30; `k` enchants thing k on frame 20 |
| `PVC_PETS` | `1` | `0`: no pets or strays (open world) |
| `PVC_PET` | unset | test aid: `dog`, `cat` or `both` yours at the start (named REX and MILO), following you; `PVC_PETMODE=2` staying, `3` sent home; `PVC_PETFRONT=1` puts them in front of you, facing you |
| `PVC_PETLOOK` | unset | `coat,marks,ears,catcoat,catmarks`: your pets' looks (test views) |
| `PVC_AUTOPET` | unset | test aid: open the menu of the pet in front of you, then press `n` (1-7); `61`-`63`: its looks page, then that key there. `PVC_PETNAME=name` types the name when asked |
| `PVC_PETLOG` | off | `1`: print each pet's state twice a second |
| `PVC_WEDDING` | unset | test aid: a wedding today: `1` the two in Oakhollow who'd get on best, or `a,b` those two villagers |
| `PVC_DATE` | unset | test aid: `a,b`: villager a asks villager b out by the fire this evening |
| `PVC_SWEET` | unset | test aid: `i[,stage]`: villager i is your sweetheart (`1` engaged, the wedding today; `2` married) |
| `PVC_EXPECT` | unset | test aid: `a,b[,d]`: villagers a and b (`-2`: you) have a baby on the way, born in d days (`0` at the next new day, `-1` at once) |
| `PVC_BABY` | unset | test aid: `a,b,d`: a child of a and b (`-2`: you) born d days ago (7 days a year) |
| `PVC_BABYNEAR` | off | `1`: with `PVC_BABY`, the child stands before you |
| `PVC_KIDGAME` | off | test aid: `1` tag, `2` hide and seek: the nearest children start it at once, before you |
| `PVC_KIDLOG` | off | `1`: print the children's places during a game of tag |
| `PVC_CRUSH` | unset | test aid: your teen falls for villager n (the next time it can happen) |
| `PVC_CHEM` | unset | test aid: your chemistry with everyone (-2 a clash to 2 a spark) |
| `PVC_NOINTRO` | unset | test aid: strangers say hello as before (no first-meeting choice); for views of other things that start with a stranger |
| `PVC_REP` | unset | test aid: famous for reputation k everywhere (0 kind, 1 charmer, 2 heartbreaker, 3 troublemaker, 4 hard worker, 5 magic, 6 brave, 7 gossip, 8 trustworthy) |
| `PVC_POORLY` | unset | test aid: `n`: your partner (married) falls poorly n mornings from now (0: the morning the game starts) |
| `PVC_SCRAPE` | unset | test aid: your first child of 5 to 15 gets into a scrape the next morning (1 lost in the woods, 2 a broken window) |
| `PVC_TALKTO` | unset | test aid: E talks to this villager wherever they are (`-1`: the newest child) |
| `PVC_SITES` | off | `1`: print flat, dry, open spots for a new village green (40 m across, 220 m or more from the villages there are; water at the edge is fine), best first, and how the villages there are compare |
| `PVC_ROUTE` | unset | `x0,z0,x1,z1,...`: print the ground along those points every 10 m: the lowest point (WET under the water) and the steepest step (STEEP) |
| `PVC_ROUTEFIND` | unset | `x0,z0,x1,z1`: print the gentlest dry way between, as a scene `path` line (a 10 m grid, no water, no step steeper than 1 in 2) |
| `PVC_LIST_AGES` | off | `1`: print every villager's age and work at startup, who has passed on (and when), and who retired, handing their work to whom (with `PVC_DAY` to look ahead) |
| `PVC_LIST_HOUSES` | off | `1`: print who lives in each house at startup (yours marked; empty ones blank) |
| `PVC_LIST_HEARTS` | off | `1`: print every villager's heart at startup (steady, slow to warm, bold, or would rather stay friends) |
| `PVC_LABAT` | unset | `x,z`: the lab there instead of where it's found (test aid) |
| `PVC_NEWCOMERS` | off | `n`: newcomers come over the water today to the first empty house of village `n` (1 Oakhollow, 2 Willowmere, 3 Brackenford, 4 Heronwick, 5 Ashcombe; test aid) |
| `PVC_HOMELOG` | off | `1`: print each move into a house of their own and each household of newcomers as it happens |
| `PVC_AGELOG` | off | `1`: print passings, retirements and your age at each turn of a season |
| `PVC_LIST_KIDS` | off | `1`: print the children at startup (name, age, parents, house, villager index, where) |
| `PVC_NOKIDS` | off | `1`: no children of the island's own at the start |
| `PVC_CHILD` | unset | test views: the player as a child of that age (`PVC_CHILDSEED` varies the child) |
| `PVC_PLAYERCARRY` | unset | test views: the player carrying a load (character.hpp `kCarry`, 5: a baby) |
| `PVC_LINEUP` | unset | test views: `x,z,yaw`: one child at 1, 3, 6, 9, 12, 15 and 18 in a row there, facing yaw degrees (`PVC_LINEUPSEX=0` a boy; `PVC_LINEUPOLD=1`: the same grown one at 20, 32, 44, 56, 68, 80 and 92) |
| `PVC_LIST_FAMILY` | off | `1`: print everyone's family (surname, relatives, those not on the island) at startup |
| `PVC_LOVELOG` | off | `1`: print the wedding's and the date's progress, and how the asking went |
| `PVC_AUTOWALK_FRAMES` | unset | `n`: with `PVC_AUTOWALK`, stop walking after n frames (test views) |
| `PVC_GOALLOG` | off | `1`: print each milestone reached to the terminal |
| `PVC_TRACK` | off | `n`: follow villager n on the compass from the start (test views) |
| `PVC_TRIP` | off | `i,village[,from,until]`: villager i spends the day in village (index, in `npc` line order) from hour `from` (default 0) to `until` (24); no other trips are planned (test aid) |
| `PVC_LIGHTCULL` | `1` | open world: `0` samples every light every frame, instead of only those within 230 m of the camera and lit (A/B tests) |
| `PVC_ATHOME` | off | `1`: every villager with a house starts seated at their table, their lantern lit (test views of an evening at home) |
| `PVC_DECKDUMP` | off | `1`: print the walk grid round each jetty's deck when it's added (`.` reachable from the deck) |
| `PVC_PATHDBG` | off | `1`: print each villager path search (length, time, cells expanded, waypoints) |
| `PVC_NO_ALT` | off | `1`: paths without the landmark guide (A* with the plain straight-line guess, for comparison) |
| `PVC_NPC_LOD` | `1` | `0`: pose every drawn villager every frame (by default those past 20 m every 2nd frame, past 40 m every 4th) |
| `PVC_ATWORK` | off | `1`: every villager with a job starts at their work spot, already working (test views of the work poses; also with `PVC_PAUSE`); a fisher with a jetty, out on its end |
| `PVC_WORKFULL` | off | `1`: the woodpile and the fish racks start full (test views of the work to see) |
| `PVC_STORYALL` | off | `1`: shows what every villager's story leaves (boat, scarecrow, bench, flower bed, signpost) as if all were done, for test views; `2`: their second stories' too (jetty, beehive, well, bird table, carved bear) |
| `PVC_FESTIVAL` | off | `1`: every day is lantern night (test views of the festival) |
| `PVC_MIDWINTER` | off | `1`: every evening is midwinter night (lanterns lit, the village round the fire, presents) |
| `PVC_FEAST` | off | `1`: every day has the harvest feast (tables out, the village gathers from noon to four) |
| `PVC_BOAT` | off | with `PVC_STORYALL=1`: every fisher with a boat goes out today; `1` out fishing already, `2` rowing out (halfway), `3` setting off when due (test views) |
| `PVC_EXPR` | off | `e,g,t`: everyone's expression `e` (0 neutral, 1 happy, 2 laughing, 3 sad, 4 cross, 5 surprised, 6 tired, 7 shy), gesture `g` (0 none, 1 wave, 2 cheer, 3 bow, 4 hug, 5 dance, 6 shrug, 7 laugh, 8 clap, 9 pat, 10 nod, 11 think) at `t` seconds into it (test views) |
| `PVC_CHAR` | the setting | a rigged glTF character as your body (`assets/characters/Knight.glb`), for this run; empty: your MakeHuman body. Unset: Settings, Interface, Your body decides |
| `PVC_NPC_CHARS` | the setting | `0`-`3`: none, a few, half or all villagers as the glTF characters in the folders, for this run |
| `PVC_CHARCLIP` | off | test: with a glTF body, one of its clips held at a time (`Walking_A:0.3`, seconds) |
| `PVC_HUMAN_STILL` | off | `1`: MakeHuman bodies stay standing (no posing each frame: a comparison) |
| `PVC_CHARANIM` | off | `key:value,...`: hold your character in a pose (test views): `stride` 0-1 and `phase` (walking), `sit` 0-1 and `seat` (m), `gest` (a gesture, as `PVC_EXPR`'s) and `gestt`, `work` (a work pose) and `workt`, `lantern` 0-1, `time` |
| `PVC_HUMAN` | on | MakeHuman people: you and the villagers (pt mode, when `tools/get_makehuman.sh` has been run; your sliders, colors and clothes carry over). `0`: the rounded SDF figures instead |
| `PVC_HUMAN_NPCS` | 28 | how many of the nearest villagers drawn are MakeHuman people (0 to 28; the rest stay figures). At 28 every villager's body is built in the background at the start, nearest first (a few seconds; until theirs is ready a villager is a figure) |
| `PVC_CATALOG` | `third_party/makehuman_assets/catalog.txt` | the wardrobe catalogue (`tools/makehuman_catalog.py`); a missing file: no WEAR items (test aid: A/B the items' cost) |
| `PVC_MOUTHDBG` | off | MakeHuman mouths in test colors: `1` the mouth's cup green; `2` also the teeth red and the tongue blue |
| `PVC_HUMAN_SYNC` | off | `1`: build villagers' bodies at once, the frame waiting (test aid: repeatable images; the goldens and screenshots use it) |
| `PVC_SPIN` | 0 | radians: the figure in the character screen turned that far (test views: its eyes stay on the camera) |
| `PVC_CARRY` | off | `1`: every worker starts at their work spot carrying their load home (test views); `11`-`14`: everyone with a job carries that load (logs, vegetables, fish, bread) |
| `PVC_MARKET` | off | `1`: market today (any mode), every stall-keeper at their stall already (test views; the host by `PVC_DAY`: 12 Oakhollow, 5 Willowmere, 19 Heronwick, 33 Brackenford, 47 Ashcombe) |
| `PVC_GUEST` | off | `1`: a friend who's called today and said hello is already sitting on one of your chairs (test views; also with `PVC_PAUSE`) |
| `PVC_AUTOTALK_N` | all | with `PVC_AUTOTALK`: press E only this many times (with the language model on, the presses wait for it to load) |
| `PVC_SIT` | off | `1`: with a guest (`PVC_GUEST=1`), you're sitting on the free chair nearest theirs (test views) |
| `PVC_MEAL` | off | `1`-`5`: with `PVC_SIT=1`, that dish (soup, pie, fish, tea, stew) is on the table between you, if your chair is at one |
| `PVC_MEAL_EATEN` | 0 | with `PVC_MEAL`: how much of it is eaten already (0-1) |
| `PVC_WALK` | off | `n`: villager n is out on a walk with you, already beside you (test views; also with `PVC_PAUSE`) |
| `PVC_TRAIL` | off | `1`: two trails of footprints walked in front of the starting camera once snow lies (test views) |
| `PVC_SEASON` | from the day | the island's look at this point of the year: `0` spring … `3` winter, fractional (`3.5`: midwinter snow). Only the look: what grows still follows the day |
| `PVC_ROD` | off | test aid: the fisher's rod is already yours |
| `PVC_AXE` | off | test aid: the woodcutter's axe is already yours |
| `PVC_AUTOCHOP` | off | test aid: with the axe, split the first deadwood in reach (with the pick, dig the first outcrop) |
| `PVC_AUTOFISH` | off | test aid: casts whenever it can and pulls 0.3 s into each bite; prints casts, bites (with the frame) and catches |
| `PVC_DAY` | from the save | start on this day (0: the first day of spring; 20: the harvest feast; 21: winter; 24: midwinter night) |
| `PVC_PLAYER_SCENE` | off | `1`: draw the player inside `scene()` as before, instead of in the character passes (A/B timing) |
| `PVC_SEED` | `0` | another random seed for the path tracer (test aid: two seeds give two noise samples of the same view) |
| `PVC_FURNACE` | off | `1`: white furnace test (uniform white sky, everything white, no sun or lamps): prints how far the raw image is from 1 everywhere, then exits. `2`: the same measurement of the scene as it is. `PVC_FURNACE_FRAMES` (256) frames, `PVC_FURNACE_OUT=file.ppm` a deviation map. Not with upscaling (use 1280x720). |
| `PVC_AUTOWALK` | off | test helper: holds W and prints the player position (`2`: runs, as with Shift) |
| `PVC_MOTION` | `1` | `0`: no motion vectors for characters (their history is looked up where the body is now), for comparison |

## Building a scene

The world's models come from [assets/scene.txt](../assets/scene.txt), one line per object:

```
# kind  file                                   x     y     z    yaw   size
model   assets/khronos/Lantern/Lantern.glb   -1.9  -1   -5.5   150   2.4
prop    assets/DamagedHelmet.glb             -6    -1    0      30   1.2
```

- **`model`**: drawn as real triangles with hardware ray tracing, at full detail with textures and normal maps. It is solid: the player collides with its baked SDF.
- **`prop`**: drawn as the model's baked SDF. That's cheaper and slightly soft, with no normal map detail. Good for decoration and many copies.
- **Position:**
  - x and z are the model's center.
  - y is where its **bottom** goes. The floor is at y = −1.
  - The player starts at (0, −1, −10.5) looking toward +z.
- **yaw:** rotation in degrees. glTF models face +z, so 180 turns them toward the start.
- **size:** the model's largest dimension in meters. 0 or omitted keeps the file's own units.
- **`knot`:** the built-in test mesh can be used like a file name.
- **`terrain <seed> [samples]`:** makes the scene an open world (terrain, water, trees, sky with day/night) instead of the gallery. In an open world, y can be `ground` to put the model on the terrain:
  ```
  terrain 7
  model assets/khronos/Lantern/Lantern.glb  -4  ground  6  200  2.4
  ```
- **`lamp <x> <y|ground> <z> [height] [power] [r g b]`:** a glowing bulb. With `ground` it stands on a thin post, `height` meters (default 2.4) above the ground. `power` scales its brightness (default 1); the color defaults to warm white. In the open world lamps switch on at dusk. Lamps, the orbs and the gallery's red sphere are *sampled lights*: they light their surroundings with soft shadows, without noise.
  ```
  lamp  3.5 ground 12            # a street lamp
  lamp -2.6 ground 6.4 1.9 0.6   # lower and dimmer
  lamp  0   1.5    -4  0  2  1 0.2 0.1    # free-floating red light (no post; height is ignored)
  ```

- **`path <x> <z> <x> <z> ...`:** a dirt footpath through these points (open world). It is pressed a little into the ground, has no grass, and trees, bushes and rocks keep a few meters away from it. Any number of paths; `assets/open.txt` has two leading from the start.
  ```
  path  0 -8   0.4 4   -0.3 16   0.6 28
  ```

- **`poi <x> <z> <name>`:** a point of interest: a landmark on the compass, discovered when the player walks within 12 m. Up to 32. `assets/open.txt` marks the island's peaks, a cape and a lake.
  ```
  poi  504 -432  High Peak
  ```

- **`npc <x> <z> [count] [radius] [name]`:** a village: a group of random people (default 6) who wander within `radius` meters (default 10) of this spot. They find their way round houses, trees, rocks and lakes (a walk grid of the area, built on the GPU at startup), steer around each other, keep out of the water, idle for a while, and stop to face you when you come close. You can't walk through them. Press E to talk: they introduce themselves and give hints about orbs and places. They keep a daily routine: out in the morning, gathered near the middle in the evening, home to bed at night. Trees keep clear of the area. Up to 24 NPCs in all. `name` is the village's name, as its people say it. Each village has its own walk grid (256 m round its green), shares out its own jobs, gathers at its own `fire` (the nearest within 60 m) on lantern night, at the feast and on midwinter night, and keeps its friendships and visits among its own people; a present can go to someone in another village. The first `npc` line is the home village: its people greet you as one of theirs, the others' welcome you as a visitor from it. `assets/open.txt` has Oakhollow, a green of 10 beside the path from the start, and Willowmere, a hamlet of 6 up the lake shore, 360 m north-east.
  ```
  npc  -18 24  10 12  Oakhollow
  npc  262 246  6 10  Willowmere
  ```

- **`fire <x> <z>`:** a village's cooking fire (open world): stones, logs and a pot, glowing orange from dusk. Press E beside it to cook. Villagers keep out of it, and gather round it on lantern night, at the feast and on midwinter night. The first fire is the home village's: lantern night's paper lanterns, the feast's tables and the woodcutter's woodpile are there, and only its smoke is drawn. `assets/open.txt` has one on each village's green.
- **`house <x> <z> [yaw] [style]`:** a village house on the ground: plastered walls with a timber frame, a tiled roof, clear windows (you can see in: a bed, a stove, a table and a chair; a lantern inside is lit in the evening while someone's home and awake), an open doorway and a lantern by the door (lit at dusk). The door faces `yaw` degrees (0: +z, 90: +x); `style` (any number) picks its size and colors. The ground under it is leveled, the floor inside is bare earth, and trees keep clear. Villagers of an `npc` group within 25 m of a house live in it (spread over the nearby houses): at bedtime they walk to the porch and in through the door, sit at their table for an hour and a half by the lantern (you can see them through the window, or walk in and talk: they'll welcome you), then go to bed; in the morning they're up an hour early for breakfast at the table before they come out again. You can walk in too. `assets/open.txt` has five around the green.
  ```
  house  -38 24  90 3
  ```
- **`bridge <x0> <z0> <x1> <z1> [from <x> <z> ...] [to <x> <z> ...]`:** the village project (open world, one per scene): a footbridge to be built across the water between these two points, each on land. It's laid out from the ground: a level deck 0.55 m above the water from where one bank reaches that height to where the other does, in 8 m sections, with the building site (a notice board and the timber brought) on clear ground beside the first end. Once it's finished the villagers' road between villages goes over it: `from` gives the way from the first end to a footpath, `to` the way from the second (the last point of each on the path; by default straight to the nearest path point). `assets/open.txt` has one across the mouth of the lake's bay, on the way to Willowmere: 56 m, which cuts the road between the villages from 507 m to 462 m.
- **`home <x> <z> [yaw] [style]`:** a house like `house`, but nobody lives in it: it's yours once the villagers give it to you, then furnished with a bed, a stove, a chest, a workbench, a shelf and a lantern inside (its windows are clear glass). One per scene. `assets/open.txt` has one by the path, east of the green.
  ```
  home  -6 38  225 6
  ```

The same file can appear any number of times; it is loaded and baked once.
Edit the file and restart the game (no rebuild needed). To try a different scene, run `PVC_SCENE=myscene.txt ./play.sh`.

Limits:
- 16 different baked models and 64 SDF instances (models + props).
- 64 sampled lights in total (lamps + the 25 orbs).
- All `model` triangles are merged into one mesh, so copies cost memory. That's fine for hundreds of thousands of triangles.

## Importing 3D models

Use **glTF 2.0** (`.glb` preferred, or `.gltf` with its files next to it).

| | glTF (`.glb` / `.gltf`) | OBJ (`.obj`) |
|---|---|---|
| Meshes, node transforms | yes | yes (one mesh) |
| Normals | yes (generated if missing) | yes (generated if missing) |
| Texture coordinates | yes | ignored |
| Base color, metal/roughness, emissive | yes, factors and textures | no; always the default gold metal |
| Normal maps | yes | no |
| Alpha cutout (MASK) | yes | no |
| Transparency (BLEND) | approximated as a cutout at 50% | no |
| Textures | PNG, JPEG | no |

**Not supported yet:**
- Skinned or animated models in a scene (they load in their rest pose; as your body they move: see "Your own character").
- Morph targets.
- Draco and meshopt compression (turn it off when exporting).
- KTX2/Basis and WebP textures.
- `KHR_texture_transform`.
- Lights and cameras stored in the file.

**Other formats** (FBX, .blend, USD, STL, PLY): open the file in Blender, then
File → Export → glTF 2.0, format *glTF Binary (.glb)*, compression off.

To add a model: put the file anywhere under `assets/` and add a line to `assets/scene.txt`.

Test assets in [assets/](../assets/), all Khronos glTF samples unless noted:

| File | License |
|---|---|
| `DamagedHelmet.glb` | CC BY 4.0 |
| `khronos/Lantern`, `khronos/BoomBox`, `khronos/WaterBottle`, `khronos/Avocado` | CC0 / CC BY 4.0; see the `LICENSE.md` next to each |
| `cutout_test.glb` | alpha cutout test, generated |

## Your own character

Any rigged, animated glTF character can be your body: one you made and rigged in Blender (by hand,
or with an AI model driving Blender), or a free one from the web. Put the `.glb` in the `characters/`
folder (it isn't in git, so models you may not share stay yours) and pick it in Settings, Interface,
**Your body**. (It draws with the MakeHuman bodies, so it needs their data, `tools/get_makehuman.sh`, and the
path tracer `play.sh` runs.) Two CC0 test characters come with the game in `assets/characters/`: the KayKit Knight
(Kay Lousberg) and the Quaternius robot (`RobotExpressive`). `.vrm` avatars work too (see "VRM avatars" below);
`tools/get_vrm_samples.sh` fetches two CC0 VRoid ones (Vita and Sendagaya Shino) into `assets/characters/vroid/`.

What the model needs:
- **A skeleton and skin** (JOINTS_0 and WEIGHTS_0, up to 4 bones a vertex), or meshes parented to
  bones (the robot's parts), or both.
- **Clips** for what you do: an idle, a walk and a run, and if it has them a sit and a jump. More if it
  has them: sitting on the ground, a wave, a cheer, a dance, yes and no, talking, chopping (axe, hammer,
  hoe, pick, shovel), handling things (sowing, sweeping, harvesting) and punching (sparring). They're
  found by the words in their names (`Idle`, `Walking_A`, `Running`, `Sit_Chair_Idle`, `Sit_Floor_Idle`,
  `ThumbsUp`, `1H_Melee_Attack_Chop`, `Interact`): `WalkJump` reads as walk and jump, `mixamorig|Running` as
  running. The clip with the action's word and the fewest other words, never one whose words name
  another action, a direction or a part of a move (left, right, back, strafe, turn, start, land, down,
  stand, pose). With no idle it stands in its rest pose (a model with one clip, Mixamo's `mixamo.com`:
  that one); a missing gesture or work clip: it stands idle. Cubic-spline keys are followed as curves. Waving, cheering, dancing, nodding, a shrug,
  telling a story, sparring and the work are the ones the figures show (the same moments).
- **Hands**, for what it holds (tools, the lantern): nodes named `handslot`, `grip`, `hand`, `palm` or
  `wrist` (not a finger, IK or pole target), one either side; or the side file's `hands`. Things in its
  hands are drawn where the figure would hold them, moved to its hands (not turned with them).
- **Up +Y, facing +Z**, as Blender's glTF export does. Size doesn't matter: it's scaled to your height
  (the character screen's), standing on the ground.
- Clips made to walk forward (root motion) are fine: the travel is taken out, as the game moves you.

The game walks you at 5 m/s and runs you at 12; the walk clip plays faster or slower to match (as if
made for 3 m/s, between half and twice its own pace), and the run as if made for 8.

**A side file** next to the model, with the same name (`Knight.glb`, `Knight.txt`), changes how it's
used, one setting a line (`#` starts a note):

| Line | What it does |
|---|---|
| `hide NODE` | leaves out a node and everything under it (`hide 2H_Sword`: props held in a hand) |
| `show NODE` | puts one back |
| `clip ACTION NAME` | the clip for `idle`, `walk`, `run`, `sit`, `jump`, `sitground`, `wave`, `cheer`, `dance`, `yes`, `no`, `talk`, `chop`, `interact` or `punch` (`clip sit Sit_Chair_Idle`) |
| `height M` | its height in metres, instead of yours |
| `walkspeed M`, `runspeed M` | the m/s its walk and run clips are made for (3 and 8 unless set) |
| `turn DEGREES` | turns it about up, if it doesn't face +Z |
| `hands LEFT RIGHT` | the two nodes it holds things at (sides found by where they are) |
| `anims PATH` | clips from another file, or every `.glb` in a folder (relative to the model's folder; may repeat): see "Shared animations" |

**Shared animations.** A model needs only its rig: `anims` in its side file takes clips from other files,
matched by bone name (`mixamorig:LeftArm`, `LeftArm` and `leftarm` are the same bone). One folder of
Mixamo downloads (one animation a file, saved "without skin") can animate every Mixamo-rigged character:
`anims ../anims`. A clip named for nothing (`mixamo.com`, `Take 001`, `Armature|...`) takes its file's name,
so name the files for what they are (`Walking.glb`, `Wave.glb`, `Sitting Idle.glb`). Each bone turns from its
own rest as the other turns from its rest, and moves as far from its rest as the other's did (scaled by the
two bones' lengths), so it works best between rigs of the same kind (Mixamo to Mixamo, Rigify to Rigify).
A file whose moving bones aren't at least half the model's is left out (the terminal says so).

**Vertex colors** (`COLOR_0`) tint the material (to 1/32 a channel), for models painted that way.

**On the character screen** (BODY tab): the **Body** row (`<` `>`) picks your own MakeHuman body or any model in the
folders (the same as Settings, Interface, Your body). With a model, its biggest materials (up to four, by name,
each 2% of it or more) get a row of colors: pick one to recolour that part (its texture times the color;
vertex-colored parts keep their shading), pick it again or **AS MADE** for the model's own. The colors are saved
with your character (`tint1`..`tint4` lines). A model with one textured material (the Knight) recolours all over;
name and split the materials in Blender to recolour parts. The HEAD tab doesn't close in on a model's head (its
head is its own); the other tabs shape your MakeHuman body only.

**Faces:** shape keys (morph targets) named for expressions play the game's expressions, blinks and talking:
the ARKit names (`mouthSmileLeft`, `eyeBlinkLeft`, `jawOpen`, `browDownLeft`, ... as VRoid, Ready Player Me and
most face rigs export them), or the common short ones (`Smile`, `Happy`, `Frown`, `Sad`, `Angry`, `Surprised`,
`Blink`, `A`/`Aa` for the open mouth; VRoid's `Fcl_` and VRChat's `vrc.v_` prefixes are skipped). The terminal
and Settings list the ones found (the robot: Angry, Surprised, Sad).

**VRM avatars** (`.vrm`: VRoid Studio's, VRoid Hub's, Booth's, VRM 0.x and 1.0) load like any glTF, plus what VRM adds:
- **Its humanoid bones** (hips, spine, upper arm, ... as the file names them), so the game knows its arms and legs.
- **No clips of its own needed.** A humanoid with none (VRM avatars come without) moves with the Knight's 76 clips,
  carried over by role: each bone turns in the world as the Knight's turns from its rest pose, and the hips move as
  the Knight's do, scaled to its height. So it walks, runs, sits, jumps, cheers, chops and punches at once. The
  Knight holds its arms out (a stocky body), so they're brought down 35 degrees (`armsdown DEGREES` in its side file
  to change). Its own clips, or `anims` files, are used instead when it has them.
- **Its expressions as the face:** joy/happy smiles, sorrow/sad frowns, angry, surprised, the A mouth (talking) and
  the blinks (one eye each when it has them), with their weights. Fun, relaxed and the other vowels aren't used yet.
- **It faces the right way** (VRM 0.x faces -Z, 1.0 +Z), its hands are its humanoid's (not a prop's), and its
  title and licence are shown in the terminal and Settings.
- Not yet: spring bones (hair and skirts swaying), the MToon toon shading (it's drawn with its base colors and
  textures, path traced), look-at.

**Retargeting by role** works for other humanoids too: `anims` files whose bone names don't match the model (a
Mixamo download on a VRoid avatar, the Knight's clips on a Rigify rig) are matched by role instead, the roles guessed
from the names (`mixamorig:LeftUpLeg`, `upperleg.l`, `J_Bip_L_UpperLeg`, `DEF-thigh.L` are all the left upper leg).

**While playing:** the game loads a model again when its `.glb` or side file changes (save from Blender, see
it a second later), and says if one won't load. Settings, Interface, Your body shows how many of the 15
actions it found clips for and which it didn't; the terminal lists each action's clip when it loads.

**Villagers** can be the folders' characters too: Settings, Interface, **Villagers' bodies** (a few: one
in four, half, or all). Each picks one of the models by who they are (the same one each time), sized to
their own height, playing its clips by what they're doing (walking, sitting at a stall, waving, working).
Their looks don't follow their families. A model with over 256 bones stays yours only (a villager with
it keeps their MakeHuman body). `PVC_NPC_CHARS=0..3` sets it for one run.

Not yet (planned, docs/ROADMAP.md): Mixamo-style models' many clips for villagers, held things turned
with the hand. The character screen's sliders and clothes change only your MakeHuman body (villagers'
models keep their own colors). While the body swap spell lasts you wear theirs, as usual.

## Villagers' needs, errands and what they remember

Every day (DAY on the HUD; a day lasts 20 minutes) some villagers come to need
something. Talk to them and ask what they need (1, or E again for their news) and they'll
ask you for help. You can hold three errands at once (ask while all three are open and they'll
say to come back later):
- **A gift for a friend:** take something (a jar of honey, a book...) to another villager.
- **Missing a friend:** take a letter to a friend they haven't seen in days. The friend
  then goes over and spends the day with them.
- **Run out of food:** ask a neighbor for some eggs, bread, honey..., then bring it back.
- **Lost something:** they left it at one of the places near them. It lies on the ground
  a few meters from the landmark (the grass is trampled around it). Walk up to it to
  pick it up, then bring it back.
- **Ill:** they keep close to their door and move slowly. Herbs that grow near one of
  the places will help: pick them (a bundle with purple flowers) and bring them.
- **Curious:** go to one of the island's places, then come back and tell them about it.
- **Orbs:** find two or three more orbs, then come back and show them.

A need left alone fades after three days (the ill get better on their own). Villagers
without a need of their own may tell you about someone who has one.

**Talking.** After the hello, the box lists what you can say: 1 WHAT DID YOU NEED? (whoever
gave you the errand reminds you of it; anyone else tells you who asked you for what; with
no errand going, they ask for help if they need it), 2 ANY NEWS? (gossip, who needs a hand,
orb hints, places, small talk: what E gives too), 3 WHAT DO YOU LIKE?, 4 GIVE A GIFT...
and 5 GOODBYE. With a CLOSE FRIEND there's also 6 COME FOR A WALK? (see below); with anyone at work, 6 LEND A HAND.
8 DO SOMETHING... opens the things you can do together (below). 9 ASK ABOUT... lets you ask
them straight out: 1 YOUR FAMILY (everyone they have, in a breath: kin on the island by kind,
their children, a young one's parents and siblings, those they've lost and those across the water;
after that the villager book shows them all), 2 YOURSELF (their age, their work or the work they
retired from, their village and their nature), 3 YOUR FRIENDS (who they're closest to; once
you're FRIENDLY, who they don't get on with or had words with), 4 WHAT THEY MAKE OF YOU (how well
you know each other, or more) and 5 WHO'S COURTING WHO (the courting and engaged couples of
their village, themselves included). 6 SAY SOMETHING... opens a line to type your own words:
Enter says it, Backspace rubs out, Esc goes back. The villager answers in their own voice from what
the game knows of them (their family, age, village, work, tastes, what you've done together, how
well they know you, the way to the nearest orb and an unseen place), and remembers the last two
things you said in this conversation. It needs the language model (below); without it the line is grey.
A reply that names a way or a distance they weren't given, a wrong age, or talks like a program is
replaced by a short written one that fits the tone ("I couldn't tell you, honestly."). E goes back.
What you type matters. Kind words (thanks, a compliment) warm the friendship a little, up to the same
daily limit as doing things together, and lift their mood ("ANTON LIKED THAT"). Rude ones lower it and hurt;
a few of them and they're upset with you until you make amends, as with any falling out (SAY SORRY).
Flirting pleases your sweetheart, flusters a friend and takes a stranger aback, and your sweetheart
won't like hearing it said to someone else. Offering help ("need a hand?") asks what they need, as 1 does;
"sorry" while they're upset is 7 SAY SORRY; a short "goodbye" is 5 GOODBYE.
They remember what you say: kind, rude and flirty lines, and anything you tell them about yourself
(three words or more, not a question), the last three for each villager, kept in the save. The model
hears them whenever that villager speaks, and a day or more later (most days, once each) they bring
it up themselves, at the hello or just after ("You said my bread was awful. I still remember."). The
villager book shows the last one: YOU WERE KIND, YOU WERE RUDE, YOU FLIRTED or YOU TOLD THEM.
Tell someone what you love ("I love fishing at dawn", "baking bread is my favourite thing") and
it shapes what they do. The interests are fishing, cooking, flowers, singing, dancing, games,
reading, walking and woodwork; a "hate", "don't" or "not" in the same line doesn't count, and the
latest thing you said wins. A fisher, farmer or woodcutter whose work it is asks you once to lend a
hand ("You said you love fishing! Come and lend me a hand at the lake some time"). A close friend's
present is, half the time, something for it (a fresh fish, bread, wildflowers, a book, berries, a
carved bird). When they come over, half the time they ask you to the act you love if it's on (sing,
dance, a game of catch, a picnic at midday). Word spreads: a friend or relative in the same village
knows it too, and says who told them ("Erik tells me you love fishing!").
They notice what you do, too: fish, cook, pick flowers, sing, dance, play catch or split wood often
enough (8 times, the one you've done most) and anyone who knows you takes it as something you love
("I've seen you out fishing so often - you must love it!"). What you've told them comes first. And
they remember what you can't abide ("I hate fishing", "I don't like dancing", "I can't stand
singing"): they won't invite you to it, give you a present of it, or take your fishing for love of it.
With the language model on, ask what to do ("what should we do together?", "any plans?", "what do I
like?") and they suggest what they know you love, never what you can't abide.

**Your party.** Once you have a house, talking to a neighbour from your village shows 0 COME TO MY
PARTY TONIGHT? (TOMORROW? after five in the afternoon). Your sweetheart, close friends and those who love
company always say yes; others go by how well you know them, their mood and nature (some who like a
quiet life would rather not, strangers mostly decline, and nobody comes while upset with you). From six
the guests walk over and gather before your door, lanterns in hand after dark; each one as they arrive
eats a dish from your bag if you have one ("ANTON ARRIVES AND TUCKS INTO YOUR BERRY PIE"). Dance (the
emote) to get them going. At ten it's over: how many came, how many you fed, whether you danced ("8
GUESTS CAME, 4 ATE YOUR COOKING - A NICE EVENING"). Every guest is a little closer for it, remembers it
(YOUR PARTY in the book), and talks about it the next day or two, from "a quiet one" to "the best night
I've had in ages", or "I could have eaten a horse" if you didn't feed them. A good friend in the village
you didn't ask will tell you their invitation must have got lost (those who love company take it a
little harder); one who said no won't. `PVC_AUTOINVITE=1` asks whoever you talk to (test aid).

**Kinds of party.** The first 0 for an evening asks what kind of party it is. The next guests you ask
come to the same one:
- A dinner: the food matters most. Guests who go hungry have a poor night.
- A dance: music matters most (the dance emote, playing an instrument, or winding your music box).
  Without music it falls flat. The shy and the grumpy sometimes won't come to a dance.
- Your birthday (on your birthday, or the day either side): good friends always come, and each
  guest brings a present of their trade ("A PRESENT FOR YOU: FRESH FISH").
- A party for you two (married): your partner has the best night of all. It's called your
  anniversary when that's within three days, and on the day itself it counts as marking it.

Your name counts too: with a name for kindness or charm, friends rarely say no; a famous
troublemaker gets some refusals and unsettles the worriers and the shy.

Every half hour two guests mingle. Two who've fallen out may make up, or have words, which spoils
the night a little for everyone and more for those two. Two who hardly know each other may hit it
off and become friends; friends chat as they do anywhere. At ten you see the night in a few words
("YOUR DINNER: 5 GUESTS, 4 ATE YOUR COOKING, MUSIC AND DANCING, NEW FRIENDS MADE - WHAT A NIGHT!").
A great night (three or more guests who all had a fine time) is talked about for two weeks, by
those who weren't there, and your name for kindness grows.

**Their parties.** Good friends throw parties of their own and ask you by day: a dance, or dinner
with friends, at seven at their house. Go to their door like a supper. Miss it and they'll say so.
`PVC_PARTYKIND=n` throws kind n without asking (0 dinner, 1 dance, 2 birthday, 3 for you two; test aid).

**Hedge magic.** At a fire or your stove, the cook menu's 0 turns to BREW: five brews and charms made
from what grows wild. A bloom tonic (2 herbs, a wildflower) ripens everything you've planted; a
fair-weather charm (a flower, berries, herbs) clears the sky; a friendship brew (2 berries, a wildflower)
is a gift; a glow charm (2 mushrooms, firewood) puts a soft blue-green wisp at your shoulder that lights
your way until dawn; an angler's charm (a fish, herbs, a mushroom) makes fish bite sooner and one in two
a big one, for the rest of the day. C opens your charms (what each does, how many you have) and 1-5 use
one; C again closes. The key bar shows C CHARMS while you carry any. Given as a gift, a friendship brew
warms anyone (more than a dish, and lifts their mood); any other charm goes by their nature: the curious,
dreamers and the wise love magic, the practical, grumps and worriers are wary of it, and the rest find it
pretty. `PVC_CHARMS=1` opens the charms menu (`2`: its second page), `PVC_AUTOCHARM=k` uses brew k (its number in the table below, not the menu's) on frame 20 and `PVC_BREWPAGE=1` opens the cook menu on its brew page (`2`: the second) (test aids).

The brew and charm menus show 8 to a page; 9 turns the page.

**Brews you work out.** As you brew, the craft deepens: after so many brews of any kind you work out
another (the brew page shows the next one as ???, with how many brews to go):

| # | Brew | After | Made from | Does |
|---|------|-------|-----------|------|
| 10 | fleetfoot tonic | 4 brews | 2 carrots, herbs | you run 40% faster, today |
| 11 | featherleaf draught | 5 | 2 wildflowers, berries, firewood | you jump half again as high and fall gently, today |
| 12 | truth tea | 7 | 2 herbs, a tomato | a gift: they tell you their favorite and least favorite things, and what they love to do and can't abide |
| 13 | heartmend | 9 | berries, a wildflower, a tomato | a gift: mends a falling-out at once (on a friend who isn't cross, a warm glow) |
| 14 | four-leaf tonic | 10 | a chunk of stone, herbs, a wildflower | today every gift you give lands like their favorite (except what they can't abide) |
| 15 | love potion | 11 | 3 wildflowers, 2 berries | a gift: a grown villager whose heart is free is sweet on you for the day (friendship up, and 15 readier to walk out with you, today only). Your sweetheart teases you that they're yours already; someone spoken for (or anyone, if you're courting someone else) just feels fluttery; those who aren't the courting kind feel fond, as a friend; under 20 it's a sweet drink. Called over by the come hither spell, the smitten say so. |
| 9 | elixir of youth | 12 | a pumpkin, 2 wildflowers, herbs | you, a year younger (not below 18; growing old, you go on from there) |

(Numbers 1-8 are the first five and the spirits' three.) The tomatoes, carrots and pumpkins come
from your garden; the stone from an outcrop.

**The spirits' brews.** Each spirit teaches its own brew the night it calls you friend (its fourth gift).
Until then, once you've met it, the brew page lists it as ??? with who may teach it. Sylva's wildwood
draught (a mushroom, berries, herbs): all you forage today comes in twos. Marin's moonwater (a fish, two
wildflowers): your power full and one more, until you spend it or the day turns. Ember's laughing charm
(firewood, berries, herbs): today every joke and tease lands, even with the shy and the worriers. They're
charms like the others (C, 6-8).

**Spells.** Your first brew wakes the magic in you (M MAGIC joins the key bar), and more brews teach
more spells: light after 1, growth after 2; the lake spirit teaches call the weather and the forest
spirit speak with animals. M
opens your spells, 1-4 casts one, M closes. Casting spends power (3 a day, more with the hearth spirit; back overnight): light 1,
growth 1, the weather 2, animals 1. Light sends a ball of light 4 m ahead, above head height, that
hangs there for two and a half minutes. Growth makes everything picked within 30 m grow back now, if
it's in season. Call the weather brings rain on a clear or fair day and the sun on a grey one. Speak
with animals keeps deer, foxes and rabbits calm by you for three minutes (they watch you but don't
run), and the nearest pet within 15 m says what it's thinking. The nearest villager within 14 m
reacts by nature: those who love magic clap, the wary look uneasy, the rest stare. `PVC_SPELLS=1` opens
the spells menu on frame 30 (`2`: its second page) and `PVC_AUTOCAST=k` casts spell k (its number below) on frame 20 (test aids).

The spells menu shows 8 to a page; 9 turns it. More spells come with more brews, and the rest with
practice (spells cast of any kind).

**Spells on someone** (charm, prank, come hither, body swap) ask "on whom?": a list of those in reach, numbered 1-8,
the one you're facing first, each with how far and which way. Press their number. Or talk to them and press M while
talking: the spells menu opens for them ("ON HUGO"), and the next of these spells you cast goes to them.
`PVC_AUTOAIM=n` picks the n-th on the list after `PVC_AUTOCAST` (default 1; `0` leaves the list showing), and
`PVC_TALKSPELL=k` presses M while talking (with `PVC_AUTOTALK`) and casts spell k on them (test aids).

| # | Spell | Learned | Power | Does |
|---|-------|---------|-------|------|
| 5 | homeward | 3 brews | 2 | home to just outside your door (once you have a home) |
| 6 | blossom | 5 brews | 1 | 3 wildflowers into your bag, whatever the season |
| 7 | charm | 4 spells cast | 1 | someone you pick (within 15 m) brightens: friendship up (4 if they love magic, 3, or 1 if they're wary), mood up; once a day each |
| 8 | prank | 6 spells cast | 1 | a harmless trick on someone you pick (a gust takes their hat, squeaky shoes, a shower of petals, a frog in their pocket): jokers, the cheerful, the curious and dreamers laugh (friendship up); grumps, worriers, the shy and anyone upset with you are hurt; the rest shrug; with the laughing charm, everyone laughs; once a day each |
| 9 | sparks | 8 spells cast | 1 | a burst of colored light 3 m ahead of you for 7 s; villagers within 25 m cheer (the wary stare) |
| 10 | float | 10 spells cast | 2 | you leap, then for 25 s you jump high and fall as slowly as thistledown: glide off a hilltop |
| 11 | come hither | 12 spells cast | 1 | someone you pick, 3 to 60 m off, hears your call and walks over to talk ("You called?", by their taste for magic). Not someone at work, at a stall, on a boat or busy with you already; a chat with a friend or a visit they'll leave. One at a time; they give up after 90 s if they can't reach you. |
| 12 | body swap | 15 spells cast | 2 | you and a grown villager you pick (within 15 m; not a spirit) trade looks, clothes and all, until 6 in the morning; cast it again to undo it early (no power spent). Those who love magic, jokers and the curious laugh (friendship up); the wary, grumps and anyone upset with you are hurt; the rest are bewildered; once a day each, with charm and prank. While it lasts, each villager you talk to has their say once: the one wearing your face by how they took it (delighted, bewildered or cross), your sweetheart knows you anyway, the swapped one's partner wants them back, and the rest by nature (jokers want a turn, grumps disapprove, worriers fret that it won't wear off, the shy don't know where to look, the practical want it sorted by morning, the curious, wise and dreamy are fascinated and warm to you a little). The next time you talk after it ends, the one who wore your face tells you how they feel about it. Nothing is saved: your look stays yours in the save and the customizer. |
| 13 | unearth | Tor's second gift | 1 | the stone and ore dug up within 40 m are back now (whatever the day; growth no longer refills them) |
| 14 | tailwind | Skye's second gift | 1 | the wind at your back for two minutes: you run and walk half again as fast |
| 15 | sweet dreams | Lune's second gift | 2 | every villager within 20 m (not the spirits) dreams sweetly tonight: they wake happy, smiling about it till 2 in the afternoon |

**Enchanting.** After 6 brews, 0 in the spells menu opens its enchanting page (0 again goes back; 9
turns it). Enchanting binds a charm into everything of a kind you own, for good: it uses one charm from
your bag and 2 power. You need to own the thing (a placed lamp post or planter, a made music box or
telescope, the tool, or a home for the last three). `PVC_ENCHANT=0` opens the page on frame 30 and
`PVC_ENCHANT=k` enchants thing k on frame 20 (test aids).

| # | Enchant | Charm | Then |
|---|---------|-------|------|
| 1 | lamp posts | glow charm | lit day and night, a soft violet |
| 2 | music box | laughing charm | villagers within 40 m dance along (12 m before) |
| 3 | telescope | moonwater | at night it swings round to the forest and lake spirits' lights: how far, and which way |
| 4 | pick | fleetfoot tonic | digs twice as fast |
| 5 | axe | fleetfoot tonic | chops twice as fast |
| 6 | fishing rod | angler's charm | the fish bite sooner (the wait ×0.55) |
| 7 | planters | bloom tonic | a wildflower into your bag from each, every morning |
| 8 | garden beds | wildwood draught | what you plant grows two days for each day watered |
| 9 | bed | featherleaf draught | you wake with one more power than your most |
| 10 | stove | friendship brew | every dish cooked at it makes two |

**Enchanted pieces.** Once you can enchant, the workbench's inventions page (0 from the yard's page) has
two magic pieces as well, made with a charm and set down in the house like the music box:

| Key | Piece | Made from | E |
|-----|-------|-----------|---|
| 6 | a crystal ball on a turned wooden pedestal, its violet mist slowly turning | 2 chunks of stone, a glow charm, firewood | shows where a villager you know is and what they're doing (at work, at the market stall, chatting by the pump, by the fire, out on their village's green or out walking, indoors or asleep), how far and which way, and puts them on your compass; each E the next, fondest first |
| 7 | a magic mirror: an oval glass (a true mirror) in a gilt frame between two posts | 2 iron ore, truth tea, 2 firewood | what a villager you know thinks of you (from "hardly knows you" to "holds you dear"; cross, a little hurt, giddy from a love potion, head over heels as your sweetheart; and whether they hope you'll ask them out), their mood, who their heart is set on (devoted to their partner, secretly sweet on someone, or not the courting kind) and the gift they'd love most (now known, as if they'd told you); each E the next, fondest first |

**The forest spirit.** Once your magic wakes, villagers who like magic (or don't mind it) and know you
tell you the old story: a light walks in the woods by night, which way from the village, and what it
likes. It's out from half past eight in the evening until half past four, in a glade ringed by trees
70-170 m from the first village (the game picks the same one every time), seen only by those whose magic
has woken and only from within 45 m: a soft green light drifting
over the grass that keeps a couple of metres from you. While it's shy, run at it and it winks out for the
night. Within reach, E (APPROACH THE LIGHT, later SPEAK WITH THE FOREST SPIRIT) offers it mushrooms or
berries from your bag, once a night: each gift wins a little more trust, and it shines brighter. The second
teaches speak with animals, the third leaves you a bloom tonic and a friendship brew, the fourth makes you
a friend of the wood: animals no longer run from you while you walk. Villagers who told you the story
marvel when you're its friend. `PVC_AUTOSPIRIT=1` presses E at the spirit on frame 40 (test aid).
Running means holding Shift (or the test's run): walk, and it stays.

**The spirits as people.** Once a spirit trusts you (its first gift), it shows you its shape: a MakeHuman
person at its place, its light over its head, its skin and hair glowing softly in its own color (`PVC_SPIRITGLOW=x` sets the strength; 0 none). Sylva, the forest's, is a tall antlered woman with moth
wings in a long green dress; Marin, the lake's, a pale man in a robe who stands on the water; Ember, the
hearth's, a short woman with faun horns in a tunic who sits on the hearthstone a step aside from the stove (at the stove
itself E still cooks). From then on E talks to them like anyone: their own hellos, and things only they
know instead of the village's news; gifts (what each loves, once a night) are how their trust grows and
what they teach; Ask about... gets their own answers. Friendship grows as with villagers, and they're in
the villager book with portraits. Each has its own thing to do together in Do something... (in a picnic's
place, since spirits don't eat): WATCH THE STARS with Sylva, LISTEN TO THE LAKE with Marin, TELL FIRE STORIES
with Ember. You sit down facing them for 14 s while they talk; once a night, a little friendship, and they
remember it (`PVC_AUTOSOCIAL=12` picks it in tests). Any of the three can become your sweetheart (Sylva is slow to warm, Ember bold); a
spirit who says yes to marrying you weds you there and then, by night, since it can't come to the green.
The village has its say: each grown villager who knows you remarks on it once when you start courting a
spirit and once when you wed one, by nature. The dreamy, curious and wise are delighted (+2 friendship),
worriers fret and the grumpy and practical think it unnatural (-2); the rest just talk.
Spirits don't walk with you, come to parties, start families, take
work, court villagers or tire at night; villagers don't count them as friends. They join the villager list
the day your magic wakes (after anyone who joined that day), so saves keep everyone's place.

**The lake spirit.** Once a villager has told you of the forest spirit, they tell of an older one: a
shimmer that rises from the water on still nights, which way from the village, fond of fish and wildflowers.
It's out at the same hours, a little way off a gentle shore near the first village (the nearest water
deep enough, 40-220 m off), a moon-blue light low over the water, within reach of E from the shore (5 m).
It's shy like the forest spirit. Its second gift teaches call the weather, the third leaves two angler's
charms, the fourth makes you a friend of the lake: fish bite sooner, and with the angler's charm every
one is a big one.

**The hearth spirit.** Once you have a house (and a villager has told you of the forest spirit), they
tell you every hearth has a spirit. Late at night (the same hours), an ember glow wakes at your stove's
door. It isn't shy of you. Until you've visited it tonight, E at the stove is LOOK INTO THE FIRE (later
SPEAK WITH THE HEARTH SPIRIT) instead of cooking: it takes firewood, else any dish you've cooked. Its
second gift gives you one more power, the third two glow charms and a friendship brew, the fourth one
more power again (5 a day in all).

**The mountain, wind and moon spirits.** Once your magic is awake, three more spirits join, each a
MakeHuman person from their first gift like the others, each befriendable and courtable, each in the
villager book. Villagers tell of them in turn (the mountain after the forest, the wind after the mountain,
the moon after the wind), and where to find them. Each has its own likes, its own thing to do together and
a spell at the second gift:
- **Tor, the mountain spirit**, a huge grey-bearded man in a Norse tunic (grumpy, slow to warm), on the
  top of Grey Crags: the highest ground near it that's level enough to stand on. He likes ore or stone and
  hates flowers. WATCH THE VALLEY with him. Second gift: unearth; third: three lumps of ore and two
  stones; fourth: as his friend you dig twice as fast.
- **Skye, the wind spirit**, a white-haired woman with dragonfly wings (curious, bold), on the top of
  Sunrise Hill, out only on cloudy or rainy nights. Wildflowers or berries; not stone. LISTEN TO THE WIND.
  Second gift: tailwind; third: two featherleaf draughts; fourth: you run 15% faster (not while flying).
- **Lune, the moon spirit**, a silver-skinned man in a dark kimono (shy, slow), in the open meadow
  farthest from the trees within 90-320 m of the first village, out only on clear dry nights. Herbs or
  mushrooms; not vegetables. WATCH THE MOON. Second gift: sweet dreams; third: two moon charms; fourth:
  each morning you wake from a dream of what a villager you know would love (one whose likes you didn't
  know yet), and it's known from then on.
They join after the first three (the day your magic woke, or the day you load a save from before them),
so saves keep everyone's place.

**Homes, moving out and newcomers.** Each village has an empty house. At the turn of a season,
half the time, the oldest grown child of a village (20 to 39, single, with no children of their
own) who still lives with a parent moves into an empty house there; they tell you about it, and so
do their family and neighbours. Half the time, a house that has stood empty two seasons or more
(from the start, or since the last of its people passed on) draws newcomers from over the water:
one person or a couple, with a surname new to the island, one household a season at most. Word
goes round their village, a neighbour asks you to take them a loaf of bread to say welcome, and
they introduce themselves the first time you meet. They grow older like everyone else, can take
up work nobody else is doing, and a couple can start a family.

**Shared memories.** Villagers remember things you did together: a picnic (and what you shared),
a game of catch, a song by the fire, a dance, a hug or cheering them up when they were low, your
joke, making peace for them, a gift worth keeping (something you cooked or made, or their
favorite), a hand at their work, a favor done, a walk, their wedding (if you came), the day they
said yes to you and your own wedding, and bringing them together with their sweetheart. Once
you're FRIENDLY they bring one up now and then, as a hello or later in a talk ("That walk we took
last spring was lovely"): at most every third day, each thing once until it happens again or a
year has gone by. The villager book lists the latest under TOGETHER, and a language model is told
of them too.

**Moods.** Each villager has a mood, shown beside their name when you talk (HAPPY, IN HIGH
SPIRITS, SAD, CROSS, TIRED, UNWELL; nothing when they're content) and on their face. It comes
from their nature (a cheerful soul starts higher than a worrier; a grumpy one turns cross
where others get sad), their day (a need on their mind, missing a friend, illness, rain,
a festival or market day, being up late) and what's just happened: something that went well
lifts them for a few hours, something that went badly stings for as long. It shows in how
they greet you too, and a language model told their mood lets it colour its lines. Friends
wave hello; others nod. Villagers chatting with each other laugh, nod and shrug now and then,
and at a gathering some dance or clap along.

**Faces.** Villagers look at you while you talk, and when you're close in front of them. Their
eyes flick about a face the way people's do, and now and then they glance away, more often and
lower when they're sad, shy or tired. They blink at uneven times, and their mouths move while
they say a new line. A laugh or a gasp shows their teeth, and a smile lifts their cheeks. Skin is soft-shaded and
warm rather than hard-edged, and villagers come in all shapes: some are fuller, some freckled,
some rosy-cheeked, a few with a beauty mark.

**Doing things together (8).** CHAT A WHILE, TELL A JOKE, PAY A COMPLIMENT, HUG, DANCE,
CHEER THEM UP, ASK HOW THEY ARE and TEASE. Greyed out: not yet (a hug needs a FRIEND, dancing
and teasing at least FRIENDLY; cheering up needs someone sad, cross, tired or unwell). Whether
it goes well depends on your friendship, their mood, their nature (the joker loves a joke and
a tease, the shy one doesn't; the warm one gives the best hugs; everyone dances at a festival)
and how often you've tried it today (the same joke again wears thin). Both of you act it out:
you hug, they hug back; they laugh at your joke while you shrug at the punchline; you dance
together. Going well: a little friendship (at most 8 a day from these, each) and a better mood;
going badly: a little less, and a sour mood for a while. Asking how they are always works:
they tell you why they feel the way they do.

9 MORE... turns to the second page: HIGH FIVE (you step in, hands meet), PLAY CATCH, SING A
SONG, HAVE A PICNIC, MAKE PEACE and ASK THEM OUT (see "Your own sweetheart" below). Catch and picnics are for the daytime and dry weather,
singing is for the evening (or a festival), and all three need you to be at least FRIENDLY.
A picnic shares something from your bag (a dish first, then bread, apples, berries...):
greyed out with nothing to share. When one goes well it runs for a while: for catch they step
back a few meters and you throw a ball between you, underarm, in turns; for a picnic you both
sit on a blanket in the grass, facing each other, and eat; for a song you stand side by side,
facing the fire if there's one near, and friends nearby sing along. Walk off to stop early.
MAKE PEACE is for someone who has fallen out with another villager (below): talk them round
and they make it up, and both are glad of it.

**Deeper talks** (9 MORE... again: the third page). Each lands by their nature, their heart and their mood, and can go wrong:
- FLIRT (FRIENDLY and up; never with anyone under 18). The cheerful, jokers, dreamers and bold hearts enjoy it; the grumpy,
  the wise and those who'd rather stay friends don't; your sweetheart loves it. One who's spoken for (married, engaged or
  courting someone else) says so, and if you have a sweetheart they take it worse. A good flirt leaves a spark: for a few days
  they're readier to walk out with you (it adds to their friendship when you ASK THEM OUT, fading a little each day). Your
  sweetheart can see you flirt with someone else, or hear of it, as with a hug or a dance (more jealous than for a compliment).
- SHARE A SECRET (a FRIEND). They keep it and tell you one back: their own (by nature), sometimes who they have a soft spot
  for, or who they can't warm to. Jokers and the curious may not keep it so well.
- SWAP GOSSIP. They tell you the talk about someone of their village (one they don't get on with, or a happy bit of news).
  The curious and jokers love it; the warm and the wise won't have it. Now and then word gets round, and the one you
  gossiped about thinks a little less of you.
- TALK ABOUT LIFE (a FRIEND). Their hopes and fears, by their nature; easier of an evening, and the most friendship of any talk.
- ASK ON A DATE (a FRIEND, 18 and over): with your sweetheart, or someone who could court you; with anyone else it's
  GO ON AN OUTING, as friends. Then pick where (greyed, with the reason, when you can't):
  - A MOONLIT WALK BY THE LAKE (6:30 pm to 1 am): the nearest shore.
  - STARGAZING ON THE HILL (8 pm to 3 am): the highest ground nearby.
  - DINNER AT YOUR HOME (5 pm to 10:30 pm): needs a home of your own and a cooked dish in your bag (they eat it).
  - A DANCE BY THE FIRE (6 pm to 11:30 pm): the nearest fire.

  If they say yes (not when they're cross; one who's spoken for comes as a friend) they walk beside you, and a magenta
  marker on the compass shows the way. When you're both there, three moments follow. Each has three choices, keys 1-3:
  sweet, funny, deep, bold or quiet. Each nature takes them differently (a joker loves the silly one; the shy don't like
  bold), and so do their heart and mood. Then it ends WONDERFUL, NICE or AWKWARD: friendship (+8, +4 or -1), a memory of it,
  and, if it was a date, a spark like a flirt's. E leaves early (it goes worse), and so does walking off. Once a day with each
  person. Asking someone else out while you have a sweetheart counts for jealousy like a flirt.

**They come to you.** Now and then (every few game hours at most) a villager who knows you
and is free walks over and asks: a chat, a joke (they tell it), a high five on a good day,
a game of catch, a picnic around midday (their food), a song by the fire of an evening, a
dance at a gathering, or, if they're low and you're close, a hug. 1 YES does it with them,
almost always gladly; 2 NO, THANKS leaves them a little disappointed for a while; E just
talks. Strangers come over only if they're the outgoing sort. Friends standing about a little
way off sometimes wave to you across the green.

**Close friends and your sweetheart.** The closer you are, the more it shows. Passing by, a
CLOSE FRIEND or your sweetheart lights up and cheers where a friend would wave. A close
friend's hello depends on their nature (the grump: "you're the one person I never mind
seeing"). A FRIEND you haven't talked to for three days or more has missed you and says so
("Four days and not a word!"), and will come looking for you from farther off; your
sweetheart misses you after two. A friend who comes over may ask to do again something you've
done together ("Another picnic? We had such a time of it last spring."). When you say 5
GOODBYE, friends and your sweetheart see you off ("Don't be long, love. I'll keep the fire
going."; good night late in the evening); E ends it straight away. Wearing something one
villager made you, others recognize the work.

**Tastes, falling out and making up.** Everyone has something they love doing with you and
something they can't abide, from their nature but their own (a grump may love a quiet chat
and hate a high five; a joker loves a tease; a shy one can't bear to dance). What they love
goes better and pleases them more; what they can't abide mostly goes badly, and they say so.
Ask WHAT DO YOU LIKE? a second time and they'll tell you both; the villager book keeps what
you know. Doing what they don't like, a tease gone wrong, a present they dislike, or turning
them down when they come to you all hurt a little, fading by the day. Enough at once and
they're upset with you: a cold hello that says why, no doing things together, they won't come
over, and their friends and family hear of it ("Go and say sorry - they'll come round"). Talk
to them and choose 7 SAY SORRY. The warm and cheerful forgive at once; others want a day; the
grumpy and the worriers two. A present they'd like (their favorite, something you cooked,
grew or made) is a start, and they forgive you when you say sorry. Leave it long enough and
they'll let it go on their own, but only making up is remembered between you.

**Hearts.** Love goes differently for different villagers. Most are steady. Some are slow to
warm (mostly the shy, worriers, the wise and the practical): they want to be very close before
they'll walk out with you ("I'm slow to these things - give it a little more time?"), rarely
ask first, and take twice as long before they'd marry, among themselves too. A few are bold:
they ask you out sooner, may ask again after a no, and are ready to marry sooner. And a few
would rather stay friends with everyone: they turn you down kindly, with no hurt, and never
court anyone. Flirting goes the same way: the bold flirt back (and like you a little more for
it), those who'd rather stay friends shrug it off with a smile, and the slow are flustered even
when you're friends. Once you find out, the villager book says how their heart goes. Your sweetheart
can be jealous: a compliment, a hug, a dance or a flirting word with someone else where they can see
(within about 30 m, outdoors) hurts them. Out of their sight, one of their family or friends from
their village who's near you (within 15 m) may see it and tell them: it stings half as much ("Bram
tells me you were with Elin earlier. ...Is there something I should know?"). They'll mention it
("I saw you with Elin earlier. ...Never mind. It's nothing."), and enough of it and they're upset
with you, until you say sorry. How much it stings goes with their heart: the bold shrug off more,
the slow to warm take it harder. A few (about one in twelve) aren't the jealous sort at all: they
say so ("Ha - don't look so worried. I'm not the jealous sort."), and the book notes it.

**Company.** Villagers differ in how often they want to see you. Most like a visit now and
then. Some love company (mostly the cheerful, the soft-hearted and worriers): they miss you after
two days, your friendship fades sooner when you stay away, and coming by the day after counts a
little more ("Back again! I do love it when you come by every day."). Others like some room
(mostly the grumpy, curious, dreamy and practical): they don't miss you until five days, your
friendship holds for six, a visit after three or four days is just right and warms them a little,
but coming by four days running is a bit much ("You'll wear a path to my door"), and that day's
talk counts for nothing. They tell you when you ask about themselves, and the book's profile shows
it under Company once you know.

**Anniversaries.** Each year to the day after your wedding (a year is four seasons, 28 days)
is your anniversary. The day before, a note says it's tomorrow; on the day, another says it's
today, and your partner greets you with it ("A year today since we wed! Do something with me
today - a dance, a picnic, anything. Just us."). Do something together (anything from DO
SOMETHING... but what they can't abide, and they'll gladly say yes) or give them a present, and
they thank you for it, it's remembered, and they bring it up later. Let the day go by and the
next morning they'll say "You forgot what yesterday was, didn't you?". That stings, and on top
of other hurts it can leave them upset with you. Married life changes over the years: newlyweds
are still giddy about it, and later they talk of all the years together. The villager book shows
how long you've been married and when the anniversary is. Villagers who married each other in
play mention their own anniversaries too.

**Emotes (Z).** Wave, cheer, dance, clap, laugh, bow, shrug or think, wherever you are; 9 for
more: blow a kiss, beckon over, nod, shake a fist, sing.
Villagers within about 12 m look over; those who know you answer: a wave back, a bow for a
bow, cheering and clapping, and good friends (or anyone at a festival) dance along. Strangers
might nod or clap; someone cross just looks. A blown kiss: your sweetheart blows one back,
friends giggle, the rest are taken aback. A shaken fist: the cross shake one back, everyone else
is startled. Beckon: the friend you face, within 15 m, comes over to talk (if they're free).
Friends who see you across the way sometimes wave (your sweetheart may blow you a kiss): answer
with a wave, bow, nod or kiss in the next few seconds and they're pleased (a little friendship,
once a day; the emote menu says who waved).

**Talking and reactions.**
- Questions: now and then someone you know comes over with a question about you: where you were
  before the island, your favourite season, what you're hoping for here, cats or dogs, whether you
  believe in the spirits, and (once each) what you make of someone they feel strongly about. Your
  answer matters: the same favourite as theirs and they're delighted; run down their friend and
  they're hurt, and word may get back. Whoever asked remembers (and brings it up: the season you
  love when it comes round, the home or magic you hoped for), and it gets round to their friends
  ("Ida tells me you're from the mountains!"). The villager book's YOU TWO says what each knows.
- What they see: villagers react to what's in your hands (a guitar: "play us something"; a blade
  or bow, by nature: the worried are nervous, the practical approve, given the wolves; a sceptre,
  by how they feel about magic), to horns, wings, a tail or a mask, to your being soaked from the
  lake, and to your being up in the small hours. After a parting, friends come to comfort you.
- Inside jokes: a joke, a tease or a prank that goes down well with a friend can start one ("the
  goose", "the soup", "the singing frog"...). It comes up now and then; three good laughs later
  it's a running joke, and every time it comes up it warms them a little. Shown in the book.
- Compliments and teasing on a topic: PAY A COMPLIMENT and TEASE ask "on what?": their looks,
  their cooking, their work, their way with magic. Each villager is proud of one: compliment that
  and it lands better and means more (and the book notes it, and the menu marks it after); tease
  them about it and it stings, unless they're a joker.

**Group moments.**
- INTRODUCE A FRIEND (do something, page 6): you bring over the nearest villager you know who
  isn't yet close to them. Whether they hit it off is luck and their natures (a warm or cheerful
  soul gets on with most; a joker and a grump rarely do). Once a day.
- PICNIC WITH FRIENDS: with food in your bag and friends about who are free, up to three of them
  sit round the blanket with you and the one you asked. Everyone grows a little closer, to you
  and to each other. Takes two portions of food if there are three or more of you.
- SAY A FEW WORDS: only at a gathering (a festival, the feast, midwinter, your party or a
  wedding). Choose a toast, a funny story, thanks or a song; everyone near takes it their own
  way, cheering or shrugging. Once a day.
- Joining a chat: talk (E) to someone who's standing chatting with a friend and they ask you to
  settle what they were on about (the best season, the biggest pumpkin...). Side with one, call
  it even, or tell a joke instead; the one you didn't side with may mind, unless they're easy
  going. Once a day for each pair.
- Waved over: friends chatting 4 to 12 m away sometimes wave you over to join them.

**Villagers among themselves.** Each pair gets on well or less well, from chance, living in
the same village and their natures (a warm soul gets on with most; a joker and a grump
don't). Out and about, villagers now and then walk over to a friend who's standing nearby and
stop to talk for a while, laughing and nodding. Most chats bring them a little closer; now
and then (more often between those who don't get on, or when one is cross) it ends in words:
both cross, jabbing fingers, then off their separate ways. The village gossips about it (and
about who's become thick as thieves), and those two avoid each other until they make up,
usually a day or two later, or sooner if you MAKE PEACE. The villager book shows each one's
friends, and who they've had words with or don't get on with.

**A walk with a close friend.** Ask a CLOSE FRIEND (6 while talking) and they'll come along
with you, unless they're working, ill, it's getting late (after half past six) or you've
already walked together today. They keep beside you, a little behind on your left (or right,
if the left can't be stood on), at your pace. If you run off, they catch up from out of
sight; if you wade into the lake, they wait on the shore. Now and then they say something:
about a place you've come to, someone you pass, the view from high up, the weather, the
season or the hour. Every minute or so they may find something growing wild for you, which
goes in your bag. The walk ends when you choose 6 YOU CAN HEAD HOME NOW, go into your
house, or it gets dark (half past seven); then they go back to their day. A walk of a
minute or more brings you a little closer (4 friendship), once a day.

The errand you're on is shown under the compass with its distance, a magenta mark on the
compass points to where to go next, and a magenta arrow over the place or person (when it's in
view, with its distance). Finished errands count as FAVORS on the HUD. The newest errand is
the one you're on; the others wait (and still count what you do for them: a place visited,
a thing found, enough gathered). Choose another in the book, or just talk to the villager a
waiting errand is from or for: it becomes the one you're on. When one's done, the next one
waiting takes its place.

**The villager book (J).** A window with two pages; A/D turn between them, J closes it,
and you stand still while it's open.

The first page lists your errands (the one you're on first) and then everyone you've met down
the left, each with their portrait (or their initial), three hearts for your friendship (filled up to
FRIENDLY, FRIEND, CLOSE FRIEND) and a mark when something's up: ! upset with you, a star
wanting a hand, a heart your sweetheart, an arrow the one you're following. Q changes the
order: by friendship, who needs you (upset first, then wanting a hand), not seen lately, or by
name. Before the empty house is yours, the top of the list counts the friends it takes; the
bridge's progress shows there too.

**Portraits.** Talk with someone for a moment and the game takes their picture: a small
head-and-shoulders portrait, path traced while they stand facing you, for their badge in the list,
their profile, and the top of the talk box from then on. It's retaken if their looks change. They're
kept beside your save (`saves/game_open.txt.portraits`, about 50 KB each). `PVC_PORTRAITS=0` turns
them off.

Choose someone with W/S (or the arrows) and their profile fills the right:
- At the top: their name and work, their village, their age (once they've told you about
  themselves), tags (UPSET, SWEETHEART or PARTNER, FOLLOWING), and your friendship: a bar with
  marks at each level and how many points to the next.
- ABOUT: what you've learned of them. Age and nature (ask them about themselves), what they
  like and dislike as gifts (ask what they like), what they love to do with you and can't abide
  (you find out together), how their heart goes in love, their favorite color (once they've
  said, or made you something in it; their badge takes that color). What you don't know yet
  shows as ?, with a line on how to find out.
- FAMILY: their relatives you've met by name, each with your hearts for them, those away or
  passed on once they've told you, how many you've not met, and who they're courting or
  engaged to.
- FRIENDS: who they're close to, and who they're at odds with or had words with.
- YOU TWO: your courting or marriage, the latest things you did together, and the last thing
  you said to them that stuck.
- NOW: where they are and how far, what you've done together today, why they're upset (and to
  say sorry), whether they want a hand or you can lend one at their work, and their story.

E on an errand: it's the one you're on. E on a villager: follow them, a cyan mark on the
compass and an arrow over their head, until you reach them (E again stops). The second page
lists your life goals with a dot for each milestone; the chosen one's milestones, rewards and
next step are on the right.

**The look of the menus.** Text is set in Noto Sans, and keys show as keycaps. Panels have
rounded corners and soft shadows. The talk box puts the villager's name at the top, with how
they seem in a tag beside it.

**Gathering.** Things grow wild all over the island: mushrooms under trees, berries
beside bushes, herbs on hillsides and high ground, wildflowers in low meadows. Walk over
one to pick it into your bag; it grows back after three days. Villagers ask you to
gather some (the compass points to the nearest), love them as gifts, and herbs cure the
ill.

**Deadwood and the axe.** Fallen branches lie by about one tree in three, and driftwood
lies along the shores of the sea and the lakes. The first time you lend the woodcutter a hand, they let you keep the axe
you used (or they give you their old one once you're FRIENDLY). Then E
beside a fallen branch splits it: you stand by it and chop for six seconds (a bar shows how
far along; a move key stops), and a bundle of firewood goes in your bag. The branch is gone
for four days, then another has fallen there. While you're bringing someone firewood, the
compass points to the nearest deadwood instead of the woodcutter. The woodcutter notices
how much you've split.

**At work.** Most villagers have a job and go to work for part of the day: the fisher
stands on the lake shore with a rod, the farmer hoes a strip of field, the woodcutter
chops at a tree, the keeper of the green sweeps it. The old are retired. The talk prompt
shows the job once you've met them (E TALK TO ANTON THE FISHER). Workers chat about the
work, and a friend at work gives you some of it once a day: a fresh fish, a basket of
vegetables, a bundle of firewood. These go in your bag like any gift, and helping a
worker is often rewarded with them too.

**Lending a hand.** Anyone at work, friend or not, will take your help once a day: talk to
them and press 6 LEND A HAND. You pick up a spare tool and work beside them for 15 seconds
(an axe at the woodcutter's tree, a hoe, the seed bag or a basket in the field, a rod by the
lake, a broom or shovel on the green); a bar shows how far along you are, and a move key
stops. Then they give you some of the work to take home (firewood, vegetables or a fish; the
keeper of the green just thanks you) and like you a little more.

The work shows. Beside the farmer's furrow are four beds of cabbages that ripen over two
and a half days; when one is ripe, the farmer's next spell of work there harvests it and
sows it again. By the cooking fire stands a woodpile: each spell of the woodcutter's adds
logs, and the fire burns some every night and one for each dish cooked there. The fisher
hangs each fish caught on a drying rack up the bank, and it's empty again the next morning.
All of it is kept in the saved game.

The work follows the seasons. In spring the farmer sows from a seed bag, in summer hoes, and
in autumn brings in the harvest with a basket (a friend gets two baskets then). In winter the
field lies bare under the snow, so the farmer splits logs at the woodpile by the fire, and
gives you firewood instead. The woodcutter stocks up in autumn, and on cold winter nights the
fire burns more. The fisher's float bobs out on the water, and in winter they fish through a
hole in the ice. The keeper of the green sweeps the leaves into heaps in autumn and shovels
the snow into heaps in winter; the heaps grow through the season and are gone when it turns.
What they say about the work changes with the season too.

**Their own stories.** Once a villager is FRIENDLY, they may ask for help with something
of their own that takes three chapters, one a day: the fisher wants a boat mended, the
farmer a scarecrow built, the keeper of the green a bench by the fire, the woodcutter a
signpost for travellers, and the retired want to find an old friend again. A chapter is a small errand (bring firewood, ask the
woodcutter for pine tar, cook them a meal, visit a place, deliver a letter), asked with
1 WHAT DID YOU NEED? or offered in the news. The HUD names the story and its chapter.
When the last chapter is done, it stays in the world: the boat moored on the lake near the
fisher's spot (on open water, so they can row out in it), the scarecrow past the farmer's crop beds, the bench by the fire, flowers
beside the old villager's door, and the signpost by a path near the green, its three
green arms pointing the way to three of the island's places. They thank you with a present and become closer friends,
and the village talks about it.

**Their second stories.** A few days after their first story ends, once you're a FRIEND,
each of them has another. The fisher wants a jetty so they can climb into the boat dry-shod
(planks, a coil of rope, a stew to eat on the end of it); the farmer wants bees for the beans
(wildflowers round the hive, a wild swarm to find, jars for the honey); the keeper wants a
well on the green (stones to find, a bucket from the woodcutter, tea with the first water);
the retired villager wants a bird table by the door (firewood, berries to tempt the birds,
seed for the winter); and the woodcutter carves a bear from an old stump (a place to look
for one, a borrowed chisel, a grilled fish for the carver). The jetty reaches out from the
shore near the boat, and you can walk out on it: the fisher fishes from its end some
mornings, and so can you, out over deeper water where big ones bite twice as often (a friend
walking with you waits on the shore). Where the beach by the boat shelves too gently for it,
it goes out from the bank by their spot instead. The straw hive stands by the crop beds among its flowers, the well with
its roof and bucket stands on the green, a robin and a finch sit on the bird table, and the
bear sits on its stump by the woodpile, a carved fish in its paws.

**Cooking.** The village has a cooking fire by the green: a ring of stones with a pot
on a tripod over flickering flames (sparks rising, a thread of smoke above) that light
the green after dark (after dark you also carry a lantern). Stand beside it and press E to see the recipes (the
ones you have the ingredients for are green), then press a number to cook one into your bag:
- mushroom soup: mushrooms and vegetables
- berry pie: 2 berries and eggs
- grilled fish: a fish and herbs
- herb tea: herbs and wildflowers
- vegetable stew: 2 vegetables and firewood

Once the tinker's mill is grinding (or you have flour), five more come into the menu (8 to a page;
9 turns it). E at the finished mill's door gives you 3 sacks of flour a day:
- griddle cakes: flour, eggs and honey
- pumpkin pie: flour, a pumpkin and eggs
- apple turnover: flour and apples
- fish pie: flour, a fish and vegetables
- herb flatbread: 2 flour and herbs

They're dishes like the rest: everyone loves them, you can share them at your table, and once there's a
mill villagers sometimes ask you to cook one. The life goal's "Cook every recipe" counts the first
five. `PVC_COOKPAGE=2` turns the cook menu to its second page and `PVC_AUTOFLOUR` presses E at the
mill's door on frame 30 (test aids).

Everyone loves a dish you cooked yourself, nearly as much as their favorite thing. Some
days a villager is too worn out to cook and asks you to make them one: the compass
points to the fire until it's cooked, then to them.

**Friends and gifts.** Each villager's friendship with you grows a little the first time
you talk each day, more when you help them, and fades if you stay away for more than
three days. The talk prompt shows where you stand (FRIENDLY, FRIEND, CLOSE FRIEND);
friends greet you warmly and close friends give you a present every few days. Helping
often earns a gift as well. What you're given goes in your bag (bottom right): while
talking to someone, choose 4 (give a gift), then 1-9 gives them that item. Everyone has
something they love and something they don't. The others let slip what someone loves, or
ask (3, what do you like): once you're FRIENDLY they'll tell you both. A loved gift counts
for a lot. Food someone needs to borrow, or herbs for someone ill, meets their need on
the spot.

**A place of your own.** There's an empty house by the path, east of the green, and the
villagers mention it now and then. Once you're friendly with three of them, the next
one you talk to hands you the key. Inside, its lantern is lit day and night:
- the bed: press E beside it from 8 pm to sleep till 7 in the morning; the game saves.
- the stove: cooks like the village fire.
- the chest: press E to open it. 1-9 puts one of that bag slot in, Shift+1-9 takes one
  of that chest slot out. It holds up to 99 of each kind, and it's how to reach the 10th
  and later kinds in your bag (put some away and the rest move up).
- the workbench, under the side window: press E to see what it makes, then 1-4 to make one
  into your bag: a flower wreath (3 wildflowers, herbs), a herb sachet (2 herbs,
  wildflowers), a carved wooden bird (2 firewood) or a wooden spoon (firewood). Anything you
  made is a gift every villager is touched by, nearly as much as a dish you cooked.
- the shelf, on the other side wall: press E, then 1-4 to put something you made on show
  (from your bag) or take it down again. The wreath hangs on your front door, where
  passers-by see it; the rest go on the shelf. Villagers mention the wreath now and then, and
  a friend who calls on you admires what's on your shelf.
- your wardrobe, on the back wall between the bed and the stove: press E to open your clothes
  (the customizer's CLOTHES tab). Click a piece to put it on (shoes: BARE; hat: NONE). Pick a
  slot under DYE AND SEW FOR, then:
  - DYE: a swatch dyes what you wear in that slot, using one of what the dye is made from:
    berries (bilberry blue), wildflowers (buttercup yellow), herbs (nettle green), mushrooms
    (mushroom brown), tomatoes (red), carrots (orange), firewood (charcoal grey) or eggs
    (eggshell white). Hover a swatch to see which. Swatches you have nothing for are dimmed.
  - SEW: makes a new piece in undyed linen and puts it on. Tops and bottoms take 2-5 herbs, a
    beanie or cap 2 herbs, a straw hat 3 wildflowers. Shoes can't be sewn.
  You start with what you had on. Up to 24 pieces. Villagers notice: someone you've talked to
  remarks on what you changed last when they next see you, and is pleased (friendship, once a
  day, changed or not) if you wear their favorite color or something they made you. A villager
  at FRIEND level makes you a piece in their favorite color, once. Keep wearing it and they bring
  it up by name every few days ("Still wearing the bilberry blue jacket I made you!"); in their
  color, now and then, they say it cheers them; and a FRIEND who hasn't seen you in their piece
  for ten days mentions it lightly, once a fortnight. Your sweetheart seeing you in what someone
  else made you (not their family) feels a pang, as jealous as they are ("That scarf - Ida made it
  for you? Hm. It's... very nice."); in what they made you, they're happiest of all.
- furniture: the workbench also makes a chair (2 firewood), a table (4 firewood) and a
  woven rug (3 wildflowers, 2 herbs, berries), keys 5-7. A piece goes straight into your
  arms and is carried in front of you, turned to face you (square to the walls or diagonal:
  turn to turn it). Press E to put it down. It goes anywhere inside the house that's clear of
  the walls, the other furniture and the doorway; a rug only needs to be clear of other rugs,
  since it goes under things. Where it won't fit it shows red. Press Q beside a piece to pick
  it up again (E too, for a table or rug). Up to 4 chairs, 2 tables and 2 rugs, 8 pieces in
  all; one carried at a time.
- sitting: press E beside a chair to sit on it; E again (with nobody to talk to) or any move
  key stands you up. You can talk to someone in reach while you sit.

**Your yard.** Press 0 at the open workbench to turn to its page of things for the yard (0
again turns back), then 1-6 to make one:

| Key | Piece | Made from | Up to |
|-----|-------|-----------|-------|
| 1 | a 2 m length of white picket fence | 2 firewood | 16 |
| 2 | a gate, which swings open when you or a villager come near | 3 firewood | 2 |
| 3 | a garden bench (E sits on it, Q picks it up) | 4 firewood | 2 |
| 4 | a lamp post, its candle lit from dusk to dawn | 2 firewood, honey | 4 |
| 5 | a planter of flowers | 2 firewood, 3 wildflowers | 4 |
| 6 | an arbor, an arch of slats with flowering vines to walk through | 4 firewood, 4 wildflowers | 1 |

Up to 28 pieces in all, apart from the house's 8. You carry one out like furniture, turned to
face you (turn to turn it), and E puts it down anywhere on the ground within 13 m of your
house. It won't go in the house, in front of the door, on a garden bed, in water, on a tree or
a rock, on a steep slope, or on another yard piece; where it won't fit it shows red and says
why. A fence or gate carried near the end of one already down snaps to meet it end to end, so
a line of them goes up straight and the corners close. Fences, gates, lamp posts and the
arbor's sides are solid: you and the villagers walk round them, and through a gate or under the
arbor. Q beside a piece picks it up again (E too, except for the bench).

A villager you're FRIENDLY with who's talked to you before mentions each kind of thing in your
yard once, the newest first. It's the Homesteader life goal.

**Design your home.** Press H at the open workbench to redesign the house itself. The view
moves outside to the path, and a panel lists what you can change. W/S choose a row, A/D change
it, and the house is rebuilt to match a moment later, so you see it as you go. Q/E turn the
view.

| Row | Choices |
|-----|---------|
| Width, depth | 4.6-9 m wide, 4-7.4 m deep, in 0.4 m steps |
| Wall height | 2.3-3.2 m |
| Roof pitch | low to very steep (0.9-3 m from the eaves to the ridge) |
| Door | where along the front wall |
| Front windows | none, one beside the door, or one each side |
| Back windows | 0-3 |
| Side windows | none, one or two in each side wall |
| Chimney | none, left or right |
| Floor | bare earth, floorboards or flagstones |
| Inner walls | none (one room), a bedroom, a workroom, or both |
| Bedroom width, workroom width | from 2.4 m (bedroom) and 2 m (workroom), as wide as the house leaves room for |
| Upper floor | none, or a bedroom upstairs: a second storey, up stairs along the left wall |
| Wing | none, left or right: a room against the back wall, through a doorway in that side wall |
| Wing width, depth | 2.4-4.5 m out from the side wall (less on a wide house), 3 m to the house's depth |
| Porch | none, by the door (3 m wide) or the full width: a deck, two posts and a lean-to roof |
| Porch depth | 1.2-2 m (less on a deep house) |
| Walls, timber, roof | 9 plaster colors, 5 timber colors, 7 roofs (tile, slate, moss green, thatch...) |

Inner walls make rooms. The bedroom is walled off round the bed on the left, with the wardrobe
against its wall; the workroom round the chest and the workbench on the right. Each has a doorway
near the front, and the walls reach up to the roof. The stove stays in the middle room with the
front door and the lantern. A house with a bedroom is at least 6.1 m wide, one with both 6.8 m: the
width grows to fit. Windows move clear of the walls, or go if there's no room. While you're on the
floor and inner-wall rows the view moves inside, high by the front wall (the roof would hide them);
Q/E turn it. A wing on the bedroom's side is reached through the bedroom, and a guest whose chair is in
another room goes through the doorways to it.

An upper floor puts a second storey on the house, 2.45 m high, with windows over the windows below
and one over the door. The stairs climb the left wall from the front to a landing at the back, and a
timber rail runs round the opening upstairs. The bed, the wardrobe and the shelf go upstairs, which
has its own lantern; the stove, the chest and the workbench stay below. A house with an upper floor
is at least 5.4 m wide and 5.6 m deep (the stairs need the run). The bedroom inner wall and a wing on
the left don't go with it (the bedroom is upstairs, the stairs take the left wall): those rows skip
them, and choosing an upper floor moves a left wing to the right. Things you made go downstairs only,
and your pets sleep by the stove. The upper floor's area counts in the cost like any other floor.

The wing is a little lower than the house, with its own roof, a window in its front and one at
its far end. Its doorway is as far back as the bed (left) or the chest (right) allow; the shelf or
the workbench on that wall moves forward of it if it must. Things you made go in the wing like
anywhere in the house (not across the doorway). Under the porch it doesn't rain, and the door
lantern hangs under its roof. In a small window the list scrolls with the row you choose.

ENTER builds it; ESC puts everything back as it was. Changing only the colors is free. A new
shape takes 2 firewood and the work. Every extra 6 square meters of floor (the wing's count) take
another firewood, and every extra 8 a chunk of stone. A new porch takes 3 firewood, a new inner wall 2, a new chimney or
flagstones 3 stone, floorboards 2 firewood, and no build takes more than a bagful (9) of either. The panel shows the cost in green
when your bag has it. Once it's built you step outside to see it. Your furniture follows the
walls. Anything you put down that's now in a wall, or a yard piece now under the house, comes
back to you to put down again. The garden beds stay either side of the door. Villagers you've
talked to remark on your rebuilt house, once each, in the three days after. The design is
saved with the game.

**A new house for newcomers.** South of Oakhollow, behind its houses, a plot is staked out and levelled,
with a notice board in front of it. Once your home is yours, E at the board opens the designer for a
new house there: a cottage, so only its size, walls, roof, door, windows, chimney, floor and colors
(no rooms, wing, porch or upper floor). The panel shows what it takes in all; ENTER stakes it out
(nothing paid yet) and ESC leaves the plot as it was. It then goes up in three stages, from what you
bring to the board (E puts in what's wanted from your bag): the footings (stone), the walls (firewood
and stone) and the roof (firewood), between 3 and 14 of each by its floor area. Each stage stands the
morning after the last of it is in, like the mill's; the villager book's notes say how far it is. The
morning after the roof is on, newcomers come over the water to live in it, and the first time you talk
to them they thank you for building it (and are a little friendlier for it). Other newcomers never take
the new house.

**The tinker, stone and iron ore.** One grown villager of the first village is its tinker: the
most practical (then the curious, then the wise), a retired one if there's a choice (the startup
log prints `tinker: NAME`). Once you're FRIENDLY they give you their old hammer and pick and teach
you to make a music box; once you're a FRIEND, a telescope. With the pick, E beside an outcrop
(boulders on the steeper hillsides, above the shore) digs for six seconds like splitting
deadwood: grey rock gives a chunk of stone; rust-veined rock, up high, a lump of iron ore. The
outcrop is spent for four days.

**Inventions.** At the open workbench, 0 turns from the house's page to the yard's, then (once
the tinker has taught you, or you can enchant: the crystal ball and the magic mirror, under "Enchanted
pieces") to the inventions, then back:

| Key | Invention | Made from | Up to |
|-----|-----------|-----------|-------|
| 1 | a music box with a brass horn: E winds it and plays a waltz, and you dance; villagers within 12 m join in or clap, as they're inclined | iron ore, 2 firewood | 1 |
| 2 | a telescope on a tripod: E looks up through it for 14 s (a move key stops): stars, a galaxy and the moon by night, clouds and a hawk by day | 2 iron ore, stone, firewood | 1 |
| 3 | a tall case clock, its hands at the hour and its pendulum swinging: E sets the hour it wakes you after a night's sleep (5-10; 7 without a clock) | 2 iron ore, 3 firewood | 1 |
| 4 | a weathervane, a gilt rooster on an arrow over compass arms, swinging with the wind (for the yard): E tells tomorrow's weather | 2 iron ore, firewood | 1 |
| 5 | a handcart with iron-rimmed wheels (for the yard): while it's in your yard, deadwood and outcrops give two at a time (room in the bag allowing) | 6 firewood, 2 iron ore | 1 |

The music box, the telescope and the clock go in the house like furniture (carried, E to put down, Q to
pick up); the weathervane and the cart go in the yard. E uses an invention, Q picks it up. The clock, the
weathervane and the cart are taught at the tinker's workshop (below).

**Mending.** Once you have the pick, villagers sometimes need something of theirs mended (a
weathervane, a garden wall, a kettle, a clock, a hearthstone, a cart wheel, a doorstep) and ask you
for 2-3 chunks of stone or lumps of iron ore. It works like a gathering errand: the compass points to
the nearest outcrop of that kind, and you bring them back. Others tell you who needs mending done, and
word gets round when you've done it.

**The mill.** Once the tinker has taught you both inventions, you've made one and you're FRIENDS,
they dream aloud of a water mill on the lake shore (the nearest gentle shore 25-160 m from the first
village; the startup log prints `Mill:`). A notice board marks its site. E there puts in what it wants
from your bag; when the last of a stage is in, it stands the next morning:

| Stage | Wants | Then |
|-------|-------|------|
| the footings | 8 stone | stone footings in the lake, and a pier for the wheel |
| the wheel | 6 firewood, 3 iron ore | the wheel up on its axle |
| the millhouse | 8 stone, 2 iron ore | stone walls and a slate roof; the wheel turns, the village has flour, and a fresh loaf waits in your bag each morning (once you have a home) |

The tinker remarks on each stage, and the villager book's notes show how far it's got. `PVC_MILL=n`
sets the stage (-1 to 3; `n.` with its materials in, standing the next morning; done, E at its door gives
you the day's flour: see Cooking) and `PVC_AUTOMILL`
presses E at the site on frame 30 (test aids).

**The tinker's workshop.** The morning after the mill is finished, the tinker puts up a workshop beside
their house: an open-fronted timber shop with a workbench, a vise, a big gear on the wall, an anvil on a
stump and a barrel of iron rods (the startup log prints `Workshop:`). By day (9:30 to 4) they hammer at
its bench, if they've no other trade. There they teach you, a step at a time: once you're FRIENDS the
clock; once you've made the clock, the weathervane; once you're CLOSE FRIENDS, the cart. `PVC_SHOP=1`
puts the workshop up already, once the mill's done (test aid).

**The lab.** Out past the first village, 26 to 50 m from its green on clear level ground, stands the
Lumen Lab: a white building with rounded corners, glass along the front and an open doorway facing the
green, a glowing band round its foot and a glass dome on the roof (the startup log prints `Lab:`).
Inside, three growth tanks glow along the back wall and a console stands by the right wall. It is run by
three people who were grown in a lab themselves, and it shows: flawless, tall and ageless, in the lab's
white. **Seraphine Vale**, the director (platinum hair, ice-blue eyes), works the console; **Lucien
Ardent**, the geneticist, and **Aurelia Lumen**, the biomancer (silver hair: the magic half of the lab),
tend the tanks. They work there from 9 to 5 and otherwise live as villagers of the first village:
friends, sweethearts, everything anyone else can be. The first time you talk with each, they say who
they are and what the lab does; after that, now and then (a day in three or so), a word on its work.
They join a new game on its first day, and an older save on the day it first loads with the lab.
They grow clones (below). `PVC_LABAT=x,z` puts the lab there (test aid).

**A hair for the lab.** Once the lab is there, the last page of DO SOMETHING... with a grown villager
(not a child, a spirit or the lab's own staff) offers two more things, until you have a hair of theirs:
- **ASK FOR A HAIR.** They say yes by how close you are (a stranger about one time in five, a close friend
  three in four), more readily if they're your sweetheart or family, or curious; less if grumpy or a
  worrier. Some (wise, grumpy or worried natures, now and then) refuse on principle, whoever asks. A no
  costs a little friendship, and asking again the same day gets the same answer.
- **TAKE A HAIR, SECRETLY.** A stray off their sleeve, or their shoulder just after a hug (much safer:
  caught about 15% of the time against 37%; curious and worrying natures notice more, dreamy ones less).
  Unseen, you have it. Caught, it's a scandal: they lose 15 friendship and are upset with you (SAY
  SORRY), you're more of a troublemaker in that village's eyes (Reputation), and for three days others
  there tell you what they think of it, once each. A hair taken unseen can still come out: each morning
  for ten days there's a small chance (6%, 10% with a curious or worrying one), with the same scandal and
  word in the morning news.

The lab's staff notice each sample you hold the next time you talk with one of them: glad of one
freely given, wary of one taken without asking (they can tell). Your samples are saved with the game.

**Clones.** With a hair in hand, DO SOMETHING... with any of the lab's staff (its last page) offers two
ways to grow a clone in the middle tank. Pick one, then whose hair (1-8; a hair taken without asking is
marked), then how many: 1 to 4 at once, each one taking another share of the makings (the list shows
what each number costs). One batch grows at a time; the hair is used up.
- **GROW A CLONE: A BABY.** 2 lumps of iron ore and 2 bundles of herbs. Three days in the tank, a shape
  curled up in the glow, growing. The morning it's ready the baby is yours alone, to name like a baby of
  your own: the original's face, hair, skin and build as they grow up, but a name and a nature of their own.
  They live with you and grow up like any child.
- **GROW A CLONE: GROWN.** 3 lumps of iron ore and a pearl from the lake bed, and magic: your own must have
  woken, and it takes all your power at once (it comes back overnight). Overnight a figure fills the tank;
  at dawn an adult twin of the original walks out of the lab's door, the same age as them, with no memories
  and a nature like theirs. They come to live in your house, and the first time you talk they ask you to
  help them find out who they are.

Creative mode makes both free, and Unlimited magic covers the power. The first time you talk with the
original after their clone is made, they react: moved if they gave the hair; if you took it without
asking and they never found out, they know now, with the same scandal as being caught. Others in your
village or theirs say what they make of it once each, within two seasons: some find it wonderful, the
grumpy and the worried find it uncanny (and like you a little less), and the original's kin feel the clone
is family. Clones and a clone in the tank are saved with the game.

**Carrying a baby.** A baby on the way is now carried, and it shows: by the woman of the two (you, if your
character is a woman; your wife; in a villager couple, the wife). Two men's baby simply arrives, as before.
A carried baby takes 6 days instead of 5 (a game day is as long as your Pace of life setting makes it).
- **Her belly grows** day by day (MakeHuman's own pregnant shape; the simple bodies too). Carrying
  yourself, you walk more slowly near the end.
- **Her days:** the first time you talk with her each day (from the day after the news) she tells you how
  it's going, by her nature: queasy and sleepy early on, a craving now and then (berries, fish, mushrooms,
  tomatoes, carrots, flour), tired and slow near the end.
- **Looking after her:** give her what she's craving (that day or the next) for a delighted thank-you;
  DO SOMETHING... TELL HER TO PUT HER FEET UP (once a day); and if the baby's yours and the lab is there,
  TAKE HER FOR A CHECK-UP (once): Aurelia listens to the heartbeat and tells you whether it's a girl or a boy.
  Each counts as care: the more, the easier the birth.
- **Carrying yourself:** each morning's news tells you the day and today's craving; have it in your bag by
  the next morning and you eat it. Your wife makes you breakfast and has you put your feet up every
  other day.
- **The birth** is at home, with Aurelia at her side once the lab is there (the midwife before), and word of
  how it went. Yours, you name the baby. For three days after, friends call to meet them, each with a
  little something for you (a scarf, honey, jam, eggs).
- **A clone carried instead of grown:** at the lab, GROW A CLONE: CARRIED (2 bundles of herbs, born in 6
  days). You carry it if your character is a woman; else your wife; else the closest friend who'd offer
  (a woman of 18 to 44, friendship 75 or more). It's born like a baby clone from the tank, yours alone.

**The lab's help having a baby.** With nothing of yours on the way, DO SOMETHING... THE LAB'S BABY CARE
with any of the lab's staff offers to help you have one, whatever nature says:
- **1 With:** your sweetheart (a man or a woman, at any stage), or on your own (your pattern and a donor's;
  the child looks like you).
- **2 Who carries:** you (if your character is a woman), your sweetheart (if she's a woman), a friend who
  offers (a woman of 18 to 44, friendship 75 or more, not carrying already; press again for the next), or
  the lab's tank, where you can watch the little shape grow in the middle tank. Two men, or a man on his
  own, can use a friend or the tank.
- **3 Begin:** 2 bundles of herbs (creative: free). Carried, 6 days; in the tank, 5. A friend carrying for
  you tells you so the first time you talk, and has her days like any mother-to-be; the birth is at her
  home, word comes that she gave birth to your baby, and you name them. From the tank, Seraphine brings
  the baby home the morning they're ready.

Villager couples already have babies of their own; this help is for you.

**The lab's baby care.** While a baby of yours is on the way (yours and your partner's, yours alone, or a
clone carried for you), the same choice opens the lab's choices for it (growing in the tank, comfort and the
belly aren't listed, and the rest move up). Press a row's number to change it; the staff
tell you what it means; E when you're done. They're saved with the game.
- **1 How many:** one, twins, triplets or four. All are born the same morning, each with their own name and
  nature (yours: you name them one after another). More than one shows sooner.
- **2 Boys or girls:** as chance has it, all girls, all boys, or one of each (girls and boys in turn). A
  check-up then tells you every baby. A clone is always as the original was.
- **3 Pace:** as nature (6 days carried), quicker (3) or slower (9), counted from the news; never sooner
  than tomorrow.
- **4 Comfort:** as nature, or eased: a tonic each morning, so no sickness, cravings, weariness or slow
  steps, and an easy birth.
- **5 The belly shows:** as it comes, a little, or not at all.
- **6 Who carries:** move the little one to another carrier (by Aurelia's art; nothing is lost): you, the
  mother-to-be, a friend who offers, or the lab's tank, in turn. If a friend carrying for you passes on or
  leaves, the tank takes over.
- **7 Shape the baby...** (not for a clone) opens a second page; E goes back. Each press steps to the next
  choice and round again to as nature:
  - **1 Takes after:** both of you (as nature mixes it), you, or the other parent (on your own: the donor).
  - **2 Eyes:** brown, hazel, green, blue, grey, amber or violet.
  - **3 Hair:** black, dark brown, chestnut, auburn, red, golden, platinum, silver, midnight blue or rose pink.
  - **4 A leaning in their nature:** cheerful, warm and caring, curious, practical, a dreamer, a joker, wise,
    or gentle and shy. They're born with it, saved with them, and it shows at three like any child's nature.

  Not everyone likes it: the grumpy, the worriers, the wise and the shy tell you they're uneasy (and like
  you a little less); others are curious, amused or warm about it. Each says so once, even if they'd heard
  about the baby before you chose.

`PVC_EXPECT=a,b,d,ago` puts a baby on the way to a and b (-2: you), due in d days, told ago days back (test aid).

**Lamp posts along the paths.** Once the workshop's up and the tinker has taught you the weathervane,
they want to light the village's footpaths after dark: 4 lumps of iron ore and 4 bundles of firewood.
Hand them over as you talk with the tinker, or press E at the workshop when they're not there. The
morning after the last of it is in, up to 8 iron lamp posts stand along the paths near the first village,
on the stretches the village's own lamps don't reach (the startup log prints `Path lamps:` with their
spots). They come on at dusk like the rest. The tinker thanks you the next time you talk.
`PVC_AUTOLAMPS` presses E at the workshop on frame 30 (test aid).

**The forge.** Once the lamp posts are up and the tinker has thanked you, they want a forge beside the
workshop: 6 chunks of stone and 2 lumps of iron ore, handed over in talk or with E at the workshop. It
stands the next morning (the startup log's `Workshop:` line says where, or that there's no room), its
coals roaring while the tinker works and banked low after. E at the forge makes you iron tools, one at
a time, for the old tools you have:

| Tool | Costs | Does |
|------|-------|------|
| iron axe (for the woodcutter's axe) | 3 ore, 1 firewood | chops deadwood 1.6 times as fast |
| iron pick (for the tinker's pick) | 3 ore, 1 firewood | digs stone and ore 1.6 times as fast |
| iron fish hook (for the fisher's rod) | 2 ore | fish bite in three quarters of the time |

They add to an enchanted axe or pick (twice as fast) and to the angler's charm. `PVC_AUTOFORGE`
presses E at the forge on frame 30 (test aid).

**The village pump.** Once the forge is built and the tinker has shown it you, they want to cast an iron
hand pump for the green: 4 chunks of stone and 3 lumps of iron ore, handed over in talk or with E at
the workshop. The next morning it stands on the first village's green over a stone trough (the startup
log prints `Pump:`). By day (7 to 7) villagers stroll over to it and linger, so it becomes a place to
find people together. Once a day, E at the pump fills buckets enough to water every planted bed in your
garden that isn't watered yet (and isn't ripe); with nothing to water, you just have a drink.
`PVC_AUTOPUMP` presses E at the pump on frame 30, and `PVC_ATPUMP` puts three villagers round it at
once (test aids).

**The miller.** Once the mill's finished, someone from the first village with no trade (and not the
tinker; a practical or cheerful nature first) becomes its miller (the startup log prints `miller:`). By
day (8 to 5) they sweep by the mill's door. Talk with them and they hand you the day's flour, the same
as E at the door. Once you're FRIENDS, they set a fourth sack aside for you each day. The villager book
calls them the Miller, and the tinker with a workshop the Tinker.

**The weather.** Each morning brings a new day's weather (clear, fair, cloudy, or overcast with rain;
snow in winter), the same for every game of the same world. Summer's drier, spring and autumn wetter.
The fair-weather charm, the call the weather spell and G change it for the rest of the day.
`PVC_WEATHER_FIXED=1` (or `PVC_CLOUDS`) keeps it as it is (test aid).

**Pets.** Two strays live in the village: a golden dog that hangs about near the green and a
grey striped cat by the door of the house nearest the fire. A villager who's talked to you twice
tells you about one. Go up to it and press E (facing it) for its menu:
- 1 pet it: a stray that's never eaten from your hand backs away.
- 2 feed it, from your bag: a dog prefers a dish, then fish or eggs; a cat prefers fish, then a
  dish or eggs. Once a day. Feed a stray on 3 different days and it's yours. Name it (type the
  name, Enter; Backspace rubs out; up to 10 letters; Enter on its own: SCOUT for the dog, MISTY
  for the cat).

Your pet follows you, walking where you walked, so it goes through doors and round whatever you
went round; across open ground it cuts straight to you. When you stop, it comes round to sit at
your side, then lies down, then falls asleep. It waits at the shore rather than swim, and if it
falls far behind out of sight it catches up. At night, when you're home, it goes to its bed: the
dog lies in front of the stove, the cat curls up on your bed. With your own pet, the menu has:
- 1 pet it, 2 feed it (once a day).
- 3 play: throw a stick for the dog, which bounds after it and brings it back (it needs a few
  metres of open ground ahead of you); the cat crouches, tail twitching, and pounces.
- 4 stay (it sits where it is till you come back and press 4 again: come along).
- 5 go home (if you have a house): it waits there, and follows you about your yard.
- 6 its looks: 1 coat (8 colors), 2 markings (plain, white socks and a bib, patches, stripes),
  3 the dog's ears (pricked or floppy). 7 a new name.

Its mood shows on the menu and the E prompt: OVERJOYED, HAPPY, CONTENT, LONELY or SULKING. Each
day it hasn't been fed (-25), played with (-10) or petted (-10) it's less happy; a day with all
three makes it happier (+5). Feeding (+15), petting (+10, then +3 the same day) and playing (+8,
then +3) cheer it up. A sulking pet won't play till you've fed and petted it. A villager who's
talked to you before meets each of your pets once, by name, when it's with you. It's the Animal
friend life goal.

**Families and sweethearts.** Every villager belongs to a family, worked out from who shares a
house and their ages: married couples, parents and their grown children (some living in another
house), siblings, cousins, aunts and uncles, in-laws, now and then a pair of siblings
in different villages. Relatives get on better from the start. Each family has a surname. Talk to
someone and now and then they tell you about one of their relatives, among them those who aren't
on the island: a partner who died, or one working in the city; a parent long gone. The villager
book shows the family of whoever you choose: THE BERG FAMILY, then the relatives you've met
(and the absent ones you've been told of), and how many more you haven't met.

Single villagers court. Two who get on very well now and then start courting on their own (the
village gossips about it). After a few days a courting couple who still get on may get engaged,
and the wedding is a few days later (never on a feast, festival, market or midwinter day). The
day before and that morning, villagers tell you about it. At 3 pm the couple stand under
a flowered arbor by the fire and the whole village gathers round, clapping and cheering; be
there (within 14 m) and it counts as going. Afterwards the younger moves into the elder's house.
A couple who fall out badly while courting part. A new game starts with one couple already
courting, so there's a wedding in the first week or two.

A FRIENDLY villager may confide a secret: they're sweet on someone (single, about their age,
in their village, not kin) and ask your help. First find out what that one likes (ask them;
it's the same answer the book gives). If it's a wild plant that's in season, bring 2 for a gift.
The next day they write a note: take it to their sweetheart, asking them to meet by the fire
that evening. From 6:30 pm the two stand together by the fire, shy; at 8:30 one asks the other
out. How well they get on decides the answer, and being there (within 15 m) gives a little more
nerve. A yes and they're courting, and both are much fonder of you; a no and the one who asked is
sad for a while. Either way each tells you how it went the next time you talk. Only one secret
at a time; a missed evening goes on without you.

**Your own sweetheart (optional).** Nothing happens unless you choose it. On the social menu's
second page, ASK THEM OUT is there for a single villager of your village, 20 or older, once
you're CLOSE FRIENDs (friendship 80). How likely a yes is depends on how close you are, their
nature and their mood; a no is gentle, and you can't ask them again for 3 days. A villager who's
very fond of you (85+) may also come over and ask you out: 1 YES, 2 NO. Say no and they're a
little sad, and most won't ask again. A rare few (about one villager in twenty, always a
cheerful or joking one) are bolder: if they grow very fond of you (95) they may try again
after 10 days, and once more 20 days after that, then they stop for good. Once you're courting, the talk hint and the book say so,
the village gossips about it, and your sweetheart greets you warmly each day (and now and then
comes over for a hug). After 4 days, at friendship 90 and with a home of your own, the act
becomes PROPOSE (or they may ask you). Engaged, the wedding is a few days later at 3 pm on the
green: your sweetheart waits under the arbor and the village gathers round. Stand with them
under it and you're married; then they move into your house, and the act is A KISS ON THE CHEEK.
Miss your wedding and it's put off a day or two, and they're hurt. While you're courting or
engaged, let the friendship fall below 55 and they end it; you can end it yourself (END IT
KINDLY, which only shows for your sweetheart): you stay friends, a little less close, and a
partner goes back to their own house.

**Children.** The island has young ones of its own: the children of the couples in their
twenties to forties, and of some who are bringing one up alone. They live with their parents. A
married couple of villagers (21 to 44) may have news: a baby on the way, due in about 5 days.
The parents tell you the first time you talk after that, and everyone else passes it on. The
baby is born overnight on the day it's due, and you hear its name. For its first year a parent
carries it about, a bundle in their arms. Children grow a year a season (7 days). At one they're
out and about on their own feet, keeping near a parent (to work too) till they're four. After
that they wander the green like anyone, early to bed. They talk the way children do, and they
don't send you on errands, have jobs or call on you. From 13 they talk like anyone else, and
they stop growing at 18; then they're grown, and can take up work someone has handed on. A couple has three children at most, two years apart at least, and the
island has room for 64 people (the nearest 28 are drawn at once).

**Romance with your sweetheart.** Once you're courting, the social menu has these for your
sweetheart only (the third and fourth pages):
- HOLD HANDS (7 am to 11 pm): a walk hand in hand, close beside you, till 11 pm (a walk with a friend ends at dusk).
  Send them home with 6 as for a walk.
- KISS. The first is remembered ("Do you remember our first kiss?").
- CUDDLE: you sit together on the grass, your arm round their shoulders, for a while. Walk off to stop.
- SLOW DANCE: close, swaying, for a while (no music needed). Walk off to stop.
- SPEND THE NIGHT (8 pm to 2 am): the screen fades to black, then it's the next morning (and the game saves); with a home
  you own you wake at your door. It needs a house that can be yours. While courting, they want to be close (friendship 90)
  and a few days in; slow hearts would rather wait until you're married.

Each brings a little friendship the first time in a day and lifts their mood. Upset or cross, they'll say not now. Your
sweetheart also comes to you with these, by heart: bold hearts more often with a kiss (and late at night, the night),
slow hearts mostly with a hug or a hand to hold.

**Deeper romance.** More for your sweetheart (the social menu's last page):
- SAY "I LOVE YOU": the first time, it depends on whether they're ready (by heart: bold hearts after two days of
  courting and friendship 70; most after five days and 85; slow hearts after nine and 92). Too soon and it falls
  flat (give them three days); ready, and they say it back. Or, ready, they may say it first. From then on they call
  you by a pet name, by their nature ("darling", "sunshine", "my heart"...), and saying it again warms them.
- SLIP THEM A LOVE NOTE (once a day): the next morning their letter comes back. Read your letters in the villager book.
- Surprises: every few days a sweetheart who's fond of you leaves wildflowers at your door, writes you a letter out of
  the blue, or (married) makes you breakfast.
- The honeymoon: the first three days of your marriage, everything you do together goes well and they seek you out.
- RENEW YOUR VOWS (married a year or more, by a fire, once a year): everyone about claps and cheers.

**Villagers' own love lives.** The village's romances play out where you can see them:
- Most evenings (19:00-21:00) one courting or married couple in each village goes on a date by its fire: a slow
  dance, a kiss now and then. Walk by within 25 m and you're told who it is.
- Couples kiss or hug when they meet; a quarrel between sweethearts is a lovers' tiff, and the gossip says so
  (and that they've kissed and made up).
- Love triangles: now and then someone single grows sweet on one of a courting couple. The village gossips; the
  villager book shows it ("Sweet on Signe, who's courting Rosa"). After four to seven days the one wanted chooses:
  they leave their sweetheart for the newcomer, or stay (closer than before) and the other's heart breaks.
- Heartbreak: anyone who loses a sweetheart is low for a few days, tells you about it once, bravely, and the book
  says "Heartbroken".
- Two sweet on you: while you're single, two villagers who are both fond of you may each let it show ("I saw you with
  Bo the other day..."). Court one and the other's heart breaks.
- Your ex: if they ended it (not you), after a season apart one still fond of you may ask to try again. Say yes and
  you're back together.

**Rivals and drama** (the Drama option, on unless you turn it off). On the social menu's last page,
for anyone 16 or over you know:
- ARGUE: a row. It costs friendship (8) and leaves them cross. The warm, the wise and the shy won't rise to it (they're hurt
  instead); the grumpy and bold hearts give as good as they get, and with a rival (or someone who can't stand you) it
  may boil over: they shove you. Argue with someone who already thinks little of you (under 20) and they become your RIVAL
  (the gentle only after three rows in a few days).
- SHOVE: only after words that day, or with a rival or someone upset with you. They're upset with you (SAY SORRY), it costs
  15 friendship, fiery ones shove you back, and anyone within about 14 m who knows you saw it (a little less fond of you).

Rivals greet you coldly, sometimes come over to pick a fight (1 to argue back, 2 to walk away), and show as RIVAL in the
villager book. **Grudges spread**: when someone becomes your rival, or you shove them, their family and close friends think
less of you, and say so next time ("That's my family you're talking about"). Win them back to friendship 40 (say sorry,
gifts, time) and you bury the hatchet. **A rival in love**: while you're courting, someone fond of your sweetheart may set
their cap at them too (a RIVAL IN LOVE: bitter with you, and your sweetheart mentions the flowers they bring). See your
sweetheart often and keep them close (friendship 70) or they may leave you for the other. Get engaged and the rival gives
up. **When your partner has had enough**: married, if they're unhappy with you (friendship under 40, or upset with you)
day after day, they leave you and go back to their own house: after 3 days for a bold heart, 5 for most, 2 more for the
gentle. You can still end it yourself with END IT KINDLY.

**More to do together.** The social menu's later pages also have these, for anyone you know (not the spirits):
- PLAY A BOARD GAME: you sit across a rug from each other for a while; you win, they win, or it's a draw. The
  practical and the wise enjoy it; dreamers find it dull.
- SHARE STORIES (evenings, from 5 pm, or at a festival): you sit side by side facing the nearest fire and swap tales.
  Dreamers, the wise and the warm love it.
- COOK TOGETHER (by a cooking fire or your stove): one of your ingredients becomes a dish, as at the stove (mushrooms
  become soup, and so on); it needs something to cook.
- TEND THE GARDEN (by your own garden): they help water the beds that still need it today, which counts as watering.
- SPAR: a friendly bout, fists up, for a while (14 or over). The cheerful, the practical and bold hearts enjoy it; the shy,
  worriers and the wise would rather not.
- PLAY A PRANK on someone grown of their village who knows you (never family, their sweetheart or yours): jokers love it,
  the warm and the wise don't. The victim thinks a little less of the prankster, and now and then works out it was you.

**Villagers bring you their lives.** Friends come over with more than things to do:
- **Advice**: a problem (a quarrel with someone, someone they're sweet on, work wearing them down, lonely evenings) and
  three things you could tell them (or 4: you don't know what to say). What suits them depends on their nature: a shy
  one with a crush would rather get to know them first, a cheerful one should just say it. Two days later they tell you
  how it went, and it really happens: friends make up or fall out further, a crush can turn into courting. "I'll come
  by more often" only works if you do.
- **Supper**: an invitation by day to supper at their home at seven. Say yes and go to their door between half past six
  and ten (a reminder at half past six says where it is): the evening fades by, two hours pass, and you come home a
  better friend, often with leftovers in your bag. Forget, and they'll tell you they waited.
- **Birthdays**: everyone has one (the villager book shows it once you're friendly). On the day they'll tell you, a
  present means more, and friends may invite you to a party at their home that evening (their friends are there too:
  they think a little better of you; bring a present for more). You have a birthday too: the morning says so, and
  friends have a little something for you.
- **Best friend**: a very close friend (friendship 90) may ask you to be their best friend. One at a time; shown in the
  villager book.
- **Godparent**: when a friend's baby is born, they may ask you to be its godparent.

**New kinds of bond** (the social menu's last page):
- ASK TO BE BEST FRIENDS (close friends): one best friend at a time (they may ask you first). A best friend never drifts
  away from you, comes over to you more often, and brings you a little present once a week. Let the friendship fall
  under 50, or leave them upset with you for three days, and you're best friends no more.
- ASK TO LEARN THEIR TRADE (friends with work: the fisher, the farmer, the woodcutter, the keeper of the green): they
  become your teacher, and each day you lend them a hand at work is a lesson. After 2 lessons you're their apprentice,
  after 5 skilled, after 9 a master, and the skill pays off now and then (a quarter of the time per level): an extra fish
  on the line, a bigger harvest from your garden, two bundles from the deadwood, two of whatever you gather. One
  teacher per trade; the villager book shows your lessons.
- ASK TO SHARE YOUR HOME (close friends, grown, single, with a home of your own): they move in with you. A housemate
  waters your garden every morning and leaves you a dish every other day, and never drifts from you. They move out if
  they marry; ASK THEM TO MOVE OUT (the same row) ends it, sadly.
- Godparent: your godchild's parents never drift from you, and once the little one is walking they know you.

Your own (optional): once you're married and have a home of your own, START A FAMILY appears
on the social menu for your partner (or they may bring it up: 1 YES, 2 NO; a no and they won't
ask again for a season). Yes, and a baby arrives 5 days later. Type a name for them, then Enter
(or Enter alone keeps the one suggested). Your partner carries the baby for its first year, and
then your child lives in your house with you both.

**Being a parent.** With your own child (talk to them, then Do something):
- HOLD THE BABY (ask your partner, while the baby's under one): the baby in your arms till you
  talk to your partner again (HAND THE BABY BACK), wander off, or they go indoors. Babies you've
  held often say "Mama" or "Papa" as their first word; otherwise it's your partner's name.
- PLAY TOGETHER: peekaboo and tickles when little, a game of catch from five. Not at night.
- READ A STORY: you sit side by side for a story (the curious and the dreamy love them most;
  at bedtime they beg for it again).
- TEACH THEM (from four, once a day): fishing, cooking, gardening or magic (if you know some),
  each to 10. It goes faster for the one their nature suits (fishing for the practical, cooking
  for the warm, gardening for the shy, magic for the dreamy), and a little joker sometimes won't
  sit still. They boast about what they've learned, and the villager book lists it.
- PRAISE THEM: more than twice a day and it means less ("you always say that").
- TELL THEM OFF: some days they've been up to mischief (drawn on the wall, let the goat into
  the garden, eaten all the honey...). They may own up when you say hello, and the book says so.
  Told off on such a day, they're sorry and good for the rest of it; out of the blue, it hurts.
- Milestones are told in the morning: their first word, their first steps, and at three their
  nature, often a parent's ("Vide is a dreamer - just like Anton"). Children born in the game get
  their nature this way; the island's own young keep theirs.
- You know all about your own child: the villager book shows their age, tastes and color.

**Growing up.**
- Children's games: by day in dry weather, children out near each other (4 to 12) start a game
  of tag (one is it and chases the nearest; everyone dodges) or hide and seek (one counts at the
  middle, the rest scatter, then the seeker finds each in turn and they swap). Talk to one and
  JOIN THEIR GAME: every child playing warms to you, strangers most.
- Teens (13 to 17): about one day in three they're in a mood (cross, "Ugh. What."), and then
  they won't play or hear a story and shrug off praise. Teach them anyway.
- A first crush: from 14 your teen may fall for someone their age (their own village first) and
  come to you: tell them how you feel, write them a note (better for the shy), wait and see, or
  "you're too young for that" (which they won't thank you for). How it went is news the next
  morning: sweethearts, or a broken heart for a few days. The book shows it once they've told you.
- A calling: at 16 a child with a skill of 3 or more wants to be a fisher, a cook, a farmer or a
  witch or wizard. With fishing or gardening at 5 or more they're first in line when a fisher or
  farmer retires (ahead of the retiring worker's own children).
- Grown children at home (16 and up, not moved out) help every other morning with their best
  skill at 5 or more: a fish, a dish, the garden watered, or herbs for brewing.

**Family events.**
- Birthdays: children grow a year each season, so each has a birthday every 7 days until 18.
  It's news that morning ("Rune turns 6 today"); a present means more that day, and a family
  meal on it becomes a birthday supper or picnic with a cake. The villager book shows a child's
  next birthday and the age they'll turn.
- A FAMILY MEAL (ask your partner or a child, once a day, 7:00 to 21:00): with your partner and
  children within 15 m, supper in the evening or a picnic by day. It takes food from your bag
  (two portions for three or more) and everyone at it warms to you and to each other.
- ADOPT A CHILD (ask your married partner, with a home of your own, while there's room): a child
  of 4 to 9 who needs a home comes over the water three days later, already walking and talking,
  with a nature of their own. A worried or practical partner may want to sleep on it first.
- Scrapes, now and then for a child of yours aged 5 to 15:
  - Lost in the woods: the morning's news says they didn't come home. They're sitting among the
    trees 40 to 120 m from home, and on your compass. Walk up to them for a hug; by 20:00 a
    neighbour brings them home instead (and they're a little hurt you didn't come).
  - A broken window: a neighbour comes over cross about it. Say sorry and make it right (they
    take 2 firewood if you have it, and telling your child off is fair that day), ask if they're
    sure it was them (your child is grateful, the neighbour isn't), or send your child to say
    sorry (the two get on after).

**Chemistry and first impressions.**
- First meetings: the first time you talk to a grown villager, they say hello and you choose
  how to answer: a warm hello, a joke to break the ice, polite and proper, or just a nod. How it
  lands depends on their nature (a grumpy one likes a nod and hates a joke; a joker is the
  reverse; the shy and the wise like good manners), and on what they see: their favorite color
  on you helps; wings, horns, a tail or a mask delight the curious, the dreamy and jokers but
  worry worriers and the practical; a bow or blade in your hands puts off worriers, the shy and
  the warm; dripping from the lake amuses jokers. A good start gives friendship at once (up to
  10). A bad one means a talk gives no friendship for the first few days and they're harder to
  win round until they get over it. The villager book remembers how you met.
- Chemistry: some people just click and some clash whatever you do. You have a hidden chemistry
  with each villager, from like oil and water, through cool, nothing either way and warm, to a
  spark. It's drawn for each new game. With a spark, things you do together land more often and
  count for more, a talk gives a little extra friendship, and they're readier to walk out with
  you. A clash is the reverse. Your own children never clash with you. Once you've talked a few
  times, the book shows your chemistry. A spark can show at once ("Have we met before?").
- Villagers have chemistry with each other too: everyday warming between two of them goes
  faster with a spark and slower with a clash. Big moments (a wedding, a set-up) count in full.

**Reputation.** What you do gets talked about, village by village. The book's third tab
(Reputation; D from Life goals) shows what each village says of you and what you did lately.
- Nine names to make: kind (gifts, favours, hugs, compliments, picnics, cooking and gardening
  together, making peace), a charmer (flirting with people who aren't your sweetheart), a
  heartbreaker (ending a romance, being seen with someone else), a troublemaker (pranks, rows,
  shoves, teasing that goes wrong, rude words), a hard worker (lending a hand, helping at the
  bridge), the local witch or wizard (casting spells), brave (hunting, driving off wolves), a
  gossip (letting secrets slip) and trustworthy (keeping secrets, refusing to lie for someone).
  Each grows from "a bit" through "known for it" to "famous for it".
- Talk fades in time (trouble and heartbreak soonest) and reaches the other villages over a few
  days, a little weaker than at home.
- Deeds: finding a lost child, driving off wolves, making peace between two villagers, breaking
  a heart, a prank and your wedding are news for two weeks. They're news in that village the
  same day and elsewhere from the next.
- What it does: strangers meet you with it ("Wait - you're the one who drove off the wolves!",
  or "I've heard about you - they say you're a hard worker"). People you know tell you once
  what's said of you, and mention a deed they heard of. Your name sways first impressions:
  kindness wins over worriers, the shy, the warm and the wise; a troublemaker amuses jokers but
  not worriers; magic charms some and worries others. Kindness makes things you do together go
  a little better, trouble a little worse (jokers aside), and a heartbreaker finds people slower
  to walk out with them.

**Secrets, favours and taking sides.** Friends who trust you bring you more of their lives.
- Secrets: a good friend may come to you and confide one (a grudge or a crush on a neighbour,
  a dream of leaving, something they're ashamed of). Keep it, tell them to own up, or ask why
  they're telling you (they won't confide again soon). Kept for a week, they thank you and
  your name for being trustworthy grows. Told to own up, they do, a couple of days later, and
  it goes well or badly. The book lists each secret you hold under YOU TWO.
- Letting it slip (LET A SECRET SLIP, in the social menu) makes a good story to some listeners
  and a poor one to others; told to the person it's about, it changes how they feel about the
  one who confided. Either way the secret usually gets back to its owner within a few days:
  they're hurt and the village calls you a gossip.
- Favours: friends ask to borrow a couple of things from your bag, or to cover for them ("if
  my wife asks, I was with you"). A cover may be found out. Every favour you do (lending a
  hand, a borrow, a cover kept) is owed back: CALL IN A FAVOUR and they give you something of
  their trade. The book shows how many favours each owes you.
- Taking sides: when two of your friends fall out, one may come and ask whose side you're on.
  Take theirs (they warm to you, the other cools), stay out of it, or offer to make peace:
  making peace with the other one in the next two days goes far better than usual.

**Growing old.** Everyone ages a year a season, villagers grown and young alike. Hair greys,
they stoop a little, walk slower and go to bed earlier. At 66 a worker retires and hands their
work to a grown child of theirs (else another relative, else anyone free in their village). If
nobody is old enough, the work waits for the next one to grow up. Each tells you about it once.
Retired, they have time for stories, and from 70 an elder now and then tells you about the old
days. Rarely, the very old (84 to 95) pass on, at the turn of a season. A word on screen says so,
and that evening their village gathers at the fire to remember them (19:00 to 21:00). A
remembrance stone with flowers stands at the edge of their green after that. Their family and
friends speak of them when you next talk, and later as a relative they miss. A widowed villager
may court again in time. If your partner passes on, the village comforts you.

**Growing old together.** Love through the years:
- Your ways: each season you're married, you and your partner pick up a little habit of your own
  (a morning walk, tea on your bench of an evening, finishing each other's sentences, a flower left
  by the door...), up to four. They're listed in the book under YOU TWO, and now and then your
  partner speaks of one when you meet.
- REMINISCE (DO SOMETHING...): with your partner, or a close friend you've shared a couple of
  things with, remember the day you met or something you did together, once a day each. Old
  villagers tell you, now and then, how they met their own partner years ago and what they still
  do for each other.
- Poorly: from 55, your partner sometimes falls ill for a few days (UNWELL; "Poorly - LOOK AFTER
  THEM" in the book). Sit with them (LOOK AFTER THEM), bring something warm or herb tea, or
  reminisce, once a day. Looked after, they're up sooner, thank you and remember it ("NURSING THEM
  BACK TO HEALTH"); days nobody comes make it last longer and hurt a little. Not twice in two
  seasons.
- If your partner passes on, you're in mourning for a season. Friends come with soup to see how
  you're holding up (it's hard, you're managing, or ask them to tell you about your partner).
  Nobody will walk out with you while it's so raw ("It's too soon - for you, I mean").
  After a season a close friend tells you, once, that your partner would want you to be happy.
  A year on to the day, those who knew them put flowers on the stone and say so. The book
  keeps them as your late partner, with how long you were married.

Two options for this are in Settings, on the Life page: YOU AGE: NO (the default) keeps you the age you are; YES makes you a year older each season, from the age you set in the customizer (up to 90; you don't pass on). ELDERS: PASS ON (the default) or LIVE ON, so nobody passes on from then. Both are saved with the game.

Some afternoons a friend calls on you: they wait on your porch, and when you say hello
they give you a housewarming present. If you've made a chair, once you've finished talking
they come in and sit on it a while (at your table, if a chair is near one), till two hours
on (6 pm at the latest); then they get up and go back out to their day. They also leave if
you go off more than 30 m, or pick up their chair. You can talk to them while they sit, and
once they've settled they say something about your furniture.

Sit down across the table from them and you can share a meal: the keys 1-5 put a dish you
cooked on the table (the ones in your bag show in green). A plate goes in front of each of you
and you eat together for about forty seconds while you both sit there; standing up pauses it.
When it's eaten your friend thanks you, and the friendship grows by more than a dish handed
over would (14 instead of 9). One meal a visit; the dishes are cleared when they go, and
they'll stay past the two hours to finish a meal (till 7 pm at the latest).

Every fifth day (days 3, 8, 13 and so on) is lantern night. The day before and on the day,
villagers invite you. From half past seven in the evening the village gathers in a ring
round the fire on the green, under twelve paper lanterns. At ten the lanterns are let go
one by one and rise into the sky, drifting with the wind. Everyone stays till half past
eleven, and each villager you greet there is glad you came.

The year has four seasons of a week each, starting with spring; the clock in the HUD shows
the season and its day ("AUTUMN 3"). Spring's grass is a bright young green with the most
flowers; by late summer the grass is drying to straw; in autumn most broadleaf trees turn
gold and rust, and the meadow flowers are gone; in winter snow lies on the ground, the roofs
and the treetops (it comes and thaws over a day), and the turned leaves go brown. What grows
wild follows the seasons: herbs all year, wildflowers in spring and summer, berries in summer
and autumn, mushrooms in spring and autumn. Villagers only ask for what will still be growing
for a couple of days, and a story chapter that needs what's out of season (flowers, berries,
a dish made with them) waits for it to come back.

Once the house is yours, so are the three garden beds in front of it. Press E at a bed to
plant the season's crop (carrots in spring, tomatoes in summer, pumpkins in autumn; nothing
grows in winter), then water it once a day: E again, or let the rain do it. After three
watered days it's ripe, and E harvests three. Ripe crops keep, but anything still growing
when its season ends withers. Home-grown vegetables cook in any recipe that wants
vegetables, make a welcome present, and can go on the feast table if you haven't cooked.

In winter the rain falls as snow (the HUD says SNOW), villagers wrap up in long sleeves,
beanies and scarves (and so do you: long sleeves, a beanie if you wear no hat, a scarf in
your accent color; the customizer shows and saves your own clothes), and the lake freezes out from its shore. Winter's middle day is midwinter
night: villagers invite you the day before and that day, and from five in the evening till ten
the village stands round the fire on the green under the lanterns. Each villager you greet
there gives you a little present.

While snow lies, you and the villagers leave footprints wherever you walk on it: off the
paths, round the green, out to the woodpile. They fill in over about a day and a half, faster
while it snows, and go with the snow. After dark the villagers carry lanterns of their own,
like yours, out to the green and home again (not while they work); the four nearest light
their surroundings.

Fishing: talk to a fisher while they're at work (mornings at the lake) once you're
FRIENDLY, and they give you their old rod. Then stand on a shore (or wade in at the edge, or
go out on a fisher's jetty),
look at the water and press E to cast. The float lands a few meters out, a little to one
side so you can see it. After a wait (6 to 20 seconds, shorter at dawn and dusk and in the
rain) it dips: press E within a second to land a fish, now and then a big one worth two.
Too late and it gets away; press E while waiting to reel in, and walking off does too. In
winter, where the lake has frozen, you cut a hole in the ice and fish through it. Fish
grill at the fire with herbs, and the fisher teases you about your catch.

Autumn's last day is the harvest feast. Villagers invite you the day before and that
morning; at noon two tables of bread, pies, apples and pumpkins are set beside the fire and
the village gathers there till four. Bring a dish you cooked: the first villager you greet
takes it for the table, and everyone likes you a little more.

Every seventh day (days 5, 12, 19, 26 and so on) is market day, from 9 to 1, and the
villages take turns to hold it: every other one at Oakhollow, and between them each of the others in turn (the first, day 5, at Willowmere). On the host's green each
village's fisher, farmer, woodcutter and keeper of the green stand behind a stall with a
striped awning: fish; vegetables with eggs (apples in autumn); firewood and carved spoons;
bread with honey (jam in summer and autumn). The other villages' stall-keepers walk over early
with two of their neighbours, and everyone else looks round the stalls. Talk to a stall-keeper
and choose 6 or 7 to swap something from your bag for their goods: one for one, or two for
the thing they like best, or for something you cooked, grew or made. They won't take what
they sell themselves, or the thing they dislike. Each stall has four of each good; when they're
gone, they're gone till next market.

Once the fisher has their boat, two mornings in three (not in winter, nor when they keep a
market stall) they walk down to it after getting up, wade out, climb in and row out onto the
open lake, a different way most days. Out there they fish over the stern for an hour or so,
then row back, tie up and carry the catch home on a string. Villagers point the boat out if
you talk to them while it's out, and the fisher tells you about the morning afterwards.

The workers carry their work home too: at the end of the day (and now and then between
spells) the woodcutter shoulders a bundle of logs, the farmer takes a basket of vegetables
(logs from the woodpile in winter, nothing yet while sowing) and the fisher a string of fish
to their door. On market mornings the stall-keepers carry their goods to the stalls: fish,
a basket of vegetables, logs, a basket of loaves.

**The village project.** The village has long talked of a bridge across the mouth of the
lake's bay, a short way to the next village. Once you're FRIENDLY with the woodcutter (or
friends with anyone), they bring it up and ask for your help. It's built in three stages: the
posts, the deck and the railings. Each needs materials brought to the building site by the
near shore: 6 firewood for the posts, 8 for the deck, and 4 firewood and 4 herbs for the
railings. Press E at the site's notice board to put in what you have (the prompt says what's
still wanted; the villager book's first page shows the project too). Once everything's there
the work goes on by day, from 7 to 6: the woodcutter and someone from the other village work
at the bridge's end instead of their own jobs, and a stage takes about 8 working hours. Press
E at the site to lend a hand (a spell of a few seconds, like splitting deadwood, which moves the
work on by a good part of a day). The posts go in first, then you can walk out on the deck, and
when the railings are up the bridge is finished: the villagers' road between the two villages
goes over it from then on. Each villager who knows you mentions each stage once, and when the
bridge is done they thank you. It's the Builder life goal.

Villagers remember what they told you (the orb or place they pointed you to) and ask
about it next time, remember your help, and gossip: after you finish an errand,
the others mention it. All of it is saved with the game.

## Talking villagers (optional language model)

Villagers can phrase their lines with a language model running on the CPU:
PrismML's [Bonsai 8B](https://huggingface.co/prism-ml/Bonsai-8B-gguf), a 1-bit model
(1.16 GB, Apache-2.0), run by [llama.cpp](https://github.com/ggml-org/llama.cpp).

```bash
./setup_llm.sh   # builds llama.cpp in third_party/, downloads the model
./build.sh       # links it in when third_party/llama.cpp-build exists
```

- A reply takes about 1 s; the villager shows "..." meanwhile. Frame rate is unaffected: it runs on CPU threads, not the GPU.
- The game still decides what each line is about and supplies the facts. The model only puts them in the villager's own words and personality. A reply that gets a direction or distance wrong is replaced by the written line.
- Without the setup, with Talking villagers off (Settings, Interface), or with `PVC_LLM=0`, villagers use their written lines.
- Errand offers, reminders and thanks are always the written lines, since they tell you what to do; the model words memories and gossip.
- Try typed conversations outside the game with `tests/chat_try.sh`: three villagers, eight lines each (kind, flirty, rude, questions), each reply with pass/fail.
- Typed lines (9 ASK ABOUT, 6 SAY SOMETHING) are the one place the model answers freely. It gets the villager's facts and the last two exchanges; its reply is still checked (no ways, distances or ages it wasn't given, its own name only as "I'm ..."), and a failed one becomes a short written line.

## Tests

```bash
tests/golden.sh            # render 51 fixed views and compare with tests/golden/ (about a minute)
tests/golden.sh --update   # accept intended changes: replace the references
tests/errand_test.sh       # needs, errands and village-memory logic, no GPU (under a second)
tests/footprints_test.sh   # footprints in the snow, no GPU (under a second)
tests/creatures_test.sh    # the animals' placement and behaviour on a made-up island, no GPU (under a second)
tests/house_test.sh        # house layouts: walls, rooms, stairs, plots, no GPU
tests/body_test.sh         # every customizer slider moves a MakeHuman body; every wardrobe item fits (-v: all numbers)
tests/gltfchar_test.sh     # the glTF test characters load, find their clips, stand and walk in place (-v: all numbers)
```

Every test render is deterministic, so on this machine the images match exactly. See
"Testing workflow" in [FINDINGS.md](FINDINGS.md) for timing runs and A/B builds.

## Requirements (this machine)

- Intel oneAPI 2026.1 in `/opt/intel/oneapi`, Level Zero GPU driver, `libze-intel-gpu-raytracing`
- Packages: `libvulkan-dev`, `libx11-dev`, `libtbb-dev`, `cmake`, `ninja-build`
- Embree 4.4.1, built from source into `third_party/embree` (details in [FINDINGS.md](FINDINGS.md)). Without it the build still works, using our own BVH only.
