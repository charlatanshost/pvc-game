// Expressions and gestures: what a face shows and what the arms and body do, shared by the
// character builder (character.hpp) and the village's moods and social actions (errand.hpp), which
// compile without SYCL.
#pragma once

// Faces and gestures (moods, social actions: errand.hpp, npc.hpp, main.cpp). An expression sets
// face targets the face eases toward; a gesture is a short act of the arms and body (its loop
// time gestT; the owner ends it). Both are shown on top of whatever else the pose is doing.
enum { kExprNeutral = 0, kExprHappy, kExprLaugh, kExprSad, kExprCross, kExprSurprised, kExprTired, kExprShy, kNumExpr };
enum { kGestNone = 0, kGestWave, kGestCheer, kGestBow, kGestHug, kGestDance, kGestShrug, kGestLaugh, kGestClap, kGestPat,
       kGestNod, kGestThink, kGestHighFive, kGestCatch, kGestSing, kGestEat, kGestArgue, kGestBeckon,
       kGestKiss, kGestCuddle, kGestSlow, kGestHoldL, kGestHoldR, kGestShove,
       kGestStir, kGestSpar, kGestTell, kNumGest };  // (stirring a pot, sparring with fists up, telling a story with a hand)  // (romance: a kiss, an arm round them, a slow dance, a hand held to the left or right)
// A game of catch (kGestCatch): one throw each per kCatchCycle seconds of gestT. Each tosses underarm
// from their right hand over the first kCatchToss s, the ball flies kCatchFly s, and the other's
// time runs kCatchCycle / 2 behind (main.cpp sets both, and draws the ball between the hands).
constexpr float kCatchCycle = 2.4f, kCatchToss = 0.5f, kCatchFly = 0.7f;
// face values: mouth corners up (+) / down, mouth open, eyes wider (+) / narrower, brows up, brows
// knit (+: inner ends down, cross; -: inner ends up, worried), head down (+), shoulders slumped
enum { kFaceSmile = 0, kFaceOpen, kFaceEyes, kFaceBrowUp, kFaceBrowKnit, kFaceHead, kFaceSlump, kFaceN };
inline const float *exprFace(int e) {
  static const float k[kNumExpr][kFaceN] = {
      {0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f},            // neutral
      {0.8f, 0.08f, -0.08f, 0.15f, -0.1f, -0.04f, 0.f},  // happy
      {1.2f, 0.75f, -0.45f, 0.3f, -0.15f, -0.22f, 0.f},  // laughing
      {-0.9f, 0.f, -0.12f, 0.2f, -0.9f, 0.22f, 0.6f},    // sad
      {-0.6f, 0.f, -0.05f, -0.35f, 1.f, 0.06f, 0.f},     // cross
      {-0.1f, 0.6f, 0.55f, 0.8f, -0.3f, -0.08f, 0.f},    // surprised
      {-0.3f, 0.f, -0.55f, -0.1f, -0.3f, 0.16f, 0.7f},   // tired
      {0.45f, 0.f, -0.15f, 0.15f, -0.4f, 0.28f, 0.25f},  // shy
  };
  return k[e >= 0 && e < kNumExpr ? e : 0];
}
