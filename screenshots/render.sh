#!/bin/bash
# Renders the life-sim screenshots into screenshots/life_sim/ (1920x1080, path traced,
# denoised, paused unless a shot needs time to pass). Every shot is a fixed view, so the
# same command gives the same picture; add a line per new feature.
#   screenshots/render.sh              all of them
#   screenshots/render.sh cooking      only those whose name contains "cooking"
#   SHOT_SIZE="960 540" screenshots/render.sh   a quick preview size
cd "$(dirname "$0")/.."
source /opt/intel/oneapi/setvars.sh >/dev/null 2>&1
set -u
[ -x ./pvcgame ] || { echo "build first: ./build.sh"; exit 2; }
FILTER=${1:-}; SIZE=${SHOT_SIZE:-1920 1080}
OUT=screenshots/life_sim; TMP=$(mktemp -d); trap 'rm -rf "$TMP"' EXIT
mkdir -p "$OUT"

# name | environment. SAVE=file starts from that saved game (a copy); NOPAUSE=1 lets time run
# (villagers walk). Frames: PVC_DUMP_FRAMES (default 40).
SHOTS=(
  "29_village_green|PVC_GAME=0 PVC_CAM=-3,8.5,6,-48,-11 PVC_TIME=10"
  "30_village_night|PVC_GAME=0 PVC_CAM=-3,8.5,6,-48,-11 PVC_TIME=19.6"
  "31_talk_errand|SAVE=tests/golden/talk_save.txt PVC_AUTOTALK=1 PVC_DUMP_FRAMES=100"
  "32_gift|SAVE=tests/golden/gift_save.txt PVC_AUTOTALK=1 PVC_AUTOGIVE=2 PVC_DUMP_FRAMES=80"
  "33_gathering|SAVE=tests/golden/forage_save.txt"
  "34_woodcutter|PVC_GAME=0 PVC_ATWORK=1 PVC_CAM=13.81,4.20,41.09,-35.0,-10.4 PVC_DUMP_FRAMES=90"
  "35_fisher|PVC_GAME=0 PVC_ATWORK=1 PVC_CAM=-44.4,2.6,24.6,-90,-6 PVC_DUMP_FRAMES=90"
  "36_cooking|SAVE=tests/golden/cook_save.txt PVC_AUTOTALK=1 PVC_DUMP_FRAMES=60"
  "37_your_home|SAVE=tests/golden/home_save.txt"
  "38_home_chest|SAVE=tests/golden/chest_save.txt PVC_AUTOTALK=1 PVC_DUMP_FRAMES=60"
  "39_friend_visits|SAVE=screenshots/fixtures/visit_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_DUMP_FRAMES=560"
  "40_farm_crops|PVC_GAME=0 PVC_ATWORK=1 PVC_CAM=-34.3,3.8,47.3,40,-19 PVC_DUMP_FRAMES=90"
  "41_fish_rack|PVC_GAME=0 PVC_ATWORK=1 PVC_WORKFULL=1 PVC_CAM=-44.9,3.0,29.6,-122,-9 PVC_DUMP_FRAMES=90"
  "42_workbench|SAVE=tests/golden/craft_save.txt PVC_AUTOTALK=1 PVC_DUMP_FRAMES=60"
  "43_wreath_on_door|SAVE=screenshots/fixtures/wreath_save.txt PVC_DUMP_FRAMES=60"
  "44_shelf|SAVE=tests/golden/shelf_save.txt PVC_AUTOTALK=1 PVC_DUMP_FRAMES=60"
  "45_lantern_night|NOPAUSE=1 PVC_FESTIVAL=1 PVC_GAME=0 PVC_TIME=19.6 PVC_CAM=-14,6.5,30,-139,-12 PVC_DUMP_FRAMES=900"
  "46_lanterns_rising|NOPAUSE=1 PVC_FESTIVAL=1 PVC_GAME=0 PVC_TIME=21.7 PVC_CAM=-8,4.0,36,-145,16 PVC_DUMP_FRAMES=1180"
  "47_talk_choices|SAVE=tests/golden/talk_save.txt PVC_AUTOTALK=1 PVC_DUMP_FRAMES=60"
  "48_villager_stories|PVC_GAME=0 PVC_STORYALL=1 PVC_CAM=-18.57,4.20,18.67,-45.0,-16.7 PVC_TIME=10"
  "49_tree_crowns|PVC_GAME=0 PVC_CAM=14.5,6.5,-22,190,5 PVC_TIME=10"
  "50_firelight|SAVE=tests/golden/firelight_save.txt PVC_DUMP_FRAMES=60"
  "51_fire_smoke|SAVE=screenshots/fixtures/fire_smoke_save.txt PVC_DUMP_FRAMES=60"
  "52_harvest_feast|NOPAUSE=1 PVC_FEAST=1 PVC_GAME=0 PVC_SEASON=2.9 PVC_TIME=12.05 PVC_CAM=-18.5,6.2,28.5,-150,-24 PVC_DUMP_FRAMES=900"
  "53_spring|PVC_GAME=0 PVC_SEASON=0.5 PVC_CAM=-3,8.5,6,-48,-11 PVC_TIME=10"
  "54_summer|PVC_GAME=0 PVC_SEASON=1.5 PVC_CAM=-3,8.5,6,-48,-11 PVC_TIME=10"
  "55_autumn|PVC_GAME=0 PVC_SEASON=2.5 PVC_CAM=-3,8.5,6,-48,-11 PVC_TIME=10"
  "56_winter|PVC_GAME=0 PVC_SEASON=3.5 PVC_CAM=-3,8.5,6,-48,-11 PVC_TIME=10"
  "57_garden|SAVE=tests/golden/garden_save.txt"
  "58_midwinter|NOPAUSE=1 PVC_MIDWINTER=1 PVC_GAME=0 PVC_SEASON=3.5 PVC_TIME=17.4 PVC_CAM=-14,6.5,30,-139,-12 PVC_DUMP_FRAMES=900"
  "59_snowfall|PVC_GAME=0 PVC_SEASON=3.5 PVC_CLOUDS=0.97 PVC_CAM=-3,8.5,6,-48,-11 PVC_TIME=11"
  "60_winter_villagers|NOPAUSE=1 PVC_MIDWINTER=1 PVC_GAME=0 PVC_SEASON=3.5 PVC_TIME=16.9 PVC_CAM=-18.5,4.2,28.5,-150,-14 PVC_DUMP_FRAMES=900"
  "61_frozen_lake|PVC_GAME=0 PVC_SEASON=3.5 PVC_CAM=10,2,90,40,1 PVC_TIME=15"
  "62_fishing|SAVE=tests/golden/fishing_save.txt PVC_AUTOFISH=1 PVC_DUMP_FRAMES=226"
  "63_ice_fishing|SAVE=tests/golden/fishing_save.txt PVC_AUTOFISH=1 PVC_DAY=24 PVC_DUMP_FRAMES=150"
  "64_furniture|SAVE=tests/golden/furniture_save.txt"
  "65_harvest|PVC_GAME=0 PVC_ATWORK=1 PVC_WORKFULL=1 PVC_DAY=16 PVC_SEASON=2.5 PVC_TIME=10.5 PVC_CAM=-30.58,2.70,50.83,10.0,7.8 PVC_DUMP_FRAMES=60"
  "66_winter_work|PVC_GAME=0 PVC_ATWORK=1 PVC_WORKFULL=1 PVC_DAY=22 PVC_SEASON=3.3 PVC_TIME=11 PVC_CAM=-15.80,4.00,17.95,-60.0,-7.6 PVC_DUMP_FRAMES=60"
  "67_footprints|NOPAUSE=1 PVC_GAME=0 PVC_TRAIL=1 PVC_DAY=23 PVC_SEASON=3.4 PVC_TIME=9.2 PVC_CAM=-20,3.9,15,-25,-25 PVC_DUMP_FRAMES=900"
  "68_lanterns|NOPAUSE=1 PVC_GAME=0 PVC_DAY=22 PVC_SEASON=3.3 PVC_TIME=18.4 PVC_CAM=-17,4.3,24.5,-150,-6 PVC_DUMP_FRAMES=900"
  "69_guest|SAVE=tests/golden/guest_save.txt PVC_GUEST=1"
  "70_meal|SAVE=screenshots/fixtures/meal_save.txt PVC_GUEST=1 PVC_SIT=1 PVC_MEAL=2 PVC_MEAL_EATEN=0.3"
  "71_walk|SAVE=tests/golden/walk_save.txt PVC_WALK=0"
  "72_signpost|PVC_GAME=0 PVC_STORYALL=1 PVC_CAM=-17.4,4.3,19.2,18,-7 PVC_TIME=16.5"
  "73_second_stories|PVC_GAME=0 PVC_STORYALL=2 PVC_CAM=-23.60,4.30,24.55,105.0,-9.5 PVC_TIME=16.5"
  "74_jetty|PVC_GAME=0 PVC_STORYALL=2 PVC_ATWORK=1 PVC_CAM=-36.4,3.9,11.6,-125,-17 PVC_TIME=10"
  "75_lit_houses|PVC_GAME=0 PVC_HOUSELIT=1 PVC_CAM=-4,6,16,-80,-9 PVC_TIME=21.5"
  "76_at_home|PVC_GAME=0 PVC_ATHOME=1 PVC_CAM=-12.5,3.9,3.2,-95,-4 PVC_TIME=21.5"
  "77_lend_a_hand|SAVE=tests/golden/lend_save.txt NOPAUSE=1 PVC_ATWORK=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOASK=6 PVC_DUMP_FRAMES=300"
  "78_villager_book|SAVE=tests/golden/book_save.txt PVC_BOOK=1 PVC_BOOKSEL=7"
  "79_deadwood|SAVE=tests/golden/chop_save.txt NOPAUSE=1 PVC_AXE=1 PVC_AUTOCHOP=1 PVC_DUMP_FRAMES=100"
  "80_deer_herd|PVC_GAME=0 PVC_CAM=84,3.6,42,10,-7 PVC_TIME=12"
  "81_willowmere|PVC_GAME=0 PVC_CAM=292,11,213,-42,-12 PVC_TIME=10.5"
  "82_market|PVC_GAME=0 PVC_MARKET=1 PVC_DAY=12 PVC_TIME=10.5 PVC_CAM=-24,5.8,21,35,-10 PVC_DUMP_FRAMES=200"
  "83_market_swap|SAVE=tests/golden/market_save.txt PVC_MARKET=1 PVC_DAY=12 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOASK=6 PVC_DUMP_FRAMES=95"
  "84_rowing|PVC_GAME=0 PVC_STORYALL=1 PVC_BOAT=2 PVC_DAY=4 PVC_TIME=9 PVC_CAM=-87.6,1.5,60.3,-132,-6"
  "85_boat_fishing|PVC_GAME=0 PVC_STORYALL=1 PVC_BOAT=1 PVC_DAY=4 PVC_TIME=9 PVC_CAM=-96.6,1.5,71.0,-132,-6"
  "86_carrying_home|PVC_GAME=0 PVC_CARRY=1 PVC_DAY=9 PVC_TIME=16 PVC_CAM=13.3,4.0,41.7,-42,-14"
  "87_hug|SAVE=tests/golden/social_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=4 PVC_DUMP_FRAMES=115"
  "89_catch|SAVE=tests/golden/social_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=10 PVC_DUMP_FRAMES=215"
  "90_picnic|SAVE=tests/golden/picnic_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=12 PVC_DUMP_FRAMES=300"
  "91_quarrel|SAVE=tests/golden/quarrel_save.txt NOPAUSE=1 PVC_MEET=2,8 PVC_QUARREL=1 PVC_DUMP_FRAMES=50"
  "92_comes_over|SAVE=tests/golden/approach_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=0 PVC_APPROACH=8 PVC_DUMP_FRAMES=200"
  "93_singing|SAVE=tests/golden/sing_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=11 PVC_DUMP_FRAMES=220"
  "94_dancing_along|SAVE=tests/golden/emote_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=0 PVC_EMOTE=3 PVC_DUMP_FRAMES=110"
  "95_face_detail|PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=1 PVC_CHAR_SEED=3"
  "97_wardrobe|SAVE=tests/golden/wardrobe_save.txt PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=3 PVC_WARDROBE=1"
  "98_life_goals|SAVE=tests/golden/goals_save.txt PVC_BOOK=1 PVC_BOOKPAGE=1"
  "99_bridge_building|PVC_GAME=0 PVC_ATWORK=1 PVC_PROJECT=1.5 PVC_CAM=271.5,2.5,125,5,-9 PVC_TIME=10 PVC_DUMP_FRAMES=90"
  "99_bridge_done|NOPAUSE=1 PVC_GAME=0 PVC_PROJECT=3 PVC_TRIP=12,0 PVC_CAM=279,2.6,134,-28,-7 PVC_DUMP_FRAMES=1180"
  "99_your_yard|SAVE=tests/golden/yard_save.txt"
  "99_yard_at_night|SAVE=tests/golden/yard_night_save.txt PVC_DUMP_FRAMES=60"
  "100_walking_with_pets|SAVE=tests/golden/pet_save.txt NOPAUSE=1 PVC_PET=both PVC_AUTOWALK=1 PVC_AUTOWALK_FRAMES=120 PVC_DUMP_FRAMES=300"
  "100_fetch|SAVE=tests/golden/pet_save.txt NOPAUSE=1 PVC_PET=dog PVC_PETMODE=2 PVC_PETFRONT=1 PVC_AUTOPET=3 PVC_DUMP_FRAMES=165"
  "100_pets_at_home|SAVE=tests/golden/pet_home_save.txt NOPAUSE=1 PVC_PET=both PVC_DUMP_FRAMES=400"
  "101_wedding|NOPAUSE=1 PVC_WEDDING=1 PVC_GAME=0 PVC_TIME=15.0 PVC_CAM=-16.2,5.9,27.4,-134,-25 PVC_DUMP_FRAMES=1150"
  "101_date_by_the_fire|NOPAUSE=1 PVC_DATE=2,4 PVC_GAME=0 PVC_TIME=19.9 PVC_CAM=-18.4,3.9,23.6,-128,-12 PVC_DUMP_FRAMES=600"
  "101_family_book|SAVE=screenshots/fixtures/family_save.txt PVC_BOOK=1 PVC_BOOKSEL=4"
  "102_your_wedding|SAVE=screenshots/fixtures/your_wedding_save.txt NOPAUSE=1 PVC_SWEET=8,1 PVC_DUMP_FRAMES=700"
  "103_children|PVC_GAME=0 PVC_BABY=2,-1,3 PVC_TIME=10 PVC_CAM=-10.3,3.45,14.9,-55,-8"
  "103_growing_up|PVC_GAME=0 PVC_NOKIDS=1 PVC_LINEUP=-6,27,0 PVC_TIME=10 PVC_CAM=-6,3.8,30.4,180,-9"
  "104_growing_old|PVC_GAME=0 PVC_NOKIDS=1 PVC_LINEUP=-6,27,0 PVC_LINEUPOLD=1 PVC_TIME=10 PVC_CAM=-6,3.75,30.2,180,-8"
  "104_remembrance|PVC_GAME=0 PVC_DAY=420 PVC_TIME=17.4 PVC_CAM=-10.2,3.9,23.3,72,-15"
  "105_heronwick|PVC_GAME=0 PVC_TIME=11 PVC_CAM=52,3.5,368,-45,-6"
  "105_brackenford|PVC_GAME=0 PVC_TIME=16.5 PVC_CAM=-35,3.3,-451,120,-4"
  "105_ashcombe|PVC_GAME=0 PVC_TIME=10 PVC_CAM=610,22,-30,-135,-28"
  "106_ask_about|SAVE=tests/golden/talk_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOABOUT=1 PVC_DUMP_FRAMES=110"
  "107_memories|SAVE=tests/golden/memory_save.txt PVC_AUTOTALK=1 PVC_DUMP_FRAMES=60"
  "108_newcomers|SAVE=tests/golden/newcomer_save.txt PVC_NEWCOMERS=4 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=70"
  "109_missed_you|SAVE=tests/golden/close_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=60"
  "110_falling_out|SAVE=tests/golden/upset_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=60"
  "111_jealous|SAVE=tests/golden/jealous_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=60"
  "112_anniversary|SAVE=tests/golden/anniv_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=60"
  "113_faces|PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=1 PVC_CHAR_SEED=3 PVC_SPIN=0.45 PVC_EXPR=1,0,0"
  "115_freckles|PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=2 PVC_CHAR_SEED=3 PVC_SPIN=0.3 PVC_EXPR=1,0,0 PVC_CHARSET=freckles:0.9,blush:0.6,mole:1"
  "116_makehuman|PVC_HUMAN=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=1 PVC_CHAR_SEED=3 PVC_CHARSET=top:4"
  "117_makehuman_work|PVC_HUMAN=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=0 PVC_CHAR_SEED=3 PVC_CHARSET=top:3 PVC_CHARANIM=work:3,workt:0.3 PVC_EXPR=1,0,0"
  "118_makehuman_villagers|SAVE=tests/golden/talk_save.txt NOPAUSE=1 PVC_CHAR_SEED=1 PVC_DAY_MINUTES=12 PVC_HUMAN=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=160"
  "119_wardrobe_items|PVC_HUMAN=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=4 PVC_CHAR_SEED=4 PVC_CHARSET=wear_hair:elvs_50s_updo,wear_top:elvs_ruffle_sleeve_peasant_blouse_1,wear_bottom:elvs_gored_midi_skirt,wear_shoes:elvs_flatshoe_bow1,wear_extra:elvs_sling_purse1,wear_wings:elvs_static_wings3_butterfly1,wear_hat:0,shoes:0,hat:0"
  "120_features|PVC_HUMAN=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=5 PVC_CHAR_SEED=3 PVC_CHARSET=shape_ears:jaldmic_feline_ears_v2:1,shape_cheeks:elvs_high_chubby_cheekbones_1:0.8,shape_nose:jujube_greek_statue_nose:0.6,shape_hands:0"
  "121_typed_talk|SAVE=tests/golden/talk_save.txt PVC_LLM=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSAY=What:gift:would:you:like? PVC_DUMP_FRAMES=500"
  "122_typed_rude|SAVE=tests/golden/talk_save.txt PVC_LLM=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSAY=You're:boring:and:stupid PVC_DUMP_FRAMES=320"
  "123_told_book|SAVE=screenshots/fixtures/told_save.txt PVC_BOOK=1 PVC_BOOKSEL=0"
  "124_villager_profile|SAVE=screenshots/fixtures/profile_save.txt PVC_BOOK=1 PVC_BOOKSEL=3"
  "125_refined_talk|SAVE=tests/golden/upset_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=60"
  "126_portraits|SAVE=screenshots/fixtures/profile_save.txt PVC_BOOK=1 PVC_BOOKSEL=3 PVC_PORTRAIT_ALL=1 PVC_DUMP_FRAMES=400"
  "127_talk_portrait|SAVE=tests/golden/upset_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=100"
  "128_company|SAVE=screenshots/fixtures/company_save.txt PVC_BOOK=1 PVC_BOOKSEL=3 PVC_PORTRAIT_ALL=1 PVC_DUMP_FRAMES=400"
  "129_gift_worn|SAVE=screenshots/fixtures/gift_worn_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=110"
  "130_interest|SAVE=screenshots/fixtures/interest_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=110"
  "131_party|SAVE=screenshots/fixtures/party_save.txt NOPAUSE=1 PVC_DAY_MINUTES=2 PVC_DUMP_FRAMES=380"
  "132_magic|SAVE=screenshots/fixtures/magic_save.txt PVC_CHARMS=1 PVC_DUMP_FRAMES=100"
  "133_spells|SAVE=screenshots/fixtures/spells_save.txt PVC_AUTOCAST=1 PVC_SPELLS=1 PVC_DUMP_FRAMES=100"
  "134_forest_spirit|SAVE=screenshots/fixtures/spirit_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOGIVE=2 PVC_DUMP_FRAMES=150"
  "135_lake_spirit|SAVE=screenshots/fixtures/lake_spirit_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOGIVE=3 PVC_DUMP_FRAMES=150"
  "136_hearth_spirit|SAVE=screenshots/fixtures/hearth_spirit_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOGIVE=5 PVC_DUMP_FRAMES=150"
  "138_spirit_love|SAVE=screenshots/fixtures/spirit_love_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=100"
  "139_spirit_brews|SAVE=screenshots/fixtures/spirit_brews_save.txt PVC_AUTOTALK=1 PVC_BREWPAGE=1 PVC_DUMP_FRAMES=60"
  "140_mining|SAVE=tests/golden/mine_save.txt NOPAUSE=1 PVC_PICK=1 PVC_AUTOCHOP=1 PVC_DUMP_FRAMES=118"
  "141_inventions|SAVE=tests/golden/inventions_save.txt"
  "142_telescope|SAVE=tests/golden/telescope_save.txt NOPAUSE=1 PVC_AUTOINVENT=1 PVC_DUMP_FRAMES=130"
  "143_brews|SAVE=screenshots/fixtures/brews_more_save.txt PVC_AUTOTALK=1 PVC_BREWPAGE=2 PVC_DUMP_FRAMES=60"
  "144_spells|SAVE=screenshots/fixtures/magic_grown_save.txt PVC_SPELLS=1 PVC_DUMP_FRAMES=40"
  "145_sparks|SAVE=screenshots/fixtures/magic_grown_night_save.txt PVC_AUTOCAST=9 PVC_DUMP_FRAMES=50"
  "146_enchanting|SAVE=screenshots/fixtures/enchant_save.txt PVC_ENCHANT=0 PVC_DUMP_FRAMES=40"
  "147_enchanted_lamps|SAVE=screenshots/fixtures/enchanted_lamps_save.txt"
  "148_mill|SAVE=screenshots/fixtures/mill_save.txt"
  "149_griddle_cakes|SAVE=tests/golden/meal_save.txt PVC_GUEST=1 PVC_SIT=1 PVC_MEAL=6 PVC_MEAL_EATEN=0.15"
  "150_workshop|SAVE=screenshots/fixtures/shop_save.txt PVC_ATWORK=1"
  "151_vane_and_cart|SAVE=tests/golden/tinker_yard_save.txt"
  "152_path_lamps|SAVE=tests/golden/path_lamps_save.txt"
  "153_miller|SAVE=screenshots/fixtures/miller_save.txt PVC_ATWORK=1"
  "154_forge|SAVE=screenshots/fixtures/forge_save.txt PVC_ATWORK=1"
  "155_pump|SAVE=screenshots/fixtures/pump_save.txt PVC_ATPUMP=1"
  "156_body_swap|SAVE=screenshots/fixtures/magic_more_save.txt PVC_AUTOCAST=12 PVC_DUMP_FRAMES=60"
  "157_love_potion|SAVE=screenshots/fixtures/magic_more_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOGIVE=1 PVC_DUMP_FRAMES=150"
  "158_magic_pieces|SAVE=tests/golden/magic_pieces_save.txt"
  "159_magic_mirror|SAVE=tests/golden/magic_mirror_save.txt PVC_AUTOINVENT=1 PVC_DUMP_FRAMES=60"
  "160_title_menu|SAVE=tests/golden/magic_pieces_save.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=title PVC_DUMP_FRAMES=60"
  "161_load_game|SAVE=tests/golden/magic_pieces_save.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=load PVC_DUMP_FRAMES=60"
  "162_your_name|SAVE=screenshots/fixtures/your_name_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=100"
  "163_mountain_spirit|SAVE=screenshots/fixtures/mountain_spirit_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOGIVE=1 PVC_DUMP_FRAMES=150"
  "164_wind_spirit|SAVE=screenshots/fixtures/wind_spirit_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOGIVE=1 PVC_DUMP_FRAMES=150"
  "165_moon_spirit|SAVE=screenshots/fixtures/moon_spirit_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOGIVE=1 PVC_DUMP_FRAMES=150"
  "166_settings|SAVE=tests/golden/magic_pieces_save.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=settings PVC_SETROW=1 PVC_RENDER_SCALE=0.8 PVC_DUMP_FRAMES=60"
  "167_home_designer|SAVE=screenshots/fixtures/design_save.txt PVC_DESIGNER=18 PVC_HOMEDESIGN=8.1,6.4,2.8,2.1,-1.2,2,3,1,1,2,4,2,1 PVC_DUMP_FRAMES=60"
  "168_home_extensions|PVC_GAME=0 PVC_TIME=17.6 PVC_HOMEDESIGN=8.1,6.4,2.8,2.1,-1.2,2,3,1,1,2,4,2,1,2,2.6,4.4,2,1.6 PVC_CAM=-18.5,6.2,29.5,32,-8 PVC_DUMP_FRAMES=60"
  "169_home_rooms|SAVE=tests/golden/home_rooms_save.txt PVC_DUMP_FRAMES=60"
  "170_home_upper|PVC_GAME=0 PVC_TIME=17.6 PVC_HOMEDESIGN=8.1,6.4,2.6,2.1,0.6,2,3,1,1,1,4,2,1,0,2.6,4.4,1,1.6,0,2.8,2.4,1 PVC_CAM=-18.5,6.2,29.5,32,-8 PVC_DUMP_FRAMES=60"
  "171_new_house|SAVE=screenshots/fixtures/new_house_save.txt PVC_DUMP_FRAMES=60"
  "172_figure|PVC_HUMAN=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=6 PVC_CHAR_SEED=3 PVC_SPIN=0.9 PVC_CHARSET=top:2,sex:1,chest:1.5,bustlift:0.95,bustheight:0.3,bustspacing:0.2,bustshape:0,bustfull:0.2,seat:1.15,vshape:0"
  "173_head|PVC_HUMAN=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=1 PVC_CHAR_SEED=3 PVC_SPIN=0.95 PVC_CHARSET=top:2,hair:6,earpoint:1,earsout:0.6,ears:1.3,headshape:-0.6,cheekfull:0.5,chinheight:-0.4,freckles:0.5"
  "174_diving|SAVE=screenshots/fixtures/dive_save.txt NOPAUSE=1 PVC_HUMAN=1 PVC_AUTODIVE=1 PVC_DUMP_FRAMES=150 PVC_CHARSET=wear_extra:punkduck_diver_scuba_rig"
  "175_wolves|PVC_GAME=0 PVC_TIME=20.6 PVC_CAM=-584,3.2,-68.5,15,-12 PVC_DUMP_FRAMES=40"
  "176_deeper_talks|SAVE=tests/golden/deeptalk_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=24 PVC_DUMP_FRAMES=90"
  "179_rival|SAVE=tests/golden/rival_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=28 PVC_DUMP_FRAMES=100"
  "180_stories|SAVE=tests/golden/together_save.txt NOPAUSE=1 PVC_SOCGOOD=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=30 PVC_DUMP_FRAMES=260"
  "181_advice|SAVE=tests/golden/together_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=0 PVC_APPROACH=1 PVC_LIFEASK=0 PVC_DUMP_FRAMES=200"
  "182_bonds|SAVE=tests/golden/bonds_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_SOCMENU=5 PVC_DUMP_FRAMES=90"
  "183_love_letter|SAVE=tests/golden/letter_save.txt PVC_BOOK=1 PVC_BOOKSEL=1"
  "184_couple_date|SAVE=tests/golden/couple_date_save.txt NOPAUSE=1 PVC_DAY=5 PVC_DUMP_FRAMES=800"
  "185_question|SAVE=tests/golden/together_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=0 PVC_APPROACH=1 PVC_LIFEASK=5 PVC_QUESTION=0 PVC_DUMP_FRAMES=200"
  "186_inside_joke|SAVE=tests/golden/knows_save.txt PVC_BOOK=1 PVC_BOOKSEL=1"
  "188_family_catch|SAVE=tests/golden/family_save.txt NOPAUSE=1 PVC_TALKTO=-1 PVC_BABY=8,-2,40 PVC_BABYNEAR=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=44 PVC_DUMP_FRAMES=330"
  "189_teen_crush|SAVE=tests/golden/teen_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=0 PVC_APPROACH=37 PVC_LIFEASK=7 PVC_DUMP_FRAMES=200"
  "190_kids_tag|SAVE=tests/golden/kids_save.txt NOPAUSE=1 PVC_KIDGAME=1 PVC_DUMP_FRAMES=330"
  "191_lost_found|SAVE=tests/golden/lost_save.txt PVC_SCRAPE=1 PVC_DAY=1 PVC_DUMP_FRAMES=90"
  "192_first_meet|SAVE=tests/golden/meet_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_DUMP_FRAMES=70"
  "198_settings_life|SAVE=tests/golden/options_life_save.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=settings PVC_INGAME=1 PVC_SETTAB=4 PVC_SETROW=0 PVC_DUMP_FRAMES=60"
  "200_settings_controls|SAVE=tests/golden/options_play_save.txt PVC_SETTINGS=tests/golden/controls_settings.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=settings PVC_INGAME=1 PVC_SETTAB=1 PVC_SETROW=4 PVC_DUMP_FRAMES=60"
  "204_gltf_paints|PVC_HUMAN=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=0 PVC_SETTINGS=tests/golden/robot_settings.txt PVC_CHARSET=tint1:0.90:0.78:0.15,tint2:0.15:0.35:0.75,tint3:0.85:0.85:0.85 PVC_SPIN=0.4 PVC_EXPR=1,0,0"
  "201_settings_interface|SAVE=tests/golden/options_play_save.txt PVC_SETTINGS=tests/golden/interface_settings.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=settings PVC_INGAME=1 PVC_SETTAB=2 PVC_SETROW=5 PVC_DUMP_FRAMES=60"
  "199_settings_challenge|SAVE=tests/golden/options_play_save.txt PVC_SAVES=tests/golden/menu_saves PVC_NOW=1766520000 PVC_MENU=settings PVC_INGAME=1 PVC_SETTAB=6 PVC_SETROW=0 PVC_DUMP_FRAMES=60"
  "197_comfort|SAVE=tests/golden/mourning_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=0 PVC_APPROACH=1 PVC_LIFEASK=14 PVC_DUMP_FRAMES=230"
  "196_looking_after|SAVE=tests/golden/poorly_save.txt NOPAUSE=1 PVC_POORLY=0 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=56 PVC_DUMP_FRAMES=330"
  "195_party|SAVE=tests/golden/party_pick_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_NOINTRO=1 PVC_AUTOINVITE=1 PVC_DUMP_FRAMES=110"
  "194_secret|SAVE=tests/golden/kids_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=0 PVC_APPROACH=1 PVC_LIFEASK=10 PVC_DUMP_FRAMES=230"
  "193_reputation|SAVE=tests/golden/rep_save.txt PVC_DAY=3 PVC_BOOK=1 PVC_BOOKPAGE=2 PVC_DUMP_FRAMES=40"
  "187_group_picnic|SAVE=tests/golden/group_save.txt NOPAUSE=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=42 PVC_DUMP_FRAMES=400"
  "178_romance|SAVE=tests/golden/date_save.txt NOPAUSE=1 PVC_SWEET=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=24 PVC_DUMP_FRAMES=330"
  "177_date|SAVE=tests/golden/date_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTODATE=1 PVC_DATEHERE=1 PVC_DATECHOICE= PVC_DUMP_FRAMES=160"
  "137_spirit_night|SAVE=screenshots/fixtures/lake_spirit_save.txt PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 PVC_AUTOSOCIAL=12 PVC_DUMP_FRAMES=220"
)

