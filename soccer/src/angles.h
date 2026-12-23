// sin() and friends for the rules. Two devices must compute the same match to the last bit, and the system's
// maths library may differ between them. Good to about 1e-5, plenty for running and kicking.
#pragma once

#include <cmath>

namespace zk {

inline float sine(float x) {
  constexpr float kTurn = 6.28318531f;
  x -= kTurn * std::floor(x / kTurn + .5f);              // -pi..pi
  if (x > 1.57079633f) x = 3.14159265f - x;              // -pi/2..pi/2
  else if (x < -1.57079633f) x = -3.14159265f - x;
  const float q = x * x;
  return x * (1 + q * (-1.6666657e-1f + q * (8.3330255e-3f + q * (-1.9807414e-4f + q * 2.6019031e-6f))));
}
inline float cosine(float x) { return sine(x + 1.57079633f); }

inline float angle_of(float y, float x) {  // atan2
  const float ax = std::fabs(x), ay = std::fabs(y), big = ax > ay ? ax : ay, small = ax > ay ? ay : ax;
  if (big <= 0) return 0;
  const float t = small / big, q = t * t;
  float a = t * (.99997726f + q * (-.33262347f + q * (.19354346f + q * (-.11643287f + q * (.05265332f - q * .01172120f)))));
  if (ay > ax) a = 1.57079633f - a;
  if (x < 0) a = 3.14159265f - a;
  return y < 0 ? -a : a;
}

}  // namespace zk
