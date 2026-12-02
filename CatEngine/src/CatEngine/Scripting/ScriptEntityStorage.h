#pragma once

#include <Capybara/Core/ReflectionTypes.h>
#include "CatEngine/AssetManager/Asset.h"

#include <glm/glm.hpp>

namespace CatEngine {

class ScriptClass;
class ScriptInstance;

// Script fields typed as an engine component (`Text scoreLabel;`) reference an entity that has
// that component: stored, serialized and assigned as its entity ID, like Object fields. One
// list, so the enum, the names and the component checks can't disagree.
//   X(script type name / DataType, engine component)
#define CE_SCRIPT_COMPONENT_TYPES(X)                                                               \
  X(RectTransform, RectTransformComponent)                                                         \
  X(Canvas, CanvasComponent)                                                                       \
  X(CanvasGroup, CanvasGroupComponent)                                                             \
  X(GridLayout, GridLayoutComponent)                                                               \
  X(AudioSource, AudioSourceComponent)                                                             \
  X(AudioListener, AudioListenerComponent)                                                         \
  X(Animator, AnimatorComponent)                                                                   \
  X(Panel, PanelComponent)                                                                         \
  X(Text, TextComponent)                                                                           \
  X(Slider, SliderComponent)                                                                       \
  X(Dropdown, DropdownComponent)                                                                   \
  X(InputText, InputTextComponent)                                                                 \
  X(Button, ButtonVisualComponent)                                                                 \
  X(Selectable, SelectableComponent)                                                               \
  X(EventSystem, EventSystemComponent)

#define CE_SCRIPT_COMPONENT_ENUM(Name, Component) Name,
#define CE_SCRIPT_COMPONENT_CASE(Name, Component) case DataType::Name:

enum class DataType {
  Short,
  UShort,
  Int,
  UInt,
  Long,
  ULong,

  Float,
  Double,

  Bool,

  Vector2,
  Vector3,
  Vector4,

  DynamicVector,

  Entity,

  Texture2D,
  Prefab,
  AudioClip,          // asset fields: the asset's handle
  AnimationClip,
  AnimatorController,

  ScriptComponent,

  String, // std::string: kept as text (ScriptFieldInstance::StringData)

