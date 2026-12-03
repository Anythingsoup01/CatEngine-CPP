#pragma once

// The XR Rig's input bindings: which controller input drives which action, per controller type
// (an OpenXR "interaction profile").
//
// A project's own bindings are edited in Tools > XR Interaction Binds and kept in its settings
// (ProjectConfig::XR.Bindings); a project that never changed them uses Defaults(). The rig reads
// them when its session starts; the runtime may still let the player rebind (SteamVR does).

#include <string>
#include <vector>

namespace CatEngine::XRBindings {

// What an action reads (or, for Haptic, drives).
enum class Kind { Pose, Float, Bool, Vector2, Haptic };

struct Action {
  const char *Name;  // the OpenXR action name (the rig's own)
  const char *Label; // shown to people
  Kind Type;
};

// The rig's actions, in the order it makes them.
const std::vector<Action> &Actions();
const Action *FindAction(const std::string &name);

// Which hands a binding (or an input) is for.
enum class Hands { Both = 0, Left = 1, Right = 2 };
const char *HandsName(Hands h);

// One input on a controller: its path under /user/hand/<hand>/ and what it gives.
struct Input {
  const char *Path; // "input/trigger/value"
  Kind Type;        // Float for values, Bool for clicks and touches
  Hands On = Hands::Both;
};

struct Profile {
  const char *Path; // "/interaction_profiles/oculus/touch_controller"
  const char *Name; // "Oculus Touch (Quest, Rift)"
  std::vector<Input> Inputs;
};

// The controller types the rig suggests bindings for, and their inputs (from the OpenXR spec).
const std::vector<Profile> &Profiles();
// An input on a controller type (null: it has none by that path).
const Input *FindInput(const Profile &profile, const std::string &path);
// Can an input of this kind drive an action of that kind? (Runtimes turn values into clicks
// with a threshold, and clicks into 0 / 1.)
bool Fits(Kind action, Kind input);

// One binding: on this controller type, this input drives this action.
struct Binding {
  std::string Profile; // its path
  std::string Action;  // its name
  Hands On = Hands::Both;
  std::string Input; // "input/trigger/value"
};

// The rig's own bindings, for a project that hasn't changed them.
std::vector<Binding> Defaults();
// Kept as text, a binding a line: "<profile> <action> <Both|Left|Right> <input>".
std::string Serialize(const std::vector<Binding> &bindings);
std::vector<Binding> Parse(const std::string &text);
// The active project's bindings, or the defaults.
std::vector<Binding> Load();
// Into the active project's settings (saved with it).
void Save(const std::vector<Binding> &bindings);

} // namespace CatEngine::XRBindings
