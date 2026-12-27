# PVC compute-rendered game

**A village life sim on a procedural island, path traced in real time entirely by SYCL compute kernels.**
The renderer runs on an Intel Data Center GPU Max 1100, a compute-only card with no display output,
Vulkan or OpenGL. An RTX 5070 does nothing but show the finished frames.

<a href="screenshots/life_sim/29_village_green.png"><img src="screenshots/thumbs/29_village_green.jpg" alt="The village green at midday: villagers, houses and the fire, path traced" width="100%"></a>

<p align="center"><sub>The village green at midday. Every pixel is path traced at 1 sample per pixel and denoised, on a card that has no graphics pipeline.</sub></p>

## Village life

Ten villagers each have a home, a job, needs and a memory. They walk the island on routes found by A* over a walk grid built on the GPU, go to work in the morning, gather at the fire to cook, visit friends, turn out for lantern night and go to bed.

<table>
<tr>
<td width="33%"><a href="screenshots/life_sim/31_talk_errand.png"><img src="screenshots/thumbs/31_talk_errand.jpg" alt="Talking to a villager who offers an errand"></a><br><sub><b>Talk and run errands.</b> Villagers ask for what they need and remember who helped.</sub></td>
<td width="33%"><a href="screenshots/life_sim/36_cooking.png"><img src="screenshots/thumbs/36_cooking.jpg" alt="Cooking at the village fire"></a><br><sub><b>Cook</b> at the village fire or your own stove.</sub></td>
<td width="33%"><a href="screenshots/life_sim/34_woodcutter.png"><img src="screenshots/thumbs/34_woodcutter.jpg" alt="The woodcutter at work in the forest"></a><br><sub><b>Villagers at work:</b> woodcutter, fisher, farmer and the keeper of the green.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/40_farm_crops.png"><img src="screenshots/thumbs/40_farm_crops.jpg" alt="The farmer's crop beds, from young plants to ripe cabbages"></a><br><sub><b>The work shows:</b> crops ripen and are harvested, the woodpile grows.</sub></td>
<td><a href="screenshots/life_sim/33_gathering.png"><img src="screenshots/thumbs/33_gathering.jpg" alt="Mushrooms, berries and flowers to gather"></a><br><sub><b>Gather</b> mushrooms, berries, herbs and wildflowers.</sub></td>
<td><a href="screenshots/life_sim/37_your_home.png"><img src="screenshots/thumbs/37_your_home.jpg" alt="Inside the player's house"></a><br><sub><b>A place of your own:</b> a bed, a stove, a chest and a workbench to make gifts at.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/39_friend_visits.png"><img src="screenshots/thumbs/39_friend_visits.jpg" alt="A friend visits with a gift"></a><br><sub><b>Friendship.</b> Give gifts, and friends come to visit.</sub></td>
<td><a href="screenshots/life_sim/45_lantern_night.png"><img src="screenshots/thumbs/45_lantern_night.jpg" alt="Villagers gathered round the fire under paper lanterns"></a><br><sub><b>Lantern night:</b> every fifth evening the village gathers round the fire, then lets the lanterns go.</sub></td>
<td><a href="screenshots/life_sim/41_fish_rack.png"><img src="screenshots/thumbs/41_fish_rack.jpg" alt="The fisher's catch hung to dry on a rack"></a><br><sub><b>The fisher</b> hangs the day's catch to dry.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/51_fire_smoke.png"><img src="screenshots/thumbs/51_fire_smoke.jpg" alt="The cooking fire at night: flames, sparks and smoke, the player carrying a lantern"></a><br><sub><b>Firelight:</b> flickering flames, sparks and smoke, and a lantern in your hand after dark.</sub></td>
<td><a href="screenshots/life_sim/48_villager_stories.png"><img src="screenshots/thumbs/48_villager_stories.jpg" alt="A bench by the fire and other things villagers made in their stories"></a><br><sub><b>Villagers' stories:</b> help a villager through three chapters, and what they make stays in the village.</sub></td>
<td><a href="screenshots/life_sim/49_tree_crowns.png"><img src="screenshots/thumbs/49_tree_crowns.jpg" alt="Broadleaf trees with leafy crowns on a meadow"></a><br><sub><b>Trees</b> with baked leafy crowns that sway in the wind.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/55_autumn.png"><img src="screenshots/thumbs/seasons_grid.jpg" alt="The village green in spring, summer, autumn and winter"></a><br><sub><b>Seasons:</b> a week each. Flowers in spring, trees turn in autumn, snow in winter, and what grows wild changes.</sub></td>
<td><a href="screenshots/life_sim/52_harvest_feast.png"><img src="screenshots/thumbs/52_harvest_feast.jpg" alt="Villagers round the fire at noon, with tables of food beside them"></a><br><sub><b>The harvest feast</b> on autumn's last day: bring a dish to share.</sub></td>
<td><a href="screenshots/life_sim/56_winter.png"><img src="screenshots/thumbs/56_winter.jpg" alt="The village under snow"></a><br><sub><b>Winter:</b> snow on the ground, the roofs and the trees.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/57_garden.png"><img src="screenshots/thumbs/57_garden.jpg" alt="Garden beds of tomatoes and carrots in front of the player's house"></a><br><sub><b>Your garden:</b> plant the season's crop, water it each day, harvest it for cooking and presents.</sub></td>
<td><a href="screenshots/life_sim/58_midwinter.png"><img src="screenshots/thumbs/58_midwinter.jpg" alt="Villagers round the fire on a snowy night under lanterns"></a><br><sub><b>Midwinter night:</b> the village round the fire in the snow, and a little present from everyone you greet.</sub></td>
<td><a href="screenshots/life_sim/59_snowfall.png"><img src="screenshots/thumbs/59_snowfall.jpg" alt="Snow falling on the village"></a><br><sub><b>Snowfall:</b> in winter the rain comes down as snow, villagers wear hats and scarves, and the lake freezes at its edges.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/62_fishing.png"><img src="screenshots/thumbs/62_fishing.jpg" alt="The player fishing from a sandy shore, the float dipping"></a><br><sub><b>Fishing:</b> the fisher gives you their old rod; cast where you look, and pull when the float dips.</sub></td>
<td><a href="screenshots/life_sim/63_ice_fishing.png"><img src="screenshots/thumbs/63_ice_fishing.jpg" alt="The player fishing through a hole in the ice"></a><br><sub><b>Ice fishing:</b> in winter you cut a hole in the ice and fish through it.</sub></td>
<td><a href="screenshots/life_sim/64_furniture.png"><img src="screenshots/thumbs/64_furniture.jpg" alt="A table with a jar of flowers, two chairs and a striped rug inside the player's house"></a><br><sub><b>Furniture:</b> make chairs, tables and rugs at your workbench, and put them anywhere in your house.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/65_harvest.png"><img src="screenshots/thumbs/65_harvest.jpg" alt="The farmer holding a basket of cabbages beside the crop beds in autumn"></a><br><sub><b>Work through the year:</b> the farmer sows in spring, hoes in summer and brings in the harvest in autumn.</sub></td>
<td><a href="screenshots/life_sim/66_winter_work.png"><img src="screenshots/thumbs/66_winter_work.jpg" alt="Two villagers splitting logs at the woodpile by the fire on a snowy green"></a><br><sub><b>Winter work:</b> the farmer splits logs for the fire, the keeper shovels snow, the fisher fishes through the ice.</sub></td>
<td><a href="screenshots/life_sim/67_footprints.png"><img src="screenshots/thumbs/67_footprints.jpg" alt="Trails of footprints crossing the snowy village green in the morning"></a><br><sub><b>Footprints:</b> you and the villagers leave tracks in the snow, which fill in over a day and a half, faster while it snows.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/68_lanterns.png"><img src="screenshots/thumbs/68_lanterns.jpg" alt="Villagers carrying lit lanterns across the snowy green at night, their tracks around them"></a><br><sub><b>Lanterns:</b> after dark the villagers carry their own lanterns, out to the green and home again.</sub></td>
<td><a href="screenshots/life_sim/69_guest.png"><img src="screenshots/thumbs/69_guest.jpg" alt="A villager sitting at the table in the player's house, on a chair the player made"></a><br><sub><b>Guests:</b> a friend who calls on you comes in after saying hello and sits a while on one of your chairs.</sub></td>
<td><a href="screenshots/life_sim/70_meal.png"><img src="screenshots/thumbs/70_meal.jpg" alt="The player and a visiting villager sitting across the table from each other, a pie and two plates between them"></a><br><sub><b>A meal together:</b> sit down across the table from your guest and share a dish you cooked.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/71_walk.png"><img src="screenshots/thumbs/71_walk.jpg" alt="The player and a villager walking side by side through a meadow by the lake in the late afternoon"></a><br><sub><b>A walk together:</b> ask a close friend to come along, and they walk beside you, chatting and finding things on the way.</sub></td>
<td><a href="screenshots/life_sim/72_signpost.png"><img src="screenshots/thumbs/72_signpost.jpg" alt="A wooden signpost with three green arms beside a path on the village green"></a><br><sub><b>The woodcutter's story:</b> help carve and paint a signpost whose arms point the way to the island's places.</sub></td>
<td><a href="screenshots/life_sim/73_second_stories.png"><img src="screenshots/thumbs/73_second_stories.jpg" alt="A stone well with a little roof on the village green, and a carved wooden bear on a stump"></a><br><sub><b>Second stories:</b> become a friend and each villager has another story: a jetty, bees, a well, a bird table, a carved bear.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/74_jetty.png"><img src="screenshots/thumbs/74_jetty.jpg" alt="A fisher with a rod standing at the end of a wooden jetty over a small lake, a rowing boat beside it"></a><br><sub><b>Out on the jetty:</b> walk out on the fisher's jetty once it's built; they fish from its end, and so can you.</sub></td>
<td><a href="screenshots/life_sim/75_lit_houses.png"><img src="screenshots/thumbs/75_lit_houses.jpg" alt="The village green at night, villagers with lanterns, warm light in the houses' windows and doorways"></a><br><sub><b>Furnished houses:</b> clear windows into the villagers' rooms, lit by a lantern inside in the evening.</sub></td>
<td><a href="screenshots/life_sim/76_at_home.png"><img src="screenshots/thumbs/76_at_home.jpg" alt="Through a house's side window at night, two villagers sitting at their table by lantern light"></a><br><sub><b>An evening at home:</b> after dark the villagers sit at their table by the lantern before bed, and have breakfast there in the morning; walk in and they'll welcome you.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/77_lend_a_hand.png"><img src="screenshots/thumbs/77_lend_a_hand.jpg" alt="The player and the woodcutter chopping at the same oak, a progress bar reading HELPING ROSA"></a><br><sub><b>Lending a hand:</b> work beside anyone at their job for a while, then take some of it home: firewood, vegetables or a fish.</sub></td>
<td><a href="screenshots/life_sim/78_villager_book.png"><img src="screenshots/thumbs/78_villager_book.jpg" alt="The villager book open over the village green: three errands, a list of villagers with friendship bars, and one villager's details"></a><br><sub><b>The villager book:</b> your errands (up to three at once) and everyone you've met; choose one to follow on the compass.</sub></td>
<td><a href="screenshots/life_sim/79_deadwood.png"><img src="screenshots/thumbs/79_deadwood.jpg" alt="The player splitting a fallen branch by an oak with an axe, a progress bar reading SPLITTING DEADWOOD"></a><br><sub><b>Your own axe:</b> lend the woodcutter a hand once and the axe is yours; split the fallen branches in the woods for firewood.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/80_deer_herd.png"><img src="screenshots/thumbs/80_deer_herd.jpg" alt="Deer grazing on a sandy lake shore at noon, a rabbit in the grass, mountains beyond"></a><br><sub><b>Animals:</b> deer herds, foxes and rabbits live around the island; they lift their heads to watch you, and bolt if you come too close or run at them.</sub></td>
<td><a href="screenshots/life_sim/81_willowmere.png"><img src="screenshots/thumbs/81_willowmere.jpg" alt="A hamlet of four houses on a lakeside meadow, a dirt path leading to its green, villagers about"></a><br><sub><b>Willowmere:</b> a second village up the lake shore, with its own villagers, work, green and fire. Follow the path from the end of the lamps.</sub></td>
<td><a href="screenshots/life_sim/82_market.png"><img src="screenshots/thumbs/82_market.jpg" alt="Market stalls with striped awnings in a ring on a village green, villagers behind the counters and browsing"></a><br><sub><b>Market day:</b> every seventh morning the villages take turns to hold a market; the fishers, farmers, woodcutters and keepers of both set out stalls.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/83_market_swap.png"><img src="screenshots/thumbs/83_market_swap.jpg" alt="The player at a fish stall, the fisher behind the counter, a menu asking what to swap for fish"></a><br><sub><b>Swapping at a stall:</b> trade something from your bag for their goods, two for something they like, or that you cooked, grew or made.</sub></td>
<td><a href="screenshots/life_sim/84_rowing.png"><img src="screenshots/thumbs/84_rowing.jpg" alt="The fisher rowing a small white boat across a blue-green lake, an oar dipping into the water, mountains beyond"></a><br><sub><b>Rowing out:</b> once the fisher has their boat, most mornings they wade out to it and row onto the open lake, a different way each day.</sub></td>
<td><a href="screenshots/life_sim/85_boat_fishing.png"><img src="screenshots/thumbs/85_boat_fishing.jpg" alt="The fisher sitting in the boat out on the lake, a rod held out over the stern"></a><br><sub><b>Fishing from the boat:</b> an hour or so with the rod over the stern, then back to tie up and carry the catch home on a string.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/86_carrying_home.png"><img src="screenshots/thumbs/86_carrying_home.jpg" alt="The woodcutter walking across a meadow with a bundle of logs on her shoulder"></a><br><sub><b>Taking the work home:</b> logs on the shoulder, a basket of vegetables, a string of fish; and on market mornings, the goods to the stalls.</sub></td>
<td><a href="screenshots/life_sim/87_hug.png"><img src="screenshots/thumbs/87_hug.jpg" alt="The player hugging the fisher on the village green, the talk box saying he needed that"></a><br><sub><b>Doing things together:</b> chat, joke, compliment, hug, dance, cheer someone up or tease them. How it goes depends on friendship, their mood and their nature.</sub></td>
<td><a href="screenshots/life_sim/88_expressions.png"><img src="screenshots/thumbs/88_expressions.jpg" alt="Eight close-ups of one face: neutral, smiling, laughing, sad, cross, surprised, tired and shy"></a><br><sub><b>Moods and faces:</b> villagers feel happy, low, cross or tired from their day and from what you do, and it shows: smiles, frowns, knitted brows, a laugh, a wave hello.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/89_catch.png"><img src="screenshots/thumbs/89_catch.jpg" alt="The player and the fisher a few meters apart on the green, a red ball in the air between them"></a><br><sub><b>A game of catch:</b> they step back and you throw a ball between you, underarm, in turns. Picnics and songs at the fire run a while too.</sub></td>
<td><a href="screenshots/life_sim/90_picnic.png"><img src="screenshots/thumbs/90_picnic.jpg" alt="The player and the fisher sitting on a striped blanket in the grass, eating"></a><br><sub><b>A picnic:</b> share something from your bag on a blanket in the grass. Or high-five, sing together, or talk someone round after a quarrel.</sub></td>
<td><a href="screenshots/life_sim/91_quarrel.png"><img src="screenshots/thumbs/91_quarrel.jpg" alt="Two villagers facing each other on the green, jabbing fingers, a banner saying they are quarrelling"></a><br><sub><b>Villagers among themselves:</b> friends seek each other out for a chat; sometimes it ends in words. The village gossips, and a day or two later they make up.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/92_comes_over.png"><img src="screenshots/thumbs/92_comes_over.jpg" alt="The fisher walking up to the player, waving, a box asking whether they have a minute for a chat"></a><br><sub><b>They come to you:</b> now and then someone who knows you walks over with something in mind: a chat, a joke, catch, a picnic, a song, a hug when they're low.</sub></td>
<td><a href="screenshots/life_sim/93_singing.png"><img src="screenshots/thumbs/93_singing.jpg" alt="The player and the fisher side by side at dusk, singing toward the village fire"></a><br><sub><b>A song by the fire:</b> of an evening, side by side, hand on heart. Friends nearby join in.</sub></td>
<td><a href="screenshots/life_sim/94_dancing_along.png"><img src="screenshots/thumbs/94_dancing_along.jpg" alt="The player dancing on a path, villagers turned toward them clapping and dancing along"></a><br><sub><b>Emotes:</b> Z to wave, cheer, dance, clap, laugh, bow, shrug or think. Villagers about look over; friends wave back or dance along.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/95_face_detail.png"><img src="screenshots/thumbs/95_face_detail.jpg" alt="Close-up of a red-haired character in the customizer, with green irises, pupils, lash lines and strands in the hair"></a><br><sub><b>Painted detail:</b> irises, pupils and lash lines, hair in locks and strands, and on clothes hems, seams, buttons and pockets, painted at the exact surface.</sub></td>
<td><a href="screenshots/life_sim/96_outfits.png"><img src="screenshots/thumbs/96_outfits.jpg" alt="Five people side by side: a green jacket over a white shirt, a blue button-up shirt, a blue dress with a straw hat, a red hoodie with shorts, a white tee with jeans"></a><br><sub><b>Clothes with shape:</b> hems, cuffs and collars, trousers that hang straight, and new garments: a jacket, a dress and a straw hat.</sub></td>
<td><a href="screenshots/life_sim/97_wardrobe.png"><img src="screenshots/thumbs/97_wardrobe.jpg" alt="The player in a blue jacket and straw hat before the wardrobe at home, the clothes panel listing their tops, bottoms, shoes and hats with dye swatches and sewing costs"></a><br><sub><b>Your wardrobe:</b> clothes you own, changed at home: sew them from herbs, dye them with what grows, get one from a friend in their favorite color. Villagers notice.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/98_life_goals.png"><img src="screenshots/thumbs/98_life_goals.jpg" alt="The villager book open at the life goals page: ten goals with their progress, the Cook goal's five milestones and rewards, the top line showing the next step"></a><br><sub><b>Life goals:</b> choose what to make of your life: friends, a home, cooking, living off the land, making clothes, building, your yard, a pet, matchmaking, or the orbs. Milestones bring rewards, and the village hears of it.</sub></td>
<td><a href="screenshots/life_sim/99_bridge_building.png"><img src="screenshots/thumbs/99_bridge_building.jpg" alt="Two villagers swinging axes on a beach beside a line of new posts reaching across a bay, a pile of logs and a notice board behind them"></a><br><sub><b>A village project:</b> a bridge across the bay, built in stages from the firewood and herbs you bring. Two villagers work on it by day, and you can lend a hand.</sub></td>
<td><a href="screenshots/life_sim/99_bridge_done.png"><img src="screenshots/thumbs/99_bridge_done.jpg" alt="A wooden footbridge with railings crossing a bay of the lake, a villager walking along it"></a><br><sub><b>The bridge finished:</b> walk across it yourself. The road between the villages now goes over it.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/99_your_yard.png"><img src="screenshots/thumbs/99_your_yard.jpg" alt="A cottage behind a white picket fence with a gate, two black lamp posts either side and a wooden arbor hung with flowering vines over the path to the door"></a><br><sub><b>Your yard:</b> make fences, a gate, lamp posts, planters, a bench and an arbor at the workbench and put them anywhere round your house. Fences snap end to end; villagers walk round them and admire them.</sub></td>
<td><a href="screenshots/life_sim/99_yard_at_night.png"><img src="screenshots/thumbs/99_yard_at_night.jpg" alt="The same cottage and picket fence at night, the candles lit in the two lamp posts and a warm light in the doorway"></a><br><sub><b>Lamp posts:</b> their candles light at dusk with the village lamps.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/100_walking_with_pets.png"><img src="screenshots/thumbs/100_walking_with_pets.jpg" alt="The player standing on the green, a golden dog sitting on one side of them and a grey striped cat on the other"></a><br><sub><b>A pet of your own:</b> feed a stray on three days and it's yours. It follows in your footsteps and sits at your side when you stop. Pet it, feed it, name it, choose its coat.</sub></td>
<td><a href="screenshots/life_sim/100_fetch.png"><img src="screenshots/thumbs/100_fetch.jpg" alt="A golden dog trotting back across the green with a stick in its mouth toward the player, villagers by the cooking fire"></a><br><sub><b>Fetch:</b> throw a stick for the dog; the cat pounces at a grass stalk. A pet left alone grows lonely, then sulks.</sub></td>
<td><a href="screenshots/life_sim/100_pets_at_home.png"><img src="screenshots/thumbs/100_pets_at_home.jpg" alt="Inside the player's house at night: the dog stretched out asleep before the stove, the cat curled up on the bed"></a><br><sub><b>At home:</b> at night the dog sleeps before the stove and the cat on your bed. Villagers meet your pet by name.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/101_wedding.png"><img src="screenshots/thumbs/101_wedding.jpg" alt="A wedding on the village green: a couple under a flowered arbor by the fire, villagers gathered round clapping and cheering"></a><br><sub><b>Families and sweethearts:</b> villagers court, get engaged and marry on the green under a flowered arbor, the whole village gathered round. Afterwards one moves in with the other.</sub></td>
<td><a href="screenshots/life_sim/101_date_by_the_fire.png"><img src="screenshots/thumbs/101_date_by_the_fire.jpg" alt="Evening by the village fire: two villagers hugging after one asked the other out, the houses' windows lit behind them"></a><br><sub><b>Matchmaker:</b> a villager confides a crush. Find out what their sweetheart likes, carry the note, and see whether the answer by the fire is yes.</sub></td>
<td><a href="screenshots/life_sim/101_family_book.png"><img src="screenshots/thumbs/101_family_book.jpg" alt="The villager book open at one villager: their family's surname, the relatives you've met, a late parent, and who they're courting"></a><br><sub><b>Family trees:</b> every villager has a family worked out from who lives with whom: partners, parents, siblings, cousins, in-laws, relatives in the city. They tell you a little at a time.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/102_your_wedding.png"><img src="screenshots/thumbs/102_your_wedding.jpg" alt="Your own wedding: you and your partner side by side under the flowered arbor, the village gathered on the green behind"></a><br><sub><b>Your own sweetheart (optional):</b> ask a close friend out, or answer when one asks you. Court, propose, and marry under the arbor; your partner moves in.</sub></td>
<td><a href="screenshots/life_sim/103_children.png"><img src="screenshots/thumbs/103_children.jpg" alt="A villager on the green holding a swaddled baby in her arms, her toddler beside her and an older child behind"></a><br><sub><b>Children:</b> couples have babies (news a few days ahead), a parent carries the baby, toddlers keep close, and children talk the way children do. Optionally, a family of your own.</sub></td>
<td><a href="screenshots/life_sim/103_growing_up.png"><img src="screenshots/thumbs/103_growing_up.jpg" alt="One child shown at seven ages in a row on the green, from a toddler of one to eighteen"></a><br><sub><b>Growing up:</b> a child grows a year a season. Head, legs and face change with age, and they take after their parents.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/104_growing_old.png"><img src="screenshots/thumbs/104_growing_old.jpg" alt="One villager shown at seven ages in a row on the green, from twenty to ninety-two, the hair greying along the row"></a><br><sub><b>Growing old:</b> everyone ages a year a season. Workers retire at 66 and hand their trade to a grown child, and elders tell of the old days.</sub></td>
<td><a href="screenshots/life_sim/104_remembrance.png"><img src="screenshots/thumbs/104_remembrance.jpg" alt="Two rows of grey remembrance stones with flowers laid on them at the edge of the village green in the late afternoon"></a><br><sub><b>Remembrance:</b> rarely, the very old pass on. The village gathers at the fire that evening, and a stone stands by the green. Optional.</sub></td>
<td><a href="screenshots/life_sim/105_heronwick.png"><img src="screenshots/thumbs/105_heronwick.jpg" alt="Heronwick: four houses round a green on the sands by the water, villagers by the fire and a path through the meadow toward it"></a><br><sub><b>Five villages:</b> Heronwick, Brackenford and Ashcombe join Oakhollow and Willowmere, each with its own green, fire, trades and families, linked by paths found over the land.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/105_brackenford.png"><img src="screenshots/thumbs/105_brackenford.jpg" alt="Brackenford: houses round a green under a pine-covered mountain, villagers by the lamps"></a><br><sub><b>Brackenford:</b> over the hills on the far southern shore.</sub></td>
<td><a href="screenshots/life_sim/105_ashcombe.png"><img src="screenshots/thumbs/105_ashcombe.jpg" alt="Ashcombe from above: four houses round a green in a valley, villagers gathered in the middle"></a><br><sub><b>Ashcombe:</b> in a green valley in the east. Up to 64 people live on the island, and the nearest 28 are drawn.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/106_ask_about.png"><img src="screenshots/thumbs/106_ask_about.jpg" alt="Talking to Anton by the green: he names his parent and the parent he lost, above the talk choices with 9 ASK ABOUT"></a><br><sub><b>Ask about:</b> ask a villager about their family, themselves, their friends, what they make of you, or who's courting who.</sub></td>
<td><a href="screenshots/life_sim/107_memories.png"><img src="screenshots/thumbs/107_memories.jpg" alt="Anton on the green remembering your picnics together and the berry pie you shared"></a><br><sub><b>Shared memories:</b> villagers remember picnics, songs, dances, gifts, walks, favors and weddings with you, bring them up later, and list them in the villager book.</sub></td>
<td><a href="screenshots/life_sim/108_newcomers.png"><img src="screenshots/thumbs/108_newcomers.jpg" alt="Frida Rook, just off the boat, saying hello outside the empty house in Heronwick that is now their home"></a><br><sub><b>Homes and newcomers:</b> grown children move into an empty house of their own, and when a house stands empty, newcomers come over the water to live in it.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/109_missed_you.png"><img src="screenshots/thumbs/109_missed_you.jpg" alt="Anton, a close friend, on the green: there you are, four days and not a word, I was starting to worry about you"></a><br><sub><b>Close bonds:</b> close friends and your sweetheart cheer as you pass, miss you when you stay away and come looking, ask to do again what you did together, and see you off.</sub></td>
<td><a href="screenshots/life_sim/110_falling_out.png"><img src="screenshots/thumbs/110_falling_out.jpg" alt="Anton, upset with you: oh, it's you, I don't care for being teased, with 7 SAY SORRY among the talk choices"></a><br><sub><b>Tastes and falling out:</b> each villager loves one thing and can't abide another. Hurt them enough and they're upset with you until you say sorry, forgiven at their nature's pace.</sub></td>
<td><a href="screenshots/life_sim/111_jealous.png"><img src="screenshots/thumbs/111_jealous.jpg" alt="Anton, your sweetheart: I saw you with Elin earlier, never mind, it's nothing"></a><br><sub><b>Hearts and jealousy:</b> some villagers are slow to warm, some bold, some would rather stay friends; your sweetheart notices you being sweet on someone else.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/112_anniversary.png"><img src="screenshots/thumbs/112_anniversary.jpg" alt="Anton, your partner: a year today since we wed, do something with me today, a dance, a picnic, anything, just us"></a><br><sub><b>Anniversaries:</b> each year your partner marks the day you wed and asks you to do something together, and remembers if you forget. Married life changes as the years go by.</sub></td>
<td><a href="screenshots/life_sim/113_faces.png"><img src="screenshots/thumbs/113_faces.jpg" alt="A red-haired character, head turned, eyes on the camera, smiling with the teeth just showing"></a><br><sub><b>Livelier faces:</b> eyes that look at you while you talk and flick about a face, uneven blinks, mouths that move as villagers speak, teeth when they laugh, cheeks that lift with a smile.</sub></td>
<td><a href="screenshots/life_sim/114_body_types.png"><img src="screenshots/thumbs/114_body_types.jpg" alt="One character six ways: slim, average, fit, curvy, heavy and stocky"></a><br><sub><b>Body types:</b> six quick picks in the character screen and a weight slider; villagers come in all shapes.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/115_freckles.png"><img src="screenshots/thumbs/115_freckles.jpg" alt="A red-haired character with freckles, rosy cheeks and a beauty mark, the LOOKS tab open"></a><br><sub><b>Softer skin:</b> skin shaded soft and warm, with freckles, blush and a beauty mark in the new LOOKS tab.</sub></td>
<td><a href="screenshots/life_sim/116_makehuman.png"><img src="screenshots/thumbs/116_makehuman.jpg" alt="A red-haired woman drawn as a MakeHuman person, with textured skin and eyes, mesh hair and a white jacket, the FACE tab open"></a><br><sub><b>MakeHuman people (prototype):</b> your character as a MakeHuman person, shaped by your sliders and dressed in your colors.</sub></td>
<td><a href="screenshots/life_sim/117_makehuman_work.png"><img src="screenshots/thumbs/117_makehuman_work.jpg" alt="A red-haired woman drawn as a MakeHuman person in a white sweater and jeans, holding an axe in both fists and smiling"></a><br><sub><b>MakeHuman people move:</b> walking, sitting, working, gestures and expressions, bent on the GPU each frame.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/118_makehuman_villagers.png"><img src="screenshots/thumbs/118_makehuman_villagers.jpg" alt="A village green with villagers drawn as MakeHuman people: a woman with a braided bun in a pale blue sweater, men in yellow and green shirts"></a><br><sub><b>MakeHuman villagers:</b> every villager is a MakeHuman person too, each with their own looks and clothes (the default once the data is fetched).</sub></td>
<td><a href="screenshots/life_sim/119_wardrobe_items.png"><img src="screenshots/thumbs/119_wardrobe_items.jpg" alt="The MORE CLOTHES page of the character screen, a slot a row, and a woman in a green peasant blouse and midi skirt with butterfly wings and a sling purse"></a><br><sub><b>Every MakeHuman item:</b> about 650 pieces from MakeHuman's asset packs in the WEAR tab, from hair and beards to horns and wings. Villagers wear them too, the odd ones rarely.</sub></td>
<td><a href="screenshots/life_sim/120_features.png"><img src="screenshots/thumbs/120_features.jpg" alt="The FEATURES tab of the character screen and a close-up of a woman with cat's ears and high cheekbones"></a><br><sub><b>Features:</b> the packs' shape targets with a strength each: an animal's ears, head or muzzle, noses, cheeks, arm and hand detail. A villager now and then has something of an animal.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/121_typed_talk.png"><img src="screenshots/thumbs/121_typed_talk.jpg" alt="Talking to Anton on the village green: you typed What gift would you like? and he answers that he'd love a wool scarf but can't stand books"></a><br><sub><b>Typed dialogue:</b> say anything to a villager (9 ASK ABOUT, 6 SAY SOMETHING). The language model answers in their voice from what the game knows of them: family, tastes, shared memories, the way to the nearest orb.</sub></td>
<td><a href="screenshots/life_sim/122_typed_rude.png"><img src="screenshots/thumbs/122_typed_rude.jpg" alt="You typed You're boring and stupid to Anton, who is now sad and answers I don't like that"></a><br><sub><b>Words matter:</b> kind words warm a friendship, rude ones hurt and can upset them, flirting pleases a sweetheart and takes a stranger aback. Offering help, saying sorry and goodbye work like the menu's choices.</sub></td>
<td><a href="screenshots/life_sim/123_told_book.png"><img src="screenshots/thumbs/123_told_book.jpg" alt="The villager book open at Anton the fisher, with the line YOU FLIRTED: YOU HAVE LOVELY EYES"></a><br><sub><b>They remember what you said:</b> kind, rude or flirty words and things you tell them about yourself stay with them. A day or more later they bring it up ("You said my bread was awful. I still remember."), and the book shows the last one.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/124_villager_profile.png"><img src="screenshots/thumbs/124_villager_profile.jpg" alt="The villager book open at Hugo's profile: everyone you've met down the left with hearts for friendship, and on the right his age, nature, tastes and favorite color, his family, friends and what you've done together"></a><br><sub><b>Villager profiles:</b> the book lists everyone you've met with hearts for friendship and marks for who needs you; choose one for their profile, filled in as you get to know them</sub></td>
<td><a href="screenshots/life_sim/125_refined_talk.png"><img src="screenshots/thumbs/125_refined_talk.jpg" alt="The talk box with Anton's name and an UPSET WITH YOU tag, his line in normal type, and the choices with keycaps"></a><br><sub><b>A refined UI:</b> Noto Sans type, keycaps for keys, rounded panels with soft shadows, and a talk box with the villager's name and mood</sub></td>
<td><a href="screenshots/life_sim/126_portraits.png"><img src="screenshots/thumbs/126_portraits.jpg" alt="The villager book with a small portrait of each villager down the list and a larger one of Hugo, in a green felt hat, at the top of his profile"></a><br><sub><b>Portraits:</b> talk with a villager and the game takes their picture, path traced on the GPU, for the book's list and their profile</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/127_talk_portrait.png"><img src="screenshots/thumbs/127_talk_portrait.jpg" alt="The talk box with a round portrait of Anton at its top left, beside his name and an UPSET WITH YOU tag"></a><br><sub><b>A face in the talk box:</b> once you've talked with someone, their portrait sits by their name whenever you speak, and it's kept with your save</sub></td>
<td><a href="screenshots/life_sim/128_company.png"><img src="screenshots/thumbs/128_company.jpg" alt="Hugo's profile in the villager book: In love, Steady in love; Company, Likes some room"></a><br><sub><b>Their own way with people:</b> some love seeing you every day, some like some room; the bold flirt back, others would rather stay friends. The book shows it once you know them.</sub></td>
<td><a href="screenshots/life_sim/129_gift_worn.png"><img src="screenshots/thumbs/129_gift_worn.jpg" alt="Anton says: There's the bilberry blue jacket I made you! You wear it well, you know."></a><br><sub><b>They notice what they made you:</b> wear a villager's gift and they bring it up by name now and then; your sweetheart feels a pang at someone else's work.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/130_interest.png"><img src="screenshots/thumbs/130_interest.jpg" alt="Anton says: You said you love fishing! Come and lend me a hand at the lake some time - just ask while I'm at work."></a><br><sub><b>They remember what you love:</b> tell a villager you love fishing, singing or baking and it shapes what they invite you to, the presents they save you, and who asks you to lend a hand. Word spreads to their friends.</sub></td>
<td><a href="screenshots/life_sim/131_party.png"><img src="screenshots/thumbs/131_party.jpg" alt="Night in the village: neighbours with lanterns gathering before your house for your party; a message reads Felix arrives at your party"></a><br><sub><b>Throw a party:</b> ask neighbours over (key 0 while talking); they come at six, eat what you've cooked, dance with you, and talk about it for days. Leave a friend out and they'll mention it.</sub></td>
<td><a href="screenshots/life_sim/132_magic.png"><img src="screenshots/thumbs/132_magic.jpg" alt="Night in the village: a soft blue-green wisp floats at the player's shoulder; the charms menu lists a bloom tonic, a fair-weather charm, a friendship brew, a glow charm and an angler's charm"></a><br><sub><b>Hedge magic:</b> brew tonics and charms at the fire from what grows wild (0 on the cook menu), and use them with C: ripen the garden, clear the sky, glow until dawn, lure big fish. A friendship brew is a gift; the curious love magic, the practical are wary.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/133_spells.png"><img src="screenshots/thumbs/133_spells.jpg" alt="Night in the village: a ball of light hangs in the air ahead of the player, lighting the grass; the spells menu shows power 2 of 3 and four spells: light, growth, call the sun, speak with animals"></a><br><sub><b>Spells:</b> the magic wakes with your first brew; M casts light, growth, rain or sun, and speak with animals (pets talk, deer stay calm). Power comes back overnight; villagers who see it clap or look uneasy, by their nature.</sub></td>
<td><a href="screenshots/life_sim/134_forest_spirit.png"><img src="screenshots/thumbs/134_forest_spirit.jpg" alt="Night in a glade: Sylva, the forest spirit, a tall antlered woman with moth wings under her own green light, talks with the player and teaches speak with animals"></a><br><sub><b>The forest spirit:</b> a shy light in a glade by night. Walk up softly and bring mushrooms or berries; once it trusts you it shows its shape, Sylva, and you can talk, befriend, even court her. She teaches speak with animals.</sub></td>
<td><a href="screenshots/life_sim/135_lake_spirit.png"><img src="screenshots/thumbs/135_lake_spirit.jpg" alt="Night on a lake shore: Marin, the lake spirit, a pale long-haired man, stands on the water under a moon-blue light; given a fish, he teaches call the weather"></a><br><sub><b>The lake spirit:</b> Marin stands on the water by night, fond of fish and wildflowers. He teaches call the weather, leaves angler's charms, and at last sends you his biggest fish.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/136_hearth_spirit.png"><img src="screenshots/thumbs/136_hearth_spirit.jpg" alt="Inside the player's house at night: Ember, the hearth spirit, a short woman with faun horns, stands beside the stove under an ember glow; given firewood, Ember grows the player's magic by one power"></a><br><sub><b>The hearth spirit:</b> every home has one. Late at night, look into your stove; feed it and Ember, a short horned woman, steps out to keep you company, grows your magic (up to 5 power a day) and leaves glow charms.</sub></td>
<td><a href="screenshots/life_sim/137_spirit_night.png"><img src="screenshots/thumbs/137_spirit_night.jpg" alt="Moonlit lake at night: the player sits on the shore beside Marin, the lake spirit, a pale long-haired man standing at the water's edge, who says the lapping is the shore telling the stones about the rain"></a><br><sub><b>A night with a spirit:</b> each spirit has its own thing to do together, once a night: watch the stars with Sylva, listen to the lake with Marin, trade fire stories with Ember.</sub></td>
<td><a href="screenshots/life_sim/138_spirit_love.png"><img src="screenshots/thumbs/138_spirit_love.jpg" alt="The village green by day: Anton, in the talk panel, says 'You and Sylva! It's like something out of the old songs. Do you think it'll teach you to hear the trees?'"></a><br><sub><b>The village talks:</b> court a spirit and everyone has their say once, by nature: the dreamy and wise are delighted (and like you better), worriers fret, the grumpy call it unnatural (and cool a little). Again when you wed.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/139_spirit_brews.png"><img src="screenshots/thumbs/139_spirit_brews.jpg" alt="Beside the village fire with its cooking pot, the brew menu lists the five hedge brews, then the wildwood draught (mushrooms, berries, herbs) and a greyed ??? that Marin may teach one day"></a><br><sub><b>The spirits' brews:</b> each spirit teaches its own the night it calls you friend: Sylva's wildwood draught (forage in twos), Marin's moonwater (power brimming), Ember's laughing charm (every joke lands).</sub></td>
<td><a href="screenshots/life_sim/140_mining.png"><img src="screenshots/thumbs/140_mining.jpg" alt="On a steep hillside above the lake, the player raises a pick over their head; a bar reads 'Digging out iron ore'."></a><br><sub><b>Stone and iron ore:</b> the village tinker gives you their old pick once you're friendly; dig on the hillsides, ore where the rock shows rust.</sub></td>
<td><a href="screenshots/life_sim/141_inventions.png"><img src="screenshots/thumbs/141_inventions.jpg" alt="Inside the player's house: a wooden telescope on a tripod aimed at the window, and a music box with a brass horn by the bed."></a><br><sub><b>Inventions</b> from the tinker's lessons, built at your workbench: a music box that sets you and the neighbours dancing, and a telescope.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/142_telescope.png"><img src="screenshots/thumbs/142_telescope.jpg" alt="A round eyepiece view of the night sky full of stars, a cloud and a mountain peak at its edge."></a><br><sub><b>Through the telescope:</b> stars, a far galaxy and the moon by night, clouds and a hawk by day.</sub></td>
<td><a href="screenshots/life_sim/143_brews.png"><img src="screenshots/thumbs/143_brews.jpg" alt="By the village fire, the brew menu's second page lists the featherleaf draught, truth tea, heartmend, the four-leaf tonic, and a ??? to be worked out after 12 brews."></a><br><sub><b>More brews</b> worked out as you brew: run like the wind, leap like a leaf, truth tea, heartmend, a lucky day, the elixir of youth.</sub></td>
<td><a href="screenshots/life_sim/144_spells.png"><img src="screenshots/thumbs/144_spells.jpg" alt="On the village green by day, the spells menu lists light, growth, homeward, blossom, charm and prank, with a second page."></a><br><sub><b>More spells:</b> homeward, blossom, and with practice charm, prank, sparks and float.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/145_sparks.png"><img src="screenshots/thumbs/145_sparks.jpg" alt="The village green at night: villagers raise their arms and cheer as colored light from the sparks spell falls across the path."></a><br><sub><b>Sparks</b> on the green at night, and the neighbours cheer.</sub></td>
<td><a href="screenshots/life_sim/146_enchanting.png"><img src="screenshots/thumbs/146_enchanting.jpg" alt="Your yard at night with the enchanting menu open: ten things to enchant, each with the charm it takes."></a><br><sub><b>Enchanting</b> binds a charm into your lamps, tools, bed or stove.</sub></td>
<td><a href="screenshots/life_sim/147_enchanted_lamps.png"><img src="screenshots/thumbs/147_enchanted_lamps.jpg" alt="A cottage at night behind a picket fence, its two lamp posts glowing pale violet."></a><br><sub><b>Enchanted lamps</b> glow violet, day and night.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/148_mill.png"><img src="screenshots/thumbs/148_mill.jpg" alt="A small stone mill with a slate roof on a sandy lake shore, a wooden water wheel turning beside it in the shallows."></a><br><sub><b>The mill</b> you build with the tinker grinds the village's flour.</sub></td>
<td><a href="screenshots/life_sim/149_griddle_cakes.png"><img src="screenshots/thumbs/149_griddle_cakes.jpg" alt="A guest at your kitchen table, with plates of griddle cakes and a stack of them in the middle."></a><br><sub><b>Baking</b> with the mill's flour: cakes, pies, turnovers, flatbread.</sub></td>
<td><a href="screenshots/life_sim/150_workshop.png"><img src="screenshots/thumbs/150_workshop.jpg" alt="An open-fronted timber workshop beside a cottage: the tinker stands at a workbench under a big iron gear, an anvil on a stump and a barrel of iron rods at the front."></a><br><sub><b>The tinker's workshop</b>, up once the mill is done.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/151_vane_and_cart.png"><img src="screenshots/thumbs/151_vane_and_cart.jpg" alt="A cottage with a handcart on one side of the yard and a weathervane with a gilt rooster on the other."></a><br><sub><b>A weathervane and a cart:</b> tomorrow's weather, and twice the load.</sub></td>
<td><a href="screenshots/life_sim/152_path_lamps.png"><img src="screenshots/thumbs/152_path_lamps.jpg" alt="A dirt footpath through long grass at night, iron lamp posts lit along it, the nearest throwing warm light on the path."></a><br><sub><b>Lamp posts along the paths</b>, put up by the tinker with your ore.</sub></td>
<td><a href="screenshots/life_sim/153_miller.png"><img src="screenshots/thumbs/153_miller.jpg" alt="The miller in a yellow shirt sweeping with a broom beside the stone mill's door, its water wheel behind them in the lake."></a><br><sub><b>The miller</b> sweeps by the mill and hands you the flour.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/154_forge.png"><img src="screenshots/thumbs/154_forge.jpg" alt="A brick forge with a stone hood and chimney beside the tinker's timber workshop, its bed of coals glowing orange, leather bellows on one side and a quench tub on the other."></a><br><sub><b>The forge:</b> iron tools that chop, dig and fish better.</sub></td>
<td><a href="screenshots/life_sim/155_pump.png"><img src="screenshots/thumbs/155_pump.jpg" alt="Three villagers standing round a dark green cast-iron pump and its stone trough on the village green, beside a footpath."></a><br><sub><b>The village pump:</b> where the village meets, and your garden's water.</sub></td>
<td><a href="screenshots/life_sim/156_body_swap.png"><img src="screenshots/thumbs/156_body_swap.jpg" alt="You, now with a villager's curly fair hair, beard and olive shirt, beside him wearing your bald head and green shirt, after the body swap spell."></a><br><sub><b>Body swap:</b> trade looks with a villager until dawn.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/157_love_potion.png"><img src="screenshots/thumbs/157_love_potion.jpg" alt="A talk with the villager Anton after giving him a love potion: 'It tastes of roses... oh. Oh my. Have you always had such lovely eyes?'"></a><br><sub><b>A love potion:</b> sweet on you for the day, if their heart is free.</sub></td>
<td><a href="screenshots/life_sim/158_magic_pieces.png"><img src="screenshots/thumbs/158_magic_pieces.jpg" alt="Inside your house: a standing oval mirror in a gilt frame beside the stove, and a violet crystal ball glowing on a wooden pedestal by the bed."></a><br><sub><b>A crystal ball and a magic mirror</b>, made at the workbench once you can enchant.</sub></td>
<td><a href="screenshots/life_sim/159_magic_mirror.png"><img src="screenshots/thumbs/159_magic_mirror.jpg" alt="Standing at the magic mirror: 'The mirror shows Anton: counts you a friend - and wonders if you'll ever ask them out. They're content. They'd love a wool scarf.'"></a><br><sub><b>The magic mirror:</b> what a villager really thinks of you.</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/160_title_menu.png"><img src="screenshots/thumbs/160_title_menu.jpg" alt="The title screen: Oakhollow, A village life, with Continue (Mara - Autumn 6, year 1), New game, Load game, Controls and Quit on a dark panel beside the village green."></a><br><sub><b>The title screen:</b> continue your latest save, or start a new life: name yourself, then make your character</sub></td>
<td><a href="screenshots/life_sim/161_load_game.png"><img src="screenshots/thumbs/161_load_game.jpg" alt="The Load game list: Mara (Autumn 6, year 1, today), Tobias Fenwick (Spring 4) and Your first game (Summer 7, year 2), with Enter Load, Del Delete and Esc Back."></a><br><sub><b>Your saves:</b> as many as you like, each its own world and character; Esc in play pauses with Save, Load and Main menu</sub></td>
<td><a href="screenshots/life_sim/162_your_name.png"><img src="screenshots/thumbs/162_your_name.jpg" alt="The talk box: Anton says Good morning! I'm Anton, the fisher round here. Nice to meet you, Ada."></a><br><sub><b>They call you by name:</b> the name you give a new game; you tell villagers at your first hello, and it comes up in their hellos after</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/163_mountain_spirit.png"><img src="screenshots/thumbs/163_mountain_spirit.jpg" alt="On the stony top of Grey Crags at night, Tor, a huge grey-bearded spirit in a dark tunic, teaches the spell unearth"></a><br><sub><b>Tor, the mountain spirit:</b> up on Grey Crags; bring ore or stone, learn unearth (dug ground fills again), and as his friend you dig twice as fast</sub></td>
<td><a href="screenshots/life_sim/164_wind_spirit.png"><img src="screenshots/thumbs/164_wind_spirit.jpg" alt="On Sunrise Hill on a cloudy night, Skye, a white-haired spirit with dragonfly wings, teaches the spell tailwind"></a><br><sub><b>Skye, the wind spirit:</b> on Sunrise Hill on blowy nights; flowers or berries, learn tailwind (run faster for two minutes), and as her friend the wind stays at your back</sub></td>
<td><a href="screenshots/life_sim/165_moon_spirit.png"><img src="screenshots/thumbs/165_moon_spirit.jpg" alt="In a moonlit meadow ringed by pines, Lune, a silver-skinned spirit in a dark kimono, teaches the spell sweet dreams"></a><br><sub><b>Lune, the moon spirit:</b> in an open meadow on clear nights; herbs or mushrooms, learn sweet dreams (villagers wake happy), and as his friend you dream of what someone would love</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/166_settings.png"><img src="screenshots/thumbs/166_settings.jpg" alt="The Settings menu over the village meadow: render resolution, game resolution 1920x1080 selected with its pros and cons, and windowed display"></a><br><sub><b>Settings:</b> render resolution (50, 67 or 80% upscaled, or native), game resolution (up to 2560x1440 or your screen's size) and windowed or fullscreen, each with its pros and cons; the picture always scales to fit the window</sub></td>
<td><a href="screenshots/life_sim/167_home_designer.png"><img src="screenshots/thumbs/167_home_designer.jpg" alt="The Design your home panel beside your house, rebuilt wider with white walls, dark timber and a slate roof"></a><br><sub><b>Design your home:</b> H at the workbench; width, depth, walls, roof, door, windows, chimney, floor and colors, rebuilt live as you change them and built with firewood and stone</sub></td>
<td><a href="screenshots/life_sim/168_home_extensions.png"><img src="screenshots/thumbs/168_home_extensions.jpg" alt="At golden hour, your house with a lower wing on its side and a full-width porch with posts and a lean-to roof, beside a neighbour's cottage"></a><br><sub><b>A wing and a porch:</b> the designer adds a room on either side (through a doorway, its own roof and windows) and a porch by the door or the full width</sub></td>
</tr>
<tr>
<td><a href="screenshots/life_sim/169_home_rooms.png"><img src="screenshots/thumbs/169_home_rooms.jpg" alt="Inside your house's bedroom: the bed under a window, the wardrobe against the inner wall, and the stove in the middle room through the doorway"></a><br>Rooms: a bedroom and a workroom</td>
<td><a href="screenshots/life_sim/170_home_upper.png"><img src="screenshots/thumbs/170_home_upper.jpg" alt="At golden hour, your house built two storeys high with a porch by the door, beside a neighbour's one-storey cottage"></a><br>An upper floor</td>
<td><a href="screenshots/life_sim/171_new_house.png"><img src="screenshots/thumbs/171_new_house.jpg" alt="A new cottage you built south of Oakhollow on a spring morning, the newcomers who moved in standing by its door"></a><br>A house for newcomers</td>
</tr>
<tr>
<td><a href="screenshots/life_sim/172_figure.png"><img src="screenshots/thumbs/172_figure.jpg" alt="The customizer's Figure tab: bust lift, spacing, height, shape and fullness, pectorals, V taper, seat, upper arms, calves and knees, beside a MakeHuman woman with a full, high bust"></a><br>Figure sliders</td>
<td><a href="screenshots/life_sim/173_head.png"><img src="screenshots/thumbs/173_head.jpg" alt="The customizer's Head tab, one of its tabs by body area: a rounder head, fuller cheeks and pointed ears"></a><br>Sliders by body area</td>
<td><a href="screenshots/life_sim/174_diving.png"><img src="screenshots/thumbs/174_diving.jpg" alt="Diving in the diving rig on the lake bed, the water green-blue above"></a><br>Diving in the lake</td>
</tr>
<tr>
<td><a href="screenshots/life_sim/175_wolves.png"><img src="screenshots/thumbs/175_wolves.jpg" alt="Two grey wolves on a moonlit shore by the woods"></a><br>Wolves at night</td>
<td><a href="screenshots/life_sim/176_deeper_talks.png"><img src="screenshots/thumbs/176_deeper_talks.jpg" alt="The talk menu's third page with a friend: flirt, share a secret, swap gossip, talk about life"></a><br>Deeper talks</td>
<td><a href="screenshots/life_sim/177_date.png"><img src="screenshots/thumbs/177_date.jpg" alt="A moonlit walk by the lake: the first moment of a date and its three choices"></a><br>Dates</td>
</tr>
<tr>
<td><a href="screenshots/life_sim/178_romance.png"><img src="screenshots/thumbs/178_romance.jpg" alt="A cuddle on the grass with your sweetheart at night, your arm round their shoulders"></a><br>Romance</td>
<td><a href="screenshots/life_sim/179_rival.png"><img src="screenshots/thumbs/179_rival.jpg" alt="Shoving Hugo, your rival: he stumbles back, upset with you"></a><br>Rivals</td>
<td><a href="screenshots/life_sim/180_stories.png"><img src="screenshots/thumbs/180_stories.jpg" alt="Sharing stories with Hugo by the fire, sitting side by side"></a><br>Stories by the fire</td>
</tr>
<tr>
<td><a href="screenshots/life_sim/181_advice.png"><img src="screenshots/thumbs/181_advice.jpg" alt="Hugo asks your advice about his lonely evenings, with four answers to choose from"></a><br>Asking your advice</td>
<td><a href="screenshots/life_sim/182_bonds.png"><img src="screenshots/thumbs/182_bonds.jpg" alt="The social menu with the new bonds: ask to be best friends, to learn their trade, to share your home"></a><br>New kinds of bond</td>
<td><a href="screenshots/life_sim/183_love_letter.png"><img src="screenshots/thumbs/183_love_letter.jpg" alt="A love letter from Hugo in the villager book"></a><br>Love letters</td>
</tr>
<tr>
<td><a href="screenshots/life_sim/184_couple_date.png"><img src="screenshots/thumbs/184_couple_date.jpg" alt="Signe and Rosa, a courting couple, dancing by the village fire at night"></a><br>Villagers' dates</td>
<td><a href="screenshots/life_sim/185_question.png"><img src="screenshots/thumbs/185_question.jpg" alt="Hugo asks where you were before you came to the island, with four answers"></a><br>Questions about you</td>
<td><a href="screenshots/life_sim/186_inside_joke.png"><img src="screenshots/thumbs/186_inside_joke.jpg" alt="The villager book: a running joke with Hugo and what he knows of you"></a><br>Inside jokes</td>
</tr>
<tr>
<td><a href="screenshots/life_sim/187_group_picnic.png"><img src="screenshots/thumbs/187_group_picnic.jpg" alt="A picnic with Hugo and three friends round the blanket"></a><br>Group moments</td>
<td><a href="screenshots/life_sim/188_family_catch.png"><img src="screenshots/thumbs/188_family_catch.jpg" alt="Playing catch with your son Rune"></a><br>Your own children</td>
<td><a href="screenshots/life_sim/189_teen_crush.png"><img src="screenshots/thumbs/189_teen_crush.jpg" alt="Your daughter Elsa asks your advice about her crush"></a><br>A teen's first crush</td>
</tr>
<tr>
<td><a href="screenshots/life_sim/190_kids_tag.png"><img src="screenshots/thumbs/190_kids_tag.jpg" alt="Your children playing tag on the green"></a><br>Children's games</td>
<td><a href="screenshots/life_sim/191_lost_found.png"><img src="screenshots/thumbs/191_lost_found.jpg" alt="Finding your child lost in the woods"></a><br>Lost in the woods</td>
<td><a href="screenshots/life_sim/192_first_meet.png"><img src="screenshots/thumbs/192_first_meet.jpg" alt="Meeting a villager for the first time"></a><br>First impressions</td>
</tr>
<tr>
<td><a href="screenshots/life_sim/193_reputation.png"><img src="screenshots/thumbs/193_reputation.jpg" alt="The reputation page of the villager book"></a><br>Reputation</td>
<td><a href="screenshots/life_sim/194_secret.png"><img src="screenshots/thumbs/194_secret.jpg" alt="A villager confiding a secret"></a><br>Secrets</td>
</tr>
<tr>
<td><a href="screenshots/life_sim/195_party.png"><img src="screenshots/thumbs/195_party.jpg" alt="Choosing what kind of party to throw"></a><br>Parties</td>
<td><a href="screenshots/life_sim/196_looking_after.png"><img src="screenshots/thumbs/196_looking_after.jpg" alt="Looking after a poorly partner"></a><br>Looking after them</td>
<td><a href="screenshots/life_sim/197_comfort.png"><img src="screenshots/thumbs/197_comfort.jpg" alt="A friend comes to comfort you"></a><br>Comfort</td>
</tr>
<tr>
<td><a href="screenshots/life_sim/198_settings_life.png"><img src="screenshots/thumbs/198_settings_life.jpg" alt="The Life page of the settings"></a><br>This game's options</td>
<td><a href="screenshots/life_sim/199_settings_challenge.png"><img src="screenshots/thumbs/199_settings_challenge.jpg" alt="The Challenge page of the settings"></a><br>Challenge options</td>
<td><a href="screenshots/life_sim/200_settings_controls.png"><img src="screenshots/thumbs/200_settings_controls.jpg" alt="The Controls page of the settings"></a><br>Your own keys</td>
</tr>
<tr>
<td><a href="screenshots/life_sim/201_settings_interface.png"><img src="screenshots/thumbs/201_settings_interface.jpg" alt="The Interface page of the settings"></a><br>Interface and saving</td>
<td><a href="screenshots/life_sim/202_gltf_characters.png"><img src="screenshots/thumbs/202_gltf_characters.jpg" alt="A knight and a robot, rigged glTF models, as the player"></a><br>Your own characters (glTF)</td>
<td><a href="screenshots/life_sim/203_gltf_villagers.png"><img src="screenshots/thumbs/203_gltf_villagers.jpg" alt="Villagers at the market as knights and robots"></a><br>Villagers as glTF characters</td>
</tr>
<tr>
<td><a href="screenshots/life_sim/204_gltf_paints.png"><img src="screenshots/thumbs/204_gltf_paints.jpg" alt="The robot recoloured yellow, blue and white on the character screen"></a><br>Recolouring a glTF character</td>
<td><a href="screenshots/life_sim/205_vrm_avatars.png"><img src="screenshots/thumbs/205_vrm_avatars.jpg" alt="Two VRoid avatars smiling, walking, cheering and running"></a><br>VRM avatars</td>
<td><a href="screenshots/life_sim/206_lumen_lab.png"><img src="screenshots/thumbs/206_lumen_lab.jpg" alt="A white lab with glowing tanks inside, two staff at work, the director's face, the lab at night"></a><br>The Lumen Lab</td>
</tr>
<tr>
<td><a href="screenshots/life_sim/207_hair_samples.png"><img src="screenshots/thumbs/207_hair_samples.jpg" alt="A villager gives a hair, another catches you taking one, the lab director notices, a neighbour gossips"></a><br>Hair samples for the lab</td>
<td><a href="screenshots/life_sim/208_clones.png"><img src="screenshots/thumbs/208_clones.jpg" alt="The lab director starts a clone, a figure grows in a glowing tank, a baby clone is born, a grown clone greets you"></a><br>Clones</td>
<td><a href="screenshots/life_sim/209_pregnancy.png"><img src="screenshots/thumbs/209_pregnancy.jpg" alt="A wife expecting craves mushrooms, side on her belly shows, a check-up says it's a boy, the morning he's born"></a><br>Carrying a baby</td>
</tr>
<tr>
<td><a href="screenshots/life_sim/210_lab_choices.png"><img src="screenshots/thumbs/210_lab_choices.jpg" alt="Choosing how many clones, the lab's baby care choices, a wife rounder with twins, the twins born"></a><br>The lab's choices</td>
<td><a href="screenshots/life_sim/211_lab_help.png"><img src="screenshots/thumbs/211_lab_help.jpg" alt="The lab director offers help having a baby on your own, the choices once begun, a baby's shape in a glowing tank, the morning it's ready"></a><br>The lab's help having a baby</td>
<td><a href="screenshots/life_sim/212_shape_baby.png"><img src="screenshots/thumbs/212_shape_baby.jpg" alt="The lab's baby care with a shape the baby choice, and the shaping page: takes after you, violet eyes, rose pink hair, curious"></a><br>Shaping the baby</td>
</tr>
</table>

