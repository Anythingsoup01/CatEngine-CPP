#include "cepch.h" // IWYU pragma: keep
#include "CatEngine/Renderer/Mesh.h"
#include "CatEngine/Core/LoadingScreen.h"
#include "SceneSerializer.h"
#include "CatEngine/Project/Project.h"

#include "Entity.h"

#include "CatEngine/Core/Formatter.h"
#include "CatEngine/Scripting/ScriptEngine.h"

namespace CatEngine {

static std::string GetNamedComponents(YAML::Node &node, std::string component,
                                      std::string targetItem) {
  CE_PROFILE_FUNCTION();
  std::string entityComponent;
  auto entityNode = node[component];
  if (entityNode)
    entityComponent = entityNode[targetItem].as<std::string>();
  return entityComponent = "" ? std::string() : entityComponent;
}

void SceneSerializer::SerializeEntityScriptVector(YAML::Emitter &out,
                                                  const DataType &elementType,
                                                  const void *elementPtr) {
  CE_PROFILE_FUNCTION();
  if (!elementPtr)
    return;

  switch (elementType) {
  case DataType::Short:
    out << *reinterpret_cast<const int16_t *>(elementPtr);
    break;
  case DataType::UShort:
    out << *reinterpret_cast<const uint16_t *>(elementPtr);
    break;
  case DataType::Int:
    out << *reinterpret_cast<const int32_t *>(elementPtr);
    break;
  case DataType::UInt:
    out << *reinterpret_cast<const uint32_t *>(elementPtr);
    break;
  case DataType::Long:
    out << *reinterpret_cast<const int64_t *>(elementPtr);
    break;
  case DataType::ULong:
    out << *reinterpret_cast<const uint64_t *>(elementPtr);
    break;
  case DataType::Float:
    out << *reinterpret_cast<const float *>(elementPtr);
    break;
  case DataType::Double:
    out << *reinterpret_cast<const double *>(elementPtr);
    break;
  case DataType::Bool:
    out << *reinterpret_cast<const bool *>(elementPtr);
    break;
  case DataType::Vector2:
    out << *reinterpret_cast<const glm::vec2 *>(elementPtr);
    break;
  case DataType::Vector3:
    out << *reinterpret_cast<const glm::vec3 *>(elementPtr);
    break;
  case DataType::Vector4:
    out << *reinterpret_cast<const glm::vec4 *>(elementPtr);
    break;
  case DataType::Entity:
  CE_SCRIPT_COMPONENT_TYPES(CE_SCRIPT_COMPONENT_CASE)
  case DataType::Texture2D:
  case DataType::AudioClip:
  case DataType::AnimationClip:
  case DataType::AnimatorController:
  case DataType::Prefab:
  case DataType::ScriptComponent:
    out << *reinterpret_cast<const uint64_t *>(elementPtr);
    break;
  default:
    break;
  }
}

// A control's persistent events, by name; only the ones with calls.
template <size_t N>
static void SerializeUIEvents(YAML::Emitter &out, const std::array<UIEventList, N> &events, const char *(*name)(size_t)) {
  if (std::any_of(events.begin(), events.end(), [](const UIEventList &l) { return !l.Empty(); })) {
    out << YAML::Key << "Events" << YAML::Value << YAML::BeginMap;
    for (size_t i = 0; i < events.size(); ++i) {
      if (events[i].Empty())
        continue;
      out << YAML::Key << name(i) << YAML::Value << YAML::BeginSeq;
      for (const UIPersistentCall &call : events[i].Calls) {
        out << YAML::BeginMap;
        out << YAML::Key << "Enabled" << YAML::Value << call.Enabled;
        out << YAML::Key << "Target" << YAML::Value << call.Target;
        out << YAML::Key << "Kind" << YAML::Value << (call.Kind == UICallKind::CallScript ? "CallScript" : "SetProperty");
        out << YAML::Key << "Member" << YAML::Value << call.Member;
        if (call.Dynamic)
          out << YAML::Key << "Dynamic" << YAML::Value << true;
        const UIArgument &a = call.Argument;
        out << YAML::Key << "ArgType" << YAML::Value << (int)a.Type;
        switch (a.Type) {
          case UIArgType::Bool:   out << YAML::Key << "Value" << YAML::Value << a.Bool; break;
          case UIArgType::Int:    out << YAML::Key << "Value" << YAML::Value << a.Int; break;
          case UIArgType::Float:  out << YAML::Key << "Value" << YAML::Value << a.Float; break;
          case UIArgType::String: out << YAML::Key << "Value" << YAML::Value << a.String; break;
          case UIArgType::Vec2: case UIArgType::Vec3: case UIArgType::Color:
            out << YAML::Key << "Value" << YAML::Value << a.Vec; break;
          default: break;
        }
        out << YAML::EndMap;
      }
      out << YAML::EndSeq;
    }
    out << YAML::EndMap;
  }
}

template <size_t N>
static void DeserializeUIEvents(const YAML::Node &node, std::array<UIEventList, N> &events, const char *(*name)(size_t)) {
  for (auto &list : events)
    list.Calls.clear();
  if (node && node.IsMap()) {
    for (size_t i = 0; i < events.size(); ++i) {
      const YAML::Node calls = node[name(i)];
      if (!calls || !calls.IsSequence())
        continue;
      for (const YAML::Node &entry : calls) {
        UIPersistentCall call;
        call.Enabled = entry["Enabled"].as<bool>(true);
        call.Target = entry["Target"].as<AssetHandle>(AssetHandle(0));
        call.Kind = entry["Kind"].as<std::string>("SetProperty") == "CallScript" ? UICallKind::CallScript
                                                                                : UICallKind::SetProperty;
        call.Member = entry["Member"].as<std::string>("");
        call.Dynamic = entry["Dynamic"].as<bool>(false);
        UIArgument &a = call.Argument;
        a.Type = (UIArgType)std::clamp(entry["ArgType"].as<int>(0), 0, (int)UIArgType::Color);
        if (const YAML::Node v = entry["Value"]) {
          switch (a.Type) {
            case UIArgType::Bool:   a.Bool = v.as<bool>(false); break;
            case UIArgType::Int:    a.Int = v.as<int32_t>(0); break;
            case UIArgType::Float:  a.Float = v.as<float>(0.0f); break;
            case UIArgType::String: a.String = v.as<std::string>(""); break;
            case UIArgType::Vec2: case UIArgType::Vec3: case UIArgType::Color:
              a.Vec = v.as<glm::vec4>(glm::vec4(0.0f, 0.0f, 0.0f, 1.0f)); break;
            default: break;
          }
        }
        events[i].Calls.push_back(std::move(call));
      }
    }
  }
}

void SceneSerializer::SerializeEntity(YAML::Emitter &out, Entity entity, bool includeChildren) {
  CE_PROFILE_FUNCTION();

  out << YAML::BeginMap; // Entity
  out << YAML::Key << "Entity" << YAML::Value << entity.GetComponent<IDComponent>().ID;
  if (entity.HasComponent<TagComponent>()) {
    auto &tc = entity.GetComponent<TagComponent>();
    out << YAML::Key << "TagComponent";
    out << YAML::BeginMap; // TagComponent

    out << YAML::Key << "Tag" << YAML::Value << tc.Tag;
    out << YAML::Key << "PrefabDirty" << YAML::Value << tc.PrefabDirty;

    if (s_ClearEditFlags) tc.EditDirty = false;
    out << YAML::EndMap; // TagComponent
  }
  if (entity.HasComponent<LayerComponent>()) {
    auto &lc = entity.GetComponent<LayerComponent>();
    out << YAML::Key << "LayerComponent";
    out << YAML::BeginMap; // LayerComponent

    out << YAML::Key << "Layer" << YAML::Value << lc.Layer;
    out << YAML::Key << "RenderLayers" << YAML::Value << lc.RenderLayers;
    out << YAML::Key << "PrefabDirty" << YAML::Value << lc.PrefabDirty;

    if (s_ClearEditFlags) lc.EditDirty = false;
    out << YAML::EndMap; // LayerComponent
  }
  if (entity.HasComponent<NameComponent>()) {
    auto &nc = entity.GetComponent<NameComponent>();
    out << YAML::Key << "NameComponent";
    out << YAML::BeginMap; // NameComponent

    out << YAML::Key << "Name" << YAML::Value << nc.Name;
    out << YAML::Key << "PrefabDirty" << YAML::Value << nc.PrefabDirty;

    if (s_ClearEditFlags) nc.EditDirty = false;
    out << YAML::EndMap; // NameComponent
  }
  if (entity.HasComponent<ObjectStateComponent>()) {
    auto &osc = entity.GetComponent<ObjectStateComponent>();
    out << YAML::Key << "ObjectStateComponent";
    out << YAML::BeginMap; // ObjectStateComponent

    out << YAML::Key << "Locked" << YAML::Value << osc.Locked;
    out << YAML::Key << "SelfLocked" << YAML::Value << osc.SelfLocked;
    out << YAML::Key << "HierarchyLocked" << YAML::Value << osc.HierarchyLocked;

    out << YAML::Key << "Active" << YAML::Value << osc.Active;
    out << YAML::Key << "SelfActive" << YAML::Value << osc.SelfActive;
    out << YAML::Key << "HierarchyActive" << YAML::Value << osc.HierarchyActive;

    out << YAML::Key << "PrefabDirty" << YAML::Value << osc.PrefabDirty;
    out << YAML::Key << "PrefabAdded" << YAML::Value << osc.PrefabAdded;
    if (!osc.ComponentOrder.empty()) {
      out << YAML::Key << "ComponentOrder" << YAML::Value << YAML::Flow << YAML::BeginSeq;
      for (const std::string &key : osc.ComponentOrder)
        out << key;
      out << YAML::EndSeq;
    }

    if (s_ClearEditFlags) osc.EditDirty = false;
    out << YAML::EndMap; // ObjectStateComponent
  }
  if (entity.HasComponent<PrefabLinkComponent>()) {
    auto &plc = entity.GetComponent<PrefabLinkComponent>();
    out << YAML::Key << "PrefabLinkComponent";
    out << YAML::BeginMap; // PrefabLinkComponent

    out << YAML::Key << "PrefabID" << YAML::Value << plc.PrefabID;
    out << YAML::Key << "LastKnownVersion" << YAML::Value << plc.LastKnownVersion;
    out << YAML::Key << "PrefabDirty" << YAML::Value << plc.PrefabDirty;

    out << YAML::EndMap; // PrefabLinkComponent
  }
  if (entity.HasComponent<TransformComponent>()) {
    auto &tc = entity.GetComponent<TransformComponent>();
    out << YAML::Key << "TransformComponent";
    out << YAML::BeginMap; // TransformComponent

    out << YAML::Key << "LocalPosition" << YAML::Value << tc.LocalPosition;
    out << YAML::Key << "LocalRotation" << YAML::Value << tc.LocalRotation;
    out << YAML::Key << "LocalScale" << YAML::Value << tc.LocalScale;
    out << YAML::Key << "PrefabDirty" << YAML::Value << tc.PrefabDirty;

    if (s_ClearEditFlags) tc.EditDirty = false;
    out << YAML::EndMap; // TransformComponent
  }
  if (entity.HasComponent<RectTransformComponent>()) {
    auto &rt = entity.GetComponent<RectTransformComponent>();
    out << YAML::Key << "RectTransformComponent";
    out << YAML::BeginMap; // RectTransformComponent

    out << YAML::Key << "AnchorPreset" << YAML::Value << (int)rt.AnchorPreset;
    out << YAML::Key << "AnchorMin" << YAML::Value << rt.AnchorMin;
    out << YAML::Key << "AnchorMax" << YAML::Value << rt.AnchorMax;
    out << YAML::Key << "Pivot" << YAML::Value << rt.Pivot;
    out << YAML::Key << "Position" << YAML::Value << rt.Position;
    out << YAML::Key << "Size" << YAML::Value << rt.Size;
    out << YAML::Key << "Rotation" << YAML::Value << rt.Rotation;
    out << YAML::Key << "PrefabDirty" << YAML::Value << rt.PrefabDirty;

    if (s_ClearEditFlags) rt.EditDirty = false;
    out << YAML::EndMap; // RectTransformComponent
  }

  if (entity.HasComponent<CanvasComponent>()) {
    auto &cv = entity.GetComponent<CanvasComponent>();
    out << YAML::Key << "CanvasComponent";
    out << YAML::BeginMap; // CanvasComponent

    out << YAML::Key << "RenderMode" << YAML::Value << (int)cv.RenderMode;
    out << YAML::Key << "SortOrder" << YAML::Value << cv.SortOrder;
    out << YAML::Key << "RenderCamera" << YAML::Value << cv.RenderCamera;
    out << YAML::Key << "WorldSize" << YAML::Value << cv.WorldSize;
    out << YAML::Key << "PixelsPerUnit" << YAML::Value << cv.PixelsPerUnit;
    out << YAML::Key << "ScaleMode" << YAML::Value << (int)cv.ScaleMode;
    out << YAML::Key << "ScaleFactor" << YAML::Value << cv.ScaleFactor;
    out << YAML::Key << "ReferenceResolution" << YAML::Value << cv.ReferenceResolution;
    out << YAML::Key << "ScreenMatchMode" << YAML::Value << (int)cv.ScreenMatchMode;
    out << YAML::Key << "MatchWidthOrHeight" << YAML::Value << cv.MatchWidthOrHeight;
    out << YAML::Key << "PrefabDirty" << YAML::Value << cv.PrefabDirty;

    if (s_ClearEditFlags) cv.EditDirty = false;
    out << YAML::EndMap; // CanvasComponent
  }

  if (entity.HasComponent<CanvasGroupComponent>()) {
    auto &cg = entity.GetComponent<CanvasGroupComponent>();
    out << YAML::Key << "CanvasGroupComponent";
    out << YAML::BeginMap; // CanvasGroupComponent

    out << YAML::Key << "Alpha" << YAML::Value << cg.Alpha;
    out << YAML::Key << "Interactable" << YAML::Value << cg.Interactable;
    out << YAML::Key << "BlocksRaycasts" << YAML::Value << cg.BlocksRaycasts;
    out << YAML::Key << "IgnoreParentGroups" << YAML::Value << cg.IgnoreParentGroups;
    out << YAML::Key << "PrefabDirty" << YAML::Value << cg.PrefabDirty;

    if (s_ClearEditFlags) cg.EditDirty = false;
    out << YAML::EndMap; // CanvasGroupComponent
  }

  if (entity.HasComponent<AudioSourceComponent>()) {
    auto &a = entity.GetComponent<AudioSourceComponent>();
    out << YAML::Key << "AudioSourceComponent" << YAML::BeginMap;
    out << YAML::Key << "Clip" << YAML::Value << a.Clip;
    out << YAML::Key << "Bus" << YAML::Value << a.Bus;
    out << YAML::Key << "Volume" << YAML::Value << a.Volume;
    out << YAML::Key << "Pitch" << YAML::Value << a.Pitch;
    out << YAML::Key << "Loop" << YAML::Value << a.Loop;
    out << YAML::Key << "PlayOnStart" << YAML::Value << a.PlayOnStart;
    out << YAML::Key << "Spatial" << YAML::Value << a.Spatial;
    out << YAML::Key << "MinDistance" << YAML::Value << a.MinDistance;
    out << YAML::Key << "MaxDistance" << YAML::Value << a.MaxDistance;
    out << YAML::Key << "PrefabDirty" << YAML::Value << a.PrefabDirty;
    if (s_ClearEditFlags) a.EditDirty = false;
    out << YAML::EndMap;
  }
  if (entity.HasComponent<AnimatorComponent>()) {
    auto &a = entity.GetComponent<AnimatorComponent>();
    out << YAML::Key << "AnimatorComponent" << YAML::BeginMap;
    out << YAML::Key << "Controller" << YAML::Value << a.Controller;
    out << YAML::Key << "Speed" << YAML::Value << a.Speed;
    out << YAML::Key << "PrefabDirty" << YAML::Value << a.PrefabDirty;
    if (s_ClearEditFlags) a.EditDirty = false;
    out << YAML::EndMap;
  }
  if (entity.HasComponent<AvatarComponent>()) {
    auto &a = entity.GetComponent<AvatarComponent>();
    out << YAML::Key << "AvatarComponent" << YAML::BeginMap;
    out << YAML::Key << "Bones" << YAML::BeginMap;
    for (size_t i = 0; i < (size_t)AvatarBone::Count; ++i)
      if (!a.Bones[i].empty())
        out << YAML::Key << AvatarBoneName((AvatarBone)i) << YAML::Value << a.Bones[i];
    out << YAML::EndMap;
    out << YAML::Key << "FingerPrefix" << YAML::Value << a.FingerPrefix;
    out << YAML::Key << "StepDistance" << YAML::Value << a.StepDistance;
    out << YAML::Key << "StepDuration" << YAML::Value << a.StepDuration;
    out << YAML::Key << "StepHeight" << YAML::Value << a.StepHeight;
    out << YAML::Key << "BodyTurnAngle" << YAML::Value << a.BodyTurnAngle;
    out << YAML::Key << "MaxFingerCurl" << YAML::Value << a.MaxFingerCurl;
    out << YAML::Key << "PalmDirection" << YAML::Value << a.PalmDirection;
    out << YAML::Key << "ElbowDirection" << YAML::Value << a.ElbowDirection;
    out << YAML::Key << "PrefabDirty" << YAML::Value << a.PrefabDirty;
    if (s_ClearEditFlags) a.EditDirty = false;
    out << YAML::EndMap;
  }
  if (entity.HasComponent<XRRigComponent>()) {
    auto &c = entity.GetComponent<XRRigComponent>();
    out << YAML::Key << "XRRigComponent" << YAML::BeginMap;
    out << YAML::Key << "ResolutionScale" << YAML::Value << c.ResolutionScale;
    out << YAML::Key << "NearClip" << YAML::Value << c.NearClip;
    out << YAML::Key << "FarClip" << YAML::Value << c.FarClip;
    out << YAML::Key << "StandingSpace" << YAML::Value << c.StandingSpace;
    out << YAML::Key << "HandTracking" << YAML::Value << c.HandTracking;
    out << YAML::Key << "ShowHandJoints" << YAML::Value << c.ShowHandJoints;
    out << YAML::Key << "HandModelsWithControllers" << YAML::Value << c.HandModelsWithControllers;
    out << YAML::Key << "Simulator" << YAML::Value << (int)c.Simulator;
    out << YAML::Key << "SimulatedHeight" << YAML::Value << c.SimulatedHeight;
    out << YAML::Key << "Passthrough" << YAML::Value << c.Passthrough;
    out << YAML::Key << "ChromaKeyPassthrough" << YAML::Value << c.ChromaKeyPassthrough;
    out << YAML::Key << "ChromaKeyColor" << YAML::Value << c.ChromaKeyColor;
    out << YAML::Key << "PhysicalHands" << YAML::Value << c.PhysicalHands;
    out << YAML::Key << "ArmLength" << YAML::Value << c.ArmLength;
    out << YAML::Key << "HandRadius" << YAML::Value << c.HandRadius;
    out << YAML::Key << "HandLayers" << YAML::Value << c.HandLayers;
    out << YAML::Key << "PrefabDirty" << YAML::Value << c.PrefabDirty;
    if (s_ClearEditFlags) c.EditDirty = false;
    out << YAML::EndMap;
  }
  if (entity.HasComponent<XRGrabbableComponent>()) {
    auto &c = entity.GetComponent<XRGrabbableComponent>();
    out << YAML::Key << "XRGrabbableComponent" << YAML::BeginMap;
    out << YAML::Key << "GrabRadius" << YAML::Value << c.GrabRadius;
    out << YAML::Key << "KeepOffset" << YAML::Value << c.KeepOffset;
    out << YAML::Key << "ThrowMultiplier" << YAML::Value << c.ThrowMultiplier;
    out << YAML::Key << "Haptics" << YAML::Value << c.Haptics;
    out << YAML::Key << "Physical" << YAML::Value << c.Physical;
    out << YAML::Key << "BreakDistance" << YAML::Value << c.BreakDistance;
    out << YAML::Key << "PrefabDirty" << YAML::Value << c.PrefabDirty;
    if (s_ClearEditFlags) c.EditDirty = false;
    out << YAML::EndMap;
  }
  if (entity.HasComponent<XRGrabAnchorComponent>()) {
    auto &c = entity.GetComponent<XRGrabAnchorComponent>();
    out << YAML::Key << "XRGrabAnchorComponent" << YAML::BeginMap;
    out << YAML::Key << "Strength" << YAML::Value << (int32_t)c.Strength;
    out << YAML::Key << "Length" << YAML::Value << c.Length;
    out << YAML::Key << "Radius" << YAML::Value << c.Radius;
    out << YAML::Key << "Hand" << YAML::Value << c.Hand;
    out << YAML::Key << "PrefabDirty" << YAML::Value << c.PrefabDirty;
    if (s_ClearEditFlags) c.EditDirty = false;
    out << YAML::EndMap;
  }
  if (entity.HasComponent<XRLocomotionComponent>()) {
    auto &c = entity.GetComponent<XRLocomotionComponent>();
    out << YAML::Key << "XRLocomotionComponent" << YAML::BeginMap;
    out << YAML::Key << "Walk" << YAML::Value << c.Walk;
    out << YAML::Key << "MoveSpeed" << YAML::Value << c.MoveSpeed;
    out << YAML::Key << "MoveHand" << YAML::Value << c.MoveHand;
    out << YAML::Key << "TurnMode" << YAML::Value << (int)c.TurnMode;
    out << YAML::Key << "SnapAngle" << YAML::Value << c.SnapAngle;
    out << YAML::Key << "TurnSpeed" << YAML::Value << c.TurnSpeed;
    out << YAML::Key << "Teleport" << YAML::Value << c.Teleport;
    out << YAML::Key << "TeleportReach" << YAML::Value << c.TeleportReach;
    out << YAML::Key << "MaxGroundSlope" << YAML::Value << c.MaxGroundSlope;
    out << YAML::Key << "FollowGround" << YAML::Value << c.FollowGround;
    out << YAML::Key << "StepHeight" << YAML::Value << c.StepHeight;
    out << YAML::Key << "PrefabDirty" << YAML::Value << c.PrefabDirty;
    if (s_ClearEditFlags) c.EditDirty = false;
    out << YAML::EndMap;
  }
  if (entity.HasComponent<XRUIPointerComponent>()) {
    auto &c = entity.GetComponent<XRUIPointerComponent>();
    out << YAML::Key << "XRUIPointerComponent" << YAML::BeginMap;
    out << YAML::Key << "Hand" << YAML::Value << c.Hand;
    out << YAML::Key << "MaxDistance" << YAML::Value << c.MaxDistance;
    out << YAML::Key << "IdleLength" << YAML::Value << c.IdleLength;
    out << YAML::Key << "ShowLaser" << YAML::Value << c.ShowLaser;
    out << YAML::Key << "Haptics" << YAML::Value << c.Haptics;
    out << YAML::Key << "Touch" << YAML::Value << c.Touch;
    out << YAML::Key << "TouchHover" << YAML::Value << c.TouchHover;
    out << YAML::Key << "TouchPress" << YAML::Value << c.TouchPress;
    out << YAML::Key << "TouchRelease" << YAML::Value << c.TouchRelease;
    out << YAML::Key << "PrefabDirty" << YAML::Value << c.PrefabDirty;
    if (s_ClearEditFlags) c.EditDirty = false;
    out << YAML::EndMap;
  }
  if (entity.HasComponent<XRHandModelComponent>()) {
    auto &c = entity.GetComponent<XRHandModelComponent>();
    out << YAML::Key << "XRHandModelComponent" << YAML::BeginMap;
    out << YAML::Key << "Hand" << YAML::Value << c.Hand;
    out << YAML::Key << "Color" << YAML::Value << c.Color;
    out << YAML::Key << "Thickness" << YAML::Value << c.Thickness;
    out << YAML::Key << "PalmThickness" << YAML::Value << c.PalmThickness;
    out << YAML::Key << "PrefabDirty" << YAML::Value << c.PrefabDirty;
    if (s_ClearEditFlags) c.EditDirty = false;
    out << YAML::EndMap;
  }
  if (entity.HasComponent<XRAvatarComponent>()) {
    auto &c = entity.GetComponent<XRAvatarComponent>();
    out << YAML::Key << "XRAvatarComponent" << YAML::BeginMap;
    out << YAML::Key << "OwnHeadRenderLayer" << YAML::Value << c.OwnHeadRenderLayer;
    out << YAML::Key << "HideRigHands" << YAML::Value << c.HideRigHands;
    out << YAML::Key << "HeadOffset" << YAML::Value << c.HeadOffset;
    out << YAML::Key << "HandOffset" << YAML::Value << c.HandOffset;
    out << YAML::Key << "HandRotation" << YAML::Value << c.HandRotation;
    out << YAML::Key << "PrefabDirty" << YAML::Value << c.PrefabDirty;
    if (s_ClearEditFlags) c.EditDirty = false;
    out << YAML::EndMap;
  }
  if (entity.HasComponent<NetworkObjectComponent>()) {
    auto &n = entity.GetComponent<NetworkObjectComponent>();
    out << YAML::Key << "NetworkObjectComponent" << YAML::BeginMap;
    out << YAML::Key << "SyncTransform" << YAML::Value << n.SyncTransform;
    out << YAML::Key << "SyncScale" << YAML::Value << n.SyncScale;
    out << YAML::Key << "Transferable" << YAML::Value << n.Transferable;
    out << YAML::Key << "Authority" << YAML::Value
        << (n.Authority == NetworkAuthority::Owner       ? "Owner"
            : n.Authority == NetworkAuthority::Predicted ? "Predicted"
                                                         : "Server");
    out << YAML::Key << "Interpolate" << YAML::Value << n.Interpolate;
    out << YAML::Key << "PrefabDirty" << YAML::Value << n.PrefabDirty;
    if (s_ClearEditFlags) n.EditDirty = false;
    out << YAML::EndMap;
  }
  if (entity.HasComponent<AudioListenerComponent>()) {
    auto &l = entity.GetComponent<AudioListenerComponent>();
    out << YAML::Key << "AudioListenerComponent" << YAML::BeginMap;
    out << YAML::Key << "Active" << YAML::Value << l.Active;
    out << YAML::Key << "PrefabDirty" << YAML::Value << l.PrefabDirty;
    if (s_ClearEditFlags) l.EditDirty = false;
    out << YAML::EndMap;
  }

  if (entity.HasComponent<GridLayoutComponent>()) {
    auto &g = entity.GetComponent<GridLayoutComponent>();
    out << YAML::Key << "GridLayoutComponent";
    out << YAML::BeginMap; // GridLayoutComponent
    out << YAML::Key << "CellSize" << YAML::Value << g.CellSize;
    out << YAML::Key << "Spacing" << YAML::Value << g.Spacing;
    out << YAML::Key << "Padding" << YAML::Value << g.Padding;
    out << YAML::Key << "Constraint" << YAML::Value << (int)g.Constraint;
    out << YAML::Key << "ConstraintCount" << YAML::Value << g.ConstraintCount;
    out << YAML::Key << "StartAxis" << YAML::Value << (int)g.StartAxis;
    out << YAML::Key << "Alignment" << YAML::Value << (int)g.Alignment;
    out << YAML::Key << "Mask" << YAML::Value << g.Mask;
    out << YAML::Key << "ScrollHorizontal" << YAML::Value << g.ScrollHorizontal;
    out << YAML::Key << "ScrollVertical" << YAML::Value << g.ScrollVertical;
    out << YAML::Key << "ScrollSensitivity" << YAML::Value << g.ScrollSensitivity;
    out << YAML::Key << "HorizontalScrollbar" << YAML::Value << (int)g.HorizontalScrollbar;
    out << YAML::Key << "VerticalScrollbar" << YAML::Value << (int)g.VerticalScrollbar;
    out << YAML::Key << "ScrollbarWidth" << YAML::Value << g.ScrollbarWidth;
    out << YAML::Key << "ScrollbarColor" << YAML::Value << g.ScrollbarColor;
    out << YAML::Key << "ScrollbarTrackColor" << YAML::Value << g.ScrollbarTrackColor;
    out << YAML::Key << "PrefabDirty" << YAML::Value << g.PrefabDirty;
    if (s_ClearEditFlags) g.EditDirty = false;
    out << YAML::EndMap; // GridLayoutComponent
  }

  if (entity.HasComponent<PanelComponent>()) {
    auto &pc = entity.GetComponent<PanelComponent>();
    out << YAML::Key << "PanelComponent";
    out << YAML::BeginMap; // PanelComponent

    out << YAML::Key << "Color" << YAML::Value << pc.Color;
    out << YAML::Key << "Texture" << YAML::Value << pc.Texture;
    out << YAML::Key << "RaycastTarget" << YAML::Value << pc.RaycastTarget;
    out << YAML::Key << "Atlas" << YAML::Value << pc.Atlas;
    out << YAML::Key << "AtlasRegion" << YAML::Value << pc.AtlasRegion;
    out << YAML::Key << "PrefabDirty" << YAML::Value << pc.PrefabDirty;

    if (s_ClearEditFlags) pc.EditDirty = false;
    out << YAML::EndMap; // PanelComponent
  }

  if (entity.HasComponent<TextComponent>()) {
    auto &tc = entity.GetComponent<TextComponent>();
    out << YAML::Key << "TextComponent";
    out << YAML::BeginMap; // TextComponent

    out << YAML::Key << "Text" << YAML::Value << tc.Text;
    out << YAML::Key << "Font" << YAML::Value << tc.Font;
    out << YAML::Key << "FontSize" << YAML::Value << tc.FontSize;
    out << YAML::Key << "AutoSize" << YAML::Value << tc.AutoSize;
    out << YAML::Key << "MinFontSize" << YAML::Value << tc.MinFontSize;
    out << YAML::Key << "MaxFontSize" << YAML::Value << tc.MaxFontSize;
    out << YAML::Key << "Color" << YAML::Value << tc.Color;
    out << YAML::Key << "Alignment" << YAML::Value << (int)tc.Alignment;
    out << YAML::Key << "VerticalAlignment" << YAML::Value << (int)tc.VerticalAlignment;
    out << YAML::Key << "Wrap" << YAML::Value << tc.Wrap;
    out << YAML::Key << "LineSpacing" << YAML::Value << tc.LineSpacing;
    out << YAML::Key << "CharacterSpacing" << YAML::Value << tc.CharacterSpacing;
    out << YAML::Key << "RaycastTarget" << YAML::Value << tc.RaycastTarget;
    out << YAML::Key << "PrefabDirty" << YAML::Value << tc.PrefabDirty;

    if (s_ClearEditFlags) tc.EditDirty = false;
    out << YAML::EndMap; // TextComponent
  }

  if (entity.HasComponent<SliderComponent>()) {
    auto &sc = entity.GetComponent<SliderComponent>();
    out << YAML::Key << "SliderComponent";
    out << YAML::BeginMap; // SliderComponent

    out << YAML::Key << "MinValue" << YAML::Value << sc.MinValue;
    out << YAML::Key << "MaxValue" << YAML::Value << sc.MaxValue;
    out << YAML::Key << "Value" << YAML::Value << sc.Value;
    out << YAML::Key << "WholeNumbers" << YAML::Value << sc.WholeNumbers;
    out << YAML::Key << "Direction" << YAML::Value << (int)sc.Direction;
    out << YAML::Key << "FillPath" << YAML::Value << sc.FillPath;
    out << YAML::Key << "HandlePath" << YAML::Value << sc.HandlePath;
    out << YAML::Key << "PrefabDirty" << YAML::Value << sc.PrefabDirty;

    if (s_ClearEditFlags) sc.EditDirty = false;
    out << YAML::EndMap; // SliderComponent
  }

  if (entity.HasComponent<DropdownComponent>()) {
    auto &dc = entity.GetComponent<DropdownComponent>();
    out << YAML::Key << "DropdownComponent";
    out << YAML::BeginMap; // DropdownComponent

    out << YAML::Key << "Options" << YAML::Value << YAML::BeginSeq;
    for (const std::string &option : dc.Options)
      out << option;
    out << YAML::EndSeq;
    out << YAML::Key << "Value" << YAML::Value << dc.Value;
    out << YAML::Key << "CaptionPath" << YAML::Value << dc.CaptionPath;
    out << YAML::Key << "ItemHeight" << YAML::Value << dc.ItemHeight;
    out << YAML::Key << "FontSize" << YAML::Value << dc.FontSize;
    out << YAML::Key << "TextPadding" << YAML::Value << dc.TextPadding;
    out << YAML::Key << "Font" << YAML::Value << dc.Font;
    out << YAML::Key << "ListColor" << YAML::Value << dc.ListColor;
    out << YAML::Key << "ItemHighlightColor" << YAML::Value << dc.ItemHighlightColor;
    out << YAML::Key << "ItemSelectedColor" << YAML::Value << dc.ItemSelectedColor;
    out << YAML::Key << "TextColor" << YAML::Value << dc.TextColor;
    out << YAML::Key << "PrefabDirty" << YAML::Value << dc.PrefabDirty;

    if (s_ClearEditFlags) dc.EditDirty = false;
    out << YAML::EndMap; // DropdownComponent
  }

  if (entity.HasComponent<InputTextComponent>()) {
    auto &it = entity.GetComponent<InputTextComponent>();
    out << YAML::Key << "InputTextComponent";
    out << YAML::BeginMap; // InputTextComponent

    out << YAML::Key << "Text" << YAML::Value << it.Text;
    out << YAML::Key << "Placeholder" << YAML::Value << it.Placeholder;
    out << YAML::Key << "UpdateOn" << YAML::Value << (it.UpdateOn == UIInputTextUpdate::OnReturn ? "OnReturn" : "OnEdit");
    out << YAML::Key << "CharacterLimit" << YAML::Value << it.CharacterLimit;
    out << YAML::Key << "SelectAllOnFocus" << YAML::Value << it.SelectAllOnFocus;
    out << YAML::Key << "Password" << YAML::Value << it.Password;
    out << YAML::Key << "Font" << YAML::Value << it.Font;
    out << YAML::Key << "FontSize" << YAML::Value << it.FontSize;
    out << YAML::Key << "Alignment" << YAML::Value << (int)it.Alignment;
    out << YAML::Key << "TextColor" << YAML::Value << it.TextColor;
    out << YAML::Key << "PlaceholderColor" << YAML::Value << it.PlaceholderColor;
    out << YAML::Key << "CaretColor" << YAML::Value << it.CaretColor;
    out << YAML::Key << "SelectionColor" << YAML::Value << it.SelectionColor;
    out << YAML::Key << "Padding" << YAML::Value << it.Padding;
    out << YAML::Key << "PrefabDirty" << YAML::Value << it.PrefabDirty;
    SerializeUIEvents(out, it.Events, [](size_t i) { return UIInputTextEventName((UIInputTextEvent)i); });

    if (s_ClearEditFlags) it.EditDirty = false;
    out << YAML::EndMap; // InputTextComponent
  }

  if (entity.HasComponent<ButtonVisualComponent>()) {
    auto &bv = entity.GetComponent<ButtonVisualComponent>();
    out << YAML::Key << "ButtonVisualComponent";
    out << YAML::BeginMap; // ButtonVisualComponent

    out << YAML::Key << "NormalColor" << YAML::Value << bv.NormalColor;
    out << YAML::Key << "Texture" << YAML::Value << bv.Texture;
    out << YAML::Key << "RaycastTarget" << YAML::Value << bv.RaycastTarget;
    out << YAML::Key << "Atlas" << YAML::Value << bv.Atlas;
    out << YAML::Key << "AtlasRegion" << YAML::Value << bv.AtlasRegion;
    out << YAML::Key << "PrefabDirty" << YAML::Value << bv.PrefabDirty;

    if (s_ClearEditFlags) bv.EditDirty = false;
    SerializeUIEvents(out, bv.Events, [](size_t i) { return UIButtonEventName((UIButtonEvent)i); });

    out << YAML::EndMap; // ButtonVisualComponent
  }

  if (entity.HasComponent<SelectableComponent>()) {
    auto &sel = entity.GetComponent<SelectableComponent>();
    out << YAML::Key << "SelectableComponent";
    out << YAML::BeginMap; // SelectableComponent

    out << YAML::Key << "Interactable" << YAML::Value << sel.Interactable;
    out << YAML::Key << "Navigable" << YAML::Value << sel.Navigable;
    out << YAML::Key << "Transition" << YAML::Value << (int)sel.Transition;
    out << YAML::Key << "NormalTint" << YAML::Value << sel.NormalTint;
    out << YAML::Key << "HighlightedTint" << YAML::Value << sel.HighlightedTint;
    out << YAML::Key << "PressedTint" << YAML::Value << sel.PressedTint;
    out << YAML::Key << "SelectedTint" << YAML::Value << sel.SelectedTint;
    out << YAML::Key << "DisabledTint" << YAML::Value << sel.DisabledTint;
    out << YAML::Key << "FadeDuration" << YAML::Value << sel.FadeDuration;
    out << YAML::Key << "TintChildren" << YAML::Value << sel.TintChildren;
    out << YAML::Key << "PrefabDirty" << YAML::Value << sel.PrefabDirty;

    if (s_ClearEditFlags) sel.EditDirty = false;
    out << YAML::EndMap; // SelectableComponent
  }
  if (entity.HasComponent<EventSystemComponent>()) {
    auto &el = entity.GetComponent<EventSystemComponent>();
    out << YAML::Key << "EventSystemComponent";
    out << YAML::BeginMap; // EventListenerComponent

    out << YAML::Key << "PointerInput" << YAML::Value << el.PointerInput;
    out << YAML::Key << "NavigationInput" << YAML::Value << el.NavigationInput;
    out << YAML::Key << "DeselectOnEmptyClick" << YAML::Value << el.DeselectOnEmptyClick;
    out << YAML::Key << "DragThreshold" << YAML::Value << el.DragThreshold;
    out << YAML::Key << "DoubleClickTime" << YAML::Value << el.DoubleClickTime;
    out << YAML::Key << "FirstSelected" << YAML::Value << el.FirstSelected.uuid();
    out << YAML::Key << "PrefabDirty" << YAML::Value << el.PrefabDirty;

    if (s_ClearEditFlags) el.EditDirty = false;
    out << YAML::EndMap; // EventListenerComponent
  }
  if (entity.HasComponent<SpriteRendererComponent>()) {
    auto &src = entity.GetComponent<SpriteRendererComponent>();
    out << YAML::Key << "SpriteRendererComponent";
    out << YAML::BeginMap; // SpriteRendererComponent

    out << YAML::Key << "Color" << YAML::Value << src.Color;
    out << YAML::Key << "Texture" << YAML::Value << src.Texture;
    out << YAML::Key << "Tiling" << YAML::Value << src.TilingFactor;
    out << YAML::Key << "Atlas" << YAML::Value << src.Atlas;
    out << YAML::Key << "AtlasRegion" << YAML::Value << src.AtlasRegion;
    out << YAML::Key << "Shader" << YAML::Value << src.Shader;
    out << YAML::Key << "PrefabDirty" << YAML::Value << src.PrefabDirty;

    if (s_ClearEditFlags) src.EditDirty = false;
    out << YAML::EndMap; // SpriteRendererComponent
  }

  if (entity.HasComponent<CircleRendererComponent>()) {
    auto &crc = entity.GetComponent<CircleRendererComponent>();
    out << YAML::Key << "CircleRendererComponent";
    out << YAML::BeginMap; // CircleRendererComponent

    out << YAML::Key << "Color" << YAML::Value << crc.Color;
    out << YAML::Key << "Thickness" << YAML::Value << crc.Thickness;
    out << YAML::Key << "Fade" << YAML::Value << crc.Fade;
    out << YAML::Key << "PrefabDirty" << YAML::Value << crc.PrefabDirty;

    if (s_ClearEditFlags) crc.EditDirty = false;
    out << YAML::EndMap; // CircleRendererComponent
  }

  if (entity.HasComponent<MeshRendererComponent>()) {
    auto &mrc = entity.GetComponent<MeshRendererComponent>();
    out << YAML::Key << "MeshRendererComponent" << YAML::BeginMap;
    out << YAML::Key << "Active" << YAML::Value << mrc.Active;
    out << YAML::Key << "Mesh" << YAML::Value << mrc.Mesh;
    out << YAML::Key << "Materials" << YAML::Value << YAML::Flow << YAML::BeginSeq;
    for (AssetHandle material : mrc.Materials)
      out << material;
    out << YAML::EndSeq;
    out << YAML::Key << "Lod" << YAML::Value << mrc.Lod;
    out << YAML::Key << "CastShadows" << YAML::Value << mrc.CastShadows;
    out << YAML::Key << "PrefabDirty" << YAML::Value << mrc.PrefabDirty;
    if (s_ClearEditFlags) mrc.EditDirty = false;
    out << YAML::EndMap;
  }

  if (entity.HasComponent<DirectionalLightComponent>()) {
    auto &light = entity.GetComponent<DirectionalLightComponent>();
    out << YAML::Key << "DirectionalLightComponent" << YAML::BeginMap;
    out << YAML::Key << "Active" << YAML::Value << light.Active;
    out << YAML::Key << "Color" << YAML::Value << light.Color;
    out << YAML::Key << "Intensity" << YAML::Value << light.Intensity;
    out << YAML::Key << "AmbientColor" << YAML::Value << light.AmbientColor;
    out << YAML::Key << "CastShadows" << YAML::Value << light.CastShadows;
    out << YAML::Key << "ShadowStrength" << YAML::Value << light.ShadowStrength;
    out << YAML::Key << "PrefabDirty" << YAML::Value << light.PrefabDirty;
    if (s_ClearEditFlags) light.EditDirty = false;
    out << YAML::EndMap;
  }

  if (entity.HasComponent<PointLightComponent>()) {
    auto &light = entity.GetComponent<PointLightComponent>();
    out << YAML::Key << "PointLightComponent" << YAML::BeginMap;
    out << YAML::Key << "Active" << YAML::Value << light.Active;
    out << YAML::Key << "Color" << YAML::Value << light.Color;
    out << YAML::Key << "Intensity" << YAML::Value << light.Intensity;
    out << YAML::Key << "Range" << YAML::Value << light.Range;
    out << YAML::Key << "PrefabDirty" << YAML::Value << light.PrefabDirty;
    if (s_ClearEditFlags) light.EditDirty = false;
    out << YAML::EndMap;
  }

  if (entity.HasComponent<SpotLightComponent>()) {
    auto &light = entity.GetComponent<SpotLightComponent>();
    out << YAML::Key << "SpotLightComponent" << YAML::BeginMap;
    out << YAML::Key << "Active" << YAML::Value << light.Active;
    out << YAML::Key << "Color" << YAML::Value << light.Color;
    out << YAML::Key << "Intensity" << YAML::Value << light.Intensity;
    out << YAML::Key << "Range" << YAML::Value << light.Range;
    out << YAML::Key << "InnerAngle" << YAML::Value << light.InnerAngle;
    out << YAML::Key << "OuterAngle" << YAML::Value << light.OuterAngle;
    out << YAML::Key << "PrefabDirty" << YAML::Value << light.PrefabDirty;
    if (s_ClearEditFlags) light.EditDirty = false;
    out << YAML::EndMap;
  }

  if (entity.HasComponent<CameraComponent>()) {
    out << YAML::Key << "CameraComponent";
    out << YAML::BeginMap; // CameraComponent

    auto &cameraComponent = entity.GetComponent<CameraComponent>();
    auto &camera = cameraComponent.Camera;

    out << YAML::Key << "Camera" << YAML::Value;
    out << YAML::BeginMap; // Camera
    out << YAML::Key << "ProjectionType" << YAML::Value
        << (int)camera.GetProjectionType();
    out << YAML::Key << "PerspectiveFOV" << YAML::Value
        << camera.GetPerspectiveVerticalFov();
    out << YAML::Key << "PerspectiveNear" << YAML::Value
        << camera.GetPerspectiveNearClip();
    out << YAML::Key << "PerspectiveFar" << YAML::Value
        << camera.GetPerspectiveFarClip();
    out << YAML::Key << "OrthographicSize" << YAML::Value
        << camera.GetOrthographicSize();
    out << YAML::Key << "OrthographicNear" << YAML::Value
        << camera.GetOrthographicNearClip();
    out << YAML::Key << "OrthographicFar" << YAML::Value
        << camera.GetOrthographicFarClip();
    out << YAML::EndMap; // Camera

    out << YAML::Key << "Primary" << YAML::Value << cameraComponent.Primary;
    out << YAML::Key << "Active" << YAML::Value << cameraComponent.Active;
    out << YAML::Key << "AspectMode" << YAML::Value << (int)cameraComponent.AspectMode;
    out << YAML::Key << "AspectRatio" << YAML::Value << cameraComponent.AspectRatio;
    out << YAML::Key << "Resolution" << YAML::Value << cameraComponent.Resolution;
    out << YAML::Key << "IntegerScaling" << YAML::Value << cameraComponent.IntegerScaling;
    out << YAML::Key << "StretchFill" << YAML::Value << cameraComponent.StretchFill;
    out << YAML::Key << "ViewportRect" << YAML::Value << cameraComponent.ViewportRect;
    out << YAML::Key << "OrthoSizeMode" << YAML::Value << (int)cameraComponent.OrthoSizeMode;
    out << YAML::Key << "PixelsPerUnit" << YAML::Value << cameraComponent.PixelsPerUnit;
    out << YAML::Key << "ClearMode" << YAML::Value << (int)cameraComponent.ClearMode;
    out << YAML::Key << "BackgroundColor" << YAML::Value << cameraComponent.BackgroundColor;
    out << YAML::Key << "CullingMask" << YAML::Value << cameraComponent.CullingMask;
    out << YAML::Key << "PrefabDirty" << YAML::Value << cameraComponent.PrefabDirty;

    if (s_ClearEditFlags) cameraComponent.EditDirty = false;
    out << YAML::EndMap; // CameraComponent
  }

  if (entity.HasComponent<Rigidbody2DComponent>()) {
    auto &rb2d = entity.GetComponent<Rigidbody2DComponent>();

    out << YAML::Key << "Rigidbody2DComponent";
    out << YAML::BeginMap; // Rigidbody2DComponent
    out << YAML::Key << "BodyType" << YAML::Value << (int)rb2d.Type;
    out << YAML::Key << "FixedRotation" << YAML::Value << rb2d.FixedRotation;
    out << YAML::Key << "PrefabDirty" << YAML::Value << rb2d.PrefabDirty;
    if (s_ClearEditFlags) rb2d.EditDirty = false;
    out << YAML::EndMap; // Rigidbody2DComponent
  }

  if (entity.HasComponent<BoxCollider2DComponent>()) {
    auto &bc2d = entity.GetComponent<BoxCollider2DComponent>();
    out << YAML::Key << "BoxCollider2DComponent" << YAML::Value;
    out << YAML::BeginMap; // BoxCollider2DComponent
    out << YAML::Key << "Offset" << YAML::Value << bc2d.Offset;
    out << YAML::Key << "Size" << YAML::Value << bc2d.Size;
    out << YAML::Key << "Rotation" << YAML::Value << bc2d.Rotation;
    out << YAML::Key << "ShowColliderBounds" << YAML::Value << bc2d.ShowColliderBounds;
    out << YAML::Key << "IsTrigger" << YAML::Value << bc2d.IsTrigger;
    out << YAML::Key << "Density" << YAML::Value << bc2d.Density;
    out << YAML::Key << "Friction" << YAML::Value << bc2d.Friction;
    out << YAML::Key << "Restitution" << YAML::Value << bc2d.Restitution;
    out << YAML::Key << "RestitutionThreshold" << YAML::Value
        << bc2d.RestitutionThreshold;
    out << YAML::Key << "PrefabDirty" << YAML::Value << bc2d.PrefabDirty;
    if (s_ClearEditFlags) bc2d.EditDirty = false;
    out << YAML::EndMap; // BoxCollider2DComponent
  }

  if (entity.HasComponent<CircleCollider2DComponent>()) {
    auto &cc2d = entity.GetComponent<CircleCollider2DComponent>();
    out << YAML::Key << "CircleCollider2DComponent" << YAML::Value;
    out << YAML::BeginMap; // CircleCollider2DComponent
    out << YAML::Key << "Offset" << YAML::Value << cc2d.Offset;
    out << YAML::Key << "Radius" << YAML::Value << cc2d.Radius;
    out << YAML::Key << "ShowColliderBounds" << YAML::Value << cc2d.ShowColliderBounds;
    out << YAML::Key << "IsTrigger" << YAML::Value << cc2d.IsTrigger;
    out << YAML::Key << "Density" << YAML::Value << cc2d.Density;
    out << YAML::Key << "Friction" << YAML::Value << cc2d.Friction;
    out << YAML::Key << "Restitution" << YAML::Value << cc2d.Restitution;
    out << YAML::Key << "RestitutionThreshold" << YAML::Value
        << cc2d.RestitutionThreshold;
    out << YAML::Key << "PrefabDirty" << YAML::Value << cc2d.PrefabDirty;
    if (s_ClearEditFlags) cc2d.EditDirty = false;
    out << YAML::EndMap; // CircleCollider2DComponent
  }

  // ---- 3D physics ----
  auto writeCollider = [&](const char *name, Collider3DMaterial &c, const std::function<void()> &shape) {
    out << YAML::Key << name << YAML::Value << YAML::BeginMap;
    out << YAML::Key << "Active" << YAML::Value << c.Active;
    out << YAML::Key << "IsTrigger" << YAML::Value << c.IsTrigger;
    out << YAML::Key << "Offset" << YAML::Value << c.Offset;
    out << YAML::Key << "Density" << YAML::Value << c.Density;
    out << YAML::Key << "Friction" << YAML::Value << c.Friction;
    out << YAML::Key << "Restitution" << YAML::Value << c.Restitution;
    shape();
    out << YAML::Key << "PrefabDirty" << YAML::Value << c.PrefabDirty;
    if (s_ClearEditFlags) c.EditDirty = false;
    out << YAML::EndMap;
  };
  if (entity.HasComponent<Rigidbody3DComponent>()) {
    auto &rb = entity.GetComponent<Rigidbody3DComponent>();
    out << YAML::Key << "Rigidbody3DComponent" << YAML::Value << YAML::BeginMap;
    out << YAML::Key << "Active" << YAML::Value << rb.Active;
    out << YAML::Key << "BodyType" << YAML::Value << (int)rb.Type;
    out << YAML::Key << "LinearDamping" << YAML::Value << rb.LinearDamping;
    out << YAML::Key << "AngularDamping" << YAML::Value << rb.AngularDamping;
    out << YAML::Key << "GravityScale" << YAML::Value << rb.GravityScale;
    out << YAML::Key << "FixedRotation" << YAML::Value << rb.FixedRotation;
    out << YAML::Key << "Continuous" << YAML::Value << rb.Continuous;
    out << YAML::Key << "PrefabDirty" << YAML::Value << rb.PrefabDirty;
    if (s_ClearEditFlags) rb.EditDirty = false;
    out << YAML::EndMap;
  }
  if (entity.HasComponent<BoxCollider3DComponent>()) {
    auto &c = entity.GetComponent<BoxCollider3DComponent>();
    writeCollider("BoxCollider3DComponent", c, [&] {
      out << YAML::Key << "Size" << YAML::Value << c.Size;
      out << YAML::Key << "Rotation" << YAML::Value << c.Rotation;
    });
  }
  if (entity.HasComponent<SphereCollider3DComponent>()) {
    auto &c = entity.GetComponent<SphereCollider3DComponent>();
    writeCollider("SphereCollider3DComponent", c, [&] { out << YAML::Key << "Radius" << YAML::Value << c.Radius; });
  }
  if (entity.HasComponent<CapsuleCollider3DComponent>()) {
    auto &c = entity.GetComponent<CapsuleCollider3DComponent>();
    writeCollider("CapsuleCollider3DComponent", c, [&] {
      out << YAML::Key << "Radius" << YAML::Value << c.Radius;
      out << YAML::Key << "HalfHeight" << YAML::Value << c.HalfHeight;
    });
  }
  if (entity.HasComponent<MeshCollider3DComponent>()) {
    auto &c = entity.GetComponent<MeshCollider3DComponent>();
    writeCollider("MeshCollider3DComponent", c, [&] {
      out << YAML::Key << "Mesh" << YAML::Value << c.Mesh;
      out << YAML::Key << "Convex" << YAML::Value << c.Convex;
    });
  }

  if (entity.HasComponent<ScriptComponentContainer>()) {
    auto &scriptEngine = ScriptEngine::GetMutable();
    auto &container = entity.GetComponent<ScriptComponentContainer>();
    out << YAML::Key << "ScriptComponentContainer" << YAML::Value;
    out << YAML::BeginSeq; // ScriptComponentContainer Start
    for (auto &sc : container.Scripts) {
      out << YAML::BeginMap; // ScriptComponent Start
      out << YAML::Key << "ScriptComponent" << YAML::Value;
      out << YAML::BeginMap; // ScriptComponent Start
      out << YAML::Key << "ScriptID" << YAML::Value << sc.ScriptID;
      out << YAML::Key << "ClassName" << YAML::Value << sc.ClassName;
      out << YAML::Key << "PrefabDirty" << YAML::Value << sc.PrefabDirty;
      out << YAML::Key << "Fields" << YAML::Value;
      out << YAML::BeginSeq; // Fields Start
      const FieldMap &fieldMap =
          scriptEngine.GetInitializedFields(entity.GetUUID(), sc.ScriptID);
      // Sorted by field ID: the map's own order can differ between runs, and the same scene
      // must always serialize the same way (scene diffs, undo-history matching).
      std::vector<uint64_t> fieldOrder;
      fieldOrder.reserve(fieldMap.size());
      for (const auto &entry : fieldMap)
        fieldOrder.push_back(entry.first);
      std::sort(fieldOrder.begin(), fieldOrder.end());
      for (const uint64_t fieldID : fieldOrder) {
        const auto &field = fieldMap.at(fieldID);
        out << YAML::BeginMap; // Field Map Start
        out << YAML::Key << "FieldID" << YAML::Value << fieldID;
        out << YAML::Key << "FieldName" << YAML::Value << field.Field.Name;
        std::string fieldTypeStr = DataTypeToString(field.Field.Type);
        if (fieldTypeStr.empty()) {
          fieldTypeStr = field.Field.TypeName;
        }
        out << YAML::Key << "FieldType" << YAML::Value << fieldTypeStr;
        out << YAML::Key << "FieldSize" << YAML::Value << field.Field.Size;
        out << YAML::Key << "IsVector" << YAML::Value << field.Field.IsVector;

        if (field.Field.IsVector) {
          out << YAML::Key << "ElementSize" << YAML::Value
              << field.Field.ElementSize;
          std::string fieldTypeStr = DataTypeToString(field.Field.ElementType);
          if (fieldTypeStr.empty()) {
            fieldTypeStr = field.Field.ElementTypeName;
          }
          out << YAML::Key << "ElementType" << YAML::Value << fieldTypeStr;
          out << YAML::Key << "Value" << YAML::Value;
          out << YAML::BeginSeq; // Field Vector Start
          for (size_t i = 0; i < field.VectorData.GetCount(); i++) {
            const void *elementPtr =
                field.VectorData.GetElementPointer(i, field.Field.ElementSize);
            SerializeEntityScriptVector(out, field.Field.ElementType,
                                        elementPtr);
          }
          out << YAML::EndSeq; // Field Vector End
        } else {
          out << YAML::Key << "Value";
          switch (field.Field.Type) {
            case DataType::Short:
              out << YAML::Value << field.GetValue<int16_t>();
              break;
            case DataType::UShort:
              out << YAML::Value << field.GetValue<uint16_t>();
              break;
            case DataType::Int:
              out << YAML::Value << field.GetValue<int32_t>();
              break;
            case DataType::UInt:
              out << YAML::Value << field.GetValue<uint32_t>();
              break;
            case DataType::Long:
              out << YAML::Value << field.GetValue<int64_t>();
              break;
            case DataType::ULong:
              out << YAML::Value << field.GetValue<uint64_t>();
              break;
            case DataType::Float:
              out << YAML::Value << field.GetValue<float>();
              break;
            case DataType::Double:
              out << YAML::Value << field.GetValue<double>();
              break;
            case DataType::Bool:
              out << YAML::Value << field.GetValue<bool>();
              break;
            case DataType::String:
              out << YAML::Value << field.StringData;
              break;
            case DataType::Vector2:
              out << YAML::Value << field.GetValue<glm::vec2>();
              break;
            case DataType::Vector3:
              out << YAML::Value << field.GetValue<glm::vec3>();
              break;
            case DataType::Vector4:
              out << YAML::Value << field.GetValue<glm::vec4>();
              break;
            case DataType::Entity:
            CE_SCRIPT_COMPONENT_TYPES(CE_SCRIPT_COMPONENT_CASE)
            case DataType::Texture2D:
            case DataType::AudioClip:
            case DataType::AnimationClip:
            case DataType::AnimatorController:
            case DataType::Prefab:
            case DataType::ScriptComponent:
              out << YAML::Value << field.GetValue<uint64_t>();
              break;
            default:
              break;
          }
          if (s_ClearEditFlags) sc.EditDirty = false;
        }
        out << YAML::EndMap; // Field Map End
      }
      out << YAML::EndSeq; // Fields End
      out << YAML::EndMap; // ScriptComponent End
      out << YAML::EndMap; // Script Component End
    }
    if (s_ClearEditFlags) container.EditDirty = false;
    out << YAML::EndSeq; // ScriptComponentContainer end
  }

  Scene *scene = entity.GetScene();
  if (entity.HasComponent<RelationshipComponent>()) {
    auto &rc = entity.GetComponent<RelationshipComponent>();
    out << YAML::Key << "RelationshipComponent" << YAML::Value;
    out << YAML::BeginMap;
    out << YAML::Key << "ParentID" << YAML::Value << rc.Parent.uuid();
    out << YAML::Key << "Children" << YAML::Value;
    out << YAML::BeginSeq;
    for (auto &child : rc.Children) {
      if (!includeChildren) { // flat: just the child IDs (editor snapshots)
        out << (uint64_t)child;
        continue;
      }
      Entity e = scene->GetEntityByUUID(child);
      if (!e) { // a stale child ID; skipping it keeps the save valid instead of crashing
        CE_API_WARN("Skipping missing child {} of entity {}", child.uuid(), entity.GetUUID().uuid());
        continue;
      }
      SerializeEntity(out, e);
    }

    out << YAML::EndSeq;
    out << YAML::EndMap;
  }

  out << YAML::EndMap; // Entity
}

bool SceneSerializer::Serialize(const std::filesystem::path &filepath, const Ref<Scene> &scene) {
  CE_PROFILE_FUNCTION();

  YAML::Emitter out;
  out << YAML::BeginMap;
  out << YAML::Key << "Entities" << YAML::Value << YAML::BeginSeq;
  for (auto entityID : scene->GetRootEntities()) {
    Entity entity = scene->GetEntityByUUID(entityID);
    if (!entity)
      return false;

    if (entity.GetComponent<RelationshipComponent>().Parent == 0)
      SerializeEntity(out, entity);
  }
  out << YAML::EndSeq;
  out << YAML::EndMap;

  std::ofstream fout(filepath);
  fout << out.c_str();
  return true;
}

void SceneSerializer::DeserializeEntityScriptVector(
    YAML::Node &vectorNode, DataType elementType, size_t elementSize,
    VectorBuffer &outVectorData) {
  CE_PROFILE_FUNCTION();
  if (!vectorNode.IsSequence())
    return;

  size_t count = vectorNode.size();
  // Note: Ensure your VectorData class has a resize/allocation method if count
  // differs, or that outVectorData is pre-allocated to match the YAML sequence
  // size. e.g., outVectorData.Resize(count, elementSize);

  for (const auto &element : vectorNode) {
    switch (elementType) {
    case DataType::Short: {
      int16_t value = element.as<int16_t>();
      outVectorData.PushBack(sizeof(int16_t), &value);
      break;
    }
    case DataType::UShort: {
      uint16_t value = element.as<uint16_t>();
      outVectorData.PushBack(sizeof(uint16_t), &value);
      break;
    }
    case DataType::Int: {
      int32_t value = element.as<int32_t>();
      outVectorData.PushBack(sizeof(int32_t), &value);
      break;
    }
    case DataType::UInt: {
      uint32_t value = element.as<uint32_t>();
      outVectorData.PushBack(sizeof(uint32_t), &value);
      break;
    }
    case DataType::Long: {
      int64_t value = element.as<int64_t>();
      outVectorData.PushBack(sizeof(int64_t), &value);
      break;
    }
    case DataType::ULong: {
      uint64_t value = element.as<uint64_t>();
      outVectorData.PushBack(sizeof(uint64_t), &value);
      break;
    }
    case DataType::Float: {
      float value = element.as<float>();
      outVectorData.PushBack(sizeof(float), &value);
      break;
    }
    case DataType::Double: {
      double value = element.as<double>();
      outVectorData.PushBack(sizeof(double), &value);
      break;
    }
    case DataType::Bool: {
      bool value = element.as<bool>();
      outVectorData.PushBack(sizeof(bool), &value);
      break;
    }
    case DataType::Vector2: {
      glm::vec2 value = element.as<glm::vec2>();
      outVectorData.PushBack(sizeof(glm::vec2), &value);
      break;
    }
    case DataType::Vector3: {
      glm::vec3 value = element.as<glm::vec3>();
      outVectorData.PushBack(sizeof(glm::vec3), &value);
      break;
    }
    case DataType::Vector4: {
      glm::vec4 value = element.as<glm::vec4>();
      outVectorData.PushBack(sizeof(glm::vec4), &value);
      break;
    }
    case DataType::Entity:
    CE_SCRIPT_COMPONENT_TYPES(CE_SCRIPT_COMPONENT_CASE)
    case DataType::Texture2D:
    case DataType::AudioClip:
    case DataType::AnimationClip:
    case DataType::AnimatorController:
    case DataType::Prefab:
    case DataType::ScriptComponent: {
      uint64_t value = element.as<uint64_t>();
      outVectorData.PushBack(sizeof(uint64_t), &value);
      break;
    }
    default:
      break;
    }
  }
}

// Loading-screen progress for Deserialize: entities done / in the file.
static size_t s_EntitiesLoaded = 0, s_EntitiesTotal = 0;

static size_t CountEntities(const YAML::Node &entity) {
  CE_PROFILE_FUNCTION();
  size_t count = 1;
  if (auto rel = entity["RelationshipComponent"])
    for (const auto &child : rel["Children"])
      if (child.IsMap())
        count += CountEntities(child);
  return count;
}

void SceneSerializer::DeserializeEntity(YAML::Node &entity, UUID parent, Ref<Scene> scene) {
  CE_PROFILE_FUNCTION();
  uint64_t uuid = entity["Entity"].as<uint64_t>();

  std::string name;
  auto nameComponent = entity["NameComponent"];
  if (nameComponent) {
    name = nameComponent["Name"].as<std::string>();
  }
  if (s_EntitiesTotal > 0) {
    const std::string what = "Loading " + (name.empty() ? std::string("entity") : name);
    if (LoadingScreen::HasPlan())
      LoadingScreen::Step(what); // counted in the plan (PlanLoad)
    else
      LoadingScreen::Progress(++s_EntitiesLoaded, s_EntitiesTotal, what);
  }

  Entity deserializedEntity = scene->CreateEntityWithUUID(uuid, name, parent);

  if (nameComponent && deserializedEntity.HasComponent<NameComponent>()) {
    deserializedEntity.GetComponent<NameComponent>().PrefabDirty =
        nameComponent["PrefabDirty"].as<bool>(false);
  }

  std::string tag;
  auto tagComponent = entity["TagComponent"];
  if (tagComponent) {
    tag = tagComponent["Tag"].as<std::string>();
  }
  auto &tc = deserializedEntity.GetComponent<TagComponent>();
  tc.Tag = tag;
  tc.PrefabDirty = tagComponent ? tagComponent["PrefabDirty"].as<bool>(false) : false;

  std::string layer;
  auto layerComponent = entity["LayerComponent"];
  if (layerComponent) {
    layer = layerComponent["Layer"].as<std::string>();
  }
  auto &lc = deserializedEntity.GetComponent<LayerComponent>();
  lc.Layer = layer;
  lc.RenderLayers = layerComponent ? layerComponent["RenderLayers"].as<uint32_t>(1u) : 1u;
  // A layer named in an older scene (free text then): one of the project's interaction layers now.
  if (!layer.empty() && Project::GetActive() && Project::GetConfig().Layers.InteractionIndex(layer) < 0 &&
      Project::GetConfig().Layers.EnsureInteraction(layer) >= 0)
    Project::SaveActive();
  lc.PrefabDirty = layerComponent ? layerComponent["PrefabDirty"].as<bool>(false) : false;

  auto objectStateComponent = entity["ObjectStateComponent"];
  if (objectStateComponent) {
    auto &osc = deserializedEntity.GetOrAddComponent<ObjectStateComponent>();
    osc.Locked = objectStateComponent["Locked"].as<bool>(false);
    osc.SelfLocked = objectStateComponent["SelfLocked"].as<bool>(false);
    osc.HierarchyLocked = objectStateComponent["HierarchyLocked"].as<bool>(false);
    // The Hierarchy lock button used to set Locked without SelfLocked; keep those locked.
    if (osc.Locked && !osc.SelfLocked && !osc.HierarchyLocked)
      osc.SelfLocked = true;

    osc.Active = objectStateComponent["Active"].as<bool>(true);
    osc.SelfActive = objectStateComponent["SelfActive"].as<bool>(true);
    osc.HierarchyActive = objectStateComponent["HierarchyActive"].as<bool>(true);

    osc.PrefabDirty = objectStateComponent["PrefabDirty"].as<bool>(false);
    osc.PrefabAdded = objectStateComponent["PrefabAdded"].as<bool>(false);
    osc.ComponentOrder.clear();
    if (auto order = objectStateComponent["ComponentOrder"]; order && order.IsSequence())
      for (const auto &key : order)
        osc.ComponentOrder.push_back(key.as<std::string>(""));
  }

  auto prefabLinkComponent = entity["PrefabLinkComponent"];
  if (prefabLinkComponent) {
    auto &plc = deserializedEntity.GetOrAddComponent<PrefabLinkComponent>();
    plc.PrefabID = prefabLinkComponent["PrefabID"].as<UUID>();
    plc.LastKnownVersion = prefabLinkComponent["LastKnownVersion"].as<uint32_t>(0);
    plc.PrefabDirty = prefabLinkComponent["PrefabDirty"].as<bool>(false);
  }

  auto transformComponent = entity["TransformComponent"];
  if (transformComponent) {
    auto &trc = deserializedEntity.GetOrAddComponent<TransformComponent>();
    trc.LocalPosition =
        transformComponent["LocalPosition"].as<glm::vec3>(glm::vec3{0, 0, 0});
    trc.LocalRotation =
        transformComponent["LocalRotation"].as<glm::vec3>(glm::vec3{0, 0, 0});
    trc.LocalScale =
        transformComponent["LocalScale"].as<glm::vec3>(glm::vec3{1, 1, 1});
    trc.PrefabDirty = transformComponent["PrefabDirty"].as<bool>(false);
  }

  auto rectTransformComponent = entity["RectTransformComponent"];
  if (rectTransformComponent) {
    auto &rt = deserializedEntity.GetOrAddComponent<RectTransformComponent>();
    rt.AnchorPreset = (UIAnchorPreset)rectTransformComponent["AnchorPreset"].as<int>((int)UIAnchorPreset::Center);
    rt.AnchorMin = rectTransformComponent["AnchorMin"].as<glm::vec2>(glm::vec2{0.5f});
    rt.AnchorMax = rectTransformComponent["AnchorMax"].as<glm::vec2>(glm::vec2{0.5f});
    rt.Pivot = rectTransformComponent["Pivot"].as<glm::vec2>(glm::vec2{0.5f});
    rt.Position = rectTransformComponent["Position"].as<glm::vec2>(glm::vec2{0.0f});
    rt.Size = rectTransformComponent["Size"].as<glm::vec2>(glm::vec2{160.0f, 48.0f});
    rt.Rotation = rectTransformComponent["Rotation"].as<float>(0.0f);
    rt.PrefabDirty = rectTransformComponent["PrefabDirty"].as<bool>(false);
  }

  auto canvasComponent = entity["CanvasComponent"];
  if (canvasComponent) {
    auto &cv = deserializedEntity.GetOrAddComponent<CanvasComponent>();
    cv.RenderMode = (CanvasRenderMode)std::clamp(canvasComponent["RenderMode"].as<int>(0), 0, 1);
    cv.SortOrder = canvasComponent["SortOrder"].as<int32_t>(0);
    cv.RenderCamera = canvasComponent["RenderCamera"].as<AssetHandle>(AssetHandle(0));
    cv.WorldSize = canvasComponent["WorldSize"].as<glm::vec2>(glm::vec2{800.0f, 600.0f});
    cv.PixelsPerUnit = canvasComponent["PixelsPerUnit"].as<float>(100.0f);
    cv.ScaleMode = (CanvasScaleMode)canvasComponent["ScaleMode"].as<int>((int)CanvasScaleMode::ScaleWithScreenSize);
    cv.ScaleFactor = canvasComponent["ScaleFactor"].as<float>(1.0f);
    cv.ReferenceResolution = canvasComponent["ReferenceResolution"].as<glm::vec2>(glm::vec2{1920.0f, 1080.0f});
    cv.ScreenMatchMode = (CanvasScreenMatchMode)canvasComponent["ScreenMatchMode"].as<int>(0);
    cv.MatchWidthOrHeight = canvasComponent["MatchWidthOrHeight"].as<float>(0.5f);
    cv.PrefabDirty = canvasComponent["PrefabDirty"].as<bool>(false);
  }

  auto canvasGroupComponent = entity["CanvasGroupComponent"];
  if (canvasGroupComponent) {
    auto &cg = deserializedEntity.GetOrAddComponent<CanvasGroupComponent>();
    cg.Alpha = canvasGroupComponent["Alpha"].as<float>(1.0f);
    cg.Interactable = canvasGroupComponent["Interactable"].as<bool>(true);
    cg.BlocksRaycasts = canvasGroupComponent["BlocksRaycasts"].as<bool>(true);
    cg.IgnoreParentGroups = canvasGroupComponent["IgnoreParentGroups"].as<bool>(false);
    cg.PrefabDirty = canvasGroupComponent["PrefabDirty"].as<bool>(false);
  }

  if (auto node = entity["AudioSourceComponent"]) {
    auto &a = deserializedEntity.GetOrAddComponent<AudioSourceComponent>();
    const AudioSourceComponent d;
    a.Clip = node["Clip"].as<AssetHandle>(AssetHandle(0));
    a.Bus = node["Bus"].as<std::string>(d.Bus);
    a.Volume = std::max(node["Volume"].as<float>(d.Volume), 0.0f);
    a.Pitch = std::clamp(node["Pitch"].as<float>(d.Pitch), 0.01f, 8.0f);
    a.Loop = node["Loop"].as<bool>(d.Loop);
    a.PlayOnStart = node["PlayOnStart"].as<bool>(d.PlayOnStart);
    a.Spatial = node["Spatial"].as<bool>(d.Spatial);
    a.MinDistance = std::max(node["MinDistance"].as<float>(d.MinDistance), 0.01f);
    a.MaxDistance = std::max(node["MaxDistance"].as<float>(d.MaxDistance), a.MinDistance);
    a.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  }
  if (auto node = entity["AnimatorComponent"]) {
    auto &a = deserializedEntity.GetOrAddComponent<AnimatorComponent>();
    a.Controller = node["Controller"].as<AssetHandle>(AssetHandle(0));
    a.Speed = node["Speed"].as<float>(1.0f);
    a.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  }
  if (auto node = entity["AvatarComponent"]) {
    auto &a = deserializedEntity.GetOrAddComponent<AvatarComponent>();
    const AvatarComponent defaults;
    if (auto bones = node["Bones"]; bones && bones.IsMap())
      for (size_t i = 0; i < (size_t)AvatarBone::Count; ++i)
        a.Bones[i] = bones[AvatarBoneName((AvatarBone)i)].as<std::string>("");
    a.FingerPrefix = node["FingerPrefix"].as<std::string>(defaults.FingerPrefix);
    a.StepDistance = node["StepDistance"].as<float>(defaults.StepDistance);
    a.StepDuration = node["StepDuration"].as<float>(defaults.StepDuration);
    a.StepHeight = node["StepHeight"].as<float>(defaults.StepHeight);
    a.BodyTurnAngle = node["BodyTurnAngle"].as<float>(defaults.BodyTurnAngle);
    a.MaxFingerCurl = node["MaxFingerCurl"].as<float>(defaults.MaxFingerCurl);
    a.PalmDirection = node["PalmDirection"].as<glm::vec3>(defaults.PalmDirection);
    a.ElbowDirection = node["ElbowDirection"].as<glm::vec3>(defaults.ElbowDirection);
    a.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  }
  if (auto node = entity["XRRigComponent"]) {
    auto &c = deserializedEntity.GetOrAddComponent<XRRigComponent>();
    const XRRigComponent d;
    c.ResolutionScale = node["ResolutionScale"].as<float>(d.ResolutionScale);
    c.NearClip = node["NearClip"].as<float>(d.NearClip);
    c.FarClip = node["FarClip"].as<float>(d.FarClip);
    c.StandingSpace = node["StandingSpace"].as<bool>(d.StandingSpace);
    c.HandTracking = node["HandTracking"].as<bool>(d.HandTracking);
    c.ShowHandJoints = node["ShowHandJoints"].as<bool>(d.ShowHandJoints);
    c.HandModelsWithControllers = node["HandModelsWithControllers"].as<bool>(d.HandModelsWithControllers);
    c.Simulator = (XRSimulatorMode)std::clamp(node["Simulator"].as<int>((int)d.Simulator), 0, 2);
    c.SimulatedHeight = node["SimulatedHeight"].as<float>(d.SimulatedHeight);
    c.Passthrough = node["Passthrough"].as<bool>(d.Passthrough);
    c.ChromaKeyPassthrough = node["ChromaKeyPassthrough"].as<bool>(d.ChromaKeyPassthrough);
    c.ChromaKeyColor = node["ChromaKeyColor"].as<glm::vec3>(d.ChromaKeyColor);
    c.PhysicalHands = node["PhysicalHands"].as<bool>(d.PhysicalHands);
    c.ArmLength = std::max(node["ArmLength"].as<float>(d.ArmLength), 0.1f);
    c.HandRadius = std::max(node["HandRadius"].as<float>(d.HandRadius), 0.005f);
    c.HandLayers = node["HandLayers"].as<uint32_t>(d.HandLayers);
    c.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  }
  if (auto node = entity["XRGrabbableComponent"]) {
    auto &c = deserializedEntity.GetOrAddComponent<XRGrabbableComponent>();
    const XRGrabbableComponent d;
    c.GrabRadius = node["GrabRadius"].as<float>(d.GrabRadius);
    c.KeepOffset = node["KeepOffset"].as<bool>(d.KeepOffset);
    c.ThrowMultiplier = node["ThrowMultiplier"].as<float>(d.ThrowMultiplier);
    c.Haptics = node["Haptics"].as<bool>(d.Haptics);
    c.Physical = node["Physical"].as<bool>(d.Physical);
    c.BreakDistance = node["BreakDistance"].as<float>(d.BreakDistance);
    c.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  }
  if (auto node = entity["XRGrabAnchorComponent"]) {
    auto &c = deserializedEntity.GetOrAddComponent<XRGrabAnchorComponent>();
    const XRGrabAnchorComponent d;
    c.Strength = (XRGripStrength)std::clamp(node["Strength"].as<int32_t>((int32_t)d.Strength), 0, 2);
    c.Length = node["Length"].as<float>(d.Length);
    c.Radius = node["Radius"].as<float>(d.Radius);
    c.Hand = std::clamp(node["Hand"].as<int32_t>(d.Hand), -1, 1);
    c.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  }
  if (auto node = entity["XRLocomotionComponent"]) {
    auto &c = deserializedEntity.GetOrAddComponent<XRLocomotionComponent>();
    const XRLocomotionComponent d;
    c.Walk = node["Walk"].as<bool>(d.Walk);
    c.MoveSpeed = node["MoveSpeed"].as<float>(d.MoveSpeed);
    c.MoveHand = node["MoveHand"].as<int32_t>(d.MoveHand);
    c.TurnMode = (XRTurnMode)std::clamp(node["TurnMode"].as<int>((int)d.TurnMode), 0, 2);
    c.SnapAngle = node["SnapAngle"].as<float>(d.SnapAngle);
    c.TurnSpeed = node["TurnSpeed"].as<float>(d.TurnSpeed);
    c.Teleport = node["Teleport"].as<bool>(d.Teleport);
    c.TeleportReach = node["TeleportReach"].as<float>(d.TeleportReach);
    c.MaxGroundSlope = node["MaxGroundSlope"].as<float>(d.MaxGroundSlope);
    c.FollowGround = node["FollowGround"].as<bool>(d.FollowGround);
    c.StepHeight = node["StepHeight"].as<float>(d.StepHeight);
    c.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  }
  if (auto node = entity["XRUIPointerComponent"]) {
    auto &c = deserializedEntity.GetOrAddComponent<XRUIPointerComponent>();
    const XRUIPointerComponent d;
    c.Hand = node["Hand"].as<int32_t>(d.Hand);
    c.MaxDistance = node["MaxDistance"].as<float>(d.MaxDistance);
    c.IdleLength = node["IdleLength"].as<float>(d.IdleLength);
    c.ShowLaser = node["ShowLaser"].as<bool>(d.ShowLaser);
    c.Haptics = node["Haptics"].as<bool>(d.Haptics);
    c.Touch = node["Touch"].as<bool>(d.Touch);
    c.TouchHover = node["TouchHover"].as<float>(d.TouchHover);
    c.TouchPress = node["TouchPress"].as<float>(d.TouchPress);
    c.TouchRelease = node["TouchRelease"].as<float>(d.TouchRelease);
    c.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  }
  if (auto node = entity["XRHandModelComponent"]) {
    auto &c = deserializedEntity.GetOrAddComponent<XRHandModelComponent>();
    const XRHandModelComponent d;
    c.Hand = node["Hand"].as<int32_t>(d.Hand);
    c.Color = node["Color"].as<glm::vec4>(d.Color);
    c.Thickness = node["Thickness"].as<float>(d.Thickness);
    c.PalmThickness = node["PalmThickness"].as<float>(d.PalmThickness);
    c.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  }
  if (auto node = entity["XRAvatarComponent"]) {
    auto &c = deserializedEntity.GetOrAddComponent<XRAvatarComponent>();
    const XRAvatarComponent d;
    c.OwnHeadRenderLayer = node["OwnHeadRenderLayer"].as<int32_t>(d.OwnHeadRenderLayer);
    c.HideRigHands = node["HideRigHands"].as<bool>(d.HideRigHands);
    c.HeadOffset = node["HeadOffset"].as<glm::vec3>(d.HeadOffset);
    c.HandOffset = node["HandOffset"].as<glm::vec3>(d.HandOffset);
    c.HandRotation = node["HandRotation"].as<glm::vec3>(d.HandRotation);
    c.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  }
  if (auto node = entity["NetworkObjectComponent"]) {
    auto &n = deserializedEntity.GetOrAddComponent<NetworkObjectComponent>();
    n.SyncTransform = node["SyncTransform"].as<bool>(true);
    n.SyncScale = node["SyncScale"].as<bool>(false);
    n.Transferable = node["Transferable"].as<bool>(false);
    const std::string authority = node["Authority"].as<std::string>("Server");
    n.Authority = authority == "Owner"       ? NetworkAuthority::Owner
                  : authority == "Predicted" ? NetworkAuthority::Predicted
                                             : NetworkAuthority::Server;
    n.Interpolate = node["Interpolate"].as<bool>(true);
    n.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  }
  if (auto node = entity["AudioListenerComponent"]) {
    auto &l = deserializedEntity.GetOrAddComponent<AudioListenerComponent>();
    l.Active = node["Active"].as<bool>(true);
    l.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  }

  if (auto node = entity["GridLayoutComponent"]) {
    auto &g = deserializedEntity.GetOrAddComponent<GridLayoutComponent>();
    const GridLayoutComponent d;
    g.CellSize = node["CellSize"].as<glm::vec2>(d.CellSize);
    g.Spacing = node["Spacing"].as<glm::vec2>(d.Spacing);
    g.Padding = node["Padding"].as<glm::vec4>(d.Padding);
    g.Constraint = (GridConstraint)std::clamp(node["Constraint"].as<int>(0), 0, 2);
    g.ConstraintCount = std::max(node["ConstraintCount"].as<int>(d.ConstraintCount), 1);
    g.StartAxis = (GridStartAxis)std::clamp(node["StartAxis"].as<int>(0), 0, 1);
    g.Alignment = (GridAlignment)std::clamp(node["Alignment"].as<int>(0), 0, 2);
    g.Mask = node["Mask"].as<bool>(d.Mask);
    g.ScrollHorizontal = node["ScrollHorizontal"].as<bool>(d.ScrollHorizontal);
    g.ScrollVertical = node["ScrollVertical"].as<bool>(d.ScrollVertical);
    g.ScrollSensitivity = node["ScrollSensitivity"].as<float>(d.ScrollSensitivity);
    g.HorizontalScrollbar = (ScrollbarVisibility)std::clamp(node["HorizontalScrollbar"].as<int>(1), 0, 2);
    g.VerticalScrollbar = (ScrollbarVisibility)std::clamp(node["VerticalScrollbar"].as<int>(1), 0, 2);
    g.ScrollbarWidth = node["ScrollbarWidth"].as<float>(d.ScrollbarWidth);
    g.ScrollbarColor = node["ScrollbarColor"].as<glm::vec4>(d.ScrollbarColor);
    g.ScrollbarTrackColor = node["ScrollbarTrackColor"].as<glm::vec4>(d.ScrollbarTrackColor);
    g.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  }

  auto panelComponent = entity["PanelComponent"];
  if (panelComponent) {
    auto &pc = deserializedEntity.GetOrAddComponent<PanelComponent>();
    pc.Color = panelComponent["Color"].as<glm::vec4>(glm::vec4{1.0f, 1.0f, 1.0f, 0.9f});
    pc.Texture = panelComponent["Texture"].as<AssetHandle>(AssetHandle(0));
    pc.RaycastTarget = panelComponent["RaycastTarget"].as<bool>(true);
    pc.Atlas = panelComponent["Atlas"].as<AssetHandle>(AssetHandle(0));
    pc.AtlasRegion = panelComponent["AtlasRegion"].as<std::string>("");
    pc.PrefabDirty = panelComponent["PrefabDirty"].as<bool>(false);
  }

  auto textComponent = entity["TextComponent"];
  if (textComponent) {
    auto &tc = deserializedEntity.GetOrAddComponent<TextComponent>();
    const TextComponent defaults;
    tc.Text = textComponent["Text"].as<std::string>(defaults.Text);
    tc.Font = textComponent["Font"].as<AssetHandle>(AssetHandle(0));
    tc.FontSize = textComponent["FontSize"].as<float>(defaults.FontSize);
    tc.AutoSize = textComponent["AutoSize"].as<bool>(defaults.AutoSize);
    tc.MinFontSize = textComponent["MinFontSize"].as<float>(defaults.MinFontSize);
    tc.MaxFontSize = textComponent["MaxFontSize"].as<float>(defaults.MaxFontSize);
    tc.Color = textComponent["Color"].as<glm::vec4>(defaults.Color);
    tc.Alignment = (TextAlignment)std::clamp(textComponent["Alignment"].as<int>(0), 0, 2);
    tc.VerticalAlignment = (TextVerticalAlignment)std::clamp(textComponent["VerticalAlignment"].as<int>(0), 0, 2);
    tc.Wrap = textComponent["Wrap"].as<bool>(defaults.Wrap);
    tc.LineSpacing = textComponent["LineSpacing"].as<float>(defaults.LineSpacing);
    tc.CharacterSpacing = textComponent["CharacterSpacing"].as<float>(defaults.CharacterSpacing);
    tc.RaycastTarget = textComponent["RaycastTarget"].as<bool>(defaults.RaycastTarget);
    tc.PrefabDirty = textComponent["PrefabDirty"].as<bool>(false);
  }

  auto sliderComponent = entity["SliderComponent"];
  if (sliderComponent) {
    auto &sc = deserializedEntity.GetOrAddComponent<SliderComponent>();
    const SliderComponent defaults;
    sc.MinValue = sliderComponent["MinValue"].as<float>(defaults.MinValue);
    sc.MaxValue = sliderComponent["MaxValue"].as<float>(defaults.MaxValue);
    sc.Value = sliderComponent["Value"].as<float>(defaults.Value);
    sc.WholeNumbers = sliderComponent["WholeNumbers"].as<bool>(defaults.WholeNumbers);
    sc.Direction = (UISliderDirection)std::clamp(sliderComponent["Direction"].as<int>(0), 0, 3);
    sc.FillPath = sliderComponent["FillPath"].as<std::string>(defaults.FillPath);
    sc.HandlePath = sliderComponent["HandlePath"].as<std::string>(defaults.HandlePath);
    sc.PrefabDirty = sliderComponent["PrefabDirty"].as<bool>(false);
  }

  auto dropdownComponent = entity["DropdownComponent"];
  if (dropdownComponent) {
    auto &dc = deserializedEntity.GetOrAddComponent<DropdownComponent>();
    const DropdownComponent defaults;
    dc.Options.clear();
    if (auto options = dropdownComponent["Options"]; options && options.IsSequence())
      for (const auto &option : options)
        dc.Options.push_back(option.as<std::string>(""));
    dc.Value = dropdownComponent["Value"].as<int32_t>(0);
    dc.CaptionPath = dropdownComponent["CaptionPath"].as<std::string>(defaults.CaptionPath);
    dc.ItemHeight = dropdownComponent["ItemHeight"].as<float>(defaults.ItemHeight);
    dc.FontSize = dropdownComponent["FontSize"].as<float>(defaults.FontSize);
    dc.TextPadding = dropdownComponent["TextPadding"].as<float>(defaults.TextPadding);
    dc.Font = dropdownComponent["Font"].as<AssetHandle>(AssetHandle(0));
    dc.ListColor = dropdownComponent["ListColor"].as<glm::vec4>(defaults.ListColor);
    dc.ItemHighlightColor = dropdownComponent["ItemHighlightColor"].as<glm::vec4>(defaults.ItemHighlightColor);
    dc.ItemSelectedColor = dropdownComponent["ItemSelectedColor"].as<glm::vec4>(defaults.ItemSelectedColor);
    dc.TextColor = dropdownComponent["TextColor"].as<glm::vec4>(defaults.TextColor);
    dc.PrefabDirty = dropdownComponent["PrefabDirty"].as<bool>(false);
  }

  if (auto node = entity["InputTextComponent"]) {
    auto &it = deserializedEntity.GetOrAddComponent<InputTextComponent>();
    const InputTextComponent defaults;
    it.Text = node["Text"].as<std::string>("");
    it.Placeholder = node["Placeholder"].as<std::string>(defaults.Placeholder);
    it.UpdateOn = node["UpdateOn"].as<std::string>("OnEdit") == "OnReturn" ? UIInputTextUpdate::OnReturn
                                                                           : UIInputTextUpdate::OnEdit;
    it.CharacterLimit = node["CharacterLimit"].as<int32_t>(0);
    it.SelectAllOnFocus = node["SelectAllOnFocus"].as<bool>(false);
    it.Password = node["Password"].as<bool>(false);
    it.Font = node["Font"].as<AssetHandle>(AssetHandle(0));
    it.FontSize = node["FontSize"].as<float>(defaults.FontSize);
    it.Alignment = (TextAlignment)std::clamp(node["Alignment"].as<int>(0), 0, 2);
    it.TextColor = node["TextColor"].as<glm::vec4>(defaults.TextColor);
    it.PlaceholderColor = node["PlaceholderColor"].as<glm::vec4>(defaults.PlaceholderColor);
    it.CaretColor = node["CaretColor"].as<glm::vec4>(defaults.CaretColor);
    it.SelectionColor = node["SelectionColor"].as<glm::vec4>(defaults.SelectionColor);
    it.Padding = node["Padding"].as<glm::vec2>(defaults.Padding);
    it.PrefabDirty = node["PrefabDirty"].as<bool>(false);
    DeserializeUIEvents(node["Events"], it.Events, [](size_t i) { return UIInputTextEventName((UIInputTextEvent)i); });
  }

  auto buttonVisualComponent = entity["ButtonVisualComponent"];
  if (buttonVisualComponent) {
    auto &bv = deserializedEntity.GetOrAddComponent<ButtonVisualComponent>();
    bv.NormalColor = buttonVisualComponent["NormalColor"].as<glm::vec4>(glm::vec4{1.0f});
    bv.Texture = buttonVisualComponent["Texture"].as<AssetHandle>(AssetHandle(0));
    bv.RaycastTarget = buttonVisualComponent["RaycastTarget"].as<bool>(true);
    DeserializeUIEvents(buttonVisualComponent["Events"], bv.Events, [](size_t i) { return UIButtonEventName((UIButtonEvent)i); });
    bv.Atlas = buttonVisualComponent["Atlas"].as<AssetHandle>(AssetHandle(0));
    bv.AtlasRegion = buttonVisualComponent["AtlasRegion"].as<std::string>("");
    bv.PrefabDirty = buttonVisualComponent["PrefabDirty"].as<bool>(false);
  }

  auto selectableComponent = entity["SelectableComponent"];
  if (selectableComponent) {
    auto &sel = deserializedEntity.GetOrAddComponent<SelectableComponent>();
    SelectableComponent defaults; // single source of truth for default tints
    sel.Interactable = selectableComponent["Interactable"].as<bool>(true);
    sel.Navigable = selectableComponent["Navigable"].as<bool>(true);
    sel.Transition = (UITransition)selectableComponent["Transition"].as<int>((int)UITransition::ColorTint);
    sel.NormalTint = selectableComponent["NormalTint"].as<glm::vec4>(defaults.NormalTint);
    sel.HighlightedTint = selectableComponent["HighlightedTint"].as<glm::vec4>(defaults.HighlightedTint);
    sel.PressedTint = selectableComponent["PressedTint"].as<glm::vec4>(defaults.PressedTint);
    sel.SelectedTint = selectableComponent["SelectedTint"].as<glm::vec4>(defaults.SelectedTint);
    sel.DisabledTint = selectableComponent["DisabledTint"].as<glm::vec4>(defaults.DisabledTint);
    sel.FadeDuration = selectableComponent["FadeDuration"].as<float>(defaults.FadeDuration);
    sel.TintChildren = selectableComponent["TintChildren"].as<bool>(false);
    sel.PrefabDirty = selectableComponent["PrefabDirty"].as<bool>(false);
  }

  auto eventSystemComponent = entity["EventSystemComponent"];
  if (eventSystemComponent) {
    auto &es = deserializedEntity.GetOrAddComponent<EventSystemComponent>();
    es.PointerInput = eventSystemComponent["PointerInput"].as<bool>(true);
    es.NavigationInput = eventSystemComponent["NavigationInput"].as<bool>(true);
    es.DeselectOnEmptyClick = eventSystemComponent["DeselectOnEmptyClick"].as<bool>(true);
    es.DragThreshold = eventSystemComponent["DragThreshold"].as<float>(8.0f);
    es.DoubleClickTime = eventSystemComponent["DoubleClickTime"].as<float>(0.3f);
    es.FirstSelected = UUID(eventSystemComponent["FirstSelected"].as<uint64_t>(0));
    es.PrefabDirty = eventSystemComponent["PrefabDirty"].as<bool>(false);
  }

  auto spriteRendererComponent = entity["SpriteRendererComponent"];
  if (spriteRendererComponent) {
    auto &src = deserializedEntity.GetOrAddComponent<SpriteRendererComponent>();
    src.Color = spriteRendererComponent["Color"].as<glm::vec4>();
    src.Texture = spriteRendererComponent["Texture"].as<AssetHandle>();
    src.TilingFactor = spriteRendererComponent["Tiling"].as<float>();
    src.Atlas = spriteRendererComponent["Atlas"].as<AssetHandle>(AssetHandle(0));
    src.AtlasRegion = spriteRendererComponent["AtlasRegion"].as<std::string>("");
    src.Shader = spriteRendererComponent["Shader"].as<AssetHandle>(AssetHandle(0));
    src.PrefabDirty = spriteRendererComponent["PrefabDirty"].as<bool>(false);
  }

  auto circleRendererComponent = entity["CircleRendererComponent"];
  if (circleRendererComponent) {
    auto &crc = deserializedEntity.GetOrAddComponent<CircleRendererComponent>();
    crc.Color = circleRendererComponent["Color"].as<glm::vec4>();
    crc.Thickness = circleRendererComponent["Thickness"].as<float>();
    crc.Fade = circleRendererComponent["Fade"].as<float>();
    crc.PrefabDirty = circleRendererComponent["PrefabDirty"].as<bool>(false);
  }

  if (auto node = entity["MeshRendererComponent"]) {
    auto &mrc = deserializedEntity.GetOrAddComponent<MeshRendererComponent>();
    mrc.Active = node["Active"].as<bool>(true);
    mrc.Mesh = node["Mesh"].as<UUID>(UUID(0));
    mrc.Materials.clear();
    if (const YAML::Node materials = node["Materials"]; materials && materials.IsSequence())
      for (const YAML::Node &m : materials)
        mrc.Materials.push_back(m.as<UUID>(UUID(0)));
    mrc.Lod = std::min(node["Lod"].as<uint32_t>(0), Mesh::kMaxLods - 1);
    mrc.CastShadows = node["CastShadows"].as<bool>(true);
    mrc.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  }

  if (auto node = entity["DirectionalLightComponent"]) {
    auto &light = deserializedEntity.GetOrAddComponent<DirectionalLightComponent>();
    light.Active = node["Active"].as<bool>(true);
    light.Color = node["Color"].as<glm::vec3>(glm::vec3(1.0f));
    light.Intensity = node["Intensity"].as<float>(1.0f);
    light.AmbientColor = node["AmbientColor"].as<glm::vec3>(light.AmbientColor);
    light.CastShadows = node["CastShadows"].as<bool>(true);
    light.ShadowStrength = node["ShadowStrength"].as<float>(1.0f);
    light.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  }

  if (auto node = entity["PointLightComponent"]) {
    auto &light = deserializedEntity.GetOrAddComponent<PointLightComponent>();
    light.Active = node["Active"].as<bool>(true);
    light.Color = node["Color"].as<glm::vec3>(glm::vec3(1.0f));
    light.Intensity = node["Intensity"].as<float>(8.0f);
    light.Range = node["Range"].as<float>(10.0f);
    light.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  }

  if (auto node = entity["SpotLightComponent"]) {
    auto &light = deserializedEntity.GetOrAddComponent<SpotLightComponent>();
    const SpotLightComponent defaults;
    light.Active = node["Active"].as<bool>(true);
    light.Color = node["Color"].as<glm::vec3>(glm::vec3(1.0f));
    light.Intensity = node["Intensity"].as<float>(defaults.Intensity);
    light.Range = node["Range"].as<float>(defaults.Range);
    light.InnerAngle = node["InnerAngle"].as<float>(defaults.InnerAngle);
    light.OuterAngle = node["OuterAngle"].as<float>(defaults.OuterAngle);
    light.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  }

  auto cameraComponent = entity["CameraComponent"];
  if (cameraComponent) {
    auto &cc = deserializedEntity.AddComponent<CameraComponent>();

    const auto &cameraProps = cameraComponent["Camera"];
    cc.Camera.SetProjectionType(
        (SceneCamera::ProjectionType)cameraProps["ProjectionType"].as<int>());

    cc.Camera.SetPerspectiveVerticalFov(
        cameraProps["PerspectiveFOV"].as<float>());
    cc.Camera.SetPerspectiveNearClip(
        cameraProps["PerspectiveNear"].as<float>());
    cc.Camera.SetPerspectiveFarClip(cameraProps["PerspectiveFar"].as<float>());

    cc.Camera.SetOrthographicSize(cameraProps["OrthographicSize"].as<float>());
    cc.Camera.SetOrthographicNearClip(
        cameraProps["OrthographicNear"].as<float>());
    cc.Camera.SetOrthographicFarClip(
        cameraProps["OrthographicFar"].as<float>());

    cc.Primary = cameraComponent["Primary"].as<bool>();
    cc.Active = cameraComponent["Active"].as<bool>(true);

    if (cameraComponent["AspectMode"])
      cc.AspectMode = (CameraAspectMode)cameraComponent["AspectMode"].as<int>(0);
    else if (cameraComponent["FixedAspectRatio"].as<bool>(false))
      cc.AspectMode = CameraAspectMode::Ratio; // migrate old scenes

    cc.AspectRatio = cameraComponent["AspectRatio"].as<glm::vec2>(glm::vec2{16.0f, 9.0f});
    cc.Resolution = cameraComponent["Resolution"].as<glm::vec2>(glm::vec2{1920.0f, 1080.0f});
    cc.IntegerScaling = cameraComponent["IntegerScaling"].as<bool>(false);
    cc.StretchFill = cameraComponent["StretchFill"].as<bool>(true);
    cc.ViewportRect = cameraComponent["ViewportRect"].as<glm::vec4>(glm::vec4{0, 0, 1, 1});
    cc.OrthoSizeMode = (CameraSizeMode)cameraComponent["OrthoSizeMode"].as<int>(0);
    cc.PixelsPerUnit = cameraComponent["PixelsPerUnit"].as<float>(100.0f);
    cc.ClearMode = (CameraClearMode)cameraComponent["ClearMode"].as<int>(0);
    cc.BackgroundColor = cameraComponent["BackgroundColor"].as<glm::vec4>(glm::vec4{0.1f, 0.1f, 0.1f, 1.0f});
    cc.CullingMask = cameraComponent["CullingMask"].as<uint32_t>(0xFFFFFFFFu);
    cc.PrefabDirty = cameraComponent["PrefabDirty"].as<bool>(false);
  }

  auto rigidBody2DComponent = entity["Rigidbody2DComponent"];
  if (rigidBody2DComponent) {
    auto &rb2d = deserializedEntity.AddComponent<Rigidbody2DComponent>();
    rb2d.Type = (Rigidbody2DComponent::BodyType)rigidBody2DComponent["BodyType"]
                    .as<int>();
    rb2d.FixedRotation = rigidBody2DComponent["FixedRotation"].as<bool>();
    rb2d.PrefabDirty = rigidBody2DComponent["PrefabDirty"].as<bool>(false);
  }

  auto boxCollider2D = entity["BoxCollider2DComponent"];
  if (boxCollider2D) {
    auto &bc2d = deserializedEntity.AddComponent<BoxCollider2DComponent>();

    bc2d.Offset = boxCollider2D["Offset"].as<glm::vec2>();
    bc2d.Size = boxCollider2D["Size"].as<glm::vec2>();
    bc2d.Rotation = boxCollider2D["Rotation"].as<float>();
    bc2d.ShowColliderBounds = boxCollider2D["ShowColliderBounds"].as<bool>();
    bc2d.IsTrigger = boxCollider2D["IsTrigger"].as<bool>(false);
    bc2d.Density = boxCollider2D["Density"].as<float>();
    bc2d.Friction = boxCollider2D["Friction"].as<float>();
    bc2d.Restitution = boxCollider2D["Restitution"].as<float>();
    bc2d.RestitutionThreshold =
        boxCollider2D["RestitutionThreshold"].as<float>();
    bc2d.PrefabDirty = boxCollider2D["PrefabDirty"].as<bool>(false);
  }

  auto circleCollider2D = entity["CircleCollider2DComponent"];
  if (circleCollider2D) {
    auto &cc2d = deserializedEntity.AddComponent<CircleCollider2DComponent>();

    cc2d.Offset = circleCollider2D["Offset"].as<glm::vec2>();
    cc2d.Radius = circleCollider2D["Radius"].as<float>();
    cc2d.ShowColliderBounds = circleCollider2D["ShowColliderBounds"].as<bool>();
    cc2d.IsTrigger = circleCollider2D["IsTrigger"].as<bool>(false);
    cc2d.Density = circleCollider2D["Density"].as<float>();
    cc2d.Friction = circleCollider2D["Friction"].as<float>();
    cc2d.Restitution = circleCollider2D["Restitution"].as<float>();
    cc2d.RestitutionThreshold =
        circleCollider2D["RestitutionThreshold"].as<float>();
    cc2d.PrefabDirty = circleCollider2D["PrefabDirty"].as<bool>(false);
  }

  // ---- 3D physics ----
  auto readCollider = [](const YAML::Node &node, Collider3DMaterial &c) {
    c.Active = node["Active"].as<bool>(true);
    c.IsTrigger = node["IsTrigger"].as<bool>(false);
    c.Offset = node["Offset"].as<glm::vec3>(glm::vec3(0.0f));
    c.Density = node["Density"].as<float>(1.0f);
    c.Friction = node["Friction"].as<float>(0.5f);
    c.Restitution = node["Restitution"].as<float>(0.0f);
    c.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  };
  if (auto node = entity["Rigidbody3DComponent"]) {
    auto &rb = deserializedEntity.GetOrAddComponent<Rigidbody3DComponent>();
    rb.Active = node["Active"].as<bool>(true);
    rb.Type = (Rigidbody3DComponent::BodyType)std::clamp(node["BodyType"].as<int>(2), 0, 2);
    rb.LinearDamping = node["LinearDamping"].as<float>(0.0f);
    rb.AngularDamping = node["AngularDamping"].as<float>(0.05f);
    rb.GravityScale = node["GravityScale"].as<float>(1.0f);
    rb.FixedRotation = node["FixedRotation"].as<bool>(false);
    rb.Continuous = node["Continuous"].as<bool>(false);
    rb.PrefabDirty = node["PrefabDirty"].as<bool>(false);
  }
  if (auto node = entity["BoxCollider3DComponent"]) {
    auto &c = deserializedEntity.GetOrAddComponent<BoxCollider3DComponent>();
    readCollider(node, c);
    c.Size = node["Size"].as<glm::vec3>(glm::vec3(0.5f));
    c.Rotation = node["Rotation"].as<glm::vec3>(glm::vec3(0.0f));
  }
  if (auto node = entity["SphereCollider3DComponent"]) {
    auto &c = deserializedEntity.GetOrAddComponent<SphereCollider3DComponent>();
    readCollider(node, c);
    c.Radius = node["Radius"].as<float>(0.5f);
  }
  if (auto node = entity["CapsuleCollider3DComponent"]) {
    auto &c = deserializedEntity.GetOrAddComponent<CapsuleCollider3DComponent>();
    readCollider(node, c);
    c.Radius = node["Radius"].as<float>(0.5f);
    c.HalfHeight = node["HalfHeight"].as<float>(0.5f);
  }
  if (auto node = entity["MeshCollider3DComponent"]) {
    auto &c = deserializedEntity.GetOrAddComponent<MeshCollider3DComponent>();
    readCollider(node, c);
    c.Mesh = node["Mesh"].as<AssetHandle>(AssetHandle(0));
    c.Convex = node["Convex"].as<bool>(true);
  }

  auto scriptComponentContainer = entity["ScriptComponentContainer"];
  if (scriptComponentContainer) {
    auto &scriptEngine = ScriptEngine::GetMutable();
    auto &scc = deserializedEntity.AddComponent<ScriptComponentContainer>();
    for (auto scriptEntry : scriptComponentContainer) {
      auto scriptComponent = scriptEntry["ScriptComponent"];
      if (scriptComponent) {
        uint64_t scriptID = scriptComponent["ScriptID"].as<uint64_t>();
        std::string className = scriptComponent["ClassName"].as<std::string>();
        ScriptComponent &sc = deserializedEntity.AddScriptComponent();
        sc.ScriptID = scriptID;
        sc.ClassName = className;
        sc.PrefabDirty = scriptComponent["PrefabDirty"].as<bool>(false);

        scc.LoadedScriptNames.push_back(className);

        auto &fieldMap = scriptEngine.GetScriptFieldMap(uuid)[scriptID];

        auto fieldsSeq = scriptComponent["Fields"];
        if (fieldsSeq) {
          for (auto field : fieldsSeq) {
            uint64_t fieldID = field["FieldID"].as<uint64_t>();
            ScriptFieldInstance &sfi = fieldMap[fieldID];

            sfi.Field.Name = field["FieldName"].as<std::string>();
            sfi.Field.Type =
                StringToDataType(field["FieldType"].as<std::string>());
            sfi.Field.TypeName = field["FieldType"].as<std::string>();
            sfi.Field.Size = field["FieldSize"].as<uint64_t>();

            sfi.Field.IsVector = field["IsVector"].as<bool>();

            if (sfi.Field.IsVector) {
              sfi.Field.ElementSize = field["ElementSize"].as<uint64_t>();
              sfi.Field.ElementType =
                  StringToDataType(field["ElementType"].as<std::string>());
              sfi.Field.ElementTypeName =
                  field["ElementType"].as<std::string>();
              auto valueSeq = field["Value"];
              if (valueSeq && valueSeq.IsSequence()) {
                DeserializeEntityScriptVector(valueSeq, sfi.Field.ElementType,
                                              sfi.Field.ElementSize,
                                              sfi.VectorData);
              }
            } else {
              sfi.TrivialData.Allocate(sfi.Field.Size);

              switch (sfi.Field.Type) {
              case DataType::Float:
                sfi.SetValue(field["Value"].as<float>());
                break;
              case DataType::Double:
                sfi.SetValue(field["Value"].as<double>());
                break;
              case DataType::Bool:
                sfi.SetValue(field["Value"].as<bool>());
                break;
              case DataType::String:
                sfi.StringData = field["Value"].as<std::string>("");
                break;
              case DataType::Short:
                sfi.SetValue(field["Value"].as<int16_t>());
                break;
              case DataType::UShort:
                sfi.SetValue(field["Value"].as<uint16_t>());
                break;
              case DataType::Int:
                sfi.SetValue(field["Value"].as<int32_t>());
                break;
              case DataType::UInt:
                sfi.SetValue(field["Value"].as<uint32_t>());
                break;
              case DataType::Long:
                sfi.SetValue(field["Value"].as<int64_t>());
                break;
              case DataType::ULong:
                sfi.SetValue(field["Value"].as<uint64_t>());
                break;
              case DataType::Vector2:
                sfi.SetValue(field["Value"].as<glm::vec2>());
                break;
              case DataType::Vector3:
                sfi.SetValue(field["Value"].as<glm::vec3>());
                break;
              case DataType::Vector4:
                sfi.SetValue(field["Value"].as<glm::vec4>());
                break;
              case DataType::Entity:
              CE_SCRIPT_COMPONENT_TYPES(CE_SCRIPT_COMPONENT_CASE)
              case DataType::Texture2D:
              case DataType::AudioClip:
              case DataType::AnimationClip:
              case DataType::AnimatorController:
              case DataType::Prefab:
              case DataType::ScriptComponent:
                sfi.SetValue(field["Value"].as<uint64_t>());
                break;
              default:
                break;
              }
            }
          }
        }
      }
    }
  }

  auto relationshipComponent = entity["RelationshipComponent"];
  if (relationshipComponent) {
    auto &rc = deserializedEntity.GetComponent<RelationshipComponent>();
    rc.Parent = parent;
    for (auto child : relationshipComponent["Children"]) {
      DeserializeEntity(child, uuid, scene);
    }
  }
}

static void CollectFonts(const YAML::Node &entity, std::vector<AssetHandle> &fonts) {
  CE_PROFILE_FUNCTION();
  for (const char *key : {"TextComponent", "DropdownComponent"})
    if (auto component = entity[key])
      fonts.push_back(component["Font"].as<AssetHandle>(AssetHandle(0)));
  if (auto rel = entity["RelationshipComponent"])
    for (const auto &child : rel["Children"])
      if (child.IsMap())
        CollectFonts(child, fonts);
}

size_t SceneSerializer::PlanLoad(const std::filesystem::path &path, std::vector<AssetHandle> &fonts) {
  CE_PROFILE_FUNCTION();
  YAML::Node data;
  try {
    data = YAML::LoadFile(path);
  } catch (const YAML::Exception &) {
    return 0;
  }
  size_t entities = 0;
  if (auto list = data["Entities"])
    for (const auto &entity : list) {
      entities += CountEntities(entity);
      CollectFonts(entity, fonts);
    }
  return entities;
}

bool SceneSerializer::Deserialize(const std::filesystem::path &filepath, Ref<Scene> scene) {
  CE_PROFILE_FUNCTION();

  YAML::Node data;
  try {
    data = YAML::LoadFile(filepath);
  } catch (const YAML::Exception &ex) {
    CE_API_ERROR("Failed to load .catengine file '{0}'\n       {1}", filepath.generic_string(),
                 ex.what());
    return false;
  }

  auto entities = data["Entities"];
  if (entities) {
    s_EntitiesLoaded = 0;
    s_EntitiesTotal = 0;
    // A value that isn't what it should be (an ID too large for 64 bits, text for a number)
    // fails this file, not the program.
    try {
      for (const auto &entity : entities)
        s_EntitiesTotal += CountEntities(entity);
      for (auto entity : entities) {
        DeserializeEntity(entity, UUID(0), scene);
      }
    } catch (const YAML::Exception &ex) {
      s_EntitiesTotal = 0;
      CE_API_ERROR("Failed to load '{0}': {1}", filepath.generic_string(), ex.what());
      return false;
    }
    s_EntitiesTotal = 0;
  }
  LoadingScreen::Status("Linking the hierarchy");
  scene->RegisterParents();
  scene->RefreshActiveStates();
  return true;
}

} // namespace CatEngine