for v in "${SHOTS[@]}"; do
  name=${v%%|*}; envs=${v#*|}
  [ -n "$FILTER" ] && [[ "$name" != *"$FILTER"* ]] && continue
  rm -f "$TMP/save.txt" "$TMP/save.txt.portraits"; newgame=PVC_NEWGAME=1; pause=PVC_PAUSE=1
  save=$(sed -n 's/.*SAVE=\([^ ]*\).*/\1/p' <<<"$envs")
  [ -n "$save" ] && { cp "$save" "$TMP/save.txt"; newgame=; }
  [[ "$envs" == *NOPAUSE=1* ]] && pause=
  if ! env PVC_SCENE=assets/open.txt PVC_MODE=pt $pause PVC_DUMP_FRAMES=40 PVC_DUMP="$TMP/shot.ppm" \
       PVC_SAVE="$TMP/save.txt" $newgame PVC_CHAR_SEED=1 PVC_LLM=0 PVC_HUMAN_SYNC=1 PVC_DAY_MINUTES=12 $envs \
       timeout 300 ./pvcgame $SIZE >"$TMP/log" 2>&1 || [ ! -s "$TMP/shot.ppm" ]; then
    echo "FAIL $name (log below)"; tail -5 "$TMP/log"; continue
  fi
  python3 -c "import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2], optimize=True)" "$TMP/shot.ppm" "$OUT/$name.png"
  echo "wrote $OUT/$name.png"
done

# 88_expressions: one face (PVC_CHAR_SEED=5) in the customizer showing each expression in turn
# (expr.hpp kExpr order: neutral, happy, laughing, sad / cross, surprised, tired, shy), 4 x 2
if [ -z "$FILTER" ] || [[ 88_expressions == *"$FILTER"* ]]; then
  for e in 0 1 2 3 4 5 6 7; do
    rm -f "$TMP/save.txt"
    env PVC_SCENE=assets/open.txt PVC_MODE=pt PVC_PAUSE=1 PVC_DUMP_FRAMES=40 PVC_DUMP="$TMP/e$e.ppm" PVC_SAVE="$TMP/save.txt" PVC_NEWGAME=1 \
        PVC_CHAR_SEED=5 PVC_LLM=0 PVC_HUMAN_SYNC=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=1 PVC_EXPR=$e,0,0 timeout 300 ./pvcgame 1920 1080 >"$TMP/log" 2>&1 \
      || { echo "FAIL 88_expressions (log below)"; tail -5 "$TMP/log"; break; }
  done
  python3 -c "
import sys
from PIL import Image
W = Image.new('RGB', (1920, 960))
for e in range(8):
    W.paste(Image.open(sys.argv[1] + '/e%d.ppm' % e).crop((1120, 250, 1700, 830)).resize((480, 480), Image.LANCZOS), ((e % 4) * 480, (e // 4) * 480))
W.save(sys.argv[2], optimize=True)" "$TMP" "$OUT/88_expressions.png" && echo "wrote $OUT/88_expressions.png"
fi

# 114_body_types: one character (PVC_CHAR_SEED=5) as each body type, whole figure in the customizer
# (character.hpp kBodyType order: slim, average, fit, curvy, heavy, stocky), side by side
if [ -z "$FILTER" ] || [[ 114_body_types == *"$FILTER"* ]]; then
  for t in 0 1 2 3 4 5; do
    rm -f "$TMP/save.txt"
    env PVC_SCENE=assets/open.txt PVC_MODE=pt PVC_PAUSE=1 PVC_DUMP_FRAMES=40 PVC_DUMP="$TMP/b$t.ppm" PVC_SAVE="$TMP/save.txt" PVC_NEWGAME=1 \
        PVC_CHAR_SEED=5 PVC_BODYTYPE=$t PVC_LLM=0 PVC_HUMAN_SYNC=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=0 timeout 300 ./pvcgame 1920 1080 >"$TMP/log" 2>&1 \
      || { echo "FAIL 114_body_types (log below)"; tail -5 "$TMP/log"; break; }
  done
  python3 -c "
import sys
from PIL import Image
W = Image.new('RGB', (1920, 800))
for t in range(6):
    W.paste(Image.open(sys.argv[1] + '/b%d.ppm' % t).crop((1110, 180, 1430, 980)), (t * 320, 0))
W.save(sys.argv[2], optimize=True)" "$TMP" "$OUT/114_body_types.png" && echo "wrote $OUT/114_body_types.png"
fi

# 202_gltf_characters: rigged glTF models as your body (assets/characters, CC0): the Knight standing and
# walking, the robot walking and waving, in the customizer, side by side
if [ -z "$FILTER" ] || [[ 202_gltf_characters == *"$FILTER"* ]]; then
  i=0
  for c in "Knight.glb Idle:0" "Knight.glb Walking_A:0.3" "RobotExpressive.glb Walking:0.3" "RobotExpressive.glb Wave:0.6"; do
    read -r m clip <<<"$c"; rm -f "$TMP/save.txt"
    env PVC_SCENE=assets/open.txt PVC_MODE=pt PVC_PAUSE=1 PVC_DUMP_FRAMES=40 PVC_DUMP="$TMP/g$i.ppm" PVC_SAVE="$TMP/save.txt" PVC_NEWGAME=1 \
        PVC_CHAR_SEED=5 PVC_LLM=0 PVC_HUMAN_SYNC=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=0 PVC_CHAR=assets/characters/$m PVC_CHARCLIP=$clip \
        timeout 300 ./pvcgame 1920 1080 >"$TMP/log" 2>&1 || { echo "FAIL 202_gltf_characters (log below)"; tail -5 "$TMP/log"; break; }
    i=$((i + 1))
  done
  python3 -c "
import sys
from PIL import Image
W = Image.new('RGB', (1920, 800))
for i in range(4):
    W.paste(Image.open(sys.argv[1] + '/g%d.ppm' % i).crop((1000, 90, 1540, 990)).resize((480, 800), Image.LANCZOS), (i * 480, 0))
W.save(sys.argv[2], optimize=True)" "$TMP" "$OUT/202_gltf_characters.png" && echo "wrote $OUT/202_gltf_characters.png"
fi

# 205_vrm_avatars: CC0 VRoid avatars (tools/get_vrm_samples.sh) as your body: Vita smiling, Shino walking and
# laughing, Vita cheering, Shino running (the Knight's clips, carried over by role), side by side
if [ -z "$FILTER" ] || [[ 205_vrm_avatars == *"$FILTER"* ]]; then
  i=0
  for c in "Vita.vrm Idle:0 1 0.3" "Sendagaya_Shino.vrm Walking_A:0.4 2 0.6" "Vita.vrm Cheer:0.9 1 -0.3" "Sendagaya_Shino.vrm Running_A:0.25 1 -0.5"; do
    read -r m clip ex sp <<<"$c"; rm -f "$TMP/save.txt"
    env PVC_SCENE=assets/open.txt PVC_MODE=pt PVC_PAUSE=1 PVC_DUMP_FRAMES=40 PVC_DUMP="$TMP/v$i.ppm" PVC_SAVE="$TMP/save.txt" PVC_NEWGAME=1 \
        PVC_CHAR_SEED=5 PVC_LLM=0 PVC_HUMAN_SYNC=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=0 PVC_CHAR=assets/characters/vroid/$m PVC_CHARCLIP=$clip \
        PVC_EXPR=$ex,0,0 PVC_SPIN=$sp timeout 300 ./pvcgame 1920 1080 >"$TMP/log" 2>&1 || { echo "FAIL 205_vrm_avatars (log below)"; tail -5 "$TMP/log"; break; }
    i=$((i + 1))
  done
  python3 -c "
import sys
from PIL import Image
W = Image.new('RGB', (1920, 800))
for i in range(4):
    W.paste(Image.open(sys.argv[1] + '/v%d.ppm' % i).crop((1000, 90, 1540, 990)).resize((480, 800), Image.LANCZOS), (i * 480, 0))
W.save(sys.argv[2], optimize=True)" "$TMP" "$OUT/205_vrm_avatars.png" && echo "wrote $OUT/205_vrm_avatars.png"
fi

# 206_lumen_lab: the lab out past the first village (cloning, stage 1): by day; inside, the tanks and two of its staff
# at work; Seraphine, its director, at the console; and by night, glowing
if [ -z "$FILTER" ] || [[ 206_lumen_lab == *"$FILTER"* ]]; then
  i=0
  for c in "-1.92,4.9,22.55,44.6,-5 11" "2.0,4.5,30.1,73,-10 11" "5.63,4.5,33.63,163,-6 11" "-1.92,4.9,22.55,44.6,-5 21.5"; do
    read -r cam tm <<<"$c"; rm -f "$TMP/save.txt"
    env PVC_SCENE=assets/open.txt PVC_MODE=pt PVC_PAUSE=1 PVC_DUMP_FRAMES=40 PVC_DUMP="$TMP/l$i.ppm" PVC_SAVE="$TMP/save.txt" PVC_NEWGAME=1 \
        PVC_GAME=0 PVC_LLM=0 PVC_HUMAN_SYNC=1 PVC_ATWORK=1 PVC_CAM=$cam PVC_TIME=$tm \
        timeout 300 ./pvcgame 1920 1080 >"$TMP/log" 2>&1 || { echo "FAIL 206_lumen_lab (log below)"; tail -5 "$TMP/log"; break; }
    i=$((i + 1))
  done
  python3 -c "
import sys
from PIL import Image
W = Image.new('RGB', (1920, 1080))
for i in range(4):
    W.paste(Image.open(sys.argv[1] + '/l%d.ppm' % i).resize((960, 540), Image.LANCZOS), ((i % 2) * 960, (i // 2) * 540))
W.save(sys.argv[2], optimize=True)" "$TMP" "$OUT/206_lumen_lab.png" && echo "wrote $OUT/206_lumen_lab.png"
fi

# 207_hair_samples: a hair for the lab (cloning, stage 2): asked for and given; caught taking one; the lab's director
# sees one was taken without asking; the village gossips about it
if [ -z "$FILTER" ] || [[ 207_hair_samples == *"$FILTER"* ]]; then
  i=0
  for c in "tests/golden/social_save.txt PVC_AUTOSOCIAL=57 115" "tests/golden/social_save.txt PVC_AUTOSOCIAL=58 115" \
           "tests/golden/sample_save.txt PVC_ATWORK=1 115" "tests/golden/scandal_save.txt PVC_NOTHING=1 90"; do
    read -r sv extra fr <<<"$c"; cp "$sv" "$TMP/save.txt"
    env PVC_SCENE=assets/open.txt PVC_MODE=pt PVC_DUMP_FRAMES=$fr PVC_DUMP="$TMP/h$i.ppm" PVC_SAVE="$TMP/save.txt" PVC_NOINTRO=1 \
        PVC_LLM=0 PVC_HUMAN_SYNC=1 PVC_AUTOTALK=1 PVC_AUTOTALK_N=1 $extra \
        timeout 300 ./pvcgame 1920 1080 >"$TMP/log" 2>&1 || { echo "FAIL 207_hair_samples (log below)"; tail -5 "$TMP/log"; break; }
    i=$((i + 1))
  done
  python3 -c "
import sys
from PIL import Image
W = Image.new('RGB', (1920, 1080))
for i in range(4):
    W.paste(Image.open(sys.argv[1] + '/h%d.ppm' % i).resize((960, 540), Image.LANCZOS), ((i % 2) * 960, (i // 2) * 540))
W.save(sys.argv[2], optimize=True)" "$TMP" "$OUT/207_hair_samples.png" && echo "wrote $OUT/207_hair_samples.png"
fi

# 208_clones: cloning, stage 3: Seraphine starts a baby clone from Felix's hair; a grown clone part-grown in the middle tank;
# the morning the baby is ready (yours to name); the grown clone, Edvin, at the lab's door
if [ -z "$FILTER" ] || [[ 208_clones == *"$FILTER"* ]]; then
  i=0
  for c in "tests/golden/clone_save.txt PVC_AUTOSOCIAL=59,PVC_SOCTOPIC=1,PVC_ATWORK=1,PVC_AUTOTALK=1 130" "tests/golden/clonetank_save.txt PVC_PAUSE=1 30" \
           "tests/golden/cloneborn_save.txt PVC_DAY=1,PVC_PAUSE=1 40" "tests/golden/clonemeet_save.txt PVC_TALKTO=45,PVC_AUTOTALK=1 70"; do
    read -r sv extra fr <<<"$c"; cp "$sv" "$TMP/save.txt"
    env PVC_SCENE=assets/open.txt PVC_MODE=pt PVC_DUMP_FRAMES=$fr PVC_DUMP="$TMP/c$i.ppm" PVC_SAVE="$TMP/save.txt" PVC_NOINTRO=1 \
        PVC_LLM=0 PVC_HUMAN_SYNC=1 PVC_AUTOTALK_N=1 ${extra//,/ } \
        timeout 300 ./pvcgame 1920 1080 >"$TMP/log" 2>&1 || { echo "FAIL 208_clones (log below)"; tail -5 "$TMP/log"; break; }
    i=$((i + 1))
  done
  python3 -c "
import sys
from PIL import Image
W = Image.new('RGB', (1920, 1080))
for i in range(4):
    W.paste(Image.open(sys.argv[1] + '/c%d.ppm' % i).resize((960, 540), Image.LANCZOS), ((i % 2) * 960, (i // 2) * 540))
W.save(sys.argv[2], optimize=True)" "$TMP" "$OUT/208_clones.png" && echo "wrote $OUT/208_clones.png"
fi

# 209_pregnancy: cloning, stage 4: Seraphine, your wife, four days into carrying your baby, craving mushrooms; side on, the
# belly showing; a check-up at the lab (a boy); the morning he's born at home
if [ -z "$FILTER" ] || [[ 209_pregnancy == *"$FILTER"* ]]; then
  i=0
  for c in "tests/golden/carry_save.txt PVC_AUTOTALK=1 90" "tests/golden/carryside_save.txt PVC_PAUSE=1 120" \
           "tests/golden/carry_save.txt PVC_AUTOTALK=1,PVC_AUTOSOCIAL=63 130" "tests/golden/carry_save.txt PVC_DAY=2,PVC_PAUSE=1 40"; do
    read -r sv extra fr <<<"$c"; cp "$sv" "$TMP/save.txt"
    env PVC_SCENE=assets/open.txt PVC_MODE=pt PVC_DUMP_FRAMES=$fr PVC_DUMP="$TMP/p$i.ppm" PVC_SAVE="$TMP/save.txt" PVC_NOINTRO=1 \
        PVC_LLM=0 PVC_HUMAN_SYNC=1 PVC_AUTOTALK_N=1 PVC_ATWORK=1 PVC_CHAR_SEED=1 ${extra//,/ } \
        timeout 300 ./pvcgame 1920 1080 >"$TMP/log" 2>&1 || { echo "FAIL 209_pregnancy (log below)"; tail -5 "$TMP/log"; break; }
    i=$((i + 1))
  done
  python3 -c "
import sys
from PIL import Image
W = Image.new('RGB', (1920, 1080))
for i in range(4):
    W.paste(Image.open(sys.argv[1] + '/p%d.ppm' % i).resize((960, 540), Image.LANCZOS), ((i % 2) * 960, (i // 2) * 540))
W.save(sys.argv[2], optimize=True)" "$TMP" "$OUT/209_pregnancy.png" && echo "wrote $OUT/209_pregnancy.png"
fi

# 210_lab_choices: cloning, stage 5: how many clones of Felix (the makings for each); the lab's baby care for Seraphine's baby
# (twins, born quicker); side on, rounder with twins; the twins born, a girl to name and one more
if [ -z "$FILTER" ] || [[ 210_lab_choices == *"$FILTER"* ]]; then
  i=0
  for c in "tests/golden/clone_save.txt PVC_AUTOTALK=1,PVC_AUTOSOCIAL=59,PVC_SOCTOPIC=1,PVC_SOCCOUNT=0 130" "tests/golden/carry_save.txt PVC_AUTOTALK=1,PVC_AUTOSOCIAL=64,PVC_LABKEYS=13 130" \
           "tests/golden/carrytwinsside_save.txt PVC_DAY=1,PVC_PAUSE=1 120" "tests/golden/carrytwins_save.txt PVC_DAY=2,PVC_PAUSE=1 40"; do
    read -r sv extra fr <<<"$c"; cp "$sv" "$TMP/save.txt"
    env PVC_SCENE=assets/open.txt PVC_MODE=pt PVC_DUMP_FRAMES=$fr PVC_DUMP="$TMP/l$i.ppm" PVC_SAVE="$TMP/save.txt" PVC_NOINTRO=1 \
        PVC_LLM=0 PVC_HUMAN_SYNC=1 PVC_AUTOTALK_N=1 PVC_ATWORK=1 PVC_CHAR_SEED=1 ${extra//,/ } \
        timeout 300 ./pvcgame 1920 1080 >"$TMP/log" 2>&1 || { echo "FAIL 210_lab_choices (log below)"; tail -5 "$TMP/log"; break; }
    i=$((i + 1))
  done
  python3 -c "
import sys
from PIL import Image
W = Image.new('RGB', (1920, 1080))
for i in range(4):
    W.paste(Image.open(sys.argv[1] + '/l%d.ppm' % i).resize((960, 540), Image.LANCZOS), ((i % 2) * 960, (i // 2) * 540))
W.save(sys.argv[2], optimize=True)" "$TMP" "$OUT/210_lab_choices.png" && echo "wrote $OUT/210_lab_choices.png"
fi

# 211_lab_help: cloning, stage 6: the lab's help having a baby on your own (who carries: the lab's tank); begun, the care
# choices with who carries; the baby's shape in the middle tank; the morning it's ready, yours to name
if [ -z "$FILTER" ] || [[ 211_lab_help == *"$FILTER"* ]]; then
  i=0
  for c in "tests/golden/clone_save.txt PVC_AUTOTALK=1,PVC_AUTOSOCIAL=64,PVC_LABKEYS=2 130" "tests/golden/clone_save.txt PVC_AUTOTALK=1,PVC_AUTOSOCIAL=64,PVC_LABKEYS=3 130" \
           "tests/golden/labtank_save.txt PVC_PAUSE=1 30" "tests/golden/labtank_save.txt PVC_DAY=2,PVC_PAUSE=1 40"; do
    read -r sv extra fr <<<"$c"; cp "$sv" "$TMP/save.txt"
    env PVC_SCENE=assets/open.txt PVC_MODE=pt PVC_DUMP_FRAMES=$fr PVC_DUMP="$TMP/b$i.ppm" PVC_SAVE="$TMP/save.txt" PVC_NOINTRO=1 \
        PVC_LLM=0 PVC_HUMAN_SYNC=1 PVC_AUTOTALK_N=1 PVC_ATWORK=1 PVC_CHAR_SEED=1 ${extra//,/ } \
        timeout 300 ./pvcgame 1920 1080 >"$TMP/log" 2>&1 || { echo "FAIL 211_lab_help (log below)"; tail -5 "$TMP/log"; break; }
    i=$((i + 1))
  done
  python3 -c "
import sys
from PIL import Image
W = Image.new('RGB', (1920, 1080))
for i in range(4):
    W.paste(Image.open(sys.argv[1] + '/b%d.ppm' % i).resize((960, 540), Image.LANCZOS), ((i % 2) * 960, (i // 2) * 540))
W.save(sys.argv[2], optimize=True)" "$TMP" "$OUT/211_lab_help.png" && echo "wrote $OUT/211_lab_help.png"
fi

# 212_shape_baby: cloning, stage 7: the lab's baby care with SHAPE THE BABY...; its page, chosen: takes after you, violet eyes,
# rose pink hair, a leaning to curious (two panels, side by side)
if [ -z "$FILTER" ] || [[ 212_shape_baby == *"$FILTER"* ]]; then
  i=0
  for c in "tests/golden/carry_save.txt PVC_AUTOTALK=1,PVC_AUTOSOCIAL=64,PVC_LABKEYS=3 130" "tests/golden/carry_save.txt PVC_AUTOTALK=1,PVC_AUTOSOCIAL=64,PVC_LABKEYS=7122222223333333333444 130"; do
    read -r sv extra fr <<<"$c"; cp "$sv" "$TMP/save.txt"
    env PVC_SCENE=assets/open.txt PVC_MODE=pt PVC_DUMP_FRAMES=$fr PVC_DUMP="$TMP/s$i.ppm" PVC_SAVE="$TMP/save.txt" PVC_NOINTRO=1 \
        PVC_LLM=0 PVC_HUMAN_SYNC=1 PVC_AUTOTALK_N=1 PVC_ATWORK=1 PVC_CHAR_SEED=1 ${extra//,/ } \
        timeout 300 ./pvcgame 1920 1080 >"$TMP/log" 2>&1 || { echo "FAIL 212_shape_baby (log below)"; tail -5 "$TMP/log"; break; }
    i=$((i + 1))
  done
  python3 -c "
import sys
from PIL import Image
W = Image.new('RGB', (1920, 540))
for i in range(2):
    W.paste(Image.open(sys.argv[1] + '/s%d.ppm' % i).resize((960, 540), Image.LANCZOS), (i * 960, 0))
W.save(sys.argv[2], optimize=True)" "$TMP" "$OUT/212_shape_baby.png" && echo "wrote $OUT/212_shape_baby.png"
fi

# 203_gltf_villagers: every villager at the market one of the glTF characters (Settings, Interface, Villagers' bodies)
if [ -z "$FILTER" ] || [[ 203_gltf_villagers == *"$FILTER"* ]]; then
  env PVC_SCENE=assets/open.txt PVC_MODE=pt PVC_PAUSE=1 PVC_DUMP_FRAMES=200 PVC_DUMP="$TMP/v.ppm" PVC_LLM=0 PVC_HUMAN_SYNC=1 \
      PVC_GAME=0 PVC_MARKET=1 PVC_DAY=12 PVC_TIME=10.5 PVC_CAM=-24,5.8,21,35,-10 PVC_NPC_CHARS=3 timeout 300 ./pvcgame 1920 1080 >"$TMP/log" 2>&1 \
    && python3 -c "import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2], optimize=True)" "$TMP/v.ppm" "$OUT/203_gltf_villagers.png" \
    && echo "wrote $OUT/203_gltf_villagers.png" || { echo "FAIL 203_gltf_villagers (log below)"; tail -5 "$TMP/log"; }
fi

# 96_outfits: five people dressed from screenshots/outfits/ (a jacket over a shirt, a button-up shirt,
# a dress with a straw hat, a hoodie and shorts, a tee and trousers) in the customizer, side by side
if [ -z "$FILTER" ] || [[ 96_outfits == *"$FILTER"* ]]; then
  for o in jacket shirt dress hoodie tee; do
    rm -f "$TMP/save.txt"
    env PVC_SCENE=assets/open.txt PVC_MODE=pt PVC_PAUSE=1 PVC_DUMP_FRAMES=40 PVC_DUMP="$TMP/o_$o.ppm" PVC_SAVE="$TMP/save.txt" PVC_NEWGAME=1 \
        PVC_CHARACTER=screenshots/outfits/$o.txt PVC_LLM=0 PVC_HUMAN_SYNC=1 PVC_CUSTOMIZE=1 PVC_CUSTOMIZE_TAB=3 timeout 300 ./pvcgame 1920 1080 >"$TMP/log" 2>&1 \
      || { echo "FAIL 96_outfits (log below)"; tail -5 "$TMP/log"; break; }
  done
  python3 -c "
import sys
from PIL import Image
W = Image.new('RGB', (1920, 768))
for i, o in enumerate(['jacket', 'shirt', 'dress', 'hoodie', 'tee']):
    W.paste(Image.open(sys.argv[1] + '/o_%s.ppm' % o).crop((1080, 150, 1480, 950)).resize((384, 768), Image.LANCZOS), (i * 384, 0))
W.save(sys.argv[2], optimize=True)" "$TMP" "$OUT/96_outfits.png" && echo "wrote $OUT/96_outfits.png"
fi