Villagers can optionally word their lines with a 1-bit language model running on the CPU ([how](docs/GUIDE.md#talking-villagers-optional-language-model)).

## The island

A 2 km island with meadows, forests, lakes, beaches and snowy mountains, generated on the GPU in about 50 ms. A full day takes 20 minutes under a physically based sky, with volumetric clouds, fog and rain.

<table>
<tr>
<td width="33%"><a href="screenshots/open_world/02_aerial_island.png"><img src="screenshots/thumbs/02_aerial_island.jpg" alt="Aerial view of the island"></a><br><sub>The island from the air</sub></td>
<td width="33%"><a href="screenshots/open_world/18_sunset_bloom.png"><img src="screenshots/thumbs/18_sunset_bloom.jpg" alt="Sunset with bloom"></a><br><sub>Sunset</sub></td>
<td width="33%"><a href="screenshots/open_world/23_valley_fog_shafts.png"><img src="screenshots/thumbs/23_valley_fog_shafts.jpg" alt="Light shafts through valley fog"></a><br><sub>Light shafts through valley fog</sub></td>
</tr>
<tr>
<td><a href="screenshots/open_world/13_rainy_night_lamps.png"><img src="screenshots/thumbs/13_rainy_night_lamps.jpg" alt="Lamps on a rainy night"></a><br><sub>A rainy night</sub></td>
<td><a href="screenshots/open_world/04_lake_reflections.png"><img src="screenshots/thumbs/04_lake_reflections.jpg" alt="Reflections on a lake"></a><br><sub>Lake reflections</sub></td>
<td><a href="screenshots/open_world/11_sunset_clouds.png"><img src="screenshots/thumbs/11_sunset_clouds.jpg" alt="Volumetric clouds at sunset"></a><br><sub>Volumetric clouds</sub></td>
</tr>
</table>

More pictures: [screenshots/](screenshots/). Every shot can be re-rendered with [screenshots/render.sh](screenshots/render.sh).

## Quick start

```bash
./play.sh open          # the island and the village (builds first if needed, about a minute)
./play.sh open 1920 1080
./play.sh               # the small test scene
tools/get_makehuman.sh  # once (about 1 GB to fetch, 2 GB on disk; CC0 and CC-BY): people drawn as MakeHuman people
```

Without the MakeHuman data, people are drawn as the game's own rounded figures.

The open world starts at a title screen: continue your latest save, start a new game (name yourself and
make your character), or load any of your saves. Move with **W A S D**, look by dragging the mouse, **E** to talk
or use things, **Tab** for the character customizer, **Esc** for the game menu, **F5 / F9** to save / load. All keys and options are in the [guide](docs/GUIDE.md#controls).

## How it works

- **Path tracing at 1 sample per pixel**, wavefront style, with a denoiser, temporal upscaling, bloom and auto exposure.
- **The world is signed distance fields**: terrain, trees, houses and people. Triangle meshes (glTF, with textures and normal maps) are traced by our own BVH or by the card's ray-tracing units through Embree, or baked into SDFs on the GPU.
- **The heavy work is kernels**: terrain generation, physics, lights, sky, clouds, and the 512x512 walk grid used for path finding.
- **The game logic is plain C++** on the CPU, about 0.2 ms per frame.

| Window | Native | Upscaled 0.67 (default) | Upscaled 0.5 |
|---|---|---|---|
| `1280 720` | 101 fps | (native by default) | |
| `1760 940` | 67 fps | 107 fps | 136 fps |
| `1920 1080` | 55 fps | 94 fps | 123 fps |
| `2560 1440` | 33 fps | 61 fps | 88 fps |
| `3840 2160` | 15 fps | 28 fps | 43 fps |

<sub>The test scene on the Max 1100 (measured 2026-12-10). The island runs at about 65-99 fps at 1920x1080 (upscaled), depending on the view: about 65 in the game view on the village green, 99 by the lake.</sub>

## Documentation

| | |
|---|---|
| [docs/GUIDE.md](docs/GUIDE.md) | Running and playing: controls, options, building scenes, importing models, the village systems, the language model, tests |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | How the engine works and where things go |
| [docs/FINDINGS.md](docs/FINDINGS.md) | Measurements, toolchain gotchas and performance lessons |
| [docs/ROADMAP.md](docs/ROADMAP.md) | What's done and what's next |
| [CREDITS.md](CREDITS.md) | The MakeHuman assets used and their authors |

## Requirements

- An Intel Data Center GPU Max (developed on a Max 1100) with the Level Zero driver and `libze-intel-gpu-raytracing`
- Intel oneAPI 2026.1 in `/opt/intel/oneapi`
- Packages: `libvulkan-dev`, `libx11-dev`, `libtbb-dev`, `cmake`, `ninja-build`
- Optional: Embree 4.4.1 built into `third_party/embree` for hardware ray tracing of meshes ([details](docs/FINDINGS.md)); without it our own BVH is used
- Any GPU to display the window (here an RTX 5070)
