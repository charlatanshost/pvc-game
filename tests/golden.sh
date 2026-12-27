#!/bin/bash
# Golden-image regression test: renders fixed views and compares them with the
# references in tests/golden/.
#   tests/golden.sh            render and compare (exit 1 if any view differs)
#   tests/golden.sh --update   render and replace the references
#   tests/golden.sh night      only the views whose name contains "night"
# Every run is deterministic (fixed dt, paused clock, frame-count dump, seeded
# RNG, deterministic erosion), so on the same machine and driver the images
# match exactly; the tolerance only absorbs driver or compiler drift.
# Needs a display (the window opens briefly) and takes a few seconds per view.
cd "$(dirname "$0")/.."
source /opt/intel/oneapi/setvars.sh >/dev/null 2>&1
set -u
[ -x ./pvcgame ] || { echo "build first: ./build.sh"; exit 2; }

UPDATE=0; FILTER=""
for a in "$@"; do [ "$a" = "--update" ] && UPDATE=1 || FILTER="$a"; done
W=640; H=360; FRAMES=${GOLDEN_FRAMES:-30}
MAXPCT=${GOLDEN_MAXPCT:-0.5}   # % of pixels allowed to differ ...
THRESH=${GOLDEN_THRESH:-8}     # ... by more than this (0-255)
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
mkdir -p tests/golden

