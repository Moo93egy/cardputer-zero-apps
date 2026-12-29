#include "body.h"

#include <array>
#include <cstring>
#include <map>

namespace ze {
namespace {

constexpr float kPi = 3.14159265f;

// The standing body: x forward, y to its left, z up, in metres of the pitch (a player is 2.35 high, so that he can be
// seen well on the small screen).
constexpr float kHipZ = 1.17f, kKneeZ = .64f, kAnkleZ = .13f, kHipY = .115f;
constexpr float kShoulderZ = 1.80f, kShoulderY = .285f, kElbowZ = 1.44f, kWristZ = 1.10f;
constexpr float kNeckZ = 1.94f, kWaistZ = 1.28f;
constexpr float kThigh = kHipZ - kKneeZ, kShin = kKneeZ - kAnkleZ, kUpper = kShoulderZ - kElbowZ, kFore = kElbowZ - kWristZ;

const V3 kJoints[kBones] = {{0, 0, kHipZ}, {0, 0, kWaistZ}, {0, 0, kNeckZ},
                            {0, -kShoulderY, kShoulderZ}, {0, kShoulderY, kShoulderZ}, {0, -kShoulderY, kElbowZ}, {0, kShoulderY, kElbowZ},
                            {0, -kHipY, kHipZ}, {0, kHipY, kHipZ}, {0, -kHipY, kKneeZ}, {0, kHipY, kKneeZ},
                            {0, -kHipY, kAnkleZ}, {0, kHipY, kAnkleZ}};

float ease(float x) {
  x = std::clamp(x, 0.f, 1.f);
  return x * x * (3 - 2 * x);
}

// A slice through a limb: an ellipse around `c`.
struct Slice {
  V3 c;
  float a, b;  // half widths: forwards and sideways, or for the feet sideways and up
  Material paint;
  int bone, other;
  float share;      // of the other bone
  float shade = 1;  // darker in folds and under the arms
};

class Builder {
 public:
  explicit Builder(Body& body) : body_(body) {}

  bool coarse = false;

  // Skin around the slices. Where the material changes, a slice is given twice.
  void tube(std::vector<Slice> s, int corners, bool lengthwise = false) {
    if (coarse && corners < 12) {  // the body keeps its corners, because the number lies on it
      const auto area = [](int n) { return static_cast<float>(n) * std::sin(2 * kPi / static_cast<float>(n)); };
      const int fewer = corners == 10 ? 7 : corners == 8 ? 5 : 4;
      const float wider = std::sqrt(area(corners) / area(fewer));  // as thick as before
      for (Slice& r : s) r.a *= wider, r.b *= wider;
      corners = fewer;
    }
    const int base = static_cast<int>(body_.vertices.size()), rings = static_cast<int>(s.size());
    std::vector<V3> at, normal(s.size() * static_cast<size_t>(corners));
    for (const Slice& r : s)
      for (int k = 0; k < corners; ++k) {
        const float w = 2 * kPi * static_cast<float>(k) / static_cast<float>(corners), x = std::cos(w), y = std::sin(w);
        at.push_back(lengthwise ? V3{r.c.x, r.c.y + r.a * x, r.c.z + r.b * y} : V3{r.c.x + r.a * x, r.c.y + r.b * y, r.c.z});
      }
    std::vector<std::array<int, 3>> faces;
    for (int r = 0; r + 1 < rings; ++r)
      for (int k = 0; k < corners; ++k) {
        const int a = r * corners + k, b = r * corners + (k + 1) % corners, c = a + corners, d = b + corners;
        faces.push_back({a, b, c}), faces.push_back({b, d, c});
      }
    // Smooth over all faces that touch a point, also across a change of material.
    std::map<std::array<int, 3>, V3> sum;
    const auto key = [&](int i) {
      const V3 p = at[static_cast<size_t>(i)];
      return std::array<int, 3>{static_cast<int>(std::lround(p.x * 5e3f)), static_cast<int>(std::lround(p.y * 5e3f)), static_cast<int>(std::lround(p.z * 5e3f))};
    };
    for (const auto& f : faces) {
      const V3 a = at[static_cast<size_t>(f[0])], b = at[static_cast<size_t>(f[1])], c = at[static_cast<size_t>(f[2])];
      const V3 n = cross(b - a, c - a);
      for (const int i : f) sum[key(i)] = sum[key(i)] + n;
    }
    // Outwards, whichever way round the slices were given
    float out = 0;
    for (int i = 0; i < static_cast<int>(at.size()); ++i) out += dot(sum[key(i)], at[static_cast<size_t>(i)] - s[static_cast<size_t>(i / corners)].c);
    for (int i = 0; i < static_cast<int>(at.size()); ++i) {
      const Slice& r = s[static_cast<size_t>(i / corners)];
      const V3 p = at[static_cast<size_t>(i)], n = norm(sum[key(i)] * (out < 0 ? -1.f : 1.f));
      body_.vertices.push_back({{p.x, p.y, p.z}, {n.x, n.y, n.z},
                                {static_cast<float>(r.bone), static_cast<float>(r.other), r.share}, {static_cast<float>(r.paint), r.shade}});
    }
    for (const auto& f : faces) {
      const V3 a = at[static_cast<size_t>(f[0])], b = at[static_cast<size_t>(f[1])], c = at[static_cast<size_t>(f[2])];
      const V3 n = cross(b - a, c - a);
      if (dot(n, n) < 1e-14f) continue;  // the doubled slices, the tips
      for (const int k : {0, out < 0 ? 2 : 1, out < 0 ? 1 : 2}) body_.indices.push_back(static_cast<uint16_t>(base + f[static_cast<size_t>(k)]));  // the outside counterclockwise
    }
  }

