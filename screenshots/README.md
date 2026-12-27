# Screenshots

All captured from the running game with `PVC_DUMP` (path traced, 1 sample per pixel, denoised).

**Open world** (`./play.sh open`, 1920x1080 with temporal upscaling): [open_world/](open_world/)

| File | View | How to reproduce |
|---|---|---|
| 01_start_meadow.png | the start, third person | `PVC_TIME=9.5` |
| 02_aerial_island.png | the island from 120 m up | `PVC_GAME=0 PVC_CAM=0,120,-150,20,-20 PVC_TIME=10` |
| 03_mountains.png | lake and mountains | `PVC_GAME=0 PVC_CAM=-40,30,20,35,2 PVC_TIME=11` |
| 04_lake_reflections.png | just above the water | `PVC_GAME=0 PVC_CAM=10,2,90,40,1 PVC_TIME=16` |
| 05_sunset.png | sunset | `PVC_GAME=0 PVC_CAM=0,6,0,-70,4 PVC_TIME=17.4` |
| 06_night_stars.png | night, moonlight and stars | `PVC_GAME=0 PVC_CAM=0,4,0,30,5 PVC_TIME=23` |
| 07_fair_clouds.png | fair-weather clouds (1280x720) | `PVC_GAME=0 PVC_CAM=0,30,0,30,25` |
| 08_overcast.png | overcast cloud deck (1280x720) | `PVC_GAME=0 PVC_CAM=0,30,0,30,25 PVC_CLOUDS=0.95` |
| 09_rain.png | rain, wet ground (1280x720) | `PVC_CLOUDS=0.97` |
| 10_grass_and_clouds.png | grass and clouds at the start (1280x720) | `PVC_CLOUDS=0.45` |
| 11_sunset_clouds.png | sunset under clouds (1280x720) | `PVC_GAME=0 PVC_CAM=0,30,0,80,8 PVC_TIME=17.6` |
| 12_night_lamps.png | night: lamps and orbs light the ground (1280x720) | `PVC_GAME=0 PVC_TIME=22` |
| 13_rainy_night_lamps.png | rainy night: lamp pools, orb reflected in the wet ground | `PVC_GAME=0 PVC_TIME=22 PVC_CLOUDS=1` |
| 14_orb_light_from_above.png | an orb's green light on the ground, from above | `PVC_GAME=0 PVC_TIME=22 PVC_CLOUDS=1 PVC_CAM=0,12,-16,0,-40` |
| 15_trees.png | oaks, birches, autumn trees and tiered pines (1280x720) | `PVC_GAME=0 PVC_CAM=12,7,2,60,-3` |
| 16_eroded_valley.png / 16b_same_view_no_erosion.png | erosion on vs off: carved mountains, sediment-filled valley | `PVC_GAME=0 PVC_CAM=60,40,40,80,-12 PVC_TIME=10` (`PVC_EROSION=0` for 16b) |
| 17_night_bloom.png | night with bloom on lamps and orbs, blue-shifted shadows | `PVC_GAME=0 PVC_TIME=22` |
| 18_sunset_bloom.png | sunset glow with bloom and auto exposure | `PVC_GAME=0 PVC_CAM=0,6,0,-70,4 PVC_TIME=17.4` |
| 19_paths_flowers.png | footpaths, flower patches, bushes and a mossy rock at the start | `PVC_GAME=0` |
| 20_meadow_bush_flowers.png | close-up: a bush and flower heads in the grass | `PVC_GAME=0 PVC_CAM=-20.1,4.6,17.5,0,-20` |
| 21_shallow_water_foam.png | shallow water over sand, depth color, shore foam (from above) | `PVC_GAME=0 PVC_CAM=10,22,45,0,-40` |
| 22_shore_sunset.png | the beach and lake at sunset | `PVC_GAME=0 PVC_CAM=0,4,58,0,-12 PVC_TIME=17.4` |
| 23_valley_fog_shafts.png | dawn: valley fog with tree shadows as light shafts | `PVC_GAME=0 PVC_CAM=60,40,40,80,-12 PVC_TIME=7` |
| 24_morning_shafts.png | morning haze and sun shafts between trees | `PVC_GAME=0 PVC_CAM=12,7,2,60,-3 PVC_TIME=8` |
| 25_dawn_mist.png | mist over the lake at dawn, from the start | `PVC_GAME=0 PVC_TIME=7` |
| 26_game_hud_compass.png | game view: stats, compass with orb and landmark markers, controls | `PVC_MODE=pt` (game on)
| 27_village_npcs.png | the village green: 10 NPCs wandering (after 10 s, unpaused) | `PVC_GAME=0 PVC_CAM=-9,5.4,12,-38,-6`, no `PVC_PAUSE`, `PVC_DUMP_AFTER=10` |
| 28_villagers_close.png | villagers up close | `PVC_GAME=0 PVC_CAM=-15,5.2,17,-30,-4` |

