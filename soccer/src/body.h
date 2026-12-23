// The players: one body, wrapped around bones, and how the bones stand in every action.
#pragma once

#include <cstdint>
#include <vector>

#include "sim.h"
#include "v3.h"

namespace zk {

enum Bone { kPelvis, kChest, kHead, kUpperArmR, kUpperArmL, kLowerArmR, kLowerArmL, kThighR, kThighL, kShinR, kShinL, kFootR, kFootL, kBones };
// What the parts are made of; the colours are chosen for each player.
enum Material { kShirt, kTrim, kShorts, kSocks, kSkin, kForearm, kHands, kHair, kBoots, kDark, kMaterials };
constexpr int kHairStyles = 4;  // short, shaved, curly, long

struct BodyVertex {
  float at[3], normal[3];
  float bones[3];  // the two bones and how much the second one counts
  float paint[2];  // material, shade
};
struct Range {
  int first = 0, count = 0;  // of the indices
};
struct Body {
  std::vector<BodyVertex> vertices;
  std::vector<uint16_t> indices;
  Range figure, face, hair[kHairStyles], shadow;  // the shadow is the same body with fewer corners
};
Body make_body();

// For each bone three rows: turn and shift from the standing body to the world.
struct Bones {
  float rows[kBones * 12];
};
Bones pose(const Player& p, int index, float time);

}  // namespace zk