  // Engine components (see CE_SCRIPT_COMPONENT_TYPES)
  CE_SCRIPT_COMPONENT_TYPES(CE_SCRIPT_COMPONENT_ENUM)
};

// Asset fields that hold a handle: the asset type a dropped asset must be.
inline AssetType AssetTypeOfField(DataType type) {
  switch (type) {
  case DataType::Texture2D: return AssetType::Texture2D;
  case DataType::Prefab: return AssetType::Prefab;
  case DataType::AudioClip: return AssetType::AudioClip;
  case DataType::AnimationClip: return AssetType::AnimationClip;
  case DataType::AnimatorController: return AssetType::AnimatorController;
  default: return AssetType::None;
  }
}

// True for the engine-component field types: an entity ID that must have that component.
inline bool IsComponentDataType(DataType type) {
  switch (type) {
    CE_SCRIPT_COMPONENT_TYPES(CE_SCRIPT_COMPONENT_CASE)
    return true;
  default:
    return false;
  }
}

static std::string DataTypeToString(const DataType &type) {
  switch (type) {
  case DataType::Short:
    return "Short";
  case DataType::UShort:
    return "UShort";
  case DataType::Int:
    return "Int";
  case DataType::UInt:
    return "UInt";
  case DataType::Long:
    return "Long";
  case DataType::ULong:
    return "ULong";
  case DataType::Float:
    return "Float";
  case DataType::Double:
    return "Double";
  case DataType::Bool:
    return "Bool";
  case DataType::Vector2:
    return "Vector2";
  case DataType::Vector3:
    return "Vector3";
  case DataType::Vector4:
    return "Vector4";
  case DataType::DynamicVector:
    return "DynamicVector";
  case DataType::Entity:
    return "Entity";
  case DataType::Texture2D:
    return "Texture";
  case DataType::Prefab:
    return "Prefab";
  case DataType::AudioClip:
    return "AudioClip";
  case DataType::AnimationClip:
    return "AnimationClip";
  case DataType::AnimatorController:
    return "AnimatorController";
  case DataType::String:
    return "String";
#define CE_SCRIPT_COMPONENT_TO_STRING(Name, Component)                                             \
  case DataType::Name:                                                                             \
    return #Name;
    CE_SCRIPT_COMPONENT_TYPES(CE_SCRIPT_COMPONENT_TO_STRING)
#undef CE_SCRIPT_COMPONENT_TO_STRING

  default:
    return "";
  }
}

static DataType StringToDataType(const std::string &typeStr) {
  if (typeStr == "Short")
    return DataType::Short;
  if (typeStr == "UShort")
    return DataType::UShort;
  if (typeStr == "Int")
    return DataType::Int;
  if (typeStr == "UInt")
    return DataType::UInt;
  if (typeStr == "Long")
    return DataType::Long;
  if (typeStr == "ULong")
    return DataType::ULong;
  if (typeStr == "Float")
    return DataType::Float;
  if (typeStr == "Double")
    return DataType::Double;
  if (typeStr == "Bool")
    return DataType::Bool;
  if (typeStr == "Vector2")
    return DataType::Vector2;
  if (typeStr == "Vector3")
    return DataType::Vector3;
  if (typeStr == "Vector4")
    return DataType::Vector4;
  if (typeStr == "DynamicVector")
    return DataType::DynamicVector;
  if (typeStr == "Entity")
    return DataType::Entity;
  if (typeStr == "Texture")
    return DataType::Texture2D;
  if (typeStr == "Prefab")
    return DataType::Prefab;
  if (typeStr == "AudioClip")
    return DataType::AudioClip;
  if (typeStr == "AnimationClip")
    return DataType::AnimationClip;
  if (typeStr == "AnimatorController")
    return DataType::AnimatorController;
  if (typeStr == "String")
    return DataType::String;
#define CE_SCRIPT_COMPONENT_FROM_STRING(Name, Component)                                           \
  if (typeStr == #Name)                                                                            \
    return DataType::Name;
  CE_SCRIPT_COMPONENT_TYPES(CE_SCRIPT_COMPONENT_FROM_STRING)
#undef CE_SCRIPT_COMPONENT_FROM_STRING

  return DataType::ScriptComponent;
}


// How a field shows in the inspector, from the script's CE_FIELD(...) (see Editor.h).
struct ScriptFieldSettings {
  int TextAreaLines = 0;          // > 0: a multi-line text box
  bool HasRange = false;          // a slider between RangeMin and RangeMax
  float RangeMin = 0.0f, RangeMax = 0.0f;
  std::string Tooltip;
  std::string Header;             // a heading above the field
  float SpaceAbove = 0.0f;
  bool ReadOnly = false;
  bool Hidden = false;
  std::string DisplayName;        // instead of the variable name
  int MaxLength = 0;              // strings: > 0 caps the characters typed in
  std::vector<std::string> Options; // ints: a dropdown of these, the int being the index
};

struct ScriptField {
  std::string Name;
  DataType Type;
  std::string TypeName;
  uint64_t Size;

  bool IsVector = false;
  DataType ElementType;
  std::string ElementTypeName;
  uint64_t ElementSize;
  uint64_t ElementCount;

  std::vector<uint8_t> DefaultValue; // for String: the default text

  ScriptFieldSettings Settings;

  std::string DefaultString() const { return std::string(DefaultValue.begin(), DefaultValue.end()); }
};

struct ScriptFieldInstance {
  ScriptField Field;
  Buffer TrivialData;
  VectorBuffer VectorData;
  std::string StringData; // DataType::String

  ScriptFieldInstance() = default;

  template <typename T> T GetValue() { return TrivialData.Read<T>(); }

  template <typename T> T GetValue() const { return TrivialData.Read<T>(); }

  template <typename T> void SetValue(T value) {
    TrivialData.Write(&value, Field.Size);
  }

  void SetVectorValue(const std::vector<uint8_t> &value) {
    if (!Field.IsVector)
      return;

    VectorData.Data = value;
  }

  void *GetVectorValue(uint64_t index) {
    if (!Field.IsVector || VectorData.GetCount() == 0)
      return nullptr;

    if (index >= VectorData.GetCount())
      return nullptr;

    return static_cast<void *>(VectorData.GetElementPointer(index, Field.ElementSize));
  }
};

// Key by script name hash, field instances keyed by field hash
using FieldMap = std::unordered_map<uint64_t, ScriptFieldInstance>;
using ScriptFieldMap = std::unordered_map<uint64_t, FieldMap>;
using EntityClassMap = std::unordered_map<uint64_t, Ref<ScriptClass>>;
using EntityScriptInstanceMap = std::unordered_map<uint64_t, Ref<ScriptInstance>>;

} // namespace CatEngine