Each is `PVC_SCENE=assets/open.txt PVC_MODE=pt PVC_PAUSE=1 PVC_DUMP=out.ppm PVC_DUMP_AFTER=9 ./pvcgame 1920 1080` plus the variables above (07–11: `PVC_DUMP_AFTER=16 ./pvcgame`, 1280x720).

**Life sim** (1920x1080): [life_sim/](life_sim/). `screenshots/render.sh` renders them all again (or `screenshots/render.sh cooking` just one); the views and saved games behind each are in the script.

| File | What |
|---|---|
| 29_village_green.png | the village: houses round the green, villagers, the cooking fire, your house by the path (front right) |
| 30_village_night.png | the village at night: lit windows, door lanterns, the green's lamps |
| 31_talk_errand.png | talking: a villager tells you who needs a hand |
| 32_gift.png | giving a gift from the bag (number keys while talking) |
| 33_gathering.png | gathering: mushrooms, berries, herbs and flowers growing by the path |
| 34_woodcutter.png | at work: the woodcutter at her tree |
| 35_fisher.png | at work: the fisher on the lake shore |
| 36_cooking.png | cooking at the village fire: the recipes you have the ingredients for are lit |
| 37_your_home.png | your own house, from the doorway: chest, stove, bed, the lantern |
| 38_home_chest.png | the chest open: what's stored, and the keys |
| 39_friend_visits.png | a friend calls on you at home with a housewarming present |
| 40_farm_crops.png | the farmer's crop beds, from just sown to ripe cabbages |
| 41_fish_rack.png | the fisher's catch hung to dry on a rack up the bank |
| 42_workbench.png | the workbench at home: what it makes from what you gathered |
| 43_wreath_on_door.png | your home from outside: a wreath you made on the door, and clear windows |
| 44_shelf.png | your shelf: what you made, on show (villagers who call notice it) |
| 45_lantern_night.png | lantern night: the village gathered round the fire under paper lanterns |
| 46_lanterns_rising.png | lantern night at ten: the lanterns let go, rising over the village |
| 47_talk_choices.png | talking: what you can say after the hello (what did you need, any news, what do you like, give a gift, goodbye) |
| 48_villager_stories.png | villagers' stories, done: the keepers' benches by the fire and flowers by the retired villagers' doors |
| 49_tree_crowns.png | oak crowns, baked: leaf clumps with dark crevices and lighter tips, leaf texture up close, swaying in the wind |
| 50_firelight.png | late evening at the cooking fire: flickering flames under the pot, and the lantern you carry after dark |
| 51_fire_smoke.png | the fire's smoke rising into the night, lit warm from below, with sparks over the flames |
| 52_harvest_feast.png | the harvest feast, autumn's last day: the village round the fire at noon, tables of bread, pie, apples and pumpkins |
| 57_garden.png | your garden in summer: ripe tomatoes, carrots kept from spring, young tomatoes on stakes in damp soil (watered today) |
| 58_midwinter.png | midwinter night: the village round the fire in the snow, lanterns overhead, lamp-lit snow |
| 59_snowfall.png | snow falling on the village green (winter's rain: `PVC_CLOUDS=0.97`) |
| 60_winter_villagers.png | villagers in winter clothes (long sleeves, beanies, scarves) gathering at the fire at sunset |
| 61_frozen_lake.png | the lake in midwinter: ice out from the shore, open water beyond |
| 62_fishing.png | fishing from the shore in summer: a bite, the float pulled under, the rod dipping |
| 63_ice_fishing.png | fishing in midwinter through a hole cut in the ice, wrapped up in a beanie and scarf |
| 64_furniture.png | inside your house with furniture you made at the workbench: a table with flowers, two chairs, a striped rug |
| 65_harvest.png | the farmer bringing in the autumn harvest with a basket of cabbages, beside the crop beds |
| 66_winter_work.png | winter on the green: the farmer splitting logs at the woodpile beside the woodcutter, the keeper's snow heaps |
| 67_footprints.png | footprints in the snow: a trail past the fire and the villagers' tracks across the green on a winter morning |
| 68_lanterns.png | a winter evening on the green: villagers carrying lit lanterns over their own tracks in the snow |
| 69_guest.png | a friend who called this afternoon sitting at your table, on a chair you made |
| 70_meal.png | you and that friend sitting across the table from each other, sharing a berry pie you baked |
| 71_walk.png | out by the lake in the late afternoon with a close friend walking beside you |
| 72_signpost.png | the woodcutter's signpost by the path near the green, its arms pointing to three of the island's places |
| 73_second_stories.png | second stories, done: the keeper's well on the green and the woodcutter's carved bear by the woodpile, the signpost behind |
| 74_jetty.png | the fisher fishing from the end of their jetty, the boat moored beside it |
| 75_lit_houses.png | the green at night (`PVC_HOUSELIT=1`): the villagers' lanterns lit inside their houses, seen through the windows and doorways |
| 76_at_home.png | an evening at home (`PVC_ATHOME=1`, 21:30): two villagers sitting at their table by the lantern, seen through the side window |
| 77_lend_a_hand.png | lending a hand (`PVC_AUTOASK=6` beside the woodcutter at work): you and Rosa chopping at the same oak, the progress bar above |
| 78_villager_book.png | the villager book (`PVC_BOOK=1`, from `tests/golden/book_save.txt`): three errands held, eight villagers with friendship bars, Rosa's details |
| 79_deadwood.png | splitting deadwood with the woodcutter's old axe (`PVC_AXE=1 PVC_AUTOCHOP=1`, from `tests/golden/chop_save.txt`): a fallen branch by an oak, the progress bar |
| 80_deer_herd.png | a deer herd and a rabbit on the lake shore by the path to Willowmere at noon (animals are on by default; `PVC_CREATURES=0` turns them off) |
| 81_willowmere.png | Willowmere, the second village up the lake shore: four houses round its green, six villagers, the path in from the home village |
| 82_market.png | Market day on Oakhollow's green: eight stalls with striped awnings, both villages' workers behind them, shoppers browsing |
| 83_market_swap.png | At the fisher's stall: what to swap for fish, from the bag |
| 84_rowing.png | The fisher rowing out onto the open lake in their boat (`PVC_BOAT=2`) |
| 85_boat_fishing.png | Out on the lake, fishing over the stern (`PVC_BOAT=1`) |
| 86_carrying_home.png | The woodcutter taking a bundle of logs home on her shoulder (`PVC_CARRY=1`) |
| 87_hug.png | A hug with a close friend, from the talk menu's "Do something..." (`PVC_AUTOSOCIAL=4`) |
| 88_expressions.png | One face showing each expression: neutral, happy, laughing, sad; cross, surprised, tired, shy (`PVC_EXPR`) |
| 89_catch.png | A game of catch with a close friend, the ball in flight (`PVC_AUTOSOCIAL=10`) |
| 90_picnic.png | A picnic on a blanket, sharing a berry pie from the bag (`PVC_AUTOSOCIAL=12`) |
| 91_quarrel.png | Two villagers quarrelling on the green (`PVC_MEET=2,8 PVC_QUARREL=1`) |
| 92_comes_over.png | A friend walks over with something in mind: yes or no thanks (`PVC_APPROACH=8`) |
| 93_singing.png | Singing side by side at dusk, facing the village fire (`PVC_AUTOSOCIAL=11`) |
| 94_dancing_along.png | Dancing (Z, 3): villagers turn to watch, clap and dance along (`PVC_EMOTE=3`) |
| 96_outfits.png | Five outfits from `screenshots/outfits/`: a jacket over a shirt, a button-up shirt, a dress and straw hat, a hoodie and shorts, a tee and trousers |
| 97_wardrobe.png | At the wardrobe at home (`tests/golden/wardrobe_save.txt`, `PVC_WARDROBE=1`): the clothes you own, dye swatches and what sewing each piece takes |
| 98_life_goals.png | The book's life goals page (`tests/golden/goals_save.txt`, `PVC_BOOK=1 PVC_BOOKPAGE=1`): ten goals, the Cook goal's milestones and rewards |
| 99_bridge_building.png | The village project under way (`PVC_PROJECT=1.5`, `PVC_ATWORK=1`): the bridge's posts in across the bay, two villagers at work at its end, the timber brought to the site's notice board |
| 99_bridge_done.png | The finished bridge (`PVC_PROJECT=3`), a villager from Willowmere crossing it on the way to Oakhollow (`PVC_TRIP=12,0`) |
| 99_your_yard.png | Your yard (`tests/golden/yard_save.txt`): a white picket fence round the front of your house with a gate, two lamp posts, a flowered arbor over the path, planters and a garden bench |
| 99_yard_at_night.png | The same yard after dark (`tests/golden/yard_night_save.txt`): the lamp posts' candles lit |
| 100_walking_with_pets.png | Your dog and cat (`tests/golden/pet_save.txt`, `PVC_PET=both`) sitting either side of you after a walk across the green |
| 100_fetch.png | Fetch (`PVC_PETFRONT=1 PVC_AUTOPET=3`): the dog bringing the stick back |
| 100_pets_at_home.png | Your house at night (`tests/golden/pet_home_save.txt`): the dog asleep before the stove, the cat curled up on the bed |
| 101_wedding.png | A wedding on the green (`PVC_WEDDING=1`, 15:00 on): the couple under the arbor by the fire, the village gathered round, clapping and cheering after the vows |
| 101_date_by_the_fire.png | The matchmaker's evening (`PVC_DATE=a,b`): the two by the fire hugging after a yes |
| 101_family_book.png | The villager book (`screenshots/fixtures/family_save.txt`): a villager's family, a late parent they've told you of, and who they're courting |
| 102_your_wedding.png | Your own wedding (`PVC_SWEET=8,1`, fixture `fixtures/your_wedding_save.txt`): you and Anton under the arbor after the vows, the village gathered round |
| 103_children.png | Children (`PVC_BABY=2,-1,3`): a villager carrying their baby, their toddler and twelve-year-old beside them |
| 103_growing_up.png | One child at 1, 3, 6, 9, 12, 15 and 18 (`PVC_LINEUP`, `PVC_NOKIDS=1`) |
| 104_growing_old.png | One villager at 20, 32, 44, 56, 68, 80 and 92 (`PVC_LINEUP`, `PVC_LINEUPOLD=1`) |
| 105_heronwick.png | Heronwick, a hamlet on the sands north of Willowmere |
| 105_brackenford.png | Brackenford, over the hills on the far southern shore, in the late afternoon |
| 105_ashcombe.png | Ashcombe from above, in its green valley in the east |
| 106_ask_about.png | ASK ABOUT... YOUR FAMILY: a villager names their kin, the living and the lost |
| 107_memories.png | A friend remembering your picnics together (`tests/golden/memory_save.txt`) |
| 108_newcomers.png | A newcomer saying hello outside the empty house they moved into (`tests/golden/newcomer_save.txt`, `PVC_NEWCOMERS=4`) |
| 109_missed_you.png | A close friend who hasn't seen you in four days (`tests/golden/close_save.txt`) |
| 110_falling_out.png | A friend upset with you, and SAY SORRY (`tests/golden/upset_save.txt`) |
| 111_jealous.png | Your sweetheart saw you with someone else (`tests/golden/jealous_save.txt`) |
| 112_anniversary.png | Your wedding anniversary: your partner asks you to do something together (`tests/golden/anniv_save.txt`) |
| 113_faces.png | Eyes on you: the head turned, the eyes following the camera, a smile with the teeth showing (`PVC_SPIN`, `PVC_EXPR=1,0,0`) |
| 114_body_types.png | One character (seed 5) as each body type: slim, average, fit, curvy, heavy, stocky (`PVC_BODYTYPE`), side by side |
| 115_freckles.png | Soft, warm skin with freckles, blush and a cheek beauty mark; the LOOKS tab (`PVC_CHARSET=freckles:0.9,blush:0.6,mole:1`) |
| 116_makehuman.png | A MakeHuman person in the character screen (`PVC_HUMAN=1`, a prototype): skin, eyes, hair and a jacket from MakeHuman's CC0 assets, tinted to your colors, its face shaped by your sliders |
| 117_makehuman_work.png | The MakeHuman person posed by the game's own animation: chopping with an axe (the SDF figure's tool in a fist), smiling (`PVC_CHARANIM=work:3,workt:0.3 PVC_EXPR=1,0,0`) |
| 118_makehuman_villagers.png | The nearest villagers as MakeHuman people too, each with their own looks and clothes, while you talk with Anton (`PVC_HUMAN=1`) |
| 120_features.png | The FEATURES tab: shape targets from the packs, each with a strength; here feline ears, high cheekbones and a Greek nose |
| 121_typed_talk.png | Typed dialogue (9 ASK ABOUT, 6 SAY SOMETHING): you ask Anton what gift he'd like, and the language model answers from what the game knows of him |
| 122_typed_rude.png | What you type matters: calling Anton boring and stupid hurts him (now SAD, friendship down); kind words warm, flirting depends on who it's with |
| 123_told_book.png | Villagers remember what you say: the book shows the last thing that stuck (here YOU FLIRTED: YOU HAVE LOVELY EYES); a day or more later they bring it up themselves |
| 124_villager_profile.png | The villager book as profiles: everyone you've met down the left (hearts for friendship, marks for who needs you), the chosen one in full on the right: about them as far as you've learned, their family with your hearts for each, friends, what you've done together, where they are now |
| 125_refined_talk.png | The refined UI: Noto Sans text, keycaps for keys, rounded panels with soft shadows; the talk box with the villager's name and a mood tag (here UPSET WITH YOU), the choices in sentence case |
| 126_portraits.png | Villager portraits: each villager's face, path traced while you talk, in the book's list and at the top of their profile, in a ring of their favorite color |
| 127_talk_portrait.png | The talk box with Anton's portrait at its top left beside his name, taken a moment into the conversation |
| 128_company.png | Hugo's profile with the new Company line (LIKES SOME ROOM): how often a villager wants to see you, shown once you've found out |
| 129_gift_worn.png | Anton noticing the bilberry blue jacket he made you, days later: "There's the bilberry blue jacket I made you! You wear it well, you know." |
| 130_interest.png | Anton, a fisher you told you love fishing: "You said you love fishing! Come and lend me a hand at the lake some time - just ask while I'm at work." |
| 131_party.png | Your party at night: eight neighbours who said yes gather with lanterns before your house; "Felix arrives at your party". |
| 132_magic.png | Hedge magic: a glow charm's wisp floating at your shoulder at night, and the charms menu (C) with what each brew and charm does. |
| 133_spells.png | Spells: a ball of light (the light spell) hanging ahead at night, and the spells menu (M) with power 2 of 3. |
| 134_forest_spirit.png | Sylva, the forest spirit, in her shape in the glade at night, teaching speak with animals when you give her mushrooms in conversation. |
| 135_lake_spirit.png | Marin, the lake spirit, standing on the water by the shore west of the village at night, teaching call the weather for a fish. |
| 136_hearth_spirit.png | Ember, the hearth spirit (a short woman with faun horns), beside your stove at night (seen through your eyes), giving you one more power for firewood. |
| 138_spirit_love.png | Anton, who loves the old stories, on hearing you're courting Sylva the forest spirit: "It's like something out of the old songs." |
| 139_spirit_brews.png | The brew page by the village fire: Sylva's wildwood draught learned, Marin's brew still a ??? he may teach you one day. |
| 140_mining.png | Digging iron ore on a hillside with the tinker's old pick, the progress bar above. |
| 141_inventions.png | Your house with two inventions from the workbench: a brass telescope on a tripod aimed at the window, and a music box with a gramophone horn. |
| 142_telescope.png | Looking through the telescope at night: stars inside the round eyepiece. |
| 143_brews.png | The brew page's second page by the village fire: brews worked out as you brew (featherleaf, truth tea, heartmend), the elixir of youth still a ??? after 12 brews. |
| 144_spells.png | The spells menu by Anton on the green, magic grown: homeward and blossom (learned with brews), charm and prank (learned by casting), a second page for sparks and float. |
| 145_sparks.png | Casting sparks on the green at night: a burst of colored light ahead, and the villagers round about cheer. |
| 146_enchanting.png | The enchanting page of the spells menu: bind a charm into everything of a kind you own (lamp posts, the music box, the telescope, your tools, planters, garden beds, bed and stove). |
| 147_enchanted_lamps.png | Your yard after dark with its lamp posts enchanted: lit violet, day and night. |
| 148_mill.png | The tinker's water mill on the lake shore by the first village: stone walls on footings in the lake, a slate roof, and the wheel turning in the shallows. |
| 149_griddle_cakes.png | Griddle cakes with honey, made with flour from the mill, shared with a guest at your table. |
| 150_workshop.png | The tinker's workshop beside their house, the tinker hammering at the bench. |
| 151_vane_and_cart.png | A weathervane and a handcart in your yard, made from the tinker's workshop plans. |
| 152_path_lamps.png | The tinker's lamp posts along the village's footpaths at night. |
| 153_miller.png | The miller sweeping by the mill's door. |
| 154_forge.png | The forge beside the tinker's workshop, its coals glowing. |
| 155_pump.png | Villagers round the village pump on the green. |
| 156_body_swap.png | The body swap spell: you wear Anton's looks and he wears yours, until dawn. |
| 157_love_potion.png | A love potion given to Anton: sweet on you for the day. |
| 158_magic_pieces.png | A crystal ball and a magic mirror in your house. |
| 159_magic_mirror.png | Asking the magic mirror what Anton thinks of you. |
| 160_title_menu.png | The title screen over the village green: continue your latest save, a new game, load, controls. |
| 161_load_game.png | Your saves, the latest first, with the season, day and time in each and when you last played. |
| 162_your_name.png | A first meeting: Anton ends his hello with "Nice to meet you, Ada." |
| 163_mountain_spirit.png | Grey Crags at night: Tor, the mountain spirit, takes a chunk of stone and teaches unearth |
| 164_wind_spirit.png | Sunrise Hill on a cloudy night: Skye, the wind spirit, takes wildflowers and teaches tailwind |
| 165_moon_spirit.png | The moon meadow on a clear night: Lune, the moon spirit, takes herbs and teaches sweet dreams |
| 166_settings.png | The Settings menu: render resolution, game resolution (selected: 1920x1080, with its pros and cons) and windowed or fullscreen |
| 167_home_designer.png | The home designer (H at the workbench): your house rebuilt live as wider and deeper, white walls, ebony timber and a slate roof, the door moved left; the cost in green since the bag has it |
| 168_home_extensions.png | Your house with a wing (a lower room on the side, its own roof) and a full-width porch (a deck, posts, a lean-to roof), at golden hour beside a neighbour's house |
| 169_home_rooms.png | Rooms (inner walls): inside the bedroom, the bed and the wardrobe against its wall, the stove in the middle room seen through the bedroom's doorway |
| 170_home_upper.png | Your house with an upper floor (the bedroom upstairs, windows over the windows and over the door) and a porch, at golden hour beside a neighbour's cottage |
| 171_new_house.png | A new house you built on the plot south of Oakhollow (designed at its board, put up in three stages from stone and firewood), on a spring morning: the newcomers who moved into it stand by the door |
| 172_figure.png | The customizer's FIGURE tab (shoulders, V taper, bust and its lift, spacing, height, shape and upper fullness, pectorals, waist, belly, hips, seat, thighs, upper arms, calves, knees) beside a MakeHuman woman with a full bust set high and firm |
| 173_head.png | The customizer's tabs by body area (BODY, HEAD, EYES, NOSE+LIP, TORSO, ARMS, LEGS) and the wider sliders: the HEAD tab with a rounder head, fuller cheeks, a shorter chin and pointed ears that stand out a little |
| 174_diving.png | Items that do things, stage 2: diving in the diving rig on the lake bed, the underwater grade (green-blue, a soft vignette) and the hint bar's C Dive and E Search (the silt hides pearls) |
| 175_wolves.png | Items that do things, stage 3: a wolf pack at dusk on a shore by the woods (the fox's shape at 1.5x, grey). Out in the wilds at night they circle you and snatch food; a blade drives them off |
| 176_deeper_talks.png | Relationships, stage 1: the talk menu's third page with a good friend: flirt, share a secret, swap gossip, talk about life |
| 179_rival.png | Relationships, stage 4: shoving Hugo, your rival; he's upset with you, and the one who saw it thinks less of you |
| 180_stories.png | Relations and actions, stage 1: stories by the fire with Hugo in the evening, sitting side by side |
| 181_advice.png | Relations and actions, stage 2: Hugo comes to you for advice on his lonely evenings - four things you could tell him |
| 182_bonds.png | Relations and actions, stage 3: the new bonds on the social menu - best friends, learning a trade, sharing your home |
| 183_love_letter.png | Relationships round 2, stage 1: a love letter from Hugo, your sweetheart, in the villager book - he said I love you first, and calls you "darling" |
| 184_couple_date.png | Relationships round 2, stage 2: villagers' own love lives - Signe and Rosa, courting, on a date by the fire of an evening, dancing close |
| 185_question.png | Relationships round 2, stage 3: Hugo comes over with a question about you - where you were before the island - four answers; he remembers, and tells his friends |
| 186_inside_joke.png | Relationships round 2, stage 3: the villager book's YOU TWO - a running joke with Hugo (the singing frog) and what he knows of you |
| 187_group_picnic.png | Relationships round 2, stage 4: a picnic with Hugo and three friends round the blanket (PICNIC WITH FRIENDS) |
| 188_family_catch.png | Family life, stage 1: playing catch with your son Rune (PLAY TOGETHER, from five) |
| 189_teen_crush.png | Family life, stage 2: your daughter Elsa, sixteen, asks your advice about her crush on Ole |
| 190_kids_tag.png | Family life, stage 2: your children Vide and Rune playing tag on the green |
| 191_lost_found.png | Family life, stage 3: Rune wandered into the woods; you find them and they hug you tight |
| 192_first_meet.png | Chemistry and first impressions: meeting Hugo for the first time - choose how to say hello |
| 198_settings_life.png | Settings: this game's options on pages (Pace, Life, Play style); here romance, growth, illness and ageing |
| 200_settings_controls.png | Settings, the Controls page (for every game): mouse sensitivity, invert Y, field of view, and keys you can rebind (here the arrows to move) |
| 201_settings_interface.png | Settings, the Interface page (for every game): text size, message time, key hints, a minimal HUD, the talking villagers' model on or off, autosave |
| 202_gltf_characters.png | Rigged glTF characters as your body (assets/characters, both CC0): the KayKit Knight standing and walking, the Quaternius robot walking and waving, each from its own clips |
| 203_gltf_villagers.png | Villagers as glTF characters (Settings, Interface, Villagers' bodies: All): the market's keepers and shoppers knights and robots, each playing its own clips |
| 204_gltf_paints.png | A glTF model on the character screen (Body row: RobotExpressive): its three materials recoloured from the palette, saved with the character |
| 205_vrm_avatars.png | VRM avatars as your body (CC0 VRoid samples, tools/get_vrm_samples.sh): Vita smiling and cheering, Shino walking and running, moving with the Knight's clips carried over by humanoid role, their own expressions on their faces |
| 206_lumen_lab.png | The Lumen Lab out past the first village (cloning, stage 1): by day; inside, its glowing growth tanks with Lucien and Aurelia at work; Seraphine Vale, its director, at the console; the lab by night |
| 207_hair_samples.png | A hair for the lab (cloning, stage 2): Anton gives one when asked; Anton catches you taking one; Seraphine sees a sample was taken without asking; the village gossips about it |
| 208_clones.png | Clones (cloning, stage 3): Seraphine starts a baby clone from Felix's hair; a grown clone part-grown in the middle tank; the morning the baby is ready, yours to name; Edvin, Felix's grown clone, at the lab's door |
| 209_pregnancy.png | Carrying a baby (cloning, stage 4): Seraphine, your wife, four days along, craving mushrooms; side on, her belly showing; a check-up at the lab says it's a boy; the morning he's born at home, yours to name |
| 210_lab_choices.png | The lab's choices (cloning, stage 5): how many clones of Felix, with the makings for each; the lab's baby care for Seraphine's baby (twins, born quicker); side on, rounder with twins; the twins born, a girl to name and one more |
| 211_lab_help.png | The lab's help having a baby (cloning, stage 6): on your own, the lab's tank to carry; begun, the care choices with who carries; the baby's shape in the middle tank; the morning it's ready, yours to name |
| 212_shape_baby.png | Shaping the baby (cloning, stage 7; two panels): the lab's baby care with SHAPE THE BABY...; its page, chosen: takes after you, violet eyes, rose pink hair, a leaning to curious |
| 199_settings_challenge.png | Settings, the Challenge page: things wear out, food spoils, friends drift, winter wolves (creative mode and the orb hunt are on Play style) |
| 197_comfort.png | Growing old together: a friend comes with soup after your partner has passed on |
| 196_looking_after.png | Growing old together: looking after your poorly partner |
| 195_party.png | Throwing a party: choosing what kind (a dinner, a dance, your birthday, one for you and your partner) |
| 194_secret.png | Secrets: a villager confides a secret and asks you to keep it |
| 193_reputation.png | Reputation: what each village says of you, and the deeds they talk about |
| 178_romance.png | Relationships, stage 3: a cuddle on the grass with your sweetheart, your arm round their shoulders |
| 177_date.png | Relationships, stage 2: on a moonlit walk by the lake, the first of three moments and its choices |
| 137_spirit_night.png | Listening to the lake with Marin: sitting on the moonlit shore beside him as he tells what the water is saying (each spirit has its own: stargazing with Sylva, fire stories with Ember). |
| 119_wardrobe_items.png | The CLOTHES tab's MORE CLOTHES page: MakeHuman's asset packs, a slot a row (hair, skins, brows and the rest are on their own tabs, horns, wings and tails on FEATURES); here an updo, a peasant blouse, a midi skirt, bow flats, a sling purse and butterfly wings |
| 104_remembrance.png | Remembrance stones at the edge of the green, 60 seasons on (`PVC_DAY=420`) |
| 95_face_detail.png | Painted detail on a face: irises and pupils, lash lines, hair in locks and strands (`PVC_CHAR_SEED=3`, customizer face tab) |
| 53_spring.png … 56_winter.png | the village green through the year (`PVC_SEASON` 0.5, 1.5, 2.5, 3.5): spring's young green and flowers, summer, turned trees and straw-colored grass, snow |

**Gallery and earlier features** (1280x720): the other files in this folder, including the denoiser before/after (`denoise_off_1spp.png`, `denoise_on_1spp.png`).

**Characters** (1920x1080): [characters/](characters/)

| File | What |
|---|---|
| customizer_1_body.png … customizer_4_clothes.png | the four customizer tabs (`PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=0..3`) |
| example_faces.png, example_outfits.png | six random characters (`PVC_CHAR_SEED` 1, 2, 5, 6, 7, 8): faces, then full outfits |