# name | environment (open world unless PVC_SCENE is given)
# GOLDEN_SAVE=file starts from that saved game (a copy) instead of a new one;
# NOPAUSE=1 lets time run (villagers walk; still a fixed 1/30 s a frame)
VIEWS=(
  "gallery|PVC_SCENE=assets/scene.txt PVC_GAME=0"
  "meadow|PVC_GAME=0"
  "eroded_valley|PVC_GAME=0 PVC_CAM=60,40,40,80,-12 PVC_TIME=10"
  "lake|PVC_GAME=0 PVC_CAM=10,2,90,40,1 PVC_TIME=16"
  "night_lamps|PVC_GAME=0 PVC_TIME=22"
  "rain|PVC_GAME=0 PVC_CLOUDS=0.97"
  "trees_shafts|PVC_GAME=0 PVC_CAM=12,7,2,60,-3 PVC_TIME=8"
  "villagers|PVC_GAME=0 PVC_CAM=-15,5.2,17,-30,-4"
  "animals|PVC_GAME=0 PVC_CAM=84,3.6,42,10,-7 PVC_TIME=12"
  "willowmere|PVC_GAME=0 PVC_CAM=292,11,213,-42,-12 PVC_TIME=10.5"
  "market|PVC_GAME=0 PVC_MARKET=1 PVC_DAY=12 PVC_TIME=10.5 PVC_CAM=-24,5.8,21,35,-10 PVC_DUMP_FRAMES=200"
  "market_swap|GOLDEN_SAVE=tests/golden/market_save.txt PVC_NOINTRO=1 PVC_MARKET=1 PVC_DAY=12 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOASK=6 PVC_AUTOSWAP=1 PVC_DUMP_FRAMES=130"
  "boat_row|PVC_GAME=0 PVC_STORYALL=1 PVC_BOAT=2 PVC_DAY=4 PVC_TIME=9 PVC_CAM=-86.3,1.5,61.4,-132,-8"
  "boat_fish|PVC_GAME=0 PVC_STORYALL=1 PVC_BOAT=1 PVC_DAY=4 PVC_TIME=9 PVC_CAM=-95.3,1.5,72.2,-132,-8"
  "carry|PVC_GAME=0 PVC_CARRY=1 PVC_DAY=9 PVC_TIME=16 PVC_CAM=13.3,4.0,41.7,-42,-14"
  "game_hud|PVC_TIME=9.5"
  "customizer_face|PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=1"
  "customizer_looks|PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=2 PVC_CHARSET=freckles:0.9,blush:0.6,mole:1"
  "customizer_body|PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=0 PVC_BODYTYPE=4"
  "customizer_figure|PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=6 PVC_CHARSET=sex:1,chest:1.4,bustlift:0.9,bustspacing:0.4,seat:1.2,knees:0.4"
  "talk|GOLDEN_SAVE=tests/golden/talk_save.txt PVC_NOINTRO=1 PVC_AUTOTALK=1 PVC_DUMP_FRAMES=100"
  "ask_about|GOLDEN_SAVE=tests/golden/talk_save.txt PVC_NOINTRO=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOABOUT=1 PVC_DUMP_FRAMES=110"
  "type_box|GOLDEN_SAVE=tests/golden/talk_save.txt PVC_NOINTRO=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_TYPEBOX=Do:you:have:any:family? PVC_DUMP_FRAMES=110"
  "memory|GOLDEN_SAVE=tests/golden/memory_save.txt PVC_AUTOTALK=1 PVC_DUMP_FRAMES=60"
  "newcomer|GOLDEN_SAVE=tests/golden/newcomer_save.txt PVC_NEWCOMERS=4 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=70"
  "missed_you|GOLDEN_SAVE=tests/golden/close_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=60"
  "goodbye|GOLDEN_SAVE=tests/golden/close_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOASK=5 PVC_DUMP_FRAMES=75"
  "upset|GOLDEN_SAVE=tests/golden/upset_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=60"
  "sorry|GOLDEN_SAVE=tests/golden/upset_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOASK=7 PVC_DUMP_FRAMES=80"
  "jealous|GOLDEN_SAVE=tests/golden/jealous_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=60"
  "anniversary|GOLDEN_SAVE=tests/golden/anniv_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=60"
  "hug|GOLDEN_SAVE=tests/golden/social_save.txt PVC_NOINTRO=1 NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=4 PVC_DUMP_FRAMES=115"
  "joke|GOLDEN_SAVE=tests/golden/social_save.txt PVC_NOINTRO=1 NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=2 PVC_DUMP_FRAMES=110"
  "catch|GOLDEN_SAVE=tests/golden/social_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=10 PVC_DUMP_FRAMES=215"
  "picnic|GOLDEN_SAVE=tests/golden/picnic_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=12 PVC_DUMP_FRAMES=260"
  "quarrel|GOLDEN_SAVE=tests/golden/quarrel_save.txt NOPAUSE=1 PVC_MEET=2,8 PVC_QUARREL=1 PVC_DUMP_FRAMES=50"
  "approach|GOLDEN_SAVE=tests/golden/approach_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=0 PVC_APPROACH=8 PVC_DUMP_FRAMES=200"
  "emote_dance|GOLDEN_SAVE=tests/golden/emote_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=0 PVC_EMOTE=3 PVC_DUMP_FRAMES=110"
  "expression_laugh|PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=1 PVC_EXPR=2,0,0"
  "gesture_wave|PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=0 PVC_EXPR=1,1,0.3"
  "gesture_high_five|PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=0 PVC_EXPR=2,12,0.5"
  "gesture_sing|PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=0 PVC_EXPR=1,14,0.8"
  "gift|GOLDEN_SAVE=tests/golden/gift_save.txt PVC_NOINTRO=1 PVC_AUTOTALK=1 PVC_AUTOGIVE=2 PVC_DUMP_FRAMES=80"
  "forage|GOLDEN_SAVE=tests/golden/forage_save.txt"
  "cook|GOLDEN_SAVE=tests/golden/cook_save.txt PVC_AUTOTALK=1 PVC_DUMP_FRAMES=60"
  "work|PVC_GAME=0 PVC_ATWORK=1 PVC_CAM=13.81,4.20,41.09,-35.0,-10.4 PVC_DUMP_FRAMES=90"
  "firelight|GOLDEN_SAVE=tests/golden/firelight_save.txt PVC_DUMP_FRAMES=60"
  "home|GOLDEN_SAVE=tests/golden/home_save.txt"
  "home_designer|GOLDEN_SAVE=tests/golden/home_save.txt PVC_DESIGNER=3 PVC_HOMEDESIGN=8.5,6.8,2.9,2.4,1.5,2,3,2,2,1,5,3,4 PVC_DUMP_FRAMES=50"
  "home_rebuilt|GOLDEN_SAVE=tests/golden/home_rebuilt_save.txt"
  "home_wing|GOLDEN_SAVE=tests/golden/home_wing_save.txt PVC_DUMP_FRAMES=40"
  "home_rooms|GOLDEN_SAVE=tests/golden/home_rooms_save.txt PVC_DUMP_FRAMES=40"
  "home_rooms_designer|GOLDEN_SAVE=tests/golden/home_rooms_save.txt PVC_DESIGNER=10 PVC_DUMP_FRAMES=40"
  "home_upper|GOLDEN_SAVE=tests/golden/home_upper_save.txt PVC_DUMP_FRAMES=40"
  "home_upper_designer|GOLDEN_SAVE=tests/golden/home_upper_save.txt PVC_DESIGNER=13 PVC_DUMP_FRAMES=40"
  "plot_site|GOLDEN_SAVE=tests/golden/plot_save.txt PVC_DUMP_FRAMES=40"
  "plot_designer|GOLDEN_SAVE=tests/golden/plot_save.txt PVC_DESIGNER=19 PVC_DESIGNPLOT=1 PVC_DUMP_FRAMES=40"
  "plot_give|GOLDEN_SAVE=tests/golden/plot_give_save.txt PVC_AUTOPLOT=1 PVC_DUMP_FRAMES=60"
  "plot_walls|GOLDEN_SAVE=tests/golden/plot_walls_save.txt PVC_DUMP_FRAMES=40"
  "plot_built|GOLDEN_SAVE=tests/golden/plot_built_save.txt PVC_DUMP_FRAMES=60"
  "home_extensions|PVC_GAME=0 PVC_HOMEDESIGN=7.8,6,2.8,1.8,0.9,1,2,1,1,1,0,0,0,2,3.6,4.4,1,1.6 PVC_CAM=-18,7,30,30,-15 PVC_DUMP_FRAMES=40"
  "wardrobe|GOLDEN_SAVE=tests/golden/wardrobe_save.txt PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=3 PVC_WARDROBE=1"
  "chest|GOLDEN_SAVE=tests/golden/chest_save.txt PVC_AUTOTALK=1 PVC_DUMP_FRAMES=60"
  "craft|GOLDEN_SAVE=tests/golden/craft_save.txt PVC_AUTOTALK=1 PVC_DUMP_FRAMES=60"
  "shelf|GOLDEN_SAVE=tests/golden/shelf_save.txt PVC_AUTOTALK=1 PVC_DUMP_FRAMES=60"
  "garden|GOLDEN_SAVE=tests/golden/garden_save.txt"
  "furniture|GOLDEN_SAVE=tests/golden/furniture_save.txt"
  "furniture_carry|GOLDEN_SAVE=tests/golden/furniture_carry_save.txt"
  "yard|GOLDEN_SAVE=tests/golden/yard_save.txt"
  "yard_night|GOLDEN_SAVE=tests/golden/yard_night_save.txt PVC_DUMP_FRAMES=60"
  "yard_carry|GOLDEN_SAVE=tests/golden/yard_carry_save.txt"
  "craft_yard|GOLDEN_SAVE=tests/golden/craft_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_CRAFTYARD=0 PVC_DUMP_FRAMES=60"
  "craft_yard_make|GOLDEN_SAVE=tests/golden/craft_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_TALKLOG=1 PVC_CRAFTYARD=1 PVC_DUMP_FRAMES=100"
  "stray|GOLDEN_SAVE=tests/golden/stray_save.txt NOPAUSE=1 PVC_AUTOPET=2 PVC_DUMP_FRAMES=110"
  "pet_menu|GOLDEN_SAVE=tests/golden/pet_save.txt NOPAUSE=1 PVC_PET=dog PVC_PETMODE=2 PVC_PETFRONT=1 PVC_AUTOPET=2 PVC_DUMP_FRAMES=110"
  "pet_fetch|GOLDEN_SAVE=tests/golden/pet_save.txt NOPAUSE=1 PVC_PET=dog PVC_PETMODE=2 PVC_PETFRONT=1 PVC_AUTOPET=3 PVC_DUMP_FRAMES=135"
  "pet_follow|GOLDEN_SAVE=tests/golden/pet_save.txt NOPAUSE=1 PVC_PET=both PVC_AUTOWALK=1 PVC_AUTOWALK_FRAMES=120 PVC_DUMP_FRAMES=300"
  "pet_home|GOLDEN_SAVE=tests/golden/pet_home_save.txt NOPAUSE=1 PVC_PET=both PVC_DUMP_FRAMES=400"
  "harvest|PVC_GAME=0 PVC_ATWORK=1 PVC_WORKFULL=1 PVC_DAY=16 PVC_SEASON=2.5 PVC_TIME=10.5 PVC_CAM=-30.58,2.70,50.83,10.0,7.8 PVC_DUMP_FRAMES=60"
  "winter_woodpile|PVC_GAME=0 PVC_ATWORK=1 PVC_WORKFULL=1 PVC_DAY=22 PVC_SEASON=3.3 PVC_TIME=11 PVC_CAM=-15.80,4.00,17.95,-60.0,-7.6 PVC_DUMP_FRAMES=60"
  "leaf_heaps|PVC_GAME=0 PVC_ATWORK=1 PVC_WORKFULL=1 PVC_DAY=16 PVC_SEASON=2.6 PVC_TIME=9 PVC_CAM=-9.14,3.90,27.10,-120.0,-5.7 PVC_DUMP_FRAMES=60"
  "fisher_ice|PVC_GAME=0 PVC_ATWORK=1 PVC_WORKFULL=1 PVC_DAY=22 PVC_SEASON=3.4 PVC_TIME=9 PVC_CAM=-36.81,3.00,9.72,-55.0,-18.4 PVC_DUMP_FRAMES=60"
  "fishing|GOLDEN_SAVE=tests/golden/fishing_save.txt PVC_AUTOFISH=1 PVC_DUMP_FRAMES=226"
  "ice_fishing|GOLDEN_SAVE=tests/golden/fishing_save.txt PVC_AUTOFISH=1 PVC_DAY=24 PVC_DUMP_FRAMES=150"
  "footprints|PVC_GAME=0 PVC_NPCS=0 PVC_TRAIL=1 PVC_DAY=22 PVC_SEASON=3.3 PVC_TIME=9.5 PVC_CAM=-20,3.9,15,-25,-32 PVC_DUMP_FRAMES=60"
  "lanterns|PVC_GAME=0 PVC_DAY=10 PVC_TIME=19.6 PVC_CAM=-17,4.3,24.5,-150,-6 PVC_DUMP_FRAMES=60"
  "guest|GOLDEN_SAVE=tests/golden/guest_save.txt PVC_GUEST=1"
  "meal|GOLDEN_SAVE=tests/golden/meal_save.txt PVC_GUEST=1 PVC_SIT=1 PVC_MEAL=1 PVC_MEAL_EATEN=0.3"
  "walk|GOLDEN_SAVE=tests/golden/walk_save.txt PVC_WALK=0"
  "signpost|PVC_GAME=0 PVC_STORYALL=1 PVC_CAM=-18.8,4.7,20.6,55,-8 PVC_TIME=10"
  "second_stories|PVC_GAME=0 PVC_STORYALL=2 PVC_CAM=-20.53,3.76,19.54,70,-10.1 PVC_TIME=10"
  "jetty|PVC_GAME=0 PVC_STORYALL=2 PVC_ATWORK=1 PVC_CAM=-79.5,3.2,34.5,-130,-14 PVC_TIME=10"
  "house_lit|PVC_GAME=0 PVC_HOUSELIT=1 PVC_CAM=-25.5,4.2,16.5,-135,-6 PVC_TIME=21.5"
  "house_window|PVC_GAME=0 PVC_CAM=-12.5,3.9,3.2,-95,-4 PVC_TIME=15"
  "at_home|PVC_GAME=0 PVC_ATHOME=1 PVC_CAM=-12.5,3.9,3.2,-95,-4 PVC_TIME=21.5"
  "lend_a_hand|GOLDEN_SAVE=tests/golden/lend_save.txt PVC_NOINTRO=1 NOPAUSE=1 PVC_ATWORK=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOASK=6 PVC_DUMP_FRAMES=300"
  "book|GOLDEN_SAVE=tests/golden/book_save.txt PVC_BOOK=1 PVC_BOOKSEL=7"
  "follow|GOLDEN_SAVE=tests/golden/book_save.txt PVC_TRACK=4"
  "goals|GOLDEN_SAVE=tests/golden/goals_save.txt PVC_BOOK=1 PVC_BOOKPAGE=1"
  "told_book|GOLDEN_SAVE=screenshots/fixtures/told_save.txt PVC_BOOK=1 PVC_BOOKSEL=0"
  "gift_worn|GOLDEN_SAVE=screenshots/fixtures/gift_worn_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=60"
  "interest|GOLDEN_SAVE=screenshots/fixtures/interest_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=60"
  "party|GOLDEN_SAVE=screenshots/fixtures/party_save.txt NOPAUSE=1 PVC_DAY_MINUTES=2 PVC_DUMP_FRAMES=380"
  "book_together|GOLDEN_SAVE=tests/golden/poorly_save.txt GOLDEN_SIZE=960x540 PVC_POORLY=0 PVC_BOOK=1 PVC_BOOKSEL=0 PVC_DUMP_FRAMES=40"
  "life_tend|GOLDEN_SAVE=tests/golden/poorly_save.txt NOPAUSE=1 PVC_POORLY=0 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=56 PVC_DUMP_FRAMES=330"
  "life_comfort|GOLDEN_SAVE=tests/golden/mourning_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=0 PVC_APPROACH=1 PVC_LIFEASK=14 PVC_DUMP_FRAMES=230"
  "party_birthday|GOLDEN_SAVE=tests/golden/party_bday_save.txt NOPAUSE=1 PVC_DAY_MINUTES=2 PVC_DUMP_FRAMES=380"
  "party_pick|GOLDEN_SAVE=tests/golden/party_pick_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_NOINTRO=1 PVC_AUTOINVITE=1 PVC_DUMP_FRAMES=110"
  "magic|GOLDEN_SAVE=screenshots/fixtures/magic_save.txt PVC_CHARMS=1 PVC_DUMP_FRAMES=100"
  "spells|GOLDEN_SAVE=screenshots/fixtures/spells_save.txt PVC_AUTOCAST=1 PVC_SPELLS=1 PVC_DUMP_FRAMES=100"
  "spirit|GOLDEN_SAVE=screenshots/fixtures/spirit_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOGIVE=2 PVC_DUMP_FRAMES=150"
  "spirit_orb|GOLDEN_SAVE=screenshots/fixtures/spirit_orb_save.txt PVC_AUTOSPIRIT=1 PVC_DUMP_FRAMES=100"
  "lake_spirit|GOLDEN_SAVE=screenshots/fixtures/lake_spirit_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOGIVE=3 PVC_DUMP_FRAMES=150"
  "hearth_spirit|GOLDEN_SAVE=screenshots/fixtures/hearth_spirit_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOGIVE=5 PVC_DUMP_FRAMES=150"
  "spirit_glow|GOLDEN_SAVE=screenshots/fixtures/spirit_save.txt PVC_HUMAN=1 PVC_DUMP_FRAMES=60"
  "spirit_love|GOLDEN_SAVE=screenshots/fixtures/spirit_love_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=100"
  "spirit_brews|GOLDEN_SAVE=screenshots/fixtures/spirit_brews_save.txt PVC_AUTOTALK=1 PVC_BREWPAGE=1 PVC_DUMP_FRAMES=60"
  "spirit_night|GOLDEN_SAVE=screenshots/fixtures/lake_spirit_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=12 PVC_DUMP_FRAMES=220"
  "mountain_spirit|GOLDEN_SAVE=screenshots/fixtures/mountain_spirit_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOGIVE=1 PVC_DUMP_FRAMES=150"
  "wind_spirit|GOLDEN_SAVE=screenshots/fixtures/wind_spirit_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOGIVE=1 PVC_DUMP_FRAMES=150"
  "moon_spirit|GOLDEN_SAVE=screenshots/fixtures/moon_spirit_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOGIVE=1 PVC_DUMP_FRAMES=150"
  "deadwood|GOLDEN_SAVE=tests/golden/chop_save.txt NOPAUSE=1 PVC_AXE=1 PVC_AUTOCHOP=1 PVC_DUMP_FRAMES=100"
  "bridge_done|PVC_GAME=0 PVC_PROJECT=3 PVC_CAM=276,2.2,140,-20,-15 PVC_TIME=10"
  "bridge_site|GOLDEN_SAVE=tests/golden/bridge_save.txt NOPAUSE=1 PVC_AUTOSITE=1 PVC_DUMP_FRAMES=240"
  "winter|PVC_GAME=0 PVC_SEASON=3.5 PVC_CLOUDS=0.97 PVC_CAM=-15,5.2,17,-30,-4 PVC_TIME=11"
  "frozen_lake|PVC_GAME=0 PVC_SEASON=3.5 PVC_CAM=10,2,90,40,1 PVC_TIME=15"
  "feast|NOPAUSE=1 PVC_FEAST=1 PVC_GAME=0 PVC_SEASON=2.9 PVC_TIME=12.05 PVC_CAM=-18.5,6.2,28.5,-150,-24 PVC_DUMP_FRAMES=900"
  "midwinter|NOPAUSE=1 PVC_MIDWINTER=1 PVC_GAME=0 PVC_SEASON=3.5 PVC_TIME=17.4 PVC_CAM=-14,6.5,30,-139,-12 PVC_DUMP_FRAMES=900"
  "wedding|NOPAUSE=1 PVC_WEDDING=1 PVC_GAME=0 PVC_TIME=15.0 PVC_CAM=-15.2,5.2,29.2,-134,-20 PVC_DUMP_FRAMES=1150"
  "date_fire|NOPAUSE=1 PVC_DATE=7,4 PVC_GAME=0 PVC_TIME=19.9 PVC_CAM=-17.6,4.4,24.2,-126,-15 PVC_DUMP_FRAMES=600"
  "remembrance|PVC_GAME=0 PVC_DAY=420 PVC_TIME=16 PVC_CAM=-9.5,4.0,22.5,75,-18"
  # MakeHuman people (the default when the data is fetched; the views above keep the SDF figures, the fallback)
  "human_talk|GOLDEN_SAVE=tests/golden/talk_save.txt PVC_NOINTRO=1 PVC_HUMAN=1 PVC_AUTOTALK=1 PVC_DUMP_FRAMES=100"
  "mine_dig|GOLDEN_SAVE=tests/golden/mine_save.txt NOPAUSE=1 PVC_PICK=1 PVC_AUTOCHOP=1 PVC_DUMP_FRAMES=118"
  "tinker|GOLDEN_SAVE=tests/golden/tinker_save.txt PVC_WALK=3 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=110"
  "craft_tinker|GOLDEN_SAVE=tests/golden/craft_tinker_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_CRAFTTINKER=0 PVC_DUMP_FRAMES=60"
  "inventions|GOLDEN_SAVE=tests/golden/inventions_save.txt"
  "telescope|GOLDEN_SAVE=tests/golden/telescope_save.txt NOPAUSE=1 PVC_AUTOINVENT=1 PVC_DUMP_FRAMES=130"
  "brews_more|GOLDEN_SAVE=screenshots/fixtures/brews_more_save.txt PVC_AUTOTALK=1 PVC_BREWPAGE=2 PVC_DUMP_FRAMES=60"
  "charms_more|GOLDEN_SAVE=screenshots/fixtures/brews_more_save.txt PVC_CHARMS=2 PVC_DUMP_FRAMES=40"
  "spells_more|GOLDEN_SAVE=screenshots/fixtures/magic_grown_save.txt PVC_SPELLS=1 PVC_DUMP_FRAMES=40"
  "spell_prank|GOLDEN_SAVE=screenshots/fixtures/magic_grown_save.txt PVC_AUTOCAST=8 PVC_DUMP_FRAMES=60"
  "spell_home|GOLDEN_SAVE=screenshots/fixtures/magic_grown_save.txt PVC_AUTOCAST=5 PVC_DUMP_FRAMES=60"
  "spell_sparks|GOLDEN_SAVE=screenshots/fixtures/magic_grown_night_save.txt PVC_AUTOCAST=9 PVC_DUMP_FRAMES=50"
  "enchant_menu|GOLDEN_SAVE=screenshots/fixtures/enchant_save.txt PVC_ENCHANT=0 PVC_DUMP_FRAMES=40"
  "enchanted_lamps|GOLDEN_SAVE=screenshots/fixtures/enchanted_lamps_save.txt"
  "mill|GOLDEN_SAVE=screenshots/fixtures/mill_save.txt"
  "mill_site|GOLDEN_SAVE=screenshots/fixtures/mill_site_save.txt"
  "cook_flour|GOLDEN_SAVE=screenshots/fixtures/flour_save.txt PVC_AUTOTALK=1 PVC_DUMP_FRAMES=60 PVC_COOKPAGE=2"
  "meal_flour|GOLDEN_SAVE=tests/golden/meal_save.txt PVC_GUEST=1 PVC_SIT=1 PVC_MEAL=6 PVC_MEAL_EATEN=0.3"
  "workshop|GOLDEN_SAVE=screenshots/fixtures/shop_save.txt PVC_ATWORK=1"
  "tinker_yard|GOLDEN_SAVE=tests/golden/tinker_yard_save.txt"
  "clock|GOLDEN_SAVE=tests/golden/clock_save.txt"
  "path_lamps|GOLDEN_SAVE=tests/golden/path_lamps_save.txt"
  "miller|GOLDEN_SAVE=screenshots/fixtures/miller_save.txt PVC_ATWORK=1"
  "forge|GOLDEN_SAVE=screenshots/fixtures/forge_save.txt PVC_ATWORK=1"
  "pump|GOLDEN_SAVE=tests/golden/pump_save.txt"
  "lab|PVC_GAME=0 PVC_CAM=-4.6,5.2,28,73,-8 PVC_TIME=11 PVC_ATWORK=1"
  "lab_inside|PVC_GAME=0 PVC_CAM=2.0,4.5,30.1,73,-10 PVC_TIME=11 PVC_ATWORK=1"
  "hair_ask|GOLDEN_SAVE=tests/golden/social_save.txt PVC_NOINTRO=1 NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=57 PVC_DUMP_FRAMES=115"
  "hair_caught|GOLDEN_SAVE=tests/golden/social_save.txt PVC_NOINTRO=1 NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=58 PVC_DUMP_FRAMES=115"
  "hair_lab|GOLDEN_SAVE=tests/golden/sample_save.txt PVC_NOINTRO=1 NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_ATWORK=1 PVC_DUMP_FRAMES=115"
  "hair_gossip|GOLDEN_SAVE=tests/golden/scandal_save.txt PVC_NOINTRO=1 NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=90"
  "clone_start|GOLDEN_SAVE=tests/golden/clone_save.txt PVC_NOINTRO=1 NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=59 PVC_SOCTOPIC=1 PVC_ATWORK=1 PVC_DUMP_FRAMES=130"
  "clone_tank|GOLDEN_SAVE=tests/golden/clonetank_save.txt PVC_NOINTRO=1"
  "clone_born|GOLDEN_SAVE=tests/golden/cloneborn_save.txt PVC_NOINTRO=1 PVC_DAY=1 PVC_DUMP_FRAMES=40"
  "clone_meet|GOLDEN_SAVE=tests/golden/clonemeet_save.txt PVC_NOINTRO=1 NOPAUSE=1 PVC_TALKTO=45 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=70"
  "carry_talk|GOLDEN_SAVE=tests/golden/carry_save.txt PVC_NOINTRO=1 NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_ATWORK=1 PVC_DUMP_FRAMES=90"
  "carry_checkup|GOLDEN_SAVE=tests/golden/carry_save.txt PVC_NOINTRO=1 NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_ATWORK=1 PVC_AUTOSOCIAL=63 PVC_DUMP_FRAMES=130"
  "carry_bump|GOLDEN_SAVE=tests/golden/carryside_save.txt PVC_NOINTRO=1 PVC_ATWORK=1 PVC_DUMP_FRAMES=40"
  "carry_born|GOLDEN_SAVE=tests/golden/carry_save.txt PVC_NOINTRO=1 PVC_DAY=2 PVC_DUMP_FRAMES=40"
  "carry_you|GOLDEN_SAVE=tests/golden/carryyou_save.txt PVC_NOINTRO=1 PVC_CHAR_SEED=2 PVC_DAY=1 PVC_DUMP_FRAMES=60"
  "openplay|GOLDEN_SAVE=tests/golden/openplay_save.txt PVC_NOINTRO=1 PVC_SPELLS=1 PVC_DUMP_FRAMES=60"
  "carry_clone|GOLDEN_SAVE=tests/golden/clone_save.txt PVC_NOINTRO=1 NOPAUSE=1 PVC_CHAR_SEED=2 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=61 PVC_SOCTOPIC=1 PVC_ATWORK=1 PVC_DUMP_FRAMES=130"
  "lab_care|GOLDEN_SAVE=tests/golden/carry_save.txt PVC_NOINTRO=1 NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_ATWORK=1 PVC_AUTOSOCIAL=64 PVC_LABKEYS=13 PVC_DUMP_FRAMES=130"
  "clone_count|GOLDEN_SAVE=tests/golden/clone_save.txt PVC_NOINTRO=1 NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=59 PVC_SOCTOPIC=1 PVC_SOCCOUNT=0 PVC_ATWORK=1 PVC_DUMP_FRAMES=130"
  "carry_twins|GOLDEN_SAVE=tests/golden/carrytwinsside_save.txt PVC_NOINTRO=1 PVC_ATWORK=1 PVC_DAY=1 PVC_DUMP_FRAMES=40"
  "carry_twinsborn|GOLDEN_SAVE=tests/golden/carrytwins_save.txt PVC_NOINTRO=1 PVC_DAY=2 PVC_DUMP_FRAMES=40"
  "lab_start|GOLDEN_SAVE=tests/golden/clone_save.txt PVC_NOINTRO=1 NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_ATWORK=1 PVC_AUTOSOCIAL=64 PVC_LABKEYS=2 PVC_DUMP_FRAMES=130"
  "lab_begin|GOLDEN_SAVE=tests/golden/clone_save.txt PVC_NOINTRO=1 NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_ATWORK=1 PVC_AUTOSOCIAL=64 PVC_LABKEYS=3 PVC_DUMP_FRAMES=130"
  "lab_tank|GOLDEN_SAVE=tests/golden/labtank_save.txt PVC_NOINTRO=1"
  "lab_tankborn|GOLDEN_SAVE=tests/golden/labtank_save.txt PVC_NOINTRO=1 PVC_DAY=2 PVC_DUMP_FRAMES=40"
  "lab_shape|GOLDEN_SAVE=tests/golden/carry_save.txt PVC_NOINTRO=1 NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_ATWORK=1 PVC_AUTOSOCIAL=64 PVC_LABKEYS=7122222223333333333444 PVC_DUMP_FRAMES=130"
  "spell_swap|GOLDEN_SAVE=screenshots/fixtures/magic_more_save.txt PVC_AUTOCAST=12 PVC_DUMP_FRAMES=60"
  "spell_call|GOLDEN_SAVE=screenshots/fixtures/magic_more_save.txt PVC_AUTOCAST=11 PVC_DUMP_FRAMES=60"
  "spell_aim|GOLDEN_SAVE=screenshots/fixtures/magic_more_save.txt PVC_AUTOCAST=12 PVC_AUTOAIM=0 PVC_DUMP_FRAMES=60"
  "love_potion|GOLDEN_SAVE=screenshots/fixtures/magic_more_save.txt PVC_NOINTRO=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOGIVE=1 PVC_DUMP_FRAMES=150"
  "magic_pieces|GOLDEN_SAVE=tests/golden/magic_pieces_save.txt"
  "crystal_ball|GOLDEN_SAVE=tests/golden/crystal_ball_save.txt PVC_AUTOINVENT=1 PVC_DUMP_FRAMES=60"
  "magic_mirror|GOLDEN_SAVE=tests/golden/magic_mirror_save.txt PVC_AUTOINVENT=1 PVC_DUMP_FRAMES=60"
  "menu_title|GOLDEN_SAVE=tests/golden/magic_pieces_save.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=title"
  "menu_load|GOLDEN_SAVE=tests/golden/magic_pieces_save.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=load"
  "menu_pause|GOLDEN_SAVE=tests/golden/magic_pieces_save.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=pause"
  "menu_name|GOLDEN_SAVE=tests/golden/magic_pieces_save.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=name"
  "menu_rename|GOLDEN_SAVE=tests/golden/magic_pieces_save.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=rename"
  "menu_settings|GOLDEN_SAVE=tests/golden/magic_pieces_save.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=settings"
  "social_deep|GOLDEN_SAVE=tests/golden/deeptalk_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=24 PVC_DUMP_FRAMES=90"
  "together_game|GOLDEN_SAVE=tests/golden/together_save.txt NOPAUSE=1 PVC_SOCGOOD=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=29 PVC_DUMP_FRAMES=240"
  "life_advice|GOLDEN_SAVE=tests/golden/together_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=0 PVC_APPROACH=1 PVC_LIFEASK=0 PVC_DUMP_FRAMES=200"
  "social_bonds|GOLDEN_SAVE=tests/golden/bonds_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_SOCMENU=5 PVC_DUMP_FRAMES=90"
  "book_letter|GOLDEN_SAVE=tests/golden/letter_save.txt GOLDEN_SIZE=960x540 PVC_BOOK=1 PVC_BOOKSEL=1"
  "book_triangle|GOLDEN_SAVE=tests/golden/triangle_save.txt GOLDEN_SIZE=960x540 PVC_DAY=5 PVC_BOOK=1 PVC_BOOKSEL=0"
  "life_question|GOLDEN_SAVE=tests/golden/together_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=0 PVC_APPROACH=1 PVC_LIFEASK=5 PVC_QUESTION=0 PVC_DUMP_FRAMES=200"
  "social_topic|GOLDEN_SAVE=tests/golden/bonds_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=3 PVC_DUMP_FRAMES=90"
  "emote_more|GOLDEN_SAVE=tests/golden/emote_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=0 PVC_EMOTEPAGE=1 PVC_DUMP_FRAMES=90"
  "book_knows|GOLDEN_SAVE=tests/golden/knows_save.txt GOLDEN_SIZE=960x540 PVC_BOOK=1 PVC_BOOKSEL=1"
  "join_chat|GOLDEN_SAVE=tests/golden/group_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_MEET=1,8 PVC_DUMP_FRAMES=62"
  "book_child|GOLDEN_SAVE=tests/golden/family_save.txt GOLDEN_SIZE=960x540 PVC_BOOK=1 PVC_BOOKSEL=2"
  "family_menu|GOLDEN_SAVE=tests/golden/family_save.txt PVC_TALKTO=-1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=46 PVC_DUMP_FRAMES=90"
  "family_meal|GOLDEN_SAVE=tests/golden/kids_save.txt PVC_TALKTO=-1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=51 PVC_DUMP_FRAMES=150"
  "family_found|GOLDEN_SAVE=tests/golden/lost_save.txt PVC_SCRAPE=1 PVC_DAY=1 PVC_DUMP_FRAMES=90"
  "life_scrape|GOLDEN_SAVE=tests/golden/scrape_save.txt NOPAUSE=1 PVC_SCRAPE=2 PVC_DAY=1 PVC_APPROACH=0 PVC_AUTOTALK=1 PVC_AUTOTALK_N=0 PVC_DUMP_FRAMES=420"
  "book_adopted|GOLDEN_SAVE=tests/golden/adopt_save.txt GOLDEN_SIZE=960x540 PVC_SWEET=8,2 PVC_DAY=1 PVC_BOOK=1 PVC_BOOKSEL=3"
  "first_meet|GOLDEN_SAVE=tests/golden/meet_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=70"
  "book_chemistry|GOLDEN_SAVE=tests/golden/chem_save.txt GOLDEN_SIZE=960x540 PVC_CHEM=2 PVC_BOOK=1 PVC_BOOKSEL=3"
  "book_reputation|GOLDEN_SAVE=tests/golden/rep_save.txt GOLDEN_SIZE=960x540 PVC_DAY=3 PVC_BOOK=1 PVC_BOOKPAGE=2"
  "meet_famous|GOLDEN_SAVE=tests/golden/rep_save.txt PVC_DAY=3 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=70"
  "life_secret|GOLDEN_SAVE=tests/golden/kids_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=0 PVC_APPROACH=1 PVC_LIFEASK=10 PVC_DUMP_FRAMES=230"
  "book_secret|GOLDEN_SAVE=tests/golden/secret_save.txt GOLDEN_SIZE=960x540 PVC_BOOK=1 PVC_BOOKSEL=0"
  "book_teen|GOLDEN_SAVE=tests/golden/teen_save.txt GOLDEN_SIZE=960x540 PVC_BOOK=1 PVC_BOOKSEL=2"
  "life_crush|GOLDEN_SAVE=tests/golden/teen_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=0 PVC_APPROACH=37 PVC_LIFEASK=7 PVC_DUMP_FRAMES=200"
  "social_speech|GOLDEN_SAVE=tests/golden/group_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=43 PVC_GATHER=1 PVC_DUMP_FRAMES=90"
  "drama_rival|GOLDEN_SAVE=tests/golden/rival_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=28 PVC_DUMP_FRAMES=100"
  "romance_kiss|GOLDEN_SAVE=tests/golden/date_save.txt PVC_SWEET=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=23 PVC_DUMP_FRAMES=110"
  "date_moment|GOLDEN_SAVE=tests/golden/date_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTODATE=1 PVC_DATEHERE=1 PVC_DATECHOICE= PVC_DUMP_FRAMES=160"
  "menu_options|GOLDEN_SAVE=tests/golden/options_save.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=settings PVC_INGAME=1 PVC_SETTAB=5 PVC_SETROW=1"
  "menu_controls|GOLDEN_SAVE=tests/golden/options_play_save.txt PVC_SETTINGS=tests/golden/controls_settings.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=settings PVC_INGAME=1 PVC_SETTAB=1 PVC_SETROW=4"
  "hud_keys|GOLDEN_SAVE=tests/golden/options_play_save.txt PVC_SETTINGS=tests/golden/controls_settings.txt"
  "menu_interface|GOLDEN_SAVE=tests/golden/options_play_save.txt PVC_SETTINGS=tests/golden/interface_settings.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=settings PVC_INGAME=1 PVC_SETTAB=2 PVC_SETROW=0"
  "hud_nohints|GOLDEN_SAVE=tests/golden/options_play_save.txt PVC_SETTINGS=tests/golden/interface_settings.txt"
  "hud_minimal|GOLDEN_SAVE=tests/golden/options_play_save.txt PVC_SETTINGS=tests/golden/minimal_settings.txt"
  "menu_challenge|GOLDEN_SAVE=tests/golden/options_play_save.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=settings PVC_INGAME=1 PVC_SETTAB=6 PVC_SETROW=1"
  # rigged glTF characters (gltfchar.hpp): the Knight chosen in the settings file, standing (its idle); the robot mid-stride
  "gltf_knight|PVC_HUMAN=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=0 PVC_SETTINGS=tests/golden/knight_settings.txt"
  "gltf_robot_walk|PVC_HUMAN=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=0 PVC_CHAR=assets/characters/RobotExpressive.glb PVC_CHARCLIP=Walking:0.3"
  # (stage 2) the Knight's lantern in its own hand at night; every villager at the market one of the two models
  "gltf_lantern|PVC_HUMAN=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=0 PVC_CHAR=assets/characters/Knight.glb PVC_CHARANIM=lantern:1 PVC_TIME=21"
  "menu_body|PVC_HUMAN=1 GOLDEN_SAVE=tests/golden/options_play_save.txt PVC_SETTINGS=tests/golden/knight_settings.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=settings PVC_INGAME=1 PVC_SETTAB=2 PVC_SETROW=6"
  # (stage 3) the character screen: the body row, the robot's paints recoloured; its face surprised on the HEAD tab (no close-up for a model)
  "gltf_paints|PVC_HUMAN=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=0 PVC_SETTINGS=tests/golden/robot_settings.txt PVC_CHARSET=tint2:0.75:0.12:0.10,tint3:0.15:0.35:0.75"
  "gltf_face|PVC_HUMAN=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=1 PVC_CHAR=assets/characters/RobotExpressive.glb PVC_EXPR=5,0,0"
  # VRM: a CC0 VRoid avatar (tools/get_vrm_samples.sh) as your body, walking with the Knight's clips by role, smiling (its expressions)
  "gltf_vrm|PVC_HUMAN=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=0 PVC_CHAR=assets/characters/vroid/Vita.vrm PVC_CHARCLIP=Walking_A:0.4 PVC_SPIN=0.5 PVC_EXPR=1,0,0"
  "gltf_villagers|PVC_HUMAN=1 PVC_GAME=0 PVC_MARKET=1 PVC_DAY=12 PVC_TIME=10.5 PVC_CAM=-24,5.8,21,35,-10 PVC_DUMP_FRAMES=200 PVC_NPC_CHARS=3"
  "menu_life|GOLDEN_SAVE=tests/golden/options_life_save.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=settings PVC_INGAME=1 PVC_SETTAB=4 PVC_SETROW=0"
  "menu_resolution|GOLDEN_SAVE=tests/golden/magic_pieces_save.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=settings PVC_SETROW=1"
  "human_market|PVC_HUMAN=1 PVC_GAME=0 PVC_MARKET=1 PVC_DAY=12 PVC_TIME=10.5 PVC_CAM=-24,5.8,21,35,-10 PVC_DUMP_FRAMES=200"
  "human_customizer|PVC_HUMAN=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=1 PVC_CHAR_SEED=3 PVC_CHARSET=top:4"
)

