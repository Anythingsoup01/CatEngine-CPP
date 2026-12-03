#pragma once

#include "CatEngine/Scene/Components/UI/UITypes.h"
#include "CatEngine/Scene/Components/UI/EventListenerComponent.h"
#include "CatEngine/Scene/Components/UI/InputTextComponent.h"

#include <cmath>
#include <unordered_set>

namespace CatEngine {

class Scene;
class Entity;

class EventSystem {
public:
  EventSystem() = default;

  // Don't explicitly free it
  ~EventSystem() { m_Context = nullptr; }

  void SetInput(const UIInputFrame &frame) { m_Frame = frame; }
  // A pointer that's a ray in the world (a VR controller's laser, a crosshair) instead of the mouse,
  // for the next update only: set it every frame it points. It hits world-space canvases; `down` is
  // its button (the left mouse button's part).
  void SetRay(const glm::vec3 &origin, const glm::vec3 &direction, bool down, float maxDistance);
  struct RayHit {
    bool Hit = false;
    UUID Entity = 0;
    glm::vec3 Point{0.0f};
    float Distance = 0.0f;
  };
  const RayHit &GetRayHit() const { return m_RayHit; } // (the last update's)
  // What a ray meets on the world-space canvases now (the last layout), touching nothing.
  RayHit CastRay(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance);
  // viewOrigin/layoutSize map the framebuffer pointer into canvas space.
  void Update(float dt, glm::vec2 viewOrigin, glm::vec2 layoutSize, const EventSystemComponent &settings);
  void Reset();

  bool IsPointerOverUI() const { return m_RawHit != 0; }
  // Where the pointer (the mouse, or a ray) is in a UI element's canvas: canvas pixels, Y up.
  // False when there's no pointer (off the game view, no ray).
  bool GetPointerOn(UUID uiEntity, glm::vec2 &canvasPoint) const {
    if (!m_PointerInside || !m_Context)
      return false;
    canvasPoint = PointerFor(uiEntity);
    return true;
  }
  bool IsRayPointer() const { return m_RayMode; } // (the last update's pointer was a ray)
  UUID GetRawHit() const { return m_RawHit; }
  UUID GetSelected() const { return m_Selected; }
  void SetSelected(UUID id);
  bool IsHovered(UUID id) const; // entity is the hit or one of its ancestors
  bool IsPressed(UUID id) const; // left button held, pressed on this entity or a descendant

  // The dropdown whose option list is open (0 = none) and the option under the pointer or
  // keyboard cursor (-1 = none). Runtime-only; read by Scene to draw the list.
  UUID GetOpenDropdown() const { return m_OpenDropdown; }
  int GetDropdownHover() const { return m_DropdownHover; }
  void OpenDropdown(UUID id);
  void CloseDropdown();

  // The Input Text being typed into (0: none). Begin: from scripts too (selecting all of it, or
  // the caret at the end). End: submit runs its OnSubmit; cancel puts back the text it had.
  UUID GetEditingInput() const { return m_EditingInput; }
  void BeginInputEdit(UUID id, bool selectAll);
  void EndInputEdit(bool submit, bool cancel = false);
  // UI that types into the Input Text being edited (an on-screen keyboard): a press on it, or on
  // anything under it, neither ends the typing nor changes the selection. Kept while playing.
  void SetOnScreenKeyboard(UUID root, bool isKeyboard) {
    if (isKeyboard)
      m_Keyboards.insert(root);
    else
      m_Keyboards.erase(root);
  }
  bool IsCaretShown() const { return std::fmod(m_Time - m_EditTime, 1.0f) < 0.55f; } // (blinking)

  void SetContext(Scene *context) { m_Context = context; }
  // The scene it's working for (set each frame by the playing scene's update; nullptr once that
  // scene stops: a pointer to a stopped scene would be to freed memory).
  Scene *GetContext() const { return m_Context; }

  static EventSystem &Get() { static EventSystem s_System; return s_System; }

private:
  struct ButtonState {
    bool Down = false, Ignored = false, Dragging = false;
    UUID PressTarget = 0, ClickTarget = 0, DragTarget = 0;
    glm::vec2 PressPos{0.0f}, LastPos{0.0f};
    UUID LastClickTarget = 0;
    float LastClickTime = -1.0f;
    glm::vec2 LastClickPos{0.0f};
    int ClickCount = 0;
  };
private:

