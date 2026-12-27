// A character's sliders as a MakeHuman blend (main.cpp's bodies; tests/body_test.cpp sweeps them)
#pragma once
#include "character.hpp"
#include "human.hpp"
#include <string>

// The MakeHuman blend for a character's sliders (human.hpp; MakeHuman's own 0..1 scales)
inline HumanShape humanShapeOf(const CharacterParams &c) {
  HumanShape h;
  auto cl = [](float x) { return std::fmin(std::fmax(x, 0.f), 1.f); };
  h.macro[kHcGender] = 1.f - cl(c.sex);
  h.macro[kHcAge] = humanAgeValue(c.age);
  h.macro[kHcMuscle] = cl(0.5f + 0.9f * (c.muscle - 0.35f));
  h.macro[kHcWeight] = cl(0.5f + 0.5f * c.weight + 1.6f * (c.build - 1.f) + 0.3f * c.belly);
  h.macro[kHcCup] = cl(0.5f + 1.2f * (c.chest - 1.f));
  h.macro[kHcFirm] = cl(c.bustLift);
  // the face and body sliders as MakeHuman's detail targets; each as -1..1 about its default
  auto two = [&](const char *dir, const char *n, const char *pos, const char *neg, float v) {
    h.add(std::string(dir) + "/" + n + "-" + pos, std::string(dir) + "/" + n + "-" + neg, v);
  };
  auto id = [&](const char *dir, const char *n, float v) { two(dir, n, "incr", "decr", v); };
  // face
  id("eyes", "l-eye-scale", (c.eyeSize - 1.f) / 0.4f);
  two("eyes", "l-eye-trans", "out", "in", (c.eyeSpacing - 1.f) / 0.2f);
  two("eyes", "l-eye-corner2", "up", "down", c.eyeTilt);
  id("eyes", "l-eye-height2", (c.eyeOpen - 1.f) / 0.4f);
  id("nose", "nose-scale-vert", (c.noseSize - 1.f) / 0.8f);
  id("nose", "nose-scale-depth", (c.noseSize - 1.f) / 0.8f);
  id("nose", "nose-scale-horiz", (c.noseWidth - 1.f) / 0.35f + (c.noseSize - 1.f) / 1.6f);
  id("nose", "nose-hump", c.noseBridge);
  two("nose", "nose-point", "up", "down", c.noseTip);
  id("ears", "l-ear-scale", (c.earSize - 1.f) / 0.8f);
  id("mouth", "mouth-scale-horiz", (c.mouthWidth - 1.f) / 0.35f);
  id("mouth", "mouth-upperlip-volume", (c.lips - 1.f) / 0.7f);
  id("mouth", "mouth-lowerlip-volume", (c.lips - 1.f) / 0.7f);
  two("mouth", "mouth-angles", "up", "down", 1.1f * (c.smile - 0.25f));
  two("eyebrows", "eyebrows-angle", "up", "down", 0.9f * (c.browArch - 1.f));
  id("chin", "chin-width", (c.jaw - 1.f) / 0.3f);
  id("chin", "chin-bones", (c.jaw - 1.f) / 0.3f);
  id("chin", "chin-prominent", (c.chin - 1.f) / 0.5f);
  id("cheek", "l-cheek-bones", (c.cheeks - 1.f) / 0.6f);
  id("forehead", "forehead-scale-vert", (c.forehead - 1.f) / 0.14f);
  id("head", "head-fat", 0.6f * c.weight);
  for (const char *ax : {"head-scale-vert", "head-scale-horiz", "head-scale-depth"}) id("head", ax, (c.headSize - 1.f) / 0.25f);
  // body
  id("measure", "measure-shoulder-dist", (c.shoulders - 1.f) / 0.25f);
  id("hip", "hip-scale-horiz", (c.hips - 1.f) / 0.3f);
  id("measure", "measure-waist-circ", (c.waist - 1.f) / 0.25f);
  id("measure", "measure-thigh-circ", (c.thighs - 1.f) / 0.3f);
  id("buttocks", "buttocks-volume", (c.thighs - 1.f) / 0.3f + (c.seat - 1.f) / 0.3f);
  // the figure's detail
  id("breast", "breast-dist", c.bustSpacing);
  two("breast", "breast-trans", "up", "down", c.bustHeight);
  id("breast", "breast-point", c.bustShape);
  two("breast", "breast-volume-vert", "up", "down", c.bustFull);
  id("torso", "torso-muscle-pectoral", c.pecs);
  id("torso", "torso-vshape", c.vshape);
  id("measure", "measure-upperarm-circ", (c.upperArms - 1.f) / 0.3f);
  id("measure", "measure-calf-circ", (c.calves - 1.f) / 0.3f);
  id("armslegs", "l-leg-valgus", c.knees);
  id("stomach", "stomach-pregnant", std::fmin(0.5f * c.belly + c.bump, 1.f));  // (bump: with child)
  id("torso", "torso-scale-vert", (c.torso - 1.f) / 0.12f);
  id("measure", "measure-neck-circ", (c.neck - 1.f) / 0.3f);
  id("measure", "measure-neck-height", (c.neckLength - 1.f) / 0.3f);
  id("armslegs", "l-hand-scale", (c.hands - 1.f) / 0.2f);
  id("armslegs", "l-foot-scale", (c.feet - 1.f) / 0.2f);
  id("measure", "measure-upperarm-length", (c.armLength - 1.f) / 0.15f);
  id("measure", "measure-lowerarm-length", (c.armLength - 1.f) / 0.15f);
  id("armslegs", "upperlegs-height", (c.legLength - 1.f) / 0.15f);
  id("armslegs", "lowerlegs-height", (c.legLength - 1.f) / 0.15f);
  // the detail by body area
  h.add("head/head-square", "head/head-round", c.headShape);
  id("cheek", "l-cheek-volume", c.cheekFull);
  id("chin", "chin-height", c.chinHeight);
  id("ears", "l-ear-wing", c.earsOut);
  if (c.earPoint > 0.f) h.add("ears/l-ear-shape-pointed", "", c.earPoint);
  two("eyes", "l-eye-trans", "up", "down", c.eyeHeight);
  id("eyes", "l-eye-bag", c.eyeBags);
  two("eyebrows", "eyebrows-trans", "up", "down", c.browHeight);
  id("nose", "nose-flaring", c.nostrils);
  id("mouth", "mouth-cupidsbow", c.cupidBow);
  id("torso", "torso-muscle-dorsi", c.back);
  id("armslegs", "l-lowerarm-scale-horiz", c.forearms);
  id("armslegs", "l-lowerarm-fat", 0.6f * c.forearms);
  id("armslegs", "l-hand-fingers-length", c.fingers);
  id("measure", "measure-ankle-circ", c.ankles);
  return h;
}