fail=0; ran=0
for v in "${VIEWS[@]}"; do
  name=${v%%|*}; envs=${v#*|}
  [ -n "$FILTER" ] && [[ "$name" != *"$FILTER"* ]] && continue
  if [[ "$envs" == *PVC_HUMAN=1* ]] && [ ! -f third_party/makehuman2/hm08.pvch ]; then echo "skip $name: no MakeHuman data (tools/get_makehuman.sh)"; continue; fi
  ran=$((ran + 1))
  img="$OUT/$name.ppm"
  # a scratch save file and a seeded character: never read or write the player's saves;
  # written dialogue lines (the language model's timing and wording vary)
  rm -f "$OUT/save.txt" "$OUT/save.txt.portraits"; newgame=PVC_NEWGAME=1
  fixture=$(sed -n 's/.*GOLDEN_SAVE=\([^ ]*\).*/\1/p' <<<"$envs")
  if [ -n "$fixture" ]; then cp "$fixture" "$OUT/save.txt"; newgame=; fi
  pause=PVC_PAUSE=1; [[ "$envs" == *NOPAUSE=1* ]] && pause=
  w=$W; h=$H; size=$(sed -n 's/.*GOLDEN_SIZE=\([0-9]*\)x\([0-9]*\).*/\1 \2/p' <<<"$envs"); [ -n "$size" ] && read -r w h <<<"$size"  # (GOLDEN_SIZE=WxH: a bigger view)
  if ! env PVC_SCENE=assets/open.txt PVC_MODE=pt $pause PVC_DUMP_FRAMES=$FRAMES \
       PVC_DUMP="$img" PVC_SAVE="$OUT/save.txt" $newgame PVC_CHAR_SEED=1 PVC_LLM=0 PVC_DAY_MINUTES=12 PVC_HUMAN=0 PVC_HUMAN_SYNC=1 $envs \
       timeout 180 ./pvcgame $w $h >"$OUT/$name.log" 2>&1 || [ ! -s "$img" ]; then
    echo "FAIL $name: render failed (log below)"; tail -5 "$OUT/$name.log"; fail=1; continue
  fi
  ref="tests/golden/$name.png"
  if [ $UPDATE = 1 ]; then
    python3 -c "import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2], optimize=True)" "$img" "$ref"
    echo "updated $ref"
  elif [ ! -f "$ref" ]; then
    echo "MISSING $ref (run with --update)"; fail=1
  else
    mkdir -p tests/golden/diff
    if r=$(python3 tests/imgdiff.py "$ref" "$img" $MAXPCT $THRESH "tests/golden/diff/$name.png"); then
      echo "ok   $name: $r"; rm -f "tests/golden/diff/$name.png"
    else
      echo "DIFF $name: $r  (see tests/golden/diff/$name.png)"; fail=1
    fi
  fi
done
rmdir tests/golden/diff 2>/dev/null
[ $ran = 0 ] && { echo "no view matches '$FILTER'"; exit 2; }
exit $fail