  void blob(V3 c, V3 r, Material paint, int bone, int corners = 6) {
    const auto ring = [&](float up, float wide) { return Slice{{c.x, c.y, c.z + r.z * up}, r.x * wide, r.y * wide, paint, bone, bone, 0}; };
    tube({ring(-1, .01f), ring(-.6f, .8f), ring(.1f, 1), ring(.7f, .7f), ring(1, .01f)}, corners);
  }

  Range since(int first) const { return {first, static_cast<int>(body_.indices.size()) - first}; }
  int here() const { return static_cast<int>(body_.indices.size()); }

 private:
  Body& body_;
};

struct Frame {
  V3 x, y, z, at;  // axes and the place of the joint
};

// A bone whose own upward axis points along z; y stays as close to `left` as it can.
Frame along(V3 at, V3 z, V3 left) {
  z = norm(z);
  const V3 x = norm(cross(left, z));
  return {x, cross(z, x), z, at};
}

// The knee or elbow between two ends; moves the far end closer if it is out of reach.
V3 bend(V3 from, V3& to, float first, float second, V3 towards) {
  V3 d = to - from;
  const float most = (first + second) * .995f, least = std::fabs(first - second) + .05f;
  const float whole = std::max(1e-4f, std::sqrt(dot(d, d))), l = std::clamp(whole, least, most);
  d = d * (1 / whole);
  to = from + d * l;
  const float x = (l * l + first * first - second * second) / (2 * l), h = std::sqrt(std::max(0.f, first * first - x * x));
  const V3 side = norm(towards - d * dot(towards, d));
  return from + d * x + side * h;
}

}  // namespace

Body make_body() {
  Body body;
  Builder b(body);
  const auto mid = [](float x, float z, float a, float w, Material paint, int bone, int other = kPelvis, float share = 0, float shade = 1) {
    return Slice{{x, 0, z}, a, w, paint, bone, other, share, shade};
  };

  for (const int detail : {0, 1}) {
    b.coarse = detail == 1;
    const int start = b.here();
    // Shorts around the hips, then the shirt over them, the neck and the head.
    b.tube({mid(0, 1.02f, .09f, .10f, kShorts, kPelvis, kPelvis, 0, .7f), mid(-.01f, 1.05f, .15f, .19f, kShorts, kPelvis, kPelvis, 0, .8f),
            mid(-.015f, 1.11f, .158f, .203f, kShorts, kPelvis), mid(-.005f, 1.17f, .13f, .17f, kShorts, kPelvis), mid(-.005f, 1.24f, .1f, .14f, kShorts, kPelvis)}, 12);
    b.tube({mid(-.005f, 1.12f, .15f, .19f, kShirt, kPelvis, kChest, 0, .7f), mid(-.005f, 1.115f, .172f, .218f, kShirt, kPelvis, kChest, 0, .82f),
            mid(0, 1.20f, .162f, .205f, kShirt, kPelvis, kChest, .2f, .95f), mid(.005f, 1.31f, .15f, .195f, kShirt, kPelvis, kChest, .65f),
            mid(.01f, 1.44f, .16f, .215f, kShirt, kChest), mid(.015f, 1.58f, .178f, .245f, kShirt, kChest), mid(.01f, 1.70f, .175f, .27f, kShirt, kChest),
            mid(0, 1.80f, .145f, .275f, kShirt, kChest), mid(-.005f, 1.865f, .115f, .215f, kShirt, kChest), mid(-.005f, 1.905f, .092f, .115f, kShirt, kChest),
            mid(-.005f, 1.905f, .092f, .115f, kTrim, kChest), mid(-.003f, 1.935f, .083f, .092f, kTrim, kChest), mid(-.003f, 1.93f, .06f, .065f, kTrim, kChest, kChest, 0, .7f)}, 12);
    b.tube({mid(0, 1.88f, .07f, .075f, kSkin, kChest, kHead, 0, .75f), mid(.005f, 1.95f, .068f, .07f, kSkin, kChest, kHead, .4f, .8f),
            mid(.012f, 2.03f, .07f, .072f, kSkin, kHead, kHead, 0, .82f)}, 8);
    b.tube({mid(.065f, 1.975f, .012f, .012f, kSkin, kHead, kHead, 0, .85f), mid(.06f, 1.982f, .055f, .045f, kSkin, kHead, kHead, 0, .88f),
            mid(.04f, 2.02f, .098f, .082f, kSkin, kHead, kHead, 0, .95f), mid(.022f, 2.07f, .125f, .102f, kSkin, kHead), mid(.012f, 2.13f, .138f, .115f, kSkin, kHead),
            mid(.005f, 2.20f, .143f, .12f, kSkin, kHead), mid(0, 2.265f, .13f, .112f, kSkin, kHead), mid(-.005f, 2.315f, .095f, .082f, kSkin, kHead),
            mid(-.005f, 2.34f, .045f, .04f, kSkin, kHead), mid(-.005f, 2.345f, .003f, .003f, kSkin, kHead)}, 10);
    for (int i = 0; i < 2; ++i) {
      const float s = i ? 1.f : -1.f, y = kShoulderY * s, h = kHipY * s;
      const int upper = kUpperArmR + i, lower = kLowerArmR + i, thigh = kThighR + i, shin = kShinR + i, foot = kFootR + i;
      const auto arm = [&](float z, float a, float w, Material paint, int bone, int other, float share, float shade = 1, float out = 0) {
        return Slice{{0, y + out * s, z}, a, w, paint, bone, other, share, shade};
      };
      // Sleeve, starting inside the shoulder
      b.tube({arm(1.885f, .02f, .02f, kShirt, upper, kChest, .5f, 1, -.05f), arm(1.87f, .075f, .06f, kShirt, upper, kChest, .4f, 1, -.03f),
              arm(1.81f, .102f, .088f, kShirt, upper, kChest, .2f, 1, -.005f), arm(1.72f, .1f, .088f, kShirt, upper, upper, 0),
              arm(1.62f, .092f, .085f, kShirt, upper, upper, 0), arm(1.60f, .092f, .086f, kShirt, upper, upper, 0),
              arm(1.60f, .092f, .086f, kTrim, upper, upper, 0), arm(1.57f, .093f, .087f, kTrim, upper, upper, 0),
              arm(1.575f, .06f, .055f, kTrim, upper, upper, 0, .6f)}, 8);
      b.tube({arm(1.62f, .062f, .058f, kForearm, upper, upper, 0, .8f), arm(1.53f, .062f, .057f, kForearm, upper, lower, .1f), arm(1.44f, .055f, .052f, kForearm, upper, lower, .5f),
              arm(1.37f, .058f, .054f, kForearm, upper, lower, .95f), arm(1.28f, .053f, .049f, kForearm, lower, lower, 0), arm(1.12f, .038f, .036f, kForearm, lower, lower, 0)}, 8);
      b.tube({arm(1.125f, .037f, .034f, kHands, lower, lower, 0), arm(1.07f, .05f, .032f, kHands, lower, lower, 0), arm(1.01f, .055f, .032f, kHands, lower, lower, 0),
              arm(.95f, .046f, .028f, kHands, lower, lower, 0), arm(.915f, .02f, .014f, kHands, lower, lower, 0), arm(.912f, .0005f, .0005f, kHands, lower, lower, 0)}, 6);

      const auto leg = [&](float x, float z, float a, float w, Material paint, int bone, int other, float share, float shade = 1) {
        return Slice{{x, h, z}, a, w, paint, bone, other, share, shade};
      };
      b.tube({leg(-.01f, 1.17f, .11f, .08f, kShorts, thigh, kPelvis, .6f, .9f), leg(-.008f, 1.08f, .143f, .108f, kShorts, thigh, kPelvis, .35f, .95f), leg(0, .97f, .138f, .12f, kShorts, thigh, thigh, 0),
              leg(0, .84f, .136f, .124f, kShorts, thigh, thigh, 0), leg(0, .80f, .137f, .125f, kShorts, thigh, thigh, 0), leg(0, .80f, .137f, .125f, kTrim, thigh, thigh, 0),
              leg(0, .775f, .137f, .126f, kTrim, thigh, thigh, 0), leg(0, .78f, .1f, .09f, kTrim, thigh, thigh, 0, .5f)}, 8);
      b.tube({leg(0, .84f, .105f, .096f, kSkin, thigh, thigh, 0, .65f), leg(0, .75f, .1f, .09f, kSkin, thigh, thigh, 0, .9f), leg(.005f, .69f, .088f, .08f, kSkin, thigh, shin, .2f),
              leg(.012f, .635f, .083f, .074f, kSkin, thigh, shin, .5f), leg(.004f, .57f, .076f, .07f, kSkin, thigh, shin, .9f), leg(-.004f, .53f, .076f, .071f, kSkin, shin, shin, 0)}, 8);
      b.tube({leg(-.004f, .555f, .072f, .066f, kTrim, shin, shin, 0, .8f), leg(-.004f, .552f, .083f, .078f, kTrim, shin, shin, 0), leg(-.008f, .515f, .086f, .081f, kTrim, shin, shin, 0),
              leg(-.008f, .515f, .086f, .081f, kSocks, shin, shin, 0), leg(-.02f, .43f, .092f, .085f, kSocks, shin, shin, 0), leg(-.015f, .33f, .08f, .073f, kSocks, shin, shin, 0),
              leg(-.004f, .21f, .056f, .053f, kSocks, shin, foot, .2f), leg(0, .12f, .055f, .05f, kSocks, shin, foot, .8f)}, 8);
      const auto shoe = [&](float x, float z, float w, float up) { return Slice{{x, h, z}, w, up, kBoots, foot, foot, 0}; };
      b.tube({shoe(-.094f, .075f, .0005f, .0005f), shoe(-.092f, .075f, .02f, .03f), shoe(-.075f, .07f, .05f, .062f), shoe(0, .078f, .058f, .075f), shoe(.075f, .06f, .06f, .056f), shoe(.16f, .046f, .062f, .042f),
              shoe(.225f, .04f, .046f, .032f), shoe(.25f, .036f, .015f, .014f), shoe(.253f, .036f, .0005f, .0005f)}, 8, true);
    }
    body.figure[detail] = b.since(start);

    // Nose, ears, eyes and brows: seen on a monitor and in the replays
    if (!detail) {
      const int features = b.here();
      b.blob({.158f, 0, 2.115f}, {.026f, .02f, .035f}, kSkin, kHead, 6);
      for (const float s : {-1.f, 1.f}) {
        b.blob({0, .118f * s, 2.13f}, {.026f, .016f, .04f}, kSkin, kHead, 6);
        b.blob({.134f, .046f * s, 2.155f}, {.014f, .02f, .012f}, kDark, kHead, 6);
        b.blob({.137f, .048f * s, 2.188f}, {.012f, .03f, .008f}, kHair, kHead, 6);
      }
      body.face = b.since(features);
    }

    // Hair: a second skin over the skull. In front and at the ears it dives under the skin, which draws the hairline.
    const struct {
      float thick, front, back;  // the lowest height in front and behind
    } kCuts[kHairStyles] = {{.022f, 2.245f, 2.08f}, {.007f, 2.25f, 2.11f}, {.05f, 2.235f, 2.10f}, {.028f, 2.255f, 1.95f}};
    for (int style = 0; style < kHairStyles; ++style) {
      const auto& cut = kCuts[style];
      const int first = b.here(), base = static_cast<int>(body.vertices.size());
      const int corners = detail ? 7 : 10;
      const float skull[][4] = {{1.95f, -.01f, .09f, .085f}, {2.02f, -.005f, .118f, .1f}, {2.08f, .005f, .135f, .11f}, {2.13f, .008f, .14f, .116f}, {2.18f, .006f, .143f, .12f},
                                {2.225f, .003f, .14f, .118f}, {2.265f, 0, .13f, .112f}, {2.315f, -.005f, .095f, .082f}, {2.345f, -.005f, .045f, .04f}, {2.35f, -.005f, .002f, .002f}};
      std::vector<Slice> s;
      for (const auto& k : skull) {
        const float up = std::max(0.f, k[0] - 2.2f) / .15f;
        s.push_back({{k[1], 0, k[0] + cut.thick * up}, k[2] + cut.thick, k[3] + cut.thick, kHair, kHead, kHead, 0, k[0] < 2.1f ? .8f : 1.f});
      }
      b.tube(s, 10);
      for (size_t i = static_cast<size_t>(base); i < body.vertices.size(); ++i) {
        BodyVertex& v = body.vertices[i];
        const int corner = (static_cast<int>(i) - base) % corners;
        const float forward = std::cos(2 * kPi * static_cast<float>(corner) / static_cast<float>(corners));  // 1 in front, -1 behind
        const float edge = forward > .5f ? cut.front : forward > -.2f ? (cut.front * .4f + 2.13f * .6f) : cut.back;
        if (v.at[2] < edge) v.at[0] = v.at[0] * .55f, v.at[1] *= .55f, v.at[2] = std::max(v.at[2], 2.05f);
      }
      body.hair[detail][style] = b.since(first);
    }
  }
  return body;
}

namespace {

bool lies(Act act) { return act == Act::Slide || act == Act::Fall || act == Act::Dive; }

// How the body leans and where it is, then the feet (forwards, sideways, height, tip) and hands (forwards, sideways,
// height), right and left. Only numbers, so that two of them can be mixed.
struct Stance {
  float pitch, roll, lift, twist, nod, foot_f[2], foot_l[2], foot_z[2], toe[2], hand_f[2], hand_l[2], hand_z[2];
};

Stance mix(const Stance& a, const Stance& b, float k) {
  constexpr size_t kCount = sizeof(Stance) / sizeof(float);
  float x[kCount], y[kCount];
  std::memcpy(x, &a, sizeof a), std::memcpy(y, &b, sizeof b);
  for (size_t i = 0; i < kCount; ++i) x[i] += (y[i] - x[i]) * k;
  Stance out;
  std::memcpy(&out, x, sizeof out);
  return out;
}

// One foot while running: how far in front of the hips, how high above standing, and how far the toes point down.
struct Step {
  float forward, up, tip;
};

Step stepping(float phase, float fast) {
  // On the ground the foot stays where it is: the body passes over it by as much as sim.cpp moves it for each radian.
  constexpr float kPerRadian = 1 / 1.75f, kGrounded = 1.6f, kReach = kPerRadian * kGrounded / 2;
  float at = std::fmod(phase - (kPi - kGrounded / 2), 2 * kPi);
  if (at < 0) at += 2 * kPi;
  constexpr float kPush = .72f, kHeel = .1f;  // toes down and heel up when it leaves the ground
  if (at < kGrounded) {
    const float k = at / kGrounded, off = ease((k - .45f) / .55f), land = 1 - ease(k / .25f);
    return {kReach - kPerRadian * at, kHeel * off, kPush * off - .16f * land};
  }
  // Then it swings back up, passes under the hips with the knee bent, and reaches forward.
  constexpr float kAir = 2 * kPi - kGrounded;
  const float k = (at - kGrounded) / kAir, l = 1 - k, swing = .62f * kAir * kPerRadian;
  const float forward = kReach * (k * k * (3 - 2 * k) * 2 - 1) - swing * (k * l * l - k * k * l);
  const float bump = std::pow(k, 1.2f) * std::pow(l, 1.7f) / .1399f;  // 1 at the highest
  return {forward, (.34f + .26f * fast) * bump + kHeel * l * l * (1 + 2 * k), (kPush + .35f * k) * (1 - ease(k / .8f)) - .16f * ease((k - .6f) / .4f)};
}

// Of a player who has been doing `act` for `t` seconds
Stance stance(const Player& p, Act act, float t, int index, float time) {
  const bool keeper = is_keeper(index);
  const float speed = len(p.v), go = std::min(1.f, speed / 4.5f), fast = std::clamp((speed - 4.5f) / 3, 0.f, 1.f), n = static_cast<float>(index);
  const float breath = std::sin(time * 2.4f + n);
  Stance out{};
  auto& [pitch, roll, lift, twist, nod, foot_f, foot_l, foot_z, toe, hand_f, hand_l, hand_z] = out;
  pitch = (.13f + .1f * fast) * go;
  roll = .24f * go * std::clamp(p.turn / 9, -1.f, 1.f);  // into the bend
  const float beat = std::sin(p.stride);
  lift = -.02f - go * (.075f - (.05f + .02f * fast) * beat * beat);  // lowest over the standing foot, highest in the air
  twist = -(.24f + .08f * fast) * go * beat;
  foot_l[0] = foot_l[1] = .13f - .03f * go;
  for (int i = 0; i < 2; ++i) {
    const float phase = p.stride + (i ? 0 : kPi), s = std::sin(phase);
    const Step step = stepping(phase, fast);
    foot_f[i] = step.forward * go + (1 - go) * (i ? .07f : -.07f) - .03f * go;
    foot_z[i] = kAnkleZ + go * step.up;
    toe[i] = go * step.tip;
    // The arms swing against the legs: forwards up to the chest and inwards, backwards down to the hip.
    hand_f[i] = go * (.16f - (.28f + .08f * fast) * s) + (1 - go) * .1f;
    hand_l[i] = go * (.32f + .05f * s) + (1 - go) * .38f;
    hand_z[i] = go * (1.42f + .04f * fast - (.15f + .05f * fast) * s) + (1 - go) * (1.13f + .008f * breath);
  }
  const auto arms = [&](float f, float l, float z, float k) {
    for (int i = 0; i < 2; ++i) hand_f[i] += (f - hand_f[i]) * k, hand_l[i] += (l - hand_l[i]) * k, hand_z[i] += (z - hand_z[i]) * k;
  };
  if (p.wind > .01f) {  // swinging back for a pass or a shot
    const float k = p.wind * (1 - .55f * go);
    twist -= .4f * k;
    foot_f[0] -= .5f * k, foot_z[0] += .22f * k, toe[0] += .6f * k;
    hand_f[1] += .3f * k, hand_l[1] += .24f * k, hand_z[1] += .3f * k, hand_l[0] += .14f * k;
  }
  switch (act) {
    case Act::Run:
      if (keeper) {  // ready: knees bent, hands open
        arms(.34f, .5f, 1.35f, 1 - go);
        lift -= .1f * (1 - go), pitch += .22f * (1 - go);
        foot_l[0] = foot_l[1] = .13f + .1f * (1 - go);
      }
      break;
    case Act::Kick: {  // it starts at the ball, which leaves at once
      const float k = std::clamp(t / .24f, 0.f, 1.f), swing = -.3f + 1.2f * ease(k * 2);
      foot_f[0] = swing * (k < .7f ? 1.f : 1 - (k - .7f) * 1.6f);
      foot_z[0] = kAnkleZ + .5f * swing * swing * (1 - .5f * k);
      toe[0] = swing < 0 ? .8f : .35f;
      foot_f[1] = -.02f - .12f * k, foot_z[1] = kAnkleZ, toe[1] = .3f * k;
      hand_f[1] = .5f - .5f * k, hand_f[0] = -.3f + .4f * k;
      hand_l[0] = hand_l[1] = .6f, hand_z[0] = 1.4f, hand_z[1] = 1.55f;
      pitch = -.12f + .2f * ease(k), roll = 0, twist = .35f * (ease(k * 2) - .4f);
      lift = -.05f;
      break;
    }
    case Act::Volley: {  // the leg goes up to the ball, the body leans away from it
      const float k = ease(t / .13f), down = ease((t - .16f) / .18f);
      foot_f[0] = (.35f + .4f * k) * (1 - down), foot_z[0] = kAnkleZ + (.62f + .22f * k) * (1 - down);
      foot_l[0] = .2f, toe[0] = .3f * (1 - down);
      foot_f[1] = -.05f, foot_z[1] = kAnkleZ, toe[1] = 0;
      hand_f[0] = -.25f, hand_f[1] = .35f, hand_l[0] = hand_l[1] = .68f, hand_z[0] = 1.45f, hand_z[1] = 1.7f;
      pitch = -.38f * (1 - down), roll = .12f * (1 - down), twist = .3f * (k - .5f) * (1 - down);
      break;
    }
    case Act::Header: {  // met at the top of the jump: the body snaps forwards, then he lands
      const float air = std::cos(kPi / 2 * std::clamp(t / .34f, 0.f, 1.f)), snap = ease(t / .1f);
      lift = .42f * air - .06f * (1 - air);
      pitch = (-.28f + .62f * snap) * (.25f + .75f * air), roll = 0, twist = 0;
      nod = (-.25f + .7f * snap) * air;
      foot_f[0] = -.42f * air, foot_f[1] = -.16f * air, foot_z[0] = kAnkleZ + .26f * air, foot_z[1] = kAnkleZ + .06f * air;
      toe[0] = toe[1] = .8f * air;
      arms(.28f, .58f, 1.72f, .4f + .6f * air);
      break;
    }
    case Act::Toss: {
      const float k = ease(t / .14f);
      pitch = -.12f + .34f * k * (1 - ease((t - .16f) / .14f));
      arms(.1f + .58f * k, .15f + .08f * k, 2.72f - .85f * k, 1 - ease((t - .16f) / .14f));
      break;
    }
    case Act::Touch: {  // side 1: with the chest, 0: with the inside of the foot
      const float k = 1 - ease((t - .08f) / .16f);
      if (p.side > 0) {
        pitch -= .42f * k, nod = .35f * k;
        arms(-.05f, .66f, 1.55f, k);
      } else {
        foot_f[0] += (.42f - foot_f[0]) * k, foot_z[0] += (kAnkleZ + .14f - foot_z[0]) * k, toe[0] += (-.35f - toe[0]) * k;
        hand_l[0] += .16f * k, hand_l[1] += .16f * k;
        nod = .22f * k;
      }
      break;
    }
    case Act::Slide: {
      const float down = ease(t / .12f) * (1 - ease((t - .62f) / .3f));
      pitch = -1.05f * down, lift = -.78f * down;
      foot_f[0] = foot_f[0] * (1 - down) + .55f * down, foot_z[0] = foot_z[0] * (1 - down) + .28f * down;
      foot_f[1] = foot_f[1] * (1 - down) + .12f * down, foot_z[1] = foot_z[1] * (1 - down) + .42f * down;
      toe[0] = toe[1] = -.3f * down;
      arms(-.42f, .5f, 1.3f, down);
      nod = -.6f * down;
      break;
    }
    case Act::Fall: {
      const float down = ease(t / .25f) * (1 - ease((t - .8f) / .3f));
      pitch = 1.45f * down, lift = -.95f * down;
      arms(.4f, .42f, 2.1f, down);
      foot_f[0] = -.1f, foot_f[1] = .15f, foot_z[1] = kAnkleZ + .3f * down * std::fabs(std::sin(t * 9));
      nod = .5f * down;
      break;
    }
    case Act::Dive: {
      const float down = ease(t / .18f) * (1 - ease((t - .95f) / .3f));
      const float towards = p.side * (std::cos(p.face) >= 0 ? 1.f : -1.f);
      roll = 1.38f * towards * down;
      lift = -.88f * down + .75f * std::sin(kPi * std::clamp(t / .55f, 0.f, 1.f));
      arms(.2f, .16f, 2.7f, down);
      foot_f[0] = -.15f, foot_f[1] = .2f, foot_z[1] = kAnkleZ + .3f * down;
      break;
    }
    case Act::Hold:
      arms(.46f, .17f, 1.27f, 1);
      break;
    case Act::Throw:
      arms(.1f, .15f, 2.72f, 1);
      pitch = -.12f;
      break;
    case Act::Cheer: {
      const float hop = std::fabs(std::sin(time * 5.5f + n * 1.3f));
      lift += .3f * hop * (1 - .6f * go);
      arms(.1f + .12f * std::sin(time * 9 + n), .5f, 2.5f, 1);
      nod = -.15f;
      break;
    }
    case Act::Sad:  // hands on the hips, looking down
      pitch += .1f, nod = .45f;
      arms(.03f, .27f, 1.3f, 1 - go);
      break;
  }
  return out;
}

}  // namespace

Bones pose(const Player& p, int index, float time) {
  Stance now = stance(p, p.act, p.t, index, time);
  bool lying = lies(p.act);
  // Out of one move into the next; getting up from the ground takes longer, a kick must be there at once.
  const float over = lies(p.from) && !lying ? .32f : p.act == Act::Kick || p.act == Act::Volley || p.act == Act::Header ? .06f : .14f;
  if (p.act != p.from && p.t < over) {
    now = mix(stance(p, p.from, p.from_t, index, time), now, ease(p.t / over));
    lying = lying || lies(p.from);
  }
  const auto& [pitch, roll, lift, twist, nod, foot_f, foot_l, foot_z, toe, hand_f, hand_l, hand_z] = now;
  const float down = lying ? std::min(1.f, 2.5f * (std::fabs(pitch) + std::fabs(roll))) : 0;  // the feet have left the ground

  const float cs = std::cos(p.face), sn = std::sin(p.face);
  const V3 forward{cs, sn, 0}, left{-sn, cs, 0}, up{0, 0, 1};
  const auto ground = [&](float f, float l, float z) { return V3{p.p.x, p.p.y, 0} + forward * f + left * l + up * z; };
  const float cp = std::cos(pitch), sp = std::sin(pitch), cr = std::cos(roll), sr = std::sin(roll);
  const auto lean = [&](V3 v) {  // a direction of the body when it leans
    const float f = v.x * cp + v.z * sp, z = -v.x * sp + v.z * cp;
    return forward * f + left * (v.y * cr + z * sr) + up * (-v.y * sr + z * cr);
  };
  const V3 hips = ground(0, 0, kHipZ + lift);
  const auto body = [&](float f, float l, float z) { return hips + lean({f, l, z - kHipZ}); };

  Frame bones[kBones];
  // The legs stay under the body when it only leans.
  const V3 pf = lying ? lean({1, 0, 0}) : forward, pl = lying ? lean({0, 1, 0}) : left, pu = lying ? lean({0, 0, 1}) : up;
  const float sway = lying ? 0 : -.5f * twist;
  const V3 side = pl * std::cos(sway) - pf * std::sin(sway), front = pf * std::cos(sway) + pl * std::sin(sway);
  bones[kPelvis] = {front, side, pu, hips};
  const V3 cu = lean({0, 0, 1}), cl = lean({-std::sin(twist), std::cos(twist), 0}), cf = lean({std::cos(twist), std::sin(twist), 0});
  bones[kChest] = {cf, cl, cu, body(0, 0, kWaistZ)};
  const V3 waist = bones[kChest].at;
  const auto chest = [&](V3 at) { return waist + cf * at.x + cl * at.y + cu * (at.z - kWaistZ); };
  {
    // The head looks ahead even when the body leans.
    const float level = lying ? nod : nod - pitch * .8f;
    const V3 hf = lean({std::cos(level), 0, -std::sin(level)}), hl = lean({0, 1, 0});
    bones[kHead] = {hf, hl, cross(hf, hl), chest({0, 0, kNeckZ})};
  }
  for (int i = 0; i < 2; ++i) {
    const float s = i ? 1.f : -1.f;
    const V3 hip = hips + side * (kHipY * s);
    const V3 stands = ground(foot_f[i], foot_l[i] * s, foot_z[i] + std::max(0.f, lift));
    V3 ankle = stands + (body(foot_f[i], foot_l[i] * s, foot_z[i]) - stands) * down;
    const V3 knee = bend(hip, ankle, kThigh, kShin, front + side * (.12f * s));
    bones[kThighR + i] = along(hip, hip - knee, side);
    bones[kShinR + i] = along(knee, knee - ankle, side);
    // The sole follows the shin a little and turns with the step.
    const float t = toe[i], c = std::cos(t), q = std::sin(t);
    const V3 tip = lying ? norm(front + (knee - ankle) * -.2f) : front;
    const V3 sole = lying ? norm(cross(tip, side)) : pu;
    bones[kFootR + i] = {tip * c - sole * q, side, sole * c + tip * q, ankle};

    const V3 shoulder = chest(kJoints[kUpperArmR + i]);
    V3 wrist = body(hand_f[i], hand_l[i] * s, hand_z[i]);
    // Elbows point back and out; above the head only out.
    const float high = std::clamp((hand_z[i] - 1.7f) / .5f, 0.f, 1.f);
    const V3 elbow = bend(shoulder, wrist, kUpper, kFore, cf * (-1 + .9f * high) + cl * (s * (.45f + .6f * high)) - cu * .3f);
    bones[kUpperArmR + i] = along(shoulder, shoulder - elbow, cl + cf * .05f);
    bones[kLowerArmR + i] = along(elbow, elbow - wrist, cl + cf * .05f);
  }
  Bones out;
  for (int i = 0; i < kBones; ++i) {
    const Frame& f = bones[i];
    const V3 j = kJoints[i], shift = f.at - (f.x * j.x + f.y * j.y + f.z * j.z);
    const float rows[12] = {f.x.x, f.y.x, f.z.x, shift.x, f.x.y, f.y.y, f.z.y, shift.y, f.x.z, f.y.z, f.z.z, shift.z};
    std::copy(rows, rows + 12, out.rows + i * 12);
  }
  return out;
}

}  // namespace ze