  UUID FirstNavigationTarget();
  UUID Raycast(const glm::vec2 &p);
  // The pointer in the canvas space of `uiEntity` (world-space canvases unproject it).
  glm::vec2 PointerFor(UUID uiEntity) const;
  bool IsRaycastTarget(Entity e);
  bool CanInteract(Entity e);
  void BuildChain(UUID leaf, std::vector<UUID> &out); // leaf -> root, laid-out entities only
  UUID FindHandler(UUID from, uint32_t eventBits);     // bubbles up
  UUID FindSelectable(UUID from);
  bool Send(UIEventType type, UUID target, int button = 0, glm::vec2 delta = {0.0f, 0.0f},
            int clickCount = 0, UINavDirection dir = UINavDirection::None);

  // Built-in controls react before scripts see the event. True = the event was consumed
  // (only meaningful for Move, where it stops navigation).
  bool HandleBuiltin(Entity e, const UIEvent &ev);
  bool SliderFromPointer(Entity e);
  bool SliderStep(Entity e, UINavDirection dir);
  void ChooseDropdownOption(Entity e, int index);
  // Bubbles a ValueChanged / OptionSelected from the control to the first script handling it.
  void Notify(Entity source, UIEventType type, float value, int index);
  bool ProcessDropdownPointer(int b, bool pressedNow, bool releasedNow, bool inside);
  // The keys typed into the Input Text being edited (each frame it is).
  void ProcessInputTyping();
  void InputTextChanged(Entity e); // OnValueChanged, as its UpdateOn says
  void InvokeInputEvent(Entity e, UIInputTextEvent which);
  // Grid Layouts: the wheel scrolls the innermost one under the pointer that can move that way;
  // a press on a scrollbar drags it (a press on its track jumps there first).
  bool ScrollWheel(glm::vec2 wheel);
  bool ProcessScrollbarPointer(int b, bool pressedNow, bool releasedNow, bool inside);
  void ScrollbarTo(UUID grid, int axis, glm::vec2 pointer);

  void Validate();
  void UpdateHover();
  void ProcessButton(int b, bool down, bool inside, const glm::vec2 &pos);
  void ProcessNavigation(const UIInputFrame &f);
  std::vector<UUID> CollectNavigable();
  UUID FindNavigationTarget(UUID from, UINavDirection dir);
  UUID FindTabTarget(UUID from, bool forward);

  bool HandlesEvent(Entity e, uint32_t eventBits);
private:
  Scene *m_Context = nullptr;
  UIInputFrame m_Frame;
  EventSystemComponent m_Settings; // copy of the active component's settings
  glm::vec2 m_Pointer{0.0f};
  bool m_PointerInside = false;
  bool m_RayPending = false, m_RayMode = false, m_RayDown = false;
  glm::vec3 m_RayOrigin{0.0f}, m_RayDirection{0.0f, 0.0f, -1.0f};
  float m_RayMax = 20.0f;
  RayHit m_RayHit;
  UUID RaycastRay(); // (ray mode's Raycast)
  UUID m_RawHit = 0, m_Selected = 0;
  std::vector<UUID> m_HoverChain, m_PressChain;
  std::array<ButtonState, 3> m_Btn;
  float m_Time = 0.0f;

  UUID m_OpenDropdown = 0;
  UUID m_ScrollbarGrid = 0; // the scrollbar being dragged
  int m_ScrollbarAxis = 0;
  float m_ScrollbarGrab = 0.0f; // pointer to the thumb's leading edge (left / top)
  int m_DropdownHover = -1;
  int m_DropdownPressItem = -2; // option pressed on (-1 = list background), -2 = no press in the list

  UUID m_EditingInput = 0;
  std::unordered_set<UUID> m_Keyboards; // (SetOnScreenKeyboard)
  std::string m_EditStartText; // (Escape puts it back)
  bool m_EditChanged = false;  // since the last OnValueChanged (Update On: Return)
  float m_EditTime = 0.0f;     // when the caret last moved (it shows, solid, then blinks)
};

} // namespace CatEngine
