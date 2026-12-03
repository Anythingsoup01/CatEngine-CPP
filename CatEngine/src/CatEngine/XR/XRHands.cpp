#include "cepch.h" // IWYU pragma: keep

#include "CatEngine/XR/XRInternal.h"

#include <algorithm>
#include <cmath>

namespace CatEngine::XRDetail {

namespace {
// Where the palm joint is from the grip (palm space, metres): what's held sits against the palm
// (+Y, the back of the hand, is away from it), across the bases of the fingers (+Z, toward the
// wrist).
const glm::vec3 kPalmFromGrip(0.0f, 0.03f, 0.03f);
// The turn from a grip to the palm joint. OpenXR's grip: -Z runs through the fist (the axis the
// fingers close around), +X is the right hand's back (the left's palm). The palm joint: -Z along
// the fingers, +Y the back of the hand. So the fingers run across the grip's axis (toward its
// -Y) and close around it; the fist's axis runs from the little finger to the index.
glm::quat PalmTurn(int h) {
  const float s = h == 1 ? 1.0f : -1.0f;
  // (the palm's axes, as grip-space columns: X, Y, Z)
  return glm::quat_cast(glm::mat3(glm::vec3(0, 0, s), glm::vec3(s, 0, 0), glm::vec3(0, 1, 0)));
}
} // namespace

XRPose GripFromPalm(const XRPose &palm, int h) {
  const glm::quat q = palm.Rotation * glm::inverse(PalmTurn(h));
  return MakeXRPose(palm.Position - palm.Rotation * kPalmFromGrip, q, palm.Valid);
}

XRPose PalmFromGrip(const XRPose &grip, int h) {
  const glm::quat q = grip.Rotation * PalmTurn(h);
  return MakeXRPose(grip.Position + q * kPalmFromGrip, q, grip.Valid);
}

// OpenXR's conventions: each joint's -Z along its bone toward the fingertip, +Y the back of the hand.
void SynthesizeJoints(HandState &hand, int h, const XRPose &palm, const std::array<float, 5> &curls, float pinch,
                      XRFinger pinchFinger, float thumbUp) {
  const glm::vec3 p = palm.Position;
  const glm::quat q = palm.Rotation;
  const float sx = h == 1 ? -1.0f : 1.0f; // (the thumb's side: left on a right hand, palm down)
  auto put = [&](XRHandJoint j, const glm::vec3 &local, const glm::vec3 &dir, float radius) {
    const glm::quat look = glm::quatLookAt(glm::normalize(q * dir), q * glm::vec3(0, 1, 0));
    hand.Joints[(int)j] = MakeXRPose(p + q * local, look, palm.Valid);
    hand.Radii[(int)j] = radius;
  };
  put(XRHandJoint::Palm, {0, 0, 0}, {0, 0, -1}, 0.02f);
  put(XRHandJoint::Wrist, {0, 0, 0.07f}, {0, 0, -1}, 0.02f);
  // Index to little: a bend at each of the three knuckles.
  const float x[4] = {0.026f, 0.008f, -0.009f, -0.025f};
  const float lengths[4][3] = {{0.040f, 0.025f, 0.020f}, {0.045f, 0.028f, 0.021f}, {0.042f, 0.026f, 0.020f}, {0.033f, 0.020f, 0.018f}};
  const float bends[3] = {glm::radians(90.0f), glm::radians(100.0f), glm::radians(70.0f)};
  for (int f = 0; f < 4; ++f) {
    const int base = (int)XRHandJoint::IndexMetacarpal + f * 5;
    const float curl = std::clamp(curls[f + 1], 0.0f, 1.0f);
    glm::vec3 at(sx * x[f], 0.0f, f == 3 ? -0.03f : -0.035f), dir(0, 0, -1);
    put((XRHandJoint)base, {sx * x[f], 0.0f, 0.04f}, {0, 0, -1}, 0.011f);
    for (int k = 0; k < 4; ++k) { // proximal, intermediate, distal, tip
      if (k < 3)
        dir = glm::angleAxis(-bends[k] * curl, glm::vec3(1, 0, 0)) * dir; // (toward the palm)
      put((XRHandJoint)(base + 1 + k), at, dir, 0.009f - k * 0.0012f);
      if (k < 3)
        at += dir * lengths[f][k];
    }
  }
  // The thumb: out and forward from the palm's side, curling across it; or lifted, straight out
  // along the fist's axis (a thumbs-up when the fingers are closed).
  const float up = std::clamp(thumbUp, 0.0f, 1.0f);
  const float thumb = std::clamp(curls[0], 0.0f, 1.0f) * (1.0f - up);
  glm::vec3 at(sx * 0.022f, -0.01f, 0.03f);
  glm::vec3 dir = glm::normalize(glm::mix(glm::vec3(sx * 0.75f, -0.2f, -0.65f), glm::vec3(sx * 0.9f, 0.3f, -0.15f), up));
  const float thumbLengths[3] = {0.035f, 0.032f, 0.025f}, thumbBends[3] = {glm::radians(20.0f), glm::radians(50.0f), glm::radians(70.0f)};
  for (int k = 0; k < 4; ++k) { // metacarpal, proximal, distal, tip
    if (k < 3)
      dir = glm::angleAxis(sx * thumbBends[k] * thumb, glm::vec3(0, 1, 0)) * dir;
    put((XRHandJoint)((int)XRHandJoint::ThumbMetacarpal + k), at, dir, 0.011f - k * 0.0015f);
    if (k < 3)
      at += dir * thumbLengths[k];
  }
  // A pinch: the thumb's and the finger's last joints drawn to where their tips meet.
  if (pinch > 0.0f && pinchFinger != XRFinger::Thumb && pinchFinger != XRFinger::Count) {
    const int base = (int)XRHandJoint::IndexMetacarpal + ((int)pinchFinger - 1) * 5;
    auto pos = [&](int j) { return hand.Joints[j].Position; };
    const int thumbTip = (int)XRHandJoint::ThumbTip, fingerTip = base + 4;
    const glm::vec3 meet = (pos(thumbTip) + pos(fingerTip)) * 0.5f;
    const glm::vec3 toThumb = meet - pos(thumbTip), toFinger = meet - pos(fingerTip);
    auto move = [&](int j, const glm::vec3 &by) { hand.Joints[j].Position = pos(j) + by; };
    const float w = std::clamp(pinch, 0.0f, 1.0f);
    move(thumbTip - 1, toThumb * 0.5f * w);
    move(thumbTip, toThumb * w);
    move(base + 2, toFinger * 0.25f * w);
    move(base + 3, toFinger * 0.6f * w);
    move(fingerTip, toFinger * w);
  }
  hand.HasJoints = true;
}

namespace {

// From the joints: how curled each finger is, how close the thumb is to each fingertip, and the
// hand's shape (a gesture changes once the new shape has held for a few frames).
void ReadFingers(HandState &hand) {
  auto at = [&](int j) { return hand.Joints[j].Position; };
  auto bend = [&](int a, int b, int c) {
    const glm::vec3 u = at(b) - at(a), v = at(c) - at(b);
    const float lu = glm::length(u), lv = glm::length(v);
    return lu > 1e-5f && lv > 1e-5f ? std::acos(std::clamp(glm::dot(u, v) / (lu * lv), -1.0f, 1.0f)) : 0.0f;
  };
  const int thumb = (int)XRHandJoint::ThumbMetacarpal;
  hand.Curl[0] = std::clamp((bend(thumb, thumb + 1, thumb + 2) + bend(thumb + 1, thumb + 2, thumb + 3)) / glm::radians(120.0f), 0.0f, 1.0f);
  for (int f = 0; f < 4; ++f) {
    const int base = (int)XRHandJoint::IndexMetacarpal + f * 5;
    const float total = bend(base, base + 1, base + 2) + bend(base + 1, base + 2, base + 3) + bend(base + 2, base + 3, base + 4);
    hand.Curl[f + 1] = std::clamp(total / glm::radians(260.0f), 0.0f, 1.0f);
    const float gap = glm::distance(at((int)XRHandJoint::ThumbTip), at(base + 4));
    hand.FingerPinch[f + 1] = std::clamp((0.05f - gap) / (0.05f - 0.015f), 0.0f, 1.0f);
  }
  hand.FingerPinch[0] = 0.0f;
  hand.Pinch = hand.FingerPinch[1];
  hand.PreviousPinchDown = hand.PinchDown;
  for (int f = 1; f < 5; ++f) // (held from 0.8 until it drops under 0.6: no flicker at the edge)
    hand.PinchDown[f] = hand.FingerPinch[f] > (hand.PinchDown[f] ? 0.6f : 0.8f);
  // (the least curled of the four: pointing or a peace sign isn't a grab)
  hand.Fist = std::min({hand.Curl[1], hand.Curl[2], hand.Curl[3], hand.Curl[4]});

  auto straight = [&](int f) { return hand.Curl[f] < 0.35f; };
  auto curled = [&](int f) { return hand.Curl[f] > 0.6f; };
  const bool fourCurled = curled(1) && curled(2) && curled(3) && curled(4);
  const glm::vec3 thumbDir = at(thumb + 3) - at(thumb + 1);
  const bool thumbUp = glm::length(thumbDir) > 1e-4f && glm::normalize(thumbDir).y > 0.6f;
  int pinched = 0; // (the closest fingertip the thumb is on)
  for (int f = 1; f < 5; ++f)
    if (hand.FingerPinch[f] > 0.8f && (pinched == 0 || hand.FingerPinch[f] > hand.FingerPinch[pinched]))
      pinched = f;
  XRGesture now = XRGesture::None;
  if (pinched == 1)
    now = straight(2) && straight(3) && straight(4) ? XRGesture::OK : XRGesture::Pinch;
  else if (pinched == 2)
    now = XRGesture::MiddlePinch;
  else if (pinched == 3)
    now = XRGesture::RingPinch;
  else if (pinched == 4)
    now = XRGesture::LittlePinch;
  else if (fourCurled)
    now = straight(0) && thumbUp ? XRGesture::ThumbsUp : XRGesture::Fist;
  else if (straight(1) && curled(2) && curled(3) && curled(4))
    now = straight(0) ? XRGesture::Gun : XRGesture::Point;
  else if (straight(1) && straight(2) && curled(3) && curled(4))
    now = XRGesture::Peace;
  else if (straight(1) && straight(2) && straight(3) && curled(4))
    now = XRGesture::Three;
  else if (straight(1) && curled(2) && curled(3) && straight(4))
    now = XRGesture::Horns;
  else if (straight(0) && curled(1) && curled(2) && curled(3) && straight(4))
    now = XRGesture::CallMe;
  else if (straight(1) && straight(2) && straight(3) && straight(4))
    now = straight(0) ? XRGesture::Open : curled(0) ? XRGesture::Four : XRGesture::None;
  hand.PreviousGesture = hand.Gesture;
  if (now == hand.Gesture) {
    hand.CandidateFrames = 0;
  } else if (now == hand.Candidate) {
    if (++hand.CandidateFrames >= 3)
      hand.Gesture = now, hand.CandidateFrames = 0;
  } else {
    hand.Candidate = now;
    hand.CandidateFrames = 1;
  }
}

// What a tracked hand does, as controller input: pinch as the trigger, a fist as the grip, the
// palm turned into a grip pose, a ray from the shoulder through the pinch as the aim.
void HandAsController(HandState &hand, int h) {
  const State &st = Get();
  auto at = [&](XRHandJoint j) { return hand.Joints[(int)j].Position; };
  hand.Grip = GripFromPalm(hand.Joints[(int)XRHandJoint::Palm], h); // (held as a controller would hold it)
  const glm::vec3 head = st.Head.Position;
  const glm::quat yaw = glm::angleAxis(glm::eulerAngles(st.Head.Rotation).y, glm::vec3(0, 1, 0));
  const glm::vec3 shoulder = head + yaw * glm::vec3(h == 0 ? -0.18f : 0.18f, -0.15f, 0.0f);
  const glm::vec3 through = (at(XRHandJoint::IndexProximal) + at(XRHandJoint::ThumbProximal)) * 0.5f;
  const glm::vec3 toward = through - shoulder;
  const glm::vec3 forward = glm::length(toward) > 1e-4f ? glm::normalize(toward) : glm::vec3(0, 0, -1);
  hand.Aim = MakeXRPose(through, glm::quatLookAt(forward, glm::vec3(0, 1, 0)), hand.Joints[(int)XRHandJoint::Palm].Valid);
  hand.Trigger = hand.Pinch;
  hand.Squeeze = hand.Fist;
  Threshold(hand.Buttons[(int)XRButton::Trigger], hand.Trigger);
  Threshold(hand.Buttons[(int)XRButton::Grip], hand.Squeeze);
}

} // namespace

void UpdateHands(bool modelsWithControllers) {
  State &st = Get();
  for (int h = 0; h < 2; ++h) {
    HandState &hand = st.Hands[h];
    hand.HasJoints = hand.Tracked;
    if (hand.Tracked) {
      ReadFingers(hand);
      if (hand.Source != XRInputSource::Controller) {
        hand.Source = XRInputSource::HandTracking;
        HandAsController(hand, h);
      }
    } else if (modelsWithControllers && hand.Grip.Valid &&
               (hand.Source == XRInputSource::Controller || hand.Source == XRInputSource::Simulated)) {
      // The fingers where the controller feels them. The index rests on the trigger (curled as far
      // as it's pulled) or, off it, points; the others close with the grip. The thumb rests on the
      // stick or a face button, or, off them, lifts (with the grip closed: a thumbs-up).
      const bool thumbDown = hand.Touches[(int)XRTouch::Thumbstick] || hand.Touches[(int)XRTouch::Primary] ||
                             hand.Touches[(int)XRTouch::Secondary] || hand.Buttons[(int)XRButton::Primary] ||
                             hand.Buttons[(int)XRButton::Secondary] || hand.Buttons[(int)XRButton::ThumbstickClick];
      const bool indexOn = hand.Touches[(int)XRTouch::Trigger] || hand.Trigger > 0.05f;
      const float index = indexOn ? std::max(hand.Trigger, 0.3f * hand.Squeeze + 0.15f) : 0.0f;
      SynthesizeJoints(hand, h, PalmFromGrip(hand.Grip, h), {thumbDown ? 0.7f : 0.15f, index, hand.Squeeze, hand.Squeeze, hand.Squeeze},
                       0.0f, XRFinger::Index, thumbDown ? 0.0f : hand.Squeeze);
      ReadFingers(hand);
    } else {
      hand.Gesture = hand.PreviousGesture = XRGesture::None;
      hand.PinchDown = hand.PreviousPinchDown = {};
    }
  }
}

} // namespace CatEngine::XRDetail
