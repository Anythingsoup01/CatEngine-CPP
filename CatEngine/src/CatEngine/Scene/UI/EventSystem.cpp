#include "cepch.h" // IWYU pragma: keep
#include "EventSystem.h"

#include "CatEngine/Core/Input.h"
#include "CatEngine/Scene/Components/Components.h" // IWYU pragma: keep
#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Scene.h"
#include "CatEngine/Scripting/ScriptEngine.h"
#include "UIEventInvoker.h"

namespace CatEngine {

constexpr uint32_t Bit(UIEventType t) { return 1u << (uint32_t)t; }
constexpr uint32_t kDragBits = Bit(UIEventType::BeginDrag) | Bit(UIEventType::Drag) | Bit(UIEventType::EndDrag);
constexpr uint32_t kAllBits = ~0u;

constexpr uint32_t kSelectableBits =
  Bit(UIEventType::PointerEnter) | Bit(UIEventType::PointerExit) |
    Bit(UIEventType::PointerDown)  | Bit(UIEventType::PointerUp)   |
    Bit(UIEventType::PointerClick);

// These always get delivered, so scripts and visuals never get stuck in a state.
bool IsCleanup(UIEventType t) {
  CE_PROFILE_FUNCTION();
  return t == UIEventType::PointerExit || t == UIEventType::PointerUp ||
         t == UIEventType::EndDrag || t == UIEventType::Deselect;
}
bool Has(const std::vector<UUID> &v, UUID id) { CE_PROFILE_FUNCTION(); return std::find(v.begin(), v.end(), id) != v.end(); }

void EventSystem::Reset() {
  m_ScrollbarGrid = 0;
  m_RayPending = m_RayMode = false;
  m_RayHit = {};
  CE_PROFILE_FUNCTION();
  m_Frame = {};
  m_Pointer = {0.0f, 0.0f};
  m_PointerInside = false;
  m_RawHit = m_Selected = 0;
  m_OpenDropdown = 0;
  m_DropdownHover = -1;
  m_DropdownPressItem = -2;
  m_EditingInput = 0;
  m_EditStartText.clear();
  m_EditChanged = false;
  m_Keyboards.clear();
  m_HoverChain.clear();
  m_PressChain.clear();
  m_Btn = {};
  m_Time = 0.0f;
}

bool EventSystem::IsHovered(UUID id) const { CE_PROFILE_FUNCTION(); return Has(m_HoverChain, id); }
bool EventSystem::IsPressed(UUID id) const {
  CE_PROFILE_FUNCTION();
  return m_Btn[0].Down && !m_Btn[0].Ignored && Has(m_PressChain, id);
}

// ---------------------------------------------------------------- queries

bool EventSystem::IsRaycastTarget(Entity e) {
  CE_PROFILE_FUNCTION();
  if (e.HasComponent<PanelComponent>() && e.GetComponent<PanelComponent>().RaycastTarget) return true;
  if (e.HasComponent<ButtonVisualComponent>() && e.GetComponent<ButtonVisualComponent>().RaycastTarget) return true;
  if (e.HasComponent<TextComponent>() && e.GetComponent<TextComponent>().RaycastTarget) return true;
  if (e.HasComponent<SliderComponent>() || e.HasComponent<DropdownComponent>() || e.HasComponent<InputTextComponent>())
    return true; // the whole control is clickable
  return ScriptEngine::GetMutable().HasUIHandler(e, kAllBits); // invisible hit zone
}

bool EventSystem::CanInteract(Entity e) {
  CE_PROFILE_FUNCTION();
  const UIDrawItem *item = m_Context->FindUIDrawItem(e.GetUUID());
  if (!item || !item->Interactable)
    return false;
  return !e.HasComponent<SelectableComponent>() || e.GetComponent<SelectableComponent>().Interactable;
}

UUID EventSystem::FirstNavigationTarget() {
  CE_PROFILE_FUNCTION();
  if (m_Settings.FirstSelected != 0) {
    Entity e = m_Context->GetEntityByUUID(m_Settings.FirstSelected);
    if (e && e.HasComponent<SelectableComponent>() && m_Context->FindUIDrawItem(e.GetUUID()) && CanInteract(e))
      return e.GetUUID();
  }
  return FindTabTarget(0, true);
}

void EventSystem::SetRay(const glm::vec3 &origin, const glm::vec3 &direction, bool down, float maxDistance) {
  const float len = glm::length(direction);
  if (len < 1e-6f)
    return;
  m_RayPending = true;
  m_RayOrigin = origin;
  m_RayDirection = direction / len;
  m_RayDown = down;
  m_RayMax = std::max(maxDistance, 0.01f);
}

// The nearest world-space canvas element along the ray (within a canvas, the topmost).
UUID EventSystem::RaycastRay() {
  CE_PROFILE_FUNCTION();
  m_RayHit = CastRay(m_RayOrigin, m_RayDirection, m_RayMax);
  return m_RayHit.Hit ? m_RayHit.Entity : UUID(0);
}

EventSystem::RayHit EventSystem::CastRay(const glm::vec3 &origin, const glm::vec3 &direction, float maxDistance) {
  CE_PROFILE_FUNCTION();
  RayHit hit;
  const float len = glm::length(direction);
  if (!m_Context || len < 1e-6f)
    return hit;
  const glm::vec3 dir = direction / len;
  const auto &list = m_Context->GetUIDrawList();
  for (auto it = list.rbegin(); it != list.rend(); ++it) {
    if (!it->BlocksRaycasts)
      continue;
    const UICanvasSpace *space = m_Context->GetCanvasSpace(it->Entity);
    if (!space || !space->World)
      continue;
    glm::vec2 local;
    if (!m_Context->RayToCanvas(it->Entity, origin, dir, local))
      continue;
    const UIScreenRect *r = m_Context->GetUIRect(it->Entity);
    if (!r || !r->Contains(local) || !Scene::InsideClip(*it, local))
      continue;
    const glm::vec3 point = glm::vec3(space->CanvasToWorld * glm::vec4(local, 0.0f, 1.0f));
    const float distance = glm::dot(point - origin, dir);
    if (distance < 0.0f || distance > maxDistance || (hit.Hit && distance >= hit.Distance - 1e-4f))
      continue;
    Entity e = m_Context->GetEntityByUUID(it->Entity);
    if (!e || !IsRaycastTarget(e))
      continue;
    hit = {true, it->Entity, point, distance};
  }
  return hit;
}

glm::vec2 EventSystem::PointerFor(UUID uiEntity) const {
  CE_PROFILE_FUNCTION();
  glm::vec2 local;
  if (m_RayMode) // (where the ray crosses that element's canvas)
    return m_Context->RayToCanvas(uiEntity, m_RayOrigin, m_RayDirection, local) ? local : m_Pointer;
  return m_Context->ViewToCanvas(uiEntity, m_Pointer, local) ? local : m_Pointer;
}

UUID EventSystem::Raycast(const glm::vec2 &p) {
  CE_PROFILE_FUNCTION();
  const auto &list = m_Context->GetUIDrawList();
  for (auto it = list.rbegin(); it != list.rend(); ++it) {
    if (!it->BlocksRaycasts)
      continue;
    // Canvases the game doesn't show (on a camera that isn't rendering) can't be clicked.
    const UICanvasSpace *space = m_Context->GetCanvasSpace(it->Entity);
    if (!space || !(space->World || space->VisibleInGame))
      continue;
    glm::vec2 local;
    if (!m_Context->ViewToCanvas(it->Entity, p, local))
      continue;
    const UIScreenRect *r = m_Context->GetUIRect(it->Entity);
    if (!r || local.x < r->Min.x || local.x > r->Max.x || local.y < r->Min.y || local.y > r->Max.y)
      continue;
    Entity e = m_Context->GetEntityByUUID(it->Entity);
    if (e && IsRaycastTarget(e))
      return it->Entity; // topmost raycastable graphic under the pointer
  }
  return 0;
}

void EventSystem::BuildChain(UUID leaf, std::vector<UUID> &out) {
  CE_PROFILE_FUNCTION();
  out.clear();
  Entity cur = m_Context->GetEntityByUUID(leaf);
  for (int guard = 0; cur && guard < 256; ++guard) {
    if (m_Context->FindUIDrawItem(cur.GetUUID()))
      out.push_back(cur.GetUUID());
    const UUID parent = cur.GetComponent<RelationshipComponent>().Parent;
    if (parent == 0)
      break;
    cur = m_Context->GetEntityByUUID(parent);
  }
}

// First entity from `from` upward whose scripts handle any of the events.
// A handler that can't interact (CanvasGroup / disabled selectable) swallows the event.
UUID EventSystem::FindHandler(UUID from, uint32_t eventBits) {
  CE_PROFILE_FUNCTION();
  Entity cur = m_Context->GetEntityByUUID(from);
  for (int guard = 0; cur && guard < 256; ++guard) {
    if (m_Context->FindUIDrawItem(cur.GetUUID()) && HandlesEvent(cur, eventBits))
      return CanInteract(cur) ? cur.GetUUID() : UUID(0);
    const UUID parent = cur.GetComponent<RelationshipComponent>().Parent;
    if (parent == 0)
      break;
    cur = m_Context->GetEntityByUUID(parent);
  }
  return 0;
}

UUID EventSystem::FindSelectable(UUID from) {
  CE_PROFILE_FUNCTION();
  Entity cur = m_Context->GetEntityByUUID(from);
  for (int guard = 0; cur && guard < 256; ++guard) {
    if (cur.HasComponent<SelectableComponent>() && m_Context->FindUIDrawItem(cur.GetUUID()))
      return CanInteract(cur) ? cur.GetUUID() : UUID(0);
    const UUID parent = cur.GetComponent<RelationshipComponent>().Parent;
    if (parent == 0)
      break;
    cur = m_Context->GetEntityByUUID(parent);
  }
  return 0;
}

// ---------------------------------------------------------------- dispatch

bool EventSystem::Send(UIEventType type, UUID target, int button, glm::vec2 delta,
                       int clickCount, UINavDirection dir) {
  CE_PROFILE_FUNCTION();
  if (target == 0 || !m_Context->IsRunning())
    return false;

  Entity e = m_Context->GetEntityByUUID(target);
  if (!e || !e.HasComponent<ObjectStateComponent>() ||
      !e.GetComponent<ObjectStateComponent>().Active)
    return false;
  if (!IsCleanup(type) && !CanInteract(e))
    return false;

  UIEvent ev;
  ev.Type = type;
  ev.Target = target;
  ev.Position = m_Pointer;
  ev.Delta = delta;
  ev.Button = (uint8_t)button;
  ev.ClickCount = clickCount;
  ev.Direction = dir;
  const bool builtin = HandleBuiltin(e, ev);
  // The handler's own scripts still hear about it (e.g. a sound on click).
  return ScriptEngine::GetMutable().DispatchUIEvent(e, ev) || builtin;
}

// ---------------------------------------------------------------- built-in controls

void EventSystem::Notify(Entity source, UIEventType type, float value, int index) {
  CE_PROFILE_FUNCTION();
  if (!m_Context->IsRunning())
    return;
  const UUID target = FindHandler(source.GetUUID(), Bit(type));
  Entity e = target ? m_Context->GetEntityByUUID(target) : Entity{};
  if (!e)
    return;
  UIEvent ev;
  ev.Type = type;
  ev.Target = target;
  ev.Position = m_Pointer;
  ev.Value = value;
  ev.Index = index;
  ev.Source = source.GetUUID();
  ScriptEngine::GetMutable().DispatchUIEvent(e, ev);
}

bool EventSystem::SliderFromPointer(Entity e) {
  CE_PROFILE_FUNCTION();
  const UIScreenRect *r = m_Context->GetUIRect(e.GetUUID());
  if (!r || !r->IsValid())
    return false;
  auto &s = e.GetComponent<SliderComponent>();
  const glm::vec2 size = r->GetSize();
  const glm::vec2 pointer = PointerFor(e.GetUUID());
  float t = s.IsHorizontal() ? (pointer.x - r->Min.x) / size.x : (pointer.y - r->Min.y) / size.y;
  if (s.IsReversed())
    t = 1.0f - t;

  const float before = s.Value;
  s.SetNormalized(t);
  if (s.Value != before)
    Notify(e, UIEventType::ValueChanged, s.Value, 0);
  return true;
}

bool EventSystem::SliderStep(Entity e, UINavDirection dir) {
  CE_PROFILE_FUNCTION();
  auto &s = e.GetComponent<SliderComponent>();
  // Which key moves the value toward MaxValue, from the slider's direction.
  UINavDirection up, down;
  switch (s.Direction) {
    case UISliderDirection::LeftToRight: up = UINavDirection::Right; down = UINavDirection::Left; break;
    case UISliderDirection::RightToLeft: up = UINavDirection::Left;  down = UINavDirection::Right; break;
    case UISliderDirection::BottomToTop: up = UINavDirection::Up;    down = UINavDirection::Down; break;
    default:                             up = UINavDirection::Down;  down = UINavDirection::Up; break;
  }
  if (dir != up && dir != down)
    return false; // the other axis navigates away, as usual

  const float range = s.MaxValue - s.MinValue;
  const float step = s.WholeNumbers ? (range >= 0.0f ? 1.0f : -1.0f) : range * 0.1f;
  const float before = s.Value;
  s.Value = s.Sanitize(s.Value + (dir == up ? step : -step));
  if (s.Value != before)
    Notify(e, UIEventType::ValueChanged, s.Value, 0);
  return true; // consumed even at the end of the range, so focus doesn't jump off the slider
}

void EventSystem::OpenDropdown(UUID id) {
  CE_PROFILE_FUNCTION();
  Entity e = id ? m_Context->GetEntityByUUID(id) : Entity{};
  if (!e || !e.HasComponent<DropdownComponent>() || e.GetComponent<DropdownComponent>().Options.empty())
    return;
  m_OpenDropdown = id;
  const auto &d = e.GetComponent<DropdownComponent>();
  m_DropdownHover = d.HasValidValue() ? d.Value : 0;
  m_DropdownPressItem = -2;
}

void EventSystem::CloseDropdown() {
  CE_PROFILE_FUNCTION();
  m_OpenDropdown = 0;
  m_DropdownHover = -1;
  m_DropdownPressItem = -2;
}

void EventSystem::ChooseDropdownOption(Entity e, int index) {
  CE_PROFILE_FUNCTION();
  auto &d = e.GetComponent<DropdownComponent>();
  CloseDropdown();
  if (index < 0 || index >= (int)d.Options.size() || index == d.Value)
    return;
  d.Value = index;
  Notify(e, UIEventType::OptionSelected, 0.0f, index);
}

bool EventSystem::HandleBuiltin(Entity e, const UIEvent &ev) {
  CE_PROFILE_FUNCTION();
  if (e.HasComponent<ButtonVisualComponent>()) {
    // Exit/Up are delivered even to disabled entities so visuals can reset; events must not run.
    auto fire = [&](UIButtonEvent which) {
      if (CanInteract(e))
        UIEvents::Invoke(e, e.GetComponent<ButtonVisualComponent>().Events[(size_t)which]);
    };
    switch (ev.Type) {
      case UIEventType::PointerDown:  if (ev.Button == 0) fire(UIButtonEvent::OnPressed); break;
      case UIEventType::PointerUp:    if (ev.Button == 0) fire(UIButtonEvent::OnReleased); break;
      case UIEventType::PointerClick: if (ev.Button == 0) fire(UIButtonEvent::OnClick); break;
      case UIEventType::Submit:       fire(UIButtonEvent::OnClick); break; // keyboard "click", as in Unity
      case UIEventType::PointerEnter: fire(UIButtonEvent::OnHoverEnter); break;
      case UIEventType::PointerExit:  fire(UIButtonEvent::OnHoverExit); break;
      default: break;
    }
    // A call may have destroyed or changed this entity; the checks below re-read it.
    if (!m_Context->GetEntityByUUID(ev.Target))
      return false;
  }
  if (e.HasComponent<SliderComponent>()) {
    switch (ev.Type) {
      case UIEventType::PointerDown: if (ev.Button == 0) SliderFromPointer(e); return false;
      case UIEventType::Drag:        if (ev.Button == 0) SliderFromPointer(e); return false;
      case UIEventType::Move:        return SliderStep(e, ev.Direction);
      default: break;
    }
  }
  if (e.HasComponent<InputTextComponent>()) {
    const UUID id = e.GetUUID();
    auto caretToPointer = [&](bool extend) {
      auto &it = e.GetComponent<InputTextComponent>();
      const int at = m_Context->GetInputTextIndexAt(id, PointerFor(id));
      if (at < 0)
        return;
      it.Caret = at;
      if (!extend)
        it.Anchor = at;
      m_EditTime = m_Time;
    };
    switch (ev.Type) {
      case UIEventType::PointerDown:
        if (ev.Button == 0) {
          const bool focusing = m_EditingInput != id;
          const bool selectAll = focusing && e.GetComponent<InputTextComponent>().SelectAllOnFocus;
          BeginInputEdit(id, selectAll);
          if (!selectAll && m_EditingInput == id)
            caretToPointer(!focusing && Input::IsModifierDown(KeyMod::Shift));
        }
        return false;
      case UIEventType::Drag:
        if (ev.Button == 0 && m_EditingInput == id)
          caretToPointer(true);
        return false;
      case UIEventType::PointerClick:
        if (ev.Button == 0 && ev.ClickCount >= 2 && m_EditingInput == id) { // double click: all of it
          auto &it = e.GetComponent<InputTextComponent>();
          it.Anchor = 0;
          it.Caret = (int32_t)it.Text.size();
        }
        return false;
      case UIEventType::Submit: // (selected with the keyboard, not typing yet)
        BeginInputEdit(id, true);
        return true;
      case UIEventType::Move:
        return m_EditingInput == id;
      case UIEventType::Deselect:
        if (m_EditingInput == id)
          EndInputEdit(false);
        return false;
      default: break;
    }
  }
  if (e.HasComponent<DropdownComponent>()) {
    switch (ev.Type) {
      case UIEventType::PointerClick:
        if (ev.Button == 0)
          OpenDropdown(e.GetUUID()); // a click while open is handled by ProcessDropdownPointer
        return false;
      case UIEventType::Submit:
        if (m_OpenDropdown == e.GetUUID())
          ChooseDropdownOption(e, m_DropdownHover);
        else
          OpenDropdown(e.GetUUID());
        return true;
      case UIEventType::Cancel:
        if (m_OpenDropdown == e.GetUUID()) {
          CloseDropdown();
          return true;
        }
        return false;
      case UIEventType::Move:
        if (m_OpenDropdown == e.GetUUID()) {
          const int n = (int)e.GetComponent<DropdownComponent>().Options.size();
          if (ev.Direction == UINavDirection::Down) m_DropdownHover = std::min(m_DropdownHover + 1, n - 1);
          if (ev.Direction == UINavDirection::Up)   m_DropdownHover = std::max(m_DropdownHover - 1, 0);
          return true; // nothing navigates away while the list is open
        }
        return false;
      case UIEventType::Deselect:
        if (m_OpenDropdown == e.GetUUID())
          CloseDropdown();
        return false;
      default: break;
    }
  }
  return false;
}

// ---------------------------------------------------------------- input text

void EventSystem::BeginInputEdit(UUID id, bool selectAll) {
  CE_PROFILE_FUNCTION();
  if (m_EditingInput == id || !m_Context || !m_Context->IsRunning())
    return;
  Entity e = id ? m_Context->GetEntityByUUID(id) : Entity{};
  if (!e || !e.HasComponent<InputTextComponent>() || !m_Context->FindUIDrawItem(id) || !CanInteract(e))
    return;
  EndInputEdit(false);
  m_EditingInput = id;
  auto &it = e.GetComponent<InputTextComponent>();
  m_EditStartText = it.Text;
  m_EditChanged = false;
  m_EditTime = m_Time;
  it.Caret = (int32_t)it.Text.size();
  it.Anchor = selectAll ? 0 : it.Caret;
  if (e.HasComponent<SelectableComponent>() && m_Selected != id)
    SetSelected(id);
}

void EventSystem::EndInputEdit(bool submit, bool cancel) {
  CE_PROFILE_FUNCTION();
  const UUID id = std::exchange(m_EditingInput, UUID(0));
  Entity e = id && m_Context ? m_Context->GetEntityByUUID(id) : Entity{};
  if (!e || !e.HasComponent<InputTextComponent>())
    return;
  {
    auto &it = e.GetComponent<InputTextComponent>();
    it.Anchor = it.Caret;
    if (cancel && it.Text != m_EditStartText) {
      it.Text = m_EditStartText;
      it.Caret = it.Anchor = (int32_t)it.Text.size();
      // Listeners that saw the edits as they were typed see it go back.
      if (it.UpdateOn == UIInputTextUpdate::OnEdit)
        InvokeInputEvent(e, UIInputTextEvent::OnValueChanged);
      m_EditChanged = false;
    }
  }
  if (!m_Context->GetEntityByUUID(id))
    return;
  if (submit) {
    if (m_EditChanged && e.GetComponent<InputTextComponent>().UpdateOn == UIInputTextUpdate::OnReturn)
      InvokeInputEvent(e, UIInputTextEvent::OnValueChanged);
    if (m_Context->GetEntityByUUID(id))
      InvokeInputEvent(e, UIInputTextEvent::OnSubmit);
  }
  m_EditChanged = false;
  if (m_Context->GetEntityByUUID(id))
    InvokeInputEvent(e, UIInputTextEvent::OnEndEdit);
}

void EventSystem::InvokeInputEvent(Entity e, UIInputTextEvent which) {
  CE_PROFILE_FUNCTION();
  if (!e || !e.HasComponent<InputTextComponent>())
    return;
  const auto &it = e.GetComponent<InputTextComponent>();
  UIArgument value;
  value.Type = UIArgType::String;
  value.String = it.Text;
  const UIEventList list = it.Events[(size_t)which]; // (a call may change the component)
  UIEvents::Invoke(e, list, &value);
}

void EventSystem::InputTextChanged(Entity e) {
  CE_PROFILE_FUNCTION();
  m_EditChanged = true;
  if (e.GetComponent<InputTextComponent>().UpdateOn == UIInputTextUpdate::OnEdit) {
    m_EditChanged = false;
    InvokeInputEvent(e, UIInputTextEvent::OnValueChanged);
  }
}

static int PrevCharacter(const std::string &t, int i) {
  if (i <= 0)
    return 0;
  --i;
  while (i > 0 && ((unsigned char)t[i] & 0xC0) == 0x80)
    --i;
  return i;
}

static int NextCharacter(const std::string &t, int i) {
  if (i >= (int)t.size())
    return (int)t.size();
  ++i;
  while (i < (int)t.size() && ((unsigned char)t[i] & 0xC0) == 0x80)
    ++i;
  return i;
}

// Ctrl+arrows: to the start of the word before / the end of the word after.
static int WordBoundary(const std::string &t, int i, bool forward) {
  auto space = [&](int k) { return std::isspace((unsigned char)t[k]) || std::ispunct((unsigned char)t[k]); };
  if (forward) {
    while (i < (int)t.size() && space(i)) ++i;
    while (i < (int)t.size() && !space(i)) i = NextCharacter(t, i);
    return i;
  }
  while (i > 0 && space(i - 1)) --i;
  while (i > 0 && !space(i - 1)) i = PrevCharacter(t, i);
  return i;
}

static size_t CountCharacters(const std::string &t) {
  size_t n = 0;
  for (unsigned char c : t)
    n += (c & 0xC0) != 0x80;
  return n;
}

void EventSystem::ProcessInputTyping() {
  CE_PROFILE_FUNCTION();
  const UUID id = m_EditingInput;
  Entity e = m_Context->GetEntityByUUID(id);
  if (!e || !e.HasComponent<InputTextComponent>()) {
    m_EditingInput = 0;
    return;
  }
  Input::CaptureKeyboard(); // (the editor's shortcuts leave its keys alone)

  auto &it = e.GetComponent<InputTextComponent>();
  std::string &t = it.Text;
  it.Caret = std::clamp(it.Caret, 0, (int32_t)t.size());
  it.Anchor = std::clamp(it.Anchor, 0, (int32_t)t.size());
  const bool ctrl = Input::IsModifierDown(KeyMod::Ctrl) || Input::IsModifierDown(KeyMod::Super);
  const bool shift = Input::IsModifierDown(KeyMod::Shift);
  bool changed = false, moved = false;

  auto selection = [&] { return std::pair<int, int>(std::min(it.Caret, it.Anchor), std::max(it.Caret, it.Anchor)); };
  auto eraseSelection = [&] {
    const auto [lo, hi] = selection();
    if (lo == hi)
      return false;
    t.erase(lo, hi - lo);
    it.Caret = it.Anchor = lo;
    changed = true;
    return true;
  };
  auto insert = [&](std::string text) {
    std::erase_if(text, [](char c) { return c == '\n' || c == '\r' || c == '\t'; }); // (one line)
    eraseSelection();
    if (it.CharacterLimit > 0) {
      const size_t room = (size_t)std::max<int64_t>(0, (int64_t)it.CharacterLimit - (int64_t)CountCharacters(t));
      size_t keep = 0, chars = 0;
      while (keep < text.size() && chars < room) {
        keep = (size_t)NextCharacter(text, (int)keep);
        ++chars;
      }
      text.resize(keep);
    }
    if (text.empty())
      return;
    t.insert((size_t)it.Caret, text);
    it.Caret += (int32_t)text.size();
    it.Anchor = it.Caret;
    changed = true;
  };
  auto moveTo = [&](int to) {
    it.Caret = to;
    if (!shift)
      it.Anchor = to;
    moved = true;
  };

  // (Ctrl+Alt is AltGr on some layouts: it types)
  if (const std::string &typed = Input::GetTypedText(); !typed.empty() && (!ctrl || Input::IsModifierDown(KeyMod::Alt)))
    insert(typed);

  if (Input::WasKeyTyped(KeyCode::Backspace) && !eraseSelection() && it.Caret > 0) {
    const int from = ctrl ? WordBoundary(t, it.Caret, false) : PrevCharacter(t, it.Caret);
    t.erase(from, it.Caret - from);
    it.Caret = it.Anchor = from;
    changed = true;
  }
  if (Input::WasKeyTyped(KeyCode::Delete) && !eraseSelection() && it.Caret < (int)t.size()) {
    const int to = ctrl ? WordBoundary(t, it.Caret, true) : NextCharacter(t, it.Caret);
    t.erase(it.Caret, to - it.Caret);
    changed = true;
  }
  if (Input::WasKeyTyped(KeyCode::Left)) {
    const auto [lo, hi] = selection();
    if (lo != hi && !shift) moveTo(lo);
    else moveTo(ctrl ? WordBoundary(t, it.Caret, false) : PrevCharacter(t, it.Caret));
  }
  if (Input::WasKeyTyped(KeyCode::Right)) {
    const auto [lo, hi] = selection();
    if (lo != hi && !shift) moveTo(hi);
    else moveTo(ctrl ? WordBoundary(t, it.Caret, true) : NextCharacter(t, it.Caret));
  }
  if (Input::WasKeyTyped(KeyCode::Home) || Input::WasKeyTyped(KeyCode::Up))
    moveTo(0);
  if (Input::WasKeyTyped(KeyCode::End) || Input::WasKeyTyped(KeyCode::Down))
    moveTo((int)t.size());
  if (ctrl && Input::WasKeyTyped(KeyCode::A)) {
    it.Anchor = 0;
    it.Caret = (int32_t)t.size();
    moved = true;
  }
  if (ctrl && (Input::WasKeyTyped(KeyCode::C) || Input::WasKeyTyped(KeyCode::X))) {
    const auto [lo, hi] = selection();
    if (lo != hi && !it.Password) { // (a password isn't copied out)
      Input::SetClipboardText(t.substr(lo, hi - lo));
      if (Input::WasKeyTyped(KeyCode::X))
        eraseSelection();
    }
  }
  if (ctrl && Input::WasKeyTyped(KeyCode::V))
    insert(Input::GetClipboardText());

  if (changed || moved)
    m_EditTime = m_Time; // (the caret shows while it moves)
  if (changed)
    InputTextChanged(e);
  if (m_EditingInput != id)
    return; // (a call ended it)

  if (Input::WasKeyTyped(KeyCode::Enter) || Input::WasKeyTyped(KeyCode::KPEnter))
    EndInputEdit(true);
  else if (Input::WasKeyTyped(KeyCode::Escape))
    EndInputEdit(false, true);
}

// While a dropdown is open it is modal, like Unity's blocker: a press in its list picks an
// option on release, a press anywhere else just closes it. Returns true if it took the input.
bool EventSystem::ProcessDropdownPointer(int b, bool pressedNow, bool releasedNow, bool inside) {
  CE_PROFILE_FUNCTION();
  if (m_OpenDropdown == 0)
    return false;
  Entity e = m_Context->GetEntityByUUID(m_OpenDropdown);
  if (!e)
    return false;

  const glm::vec2 pointer = PointerFor(m_OpenDropdown);
  const int item = inside ? m_Context->GetDropdownItemAt(m_OpenDropdown, pointer) : -1;
  UIScreenRect list;
  const bool inList = inside && m_Context->GetDropdownListRect(m_OpenDropdown, list) && list.Contains(pointer);
  if (inList)
    m_DropdownHover = item;

  if (pressedNow) {
    if (inList) {
      m_DropdownPressItem = (b == 0) ? item : -1;
    } else {
      CloseDropdown();
      m_Btn[b].Ignored = true; // the closing press doesn't also click what's under it
    }
    return true;
  }
  if (releasedNow && m_DropdownPressItem != -2) {
    const int pressed = m_DropdownPressItem;
    m_DropdownPressItem = -2;
    if (b == 0 && inList && item == pressed && item >= 0)
      ChooseDropdownOption(e, item);
    return true;
  }
  return m_DropdownPressItem != -2; // holding a press that started in the list
}

// ---------------------------------------------------------------- grid scrolling

// The Grid Layouts the pointer is over (inside their rect and any mask), topmost first.
static std::vector<UUID> GridsUnderPointer(Scene *scene, const std::function<glm::vec2(UUID)> &pointerFor) {
  std::vector<UUID> out;
  const auto &list = scene->GetUIDrawList();
  for (auto it = list.rbegin(); it != list.rend(); ++it) {
    Entity e = scene->GetEntityByUUID(it->Entity);
    const UICanvasSpace *space = scene->GetCanvasSpace(it->Entity);
    const UIScreenRect *r = scene->GetUIRect(it->Entity);
    if (!e || !r || !space || !(space->World || space->VisibleInGame) || !e.HasComponent<GridLayoutComponent>() || !it->Interactable)
      continue;
    const glm::vec2 p = pointerFor(it->Entity);
    if (r->Contains(p) && Scene::InsideClip(*it, p))
      out.push_back(it->Entity);
  }
  return out;
}

bool EventSystem::ScrollWheel(glm::vec2 wheel) {
  CE_PROFILE_FUNCTION();
  for (UUID id : GridsUnderPointer(m_Context, [&](UUID e) { return PointerFor(e); })) {
    auto &g = m_Context->GetEntityByUUID(id).GetComponent<GridLayoutComponent>();
    const glm::vec2 max = g.MaxScroll();
    glm::vec2 step = wheel;
    if (!g.ScrollVertical && g.ScrollHorizontal && step.x == 0.0f)
      step = {-step.y, 0.0f}; // a sideways strip: the ordinary wheel scrolls it
    // Wheel up (positive y) goes toward the top; wheel right (positive x) toward the right.
    glm::vec2 next = g.Scroll + glm::vec2(step.x, -step.y) * g.ScrollSensitivity;
    if (!g.ScrollHorizontal) next.x = g.Scroll.x;
    if (!g.ScrollVertical) next.y = g.Scroll.y;
    next = glm::clamp(next, glm::vec2(0.0f), max);
    if (next != g.Scroll) { // (an outer grid gets it when this one is at its end)
      g.Scroll = next;
      return true;
    }
  }
  return false;
}

void EventSystem::ScrollbarTo(UUID id, int axis, glm::vec2 p) {
  UIScreenRect track, thumb;
  Entity e = m_Context->GetEntityByUUID(id);
  if (!e || !e.HasComponent<GridLayoutComponent>() || !m_Context->GetScrollbarRects(id, axis, track, thumb))
    return;
  auto &g = e.GetComponent<GridLayoutComponent>();
  const float length = track.GetSize()[axis], thumbLength = thumb.GetSize()[axis];
  if (length - thumbLength <= 0.0f)
    return;
  const float t = axis == 0 ? (p.x - m_ScrollbarGrab - track.Min.x) / (length - thumbLength)
                            : (track.Max.y - (p.y + m_ScrollbarGrab)) / (length - thumbLength);
  g.Scroll[axis] = std::clamp(t, 0.0f, 1.0f) * g.MaxScroll()[axis];
}

bool EventSystem::ProcessScrollbarPointer(int b, bool pressedNow, bool releasedNow, bool inside) {
  CE_PROFILE_FUNCTION();
  if (b != 0)
    return false;
  if (m_ScrollbarGrid != 0) { // dragging: it follows the pointer until the button comes up
    if (releasedNow) {
      m_ScrollbarGrid = 0;
      return true;
    }
    ScrollbarTo(m_ScrollbarGrid, m_ScrollbarAxis, PointerFor(m_ScrollbarGrid));
    return true;
  }
  if (!pressedNow || !inside)
    return false;
  const auto &list = m_Context->GetUIDrawList();
  for (auto it = list.rbegin(); it != list.rend(); ++it) {
    Entity e = m_Context->GetEntityByUUID(it->Entity);
    const UICanvasSpace *space = m_Context->GetCanvasSpace(it->Entity);
    if (!e || !space || !(space->World || space->VisibleInGame) || !e.HasComponent<GridLayoutComponent>() || !it->Interactable)
      continue;
    const glm::vec2 p = PointerFor(it->Entity);
    if (!Scene::InsideClip(*it, p))
      continue;
    for (int axis = 0; axis < 2; ++axis) {
      UIScreenRect track, thumb;
      if (!m_Context->GetScrollbarRects(it->Entity, axis, track, thumb) || !track.Contains(p))
        continue;
      m_ScrollbarGrid = it->Entity;
      m_ScrollbarAxis = axis;
      const float thumbLength = thumb.GetSize()[axis];
      if (thumb.Contains(p)) // grabbed where it was pressed
        m_ScrollbarGrab = axis == 0 ? p.x - thumb.Min.x : thumb.Max.y - p.y;
      else {                 // on the track: the thumb jumps to centre on the pointer
        m_ScrollbarGrab = thumbLength * 0.5f;
        ScrollbarTo(it->Entity, axis, p);
      }
      m_Btn[0].Ignored = true; // (nothing under it gets the press)
      return true;
    }
  }
  return false;
}

void EventSystem::SetSelected(UUID id) {
  CE_PROFILE_FUNCTION();
  if (id != 0) {
    Entity e = m_Context->GetEntityByUUID(id);
    if (!e || !e.HasComponent<SelectableComponent>() || !CanInteract(e))
      id = 0;
  }
  if (m_Selected == id)
    return;

  const UUID prev = m_Selected;
  m_Selected = id;
  Send(UIEventType::Deselect, prev);
  Send(UIEventType::Select, id);
}

// ---------------------------------------------------------------- update

void EventSystem::Update(float dt, glm::vec2 viewOrigin, glm::vec2 layoutSize, const EventSystemComponent &settings) {
  CE_PROFILE_FUNCTION();
  m_Settings = settings;

  UIInputFrame f = m_Frame;
  m_Frame.Scroll = {0.0f, 0.0f};
  m_Frame.Move = UINavDirection::None;
  m_Frame.Submit = m_Frame.Cancel = m_Frame.TabNext = m_Frame.TabPrev = false;
  m_Time += dt;

  // A disabled input source behaves like "no input": held state is released cleanly.
  if (!settings.PointerInput) {
    f.PointerValid = false;
    f.Buttons = {false, false, false};
    f.Scroll = {0.0f, 0.0f};
  }
  if (!settings.NavigationInput) {
    f.Move = UINavDirection::None;
    f.Submit = f.Cancel = f.TabNext = f.TabPrev = false;
  }
  // Typing into an Input Text: its arrows, Return and Escape are its own (Tab still moves on).
  if (m_EditingInput != 0) {
    f.Move = UINavDirection::None;
    f.Submit = f.Cancel = false;
  }

  Validate();

  // A ray pointer set for this update replaces the mouse (its button is the left one).
  m_RayMode = std::exchange(m_RayPending, false);
  if (m_RayMode && settings.PointerInput) {
    f.PointerValid = true;
    f.Buttons = {m_RayDown, false, false};
  }

  // Framebuffer pointer -> canvas space. The letterbox bars count as outside.
  const glm::vec2 local = f.PointerPos - viewOrigin;
  const bool inside = m_RayMode ? settings.PointerInput
                                : f.PointerValid && local.x >= 0.0f && local.y >= 0.0f && local.x <= layoutSize.x &&
                                      local.y <= layoutSize.y;

  if (!m_RayMode) {
    m_Pointer = inside ? local : m_Pointer;
    m_RayHit = {};
  }
  m_PointerInside = inside;
  m_RawHit = !inside ? UUID(0) : m_RayMode ? RaycastRay() : Raycast(m_Pointer); // against last frame's layout
  if (inside && m_OpenDropdown != 0) {
    UIScreenRect list;
    const glm::vec2 pointer = PointerFor(m_OpenDropdown);
    if (m_Context->GetDropdownListRect(m_OpenDropdown, list) && list.Contains(pointer)) {
      m_RawHit = m_OpenDropdown; // the open list covers everything under it
      m_DropdownHover = m_Context->GetDropdownItemAt(m_OpenDropdown, pointer);
    }
  }

  UpdateHover();

  for (int b = 0; b < 3; ++b)
    ProcessButton(b, f.Buttons[b], inside, m_Pointer);

  if (f.Scroll != glm::vec2(0.0f) && inside) {
    Send(UIEventType::Scroll, FindHandler(m_RawHit, Bit(UIEventType::Scroll)), 0, f.Scroll);
    ScrollWheel(f.Scroll);
  }

  if (m_EditingInput != 0)
    ProcessInputTyping();
  ProcessNavigation(f);
}

// Drops references to entities that were destroyed, deactivated or disabled.
void EventSystem::Validate() {
  CE_PROFILE_FUNCTION();
  std::erase_if(m_HoverChain, [&](UUID id) { return !m_Context->FindUIDrawItem(id); });
  std::erase_if(m_PressChain, [&](UUID id) { return !m_Context->FindUIDrawItem(id); });

  if (m_OpenDropdown != 0) {
    Entity d = m_Context->GetEntityByUUID(m_OpenDropdown);
    if (!d || !d.HasComponent<DropdownComponent>() || !m_Context->FindUIDrawItem(m_OpenDropdown) || !CanInteract(d))
      CloseDropdown();
  }

  if (m_EditingInput != 0) {
    Entity in = m_Context->GetEntityByUUID(m_EditingInput);
    if (!in || !in.HasComponent<InputTextComponent>())
      m_EditingInput = 0;
    else if (!m_Context->FindUIDrawItem(m_EditingInput) || !CanInteract(in))
      EndInputEdit(false);
  }

  if (m_Selected != 0) {
    Entity sel = m_Context->GetEntityByUUID(m_Selected);
    if (!sel || !sel.HasComponent<SelectableComponent>() || !CanInteract(sel))
      SetSelected(0);
  }

  for (auto &s : m_Btn) {
    if (s.PressTarget != 0 && !m_Context->FindUIDrawItem(s.PressTarget)) s.PressTarget = 0;
    if (s.ClickTarget != 0 && !m_Context->FindUIDrawItem(s.ClickTarget)) s.ClickTarget = 0;
    if (s.DragTarget != 0 && !m_Context->FindUIDrawItem(s.DragTarget)) {
      s.DragTarget = 0;
      s.Dragging = false;
    }
  }
}

// Enter/exit go to every entity whose hover state changed, not just the leaf.
void EventSystem::UpdateHover() {
  CE_PROFILE_FUNCTION();
  std::vector<UUID> next;
  BuildChain(m_RawHit, next);

  for (UUID id : m_HoverChain)                                   // leaf -> root
    if (!Has(next, id))
      Send(UIEventType::PointerExit, id);
  for (auto it = next.rbegin(); it != next.rend(); ++it)         // root -> leaf
    if (!Has(m_HoverChain, *it))
      Send(UIEventType::PointerEnter, *it);

  m_HoverChain = std::move(next);
}

void EventSystem::ProcessButton(int b, bool down, bool inside, const glm::vec2 &pos) {
  CE_PROFILE_FUNCTION();
  auto &s = m_Btn[b];

  const bool pressedNow = down && !s.Down;
  const bool releasedNow = !down && s.Down;
  s.Down = down;

  if (pressedNow || releasedNow || down)
    if (!(pressedNow && !inside) && ProcessDropdownPointer(b, pressedNow, releasedNow, inside))
      return;
  if (ProcessScrollbarPointer(b, pressedNow, releasedNow, inside))
    return;

  if (pressedNow) {
    // A press that starts outside the game view is never ours, even if it drags in.
    s.Ignored = !inside;
    if (s.Ignored) {
      if (b == 0)
        EndInputEdit(false); // (clicked away from the game)
      return;
    }

    // A press on an on-screen keyboard (SetOnScreenKeyboard) types: the edit and the selection
    // stay where they are.
    bool onKeyboard = false;
    if (b == 0) {
      BuildChain(m_RawHit, m_PressChain);
      for (UUID id : m_PressChain)
        onKeyboard |= m_Keyboards.contains(id);
      if (m_EditingInput != 0 && !Has(m_PressChain, m_EditingInput) && !onKeyboard)
        EndInputEdit(false); // a press anywhere else ends typing
    }

    s.PressTarget = FindHandler(m_RawHit, Bit(UIEventType::PointerDown) | Bit(UIEventType::PointerUp));
    s.ClickTarget = FindHandler(m_RawHit, Bit(UIEventType::PointerClick));
    s.DragTarget = FindHandler(m_RawHit, kDragBits);
    s.PressPos = s.LastPos = pos;
    s.Dragging = false;

    const UUID sel = FindSelectable(m_RawHit);
    if (!onKeyboard && (sel != 0 || m_Settings.DeselectOnEmptyClick))
      SetSelected(sel);

    Send(UIEventType::PointerDown, s.PressTarget, b);
    return;
  }

  if (down) {
    if (s.Ignored)
      return;

    const glm::vec2 delta = pos - s.LastPos;
    s.LastPos = pos;

    // Sliders follow the pointer straight away instead of waiting out the drag threshold.
    Entity dragEntity = s.DragTarget ? m_Context->GetEntityByUUID(s.DragTarget) : Entity{};
    const float threshold = (dragEntity && (dragEntity.HasComponent<SliderComponent>() ||
                                            dragEntity.HasComponent<InputTextComponent>()))
                                ? 0.0f : m_Settings.DragThreshold;
    if (!s.Dragging && s.DragTarget != 0 && glm::distance(pos, s.PressPos) > threshold) {
      s.Dragging = true;
      Send(UIEventType::BeginDrag, s.DragTarget, b);
    }
    // The drag target keeps receiving events even when the pointer leaves it.
    if (s.Dragging && delta != glm::vec2(0.0f))
      Send(UIEventType::Drag, s.DragTarget, b, delta);
    return;
  }

  if (!releasedNow)
    return;

  if (s.Ignored) {
    s.Ignored = false;
    return;
  }

  const UUID clickNow = FindHandler(m_RawHit, Bit(UIEventType::PointerClick));

  Send(UIEventType::PointerUp, s.PressTarget, b);

  if (s.Dragging) {
    Send(UIEventType::EndDrag, s.DragTarget, b);
  } else if (s.ClickTarget != 0 && clickNow == s.ClickTarget) {
    // Pressed and released on the same handler: a click. Count rapid repeats.
    const bool repeat = s.LastClickTarget == s.ClickTarget &&
                        (m_Time - s.LastClickTime) <= m_Settings.DoubleClickTime &&
                        glm::distance(pos, s.LastClickPos) <= m_Settings.DragThreshold;
    s.ClickCount = repeat ? s.ClickCount + 1 : 1;
    s.LastClickTarget = s.ClickTarget;
    s.LastClickTime = m_Time;
    s.LastClickPos = pos;
    Send(UIEventType::PointerClick, s.ClickTarget, b, {0.0f, 0.0f}, s.ClickCount);
  }

  s.PressTarget = s.ClickTarget = s.DragTarget = 0;
  s.Dragging = false;
  if (b == 0)
    m_PressChain.clear();
}

// ---------------------------------------------------------------- navigation
// Keyboard and gamepad events go to the selected entity only; they don't bubble.

std::vector<UUID> EventSystem::CollectNavigable() {
  CE_PROFILE_FUNCTION();
  std::vector<UUID> out;
  for (const UIDrawItem &item : m_Context->GetUIDrawList()) {
    if (!item.Interactable)
      continue;
    Entity e = m_Context->GetEntityByUUID(item.Entity);
    if (!e || !e.HasComponent<SelectableComponent>())
      continue;
    const auto &s = e.GetComponent<SelectableComponent>();
    if (s.Interactable && s.Navigable)
      out.push_back(item.Entity);
  }
  return out; // draw order = hierarchy order = Tab order
}

UUID EventSystem::FindNavigationTarget(UUID from, UINavDirection dir) {
  CE_PROFILE_FUNCTION();
  const UIScreenRect *fromRect = m_Context->GetUIRect(from);
  if (!fromRect)
    return 0;

  glm::vec2 d{0.0f};
  switch (dir) {
    case UINavDirection::Left:  d = {-1.0f, 0.0f}; break;
    case UINavDirection::Right: d = { 1.0f, 0.0f}; break;
    case UINavDirection::Up:    d = { 0.0f, 1.0f}; break;
    case UINavDirection::Down:  d = { 0.0f, -1.0f}; break;
    default: return 0;
  }

  const glm::vec2 origin = (fromRect->Min + fromRect->Max) * 0.5f;
  float bestScore = 0.0f;
  UUID best = 0;

  for (UUID cand : CollectNavigable()) {
    if (cand == from)
      continue;
    const UIScreenRect *r = m_Context->GetUIRect(cand);
    if (!r)
      continue;

    const glm::vec2 v = (r->Min + r->Max) * 0.5f - origin;
    const float along = glm::dot(d, v);
    const float dist2 = glm::dot(v, v);
    if (along <= 0.0f || dist2 <= 0.0f)
      continue;

    const float score = along / dist2;
    if (score > bestScore) {
      bestScore = score;
      best = cand;
    }
  }
  return best;
}

UUID EventSystem::FindTabTarget(UUID from, bool forward) {
  CE_PROFILE_FUNCTION();
  const auto list = CollectNavigable();
  if (list.empty())
    return 0;

  size_t i = list.size();
  for (size_t k = 0; k < list.size(); ++k)
    if (list[k] == from) { i = k; break; }

  if (i == list.size())
    return forward ? list.front() : list.back();

  const size_t n = list.size();
  return list[forward ? (i + 1) % n : (i + n - 1) % n];
}
bool EventSystem::HandlesEvent(Entity e, uint32_t eventBits) {
  CE_PROFILE_FUNCTION();
  if (e.HasComponent<SelectableComponent>() && (eventBits & kSelectableBits))
    return true;
  if (e.HasComponent<SliderComponent>() && (eventBits & (kSelectableBits | kDragBits)))
    return true;
  if (e.HasComponent<DropdownComponent>() && (eventBits & kSelectableBits))
    return true;
  if (e.HasComponent<InputTextComponent>() && (eventBits & (kSelectableBits | kDragBits)))
    return true;
  if (e.HasComponent<ButtonVisualComponent>() && (eventBits & kSelectableBits))
    return true; // a button's own events need its pointer events even without a Selectable
  return ScriptEngine::GetMutable().HasUIHandler(e, eventBits);
}

void EventSystem::ProcessNavigation(const UIInputFrame &f) {
  CE_PROFILE_FUNCTION();
  if (f.Move != UINavDirection::None) {
    // The selected entity gets first refusal (e.g. a slider consuming Left/Right).
    const bool consumed = m_Selected != 0 &&
        Send(UIEventType::Move, m_Selected, 0, {0.0f, 0.0f}, 0, f.Move);
    if (!consumed) {
      const UUID next = m_Selected != 0 ? FindNavigationTarget(m_Selected, f.Move)
                                        : FindTabTarget(0, true);
      if (next != 0)
        SetSelected(next);
    }
  }

  if (f.TabNext || f.TabPrev) {
    if (UUID next = FindTabTarget(m_Selected, f.TabNext))
      SetSelected(next);
  }

  if (f.Submit) Send(UIEventType::Submit, m_Selected);
  if (f.Cancel) Send(UIEventType::Cancel, m_Selected);
}

} // namespace CatEngine
