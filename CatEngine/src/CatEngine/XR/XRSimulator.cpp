#include "cepch.h" // IWYU pragma: keep

#include "CatEngine/XR/XRInternal.h"

#include "CatEngine/Core/Input.h"
#include "CatEngine/Core/KeyCodes.h"
#include "CatEngine/Core/MouseCodes.h"
#include "CatEngine/Scene/Components/XR/XRComponents.h"

#include <algorithm>

// ---------------------------------------------------------------------------------------------
// The simulator: XR without a headset. With the XR Rig's Simulator set (to When No Headset or
// Always), the keyboard and mouse drive it:
//   hold the right mouse button + move   look around
//   left mouse button                    the right trigger (Shift: the left)
//   G / F                                the right / left grip
//   WASD                                 the left thumbstick (walking)
//   arrow keys                           the right thumbstick (turning, teleport up)
//   1 / 2                                the right controller's primary / secondary button
//   Tab                                  menu
//   P / T                                the right index off the trigger (pointing) / thumb off
//                                        the stick (thumbs up with the grip); Shift: the left's
//   H                                    tracked hands instead of controllers: the left mouse
//                                        button pinches (Shift: the left hand), G / F make a fist
// Scripts (and tests) can drive it too (XRSimulator in the script core): anything they set wins
// over the keyboard until they release it.
// ---------------------------------------------------------------------------------------------

namespace CatEngine::XRDetail {

void Simulate(const XRRigComponent &rig, bool headsetConnecting) {
  State &st = Get();
  st.Simulated = true;
  st.Running = false;
  st.Focused = true;
  if (!headsetConnecting) { // (while a headset is getting ready, its name stays)
    st.SystemName = "Simulator";
    st.Persistence = XRPersistence::RoomSpace; // (the rig's space stands for the room)
  }
  const Overrides &o = st.Override;

  // The head: looked around with the right mouse button held.
  if (Input::IsMouseButtonPressed(MouseCode::ButtonRight)) {
    const auto [dx, dy] = Input::GetMouseDelta();
    st.SimYaw -= dx * 0.004f;
    st.SimPitch = std::clamp(st.SimPitch - dy * 0.004f, -1.4f, 1.4f);
  }
  const glm::quat yaw = glm::angleAxis(st.SimYaw, glm::vec3(0, 1, 0));
  const glm::quat look = yaw * glm::angleAxis(st.SimPitch, glm::vec3(1, 0, 0));
  const glm::vec3 head(0.0f, rig.SimulatedHeight, 0.0f);
  st.Head = o.Active && o.Head.Valid ? o.Head : MakeXRPose(head, look);

  const bool shift = Input::IsKeyPressed(KeyCode::LeftShift);
  for (int h = 0; h < 2; ++h) {
    HandState &hand = st.Hands[h];
    hand.Source = XRInputSource::Simulated;
    hand.Tracked = false;
    hand.Profile = "simulator";
    // Held out in front, either side, pointing where the head looks.
    const glm::vec3 grip = st.Head.Position + yaw * glm::vec3(h == 0 ? -0.2f : 0.2f, -0.35f, -0.35f);
    hand.Grip = o.Active && o.Grip[h].Valid ? o.Grip[h] : MakeXRPose(grip, look);
    hand.Aim = o.Active && o.Aim[h].Valid ? o.Aim[h] : hand.Grip;

    const bool rightHand = h == 1;
    const bool triggerKey = Input::IsMouseButtonPressed(MouseCode::ButtonLeft) && (rightHand != shift);
    hand.Trigger = o.Active ? o.Trigger[h] : (triggerKey ? 1.0f : 0.0f);
    hand.Squeeze = o.Active ? o.Squeeze[h] : (Input::IsKeyPressed(rightHand ? KeyCode::G : KeyCode::F) ? 1.0f : 0.0f);
    glm::vec2 stick(0.0f);
    auto axis = [](KeyCode plus, KeyCode minus) {
      return (Input::IsKeyPressed(plus) ? 1.0f : 0.0f) - (Input::IsKeyPressed(minus) ? 1.0f : 0.0f);
    };
    if (!rightHand)
      stick = {axis(KeyCode::D, KeyCode::A), axis(KeyCode::W, KeyCode::S)};
    else
      stick = {axis(KeyCode::Right, KeyCode::Left), axis(KeyCode::Up, KeyCode::Down)};
    hand.Stick = o.Active ? o.Stick[h] : stick;
    if (o.Active) {
      for (int b = 0; b < 4; ++b)
        hand.Buttons[b] = o.Buttons[h][b];
    } else {
      hand.Buttons[(int)XRButton::Primary] = rightHand && Input::IsKeyPressed(KeyCode::D1);
      hand.Buttons[(int)XRButton::Secondary] = rightHand && Input::IsKeyPressed(KeyCode::D2);
      hand.Buttons[(int)XRButton::Menu] = !rightHand && Input::IsKeyPressed(KeyCode::Tab);
      hand.Buttons[(int)XRButton::ThumbstickClick] = false;
    }
    Threshold(hand.Buttons[(int)XRButton::Trigger], hand.Trigger);
    Threshold(hand.Buttons[(int)XRButton::Grip], hand.Squeeze);
    // Fingers resting on the controller, unless P lifts the index off the trigger (pointing) or
    // T the thumb off the stick (Shift: the left hand's).
    if (o.Active) {
      hand.Touches = o.Touches[h];
    } else {
      hand.Touches = {};
      hand.Touches[(int)XRTouch::Trigger] = !(Input::IsKeyPressed(KeyCode::P) && rightHand != shift);
      hand.Touches[(int)XRTouch::Thumbstick] = !(Input::IsKeyPressed(KeyCode::T) && rightHand != shift);
    }

    // Simulated tracked hands (H, or a script's): joints from finger curls, as a real hand's. The
    // trigger's button pinches and the grip's makes a fist, so pointing at UI and grabbing work the
    // same as with real hands.
    const bool tracked = o.Active ? o.HandTracked[h] : st.SimHands;
    hand.Tracked = tracked;
    if (tracked) {
      std::array<float, 5> curls = o.Active ? o.Curls[h] : std::array<float, 5>{0.1f, 0.0f, 0.0f, 0.0f, 0.0f};
      float pinch = o.Active ? o.Pinch[h] : 0.0f;
      const XRFinger pinchFinger = o.Active ? o.PinchFinger[h] : XRFinger::Index;
      if (!o.Active && hand.Squeeze > 0.5f)
        curls = {0.6f, 1.0f, 1.0f, 1.0f, 1.0f};
      else if (!o.Active && hand.Trigger > 0.5f)
        pinch = 1.0f;
      SynthesizeJoints(hand, h, PalmFromGrip(hand.Grip, h), curls, pinch, pinchFinger);
      hand.Source = XRInputSource::HandTracking;
    }
  }
  if (Input::IsKeyPressed(KeyCode::H) && !st.SimHandsKeyHeld)
    st.SimHands = !st.SimHands;
  st.SimHandsKeyHeld = Input::IsKeyPressed(KeyCode::H);
}

} // namespace CatEngine::XRDetail
