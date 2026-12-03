#include "cepch.h" // IWYU pragma: keep

#include "Physics.h"

#include "CatEngine/Math/Math.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/Mesh.h"
#include "CatEngine/Scene/Components/3D/MeshRenderer.h"
#include "CatEngine/Scene/Components/Physics/BoxCollider2D.h"
#include "CatEngine/Scene/Components/Physics/CircleCollider2D.h"
#include "CatEngine/Scene/Components/Physics/Physics3D.h"
#include "CatEngine/Scene/Components/Physics/Rigidbody2D.h"
#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Scene.h"
#include "CatEngine/Scripting/ScriptEngine.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace CatEngine {

using CatPhysics::Dimension;

namespace {

CatPhysics::Vec3 ToCP(const glm::vec3 &v) { return {v.x, v.y, v.z}; }

// An angle (difference) brought into [-pi, pi).
float WrapAngle(float a) { return a - glm::two_pi<float>() * std::floor((a + glm::pi<float>()) / glm::two_pi<float>()); }

// A rotation as Euler angles, written as close as possible to how the transform already has it.
// One rotation has two Euler triples (yaw past 90 degrees comes back from glm::eulerAngles as
// (180, 180 - yaw, 180)), and each angle has its turns: picking another than the transform's own
// makes a script that sets one angle (rotation.y = yaw) suddenly turn the object somewhere else,
// and flip which way it turns.
glm::vec3 EulerNear(const glm::quat &rotation, const glm::vec3 &current) {
  // Not turned (physics didn't rotate it: fixed rotation, at rest): kept exactly as written.
  if (std::abs(glm::dot(glm::normalize(glm::quat(current)), glm::normalize(rotation))) > 1.0f - 1e-6f)
    return current;
  const glm::vec3 e = glm::eulerAngles(rotation);
  const glm::vec3 other(e.x + glm::pi<float>(), glm::pi<float>() - e.y, e.z + glm::pi<float>());
  auto nearest = [&](const glm::vec3 &a) {
    return current + glm::vec3(WrapAngle(a.x - current.x), WrapAngle(a.y - current.y), WrapAngle(a.z - current.z));
  };
  const glm::vec3 a = nearest(e), b = nearest(other);
  const glm::vec3 da = a - current, db = b - current;
  return glm::dot(da, da) <= glm::dot(db, db) ? a : b;
}
glm::vec3 FromCP(const CatPhysics::Vec3 &v) { return {v.x, v.y, v.z}; }
CatPhysics::Quat ToCP(const glm::quat &q) { return {q.x, q.y, q.z, q.w}; }
glm::quat FromCP(const CatPhysics::Quat &q) { return glm::quat(q.w, q.x, q.y, q.z); }

CatPhysics::BodyType BodyTypeOf(int type) {
  // (both components: Static 0, Kinematic 1, Dynamic 2)
  return type == 0 ? CatPhysics::BodyType::Static : type == 1 ? CatPhysics::BodyType::Kinematic : CatPhysics::BodyType::Dynamic;
}

struct WorldPose {
  glm::vec3 Position, Rotation, Scale; // rotation: Euler radians
};
WorldPose PoseOf(const Entity &entity) {
  WorldPose pose;
  Math::DecomposeTransform(entity.GetWorldTransform(), pose.Position, pose.Rotation, pose.Scale);
  return pose;
}

bool IsActive(const Entity &entity) { return entity.GetComponent<ObjectStateComponent>().Active; }

void Material(CatPhysics::ShapeDesc &shape, bool trigger, float density, float friction, float restitution) {
  shape.Sensor = trigger;
  shape.Density = density;
  shape.Friction = friction;
  shape.Restitution = restitution;
}

} // namespace

Physics &Physics::Get() {
  static Physics s_Physics;
  return s_Physics;
}

// ---- Worlds ----------------------------------------------------------------------------------------

bool Physics::OpenWorld(Space &space, const std::string &name, const glm::vec3 &gravity) {
  space.Backend = PhysicsBackends::Find(name, space.Dimension);
  space.BackendName = space.Backend ? name : std::string();
  if (!space.Backend) {
    // Another engine of that dimension rather than none.
    for (const auto &info : PhysicsBackends::List())
      if (info.Dimension == space.Dimension)
        if (CatPhysics::Backend *fallback = PhysicsBackends::Find(info.Name, space.Dimension)) {
          CE_API_WARN("Physics: the {}D engine '{}' isn't available; using {}", (int)space.Dimension, name, info.Name);
          space.Backend = fallback;
          space.BackendName = info.Name;
          break;
        }
  }
  if (!space.Backend)
    return false;
  space.World = space.Backend->CreateWorld(ToCP(gravity));
  return space.World != nullptr;
}

void Physics::Start(Scene *context) {
  CE_PROFILE_FUNCTION();
  Stop();
  m_Context = context;
  const PhysicsSettings &settings = Project::GetConfig().Physics;
  m_2D.Dimension = Dimension::Two;
  m_3D.Dimension = Dimension::Three;
  m_2D.SubSteps = std::max(settings.SubSteps2D, 1);
  m_3D.SubSteps = std::max(settings.SubSteps3D, 1);

  // A world for each dimension the scene has bodies in.
  const bool has2D = !context->m_Registry.view<Rigidbody2DComponent>().empty();
  const bool has3D = !context->m_Registry.view<Rigidbody3DComponent>().empty();
  if (has2D && !OpenWorld(m_2D, settings.Backend2D, glm::vec3(settings.Gravity2D, 0.0f)))
    CE_API_ERROR("Physics: no 2D physics engine could be loaded (the 2D bodies won't move)");
  if (has3D && !OpenWorld(m_3D, settings.Backend3D, settings.Gravity3D))
    CE_API_ERROR("Physics: no 3D physics engine could be loaded (the 3D bodies won't move)");

  if (m_2D.World)
    for (auto e : context->m_Registry.view<Rigidbody2DComponent>())
      if (Entity entity{e, context}; IsActive(entity))
        Build(m_2D, entity);
  if (m_3D.World)
    for (auto e : context->m_Registry.view<Rigidbody3DComponent>())
      if (Entity entity{e, context}; IsActive(entity))
        Build(m_3D, entity);
}

void Physics::Stop() {
  CE_PROFILE_FUNCTION();
  m_Touching.clear();
  for (Space *space : {&m_2D, &m_3D}) {
    space->Bodies.clear();
    space->Written.clear();
    space->World.reset();
    space->Backend = nullptr;
    space->BackendName.clear();
  }
  if (m_Context) {
    for (auto e : m_Context->m_Registry.view<Rigidbody2DComponent>())
      m_Context->m_Registry.get<Rigidbody2DComponent>(e).RuntimeBody = 0;
    for (auto e : m_Context->m_Registry.view<Rigidbody3DComponent>())
      m_Context->m_Registry.get<Rigidbody3DComponent>(e).RuntimeBody = 0;
  }
  m_Context = nullptr;
  std::scoped_lock lock(m_CommandsMutex);
  m_Commands.clear();
}

const std::string &Physics::GetBackend(Dimension dimension) const { return SpaceOf(dimension).BackendName; }

bool Physics::SwitchBackend(Dimension dimension, const std::string &name) {
  CE_PROFILE_FUNCTION();
  Space &space = SpaceOf(dimension);
  if (!m_Context || !space.World) {
    // Not running: what the project starts with.
    PhysicsSettings &settings = Project::GetConfig().Physics;
    (dimension == Dimension::Two ? settings.Backend2D : settings.Backend3D) = name;
    return PhysicsBackends::Find(name, dimension) != nullptr;
  }
  if (name == space.BackendName)
    return true;
  CatPhysics::Backend *backend = PhysicsBackends::Find(name, dimension);
  if (!backend) {
    CE_API_ERROR("Physics: there's no {}D engine called '{}'", (int)dimension, name);
    return false;
  }
  // Every body as it is now, then the same bodies in a new world.
  std::vector<std::pair<UUID, CatPhysics::BodyState>> states;
  for (const auto &[entity, body] : space.Bodies)
    states.emplace_back(entity, space.World->GetState(body));
  const CatPhysics::Vec3 gravity = space.World->GetGravity();
  space.Bodies.clear();
  space.Written.clear();
  space.World.reset();
  space.Backend = backend;
  space.BackendName = name;
  space.World = backend->CreateWorld(gravity);
  for (const auto &[id, state] : states)
    if (Entity entity = m_Context->GetEntityByUUID(id))
      Build(space, entity, &state);
  CE_API_INFO("Physics: {}D now runs on {} ({} bodies carried over)", (int)dimension, name, states.size());
  return true;
}

void Physics::OnScriptsUnloading() {
  CE_PROFILE_FUNCTION();
  for (Space *space : {&m_2D, &m_3D}) {
    const PhysicsBackends::Info *info = space->World ? PhysicsBackends::GetInfo(space->BackendName) : nullptr;
    if (!info || !info->Scripted)
      continue;
    // Back to a built-in engine (the project's, else any) before the script's code goes away.
    const PhysicsSettings &settings = Project::GetConfig().Physics;
    std::string fallback = space->Dimension == Dimension::Two ? settings.Backend2D : settings.Backend3D;
    const PhysicsBackends::Info *chosen = PhysicsBackends::GetInfo(fallback);
    if (!chosen || chosen->Scripted) {
      fallback.clear();
      for (const auto &candidate : PhysicsBackends::List())
        if (!candidate.Scripted && candidate.Dimension == space->Dimension && PhysicsBackends::Find(candidate.Name, space->Dimension)) {
          fallback = candidate.Name;
          break;
        }
    }
    if (fallback.empty() || !SwitchBackend(space->Dimension, fallback)) {
      // Nothing to carry on with: the world goes with the script.
      space->Bodies.clear();
      space->Written.clear();
      space->World.reset();
      space->Backend = nullptr;
      space->BackendName.clear();
    }
  }
  PhysicsBackends::UnregisterScripted();
}

void Physics::SetGravity(Dimension dimension, const glm::vec3 &gravity) {
  if (Space &space = SpaceOf(dimension); space.World)
    space.World->SetGravity(ToCP(gravity));
}

glm::vec3 Physics::GetGravity(Dimension dimension) const {
  if (const Space &space = SpaceOf(dimension); space.World)
    return FromCP(space.World->GetGravity());
  const PhysicsSettings &settings = Project::GetConfig().Physics;
  return dimension == Dimension::Two ? glm::vec3(settings.Gravity2D, 0.0f) : settings.Gravity3D;
}

// ---- Bodies ----------------------------------------------------------------------------------------

bool Physics::Describe(const Space &space, Entity entity, CatPhysics::BodyDesc &desc) const {
  const WorldPose pose = PoseOf(entity);
  desc.UserData = (uint64_t)entity.GetUUID();
  desc.Position = ToCP(pose.Position);
  // Its interaction layer, and what that layer collides with (the project's matrix).
  if (entity.HasComponent<LayerComponent>()) {
    const LayerSettings &layers = Project::GetConfig().Layers;
    const int layer = std::max(layers.InteractionIndex(entity.GetComponent<LayerComponent>().Layer), 0);
    desc.Layer = (uint32_t)layer;
    desc.LayerMask = layers.Collides[layer];
  }

  if (space.Dimension == Dimension::Two) {
    if (!entity.HasComponent<Rigidbody2DComponent>())
      return false;
    const auto &rb = entity.GetComponent<Rigidbody2DComponent>();
    desc.Type = BodyTypeOf((int)rb.Type);
    desc.Rotation = ToCP(glm::angleAxis(pose.Rotation.z, glm::vec3(0, 0, 1)));
    desc.FixedRotation = rb.FixedRotation;
    desc.Enabled = rb.Active;
    if (entity.HasComponent<BoxCollider2DComponent>()) {
      const auto &c = entity.GetComponent<BoxCollider2DComponent>();
      if (c.Active) {
        CatPhysics::ShapeDesc shape;
        shape.Type = CatPhysics::ShapeType::Box;
        shape.HalfExtents = {std::abs(pose.Scale.x) * c.Size.x, std::abs(pose.Scale.y) * c.Size.y, 0.0f};
        shape.Offset = {c.Offset.x * pose.Scale.x, c.Offset.y * pose.Scale.y, 0.0f};
        shape.Rotation = ToCP(glm::angleAxis(glm::radians(c.Rotation), glm::vec3(0, 0, 1)));
        Material(shape, c.IsTrigger, c.Density, c.Friction, c.Restitution);
        shape.RestitutionThreshold = c.RestitutionThreshold;
        desc.Shapes.push_back(shape);
      }
    }
    if (entity.HasComponent<CircleCollider2DComponent>()) {
      const auto &c = entity.GetComponent<CircleCollider2DComponent>();
      if (c.Active) {
        CatPhysics::ShapeDesc shape;
        shape.Type = CatPhysics::ShapeType::Sphere;
        shape.Radius = std::abs(pose.Scale.x) * c.Radius;
        shape.Offset = {c.Offset.x * pose.Scale.x, c.Offset.y * pose.Scale.y, 0.0f};
        Material(shape, c.IsTrigger, c.Density, c.Friction, c.Restitution);
        shape.RestitutionThreshold = c.RestitutionThreshold;
        desc.Shapes.push_back(shape);
      }
    }
    return true;
  }

  if (!entity.HasComponent<Rigidbody3DComponent>())
    return false;
  const auto &rb = entity.GetComponent<Rigidbody3DComponent>();
  desc.Type = BodyTypeOf((int)rb.Type);
  desc.Rotation = ToCP(glm::quat(pose.Rotation));
  desc.LinearDamping = rb.LinearDamping;
  desc.AngularDamping = rb.AngularDamping;
  desc.GravityScale = rb.GravityScale;
  desc.FixedRotation = rb.FixedRotation;
  desc.Bullet = rb.Continuous;
  desc.Enabled = rb.Active;
  const glm::vec3 scale = glm::abs(pose.Scale);
  auto common = [&](CatPhysics::ShapeDesc &shape, const Collider3DMaterial &c) {
    shape.Offset = ToCP(c.Offset * pose.Scale);
    Material(shape, c.IsTrigger, c.Density, c.Friction, c.Restitution);
  };
  if (entity.HasComponent<BoxCollider3DComponent>()) {
    const auto &c = entity.GetComponent<BoxCollider3DComponent>();
    if (c.Active) {
      CatPhysics::ShapeDesc shape;
      shape.Type = CatPhysics::ShapeType::Box;
      shape.HalfExtents = ToCP(c.Size * scale);
      shape.Rotation = ToCP(glm::quat(glm::radians(c.Rotation)));
      common(shape, c);
      desc.Shapes.push_back(shape);
    }
  }
  if (entity.HasComponent<SphereCollider3DComponent>()) {
    const auto &c = entity.GetComponent<SphereCollider3DComponent>();
    if (c.Active) {
      CatPhysics::ShapeDesc shape;
      shape.Type = CatPhysics::ShapeType::Sphere;
      shape.Radius = c.Radius * std::max({scale.x, scale.y, scale.z});
      common(shape, c);
      desc.Shapes.push_back(shape);
    }
  }
  if (entity.HasComponent<CapsuleCollider3DComponent>()) {
    const auto &c = entity.GetComponent<CapsuleCollider3DComponent>();
    if (c.Active) {
      CatPhysics::ShapeDesc shape;
      shape.Type = CatPhysics::ShapeType::Capsule;
      shape.Radius = c.Radius * std::max(scale.x, scale.z);
      shape.HalfHeight = c.HalfHeight * scale.y;
      common(shape, c);
      desc.Shapes.push_back(shape);
    }
  }
  if (entity.HasComponent<MeshCollider3DComponent>()) {
    const auto &c = entity.GetComponent<MeshCollider3DComponent>();
    AssetHandle meshHandle = c.Mesh;
    if (!meshHandle && entity.HasComponent<MeshRendererComponent>())
      meshHandle = entity.GetComponent<MeshRendererComponent>().Mesh;
    if (Ref<Mesh> mesh = c.Active ? MeshLibrary::Get(meshHandle) : nullptr) {
      CatPhysics::ShapeDesc shape;
      // Triangles only hold still: a moving body uses the hull.
      shape.Type = c.Convex || desc.Type != CatPhysics::BodyType::Static ? CatPhysics::ShapeType::Convex : CatPhysics::ShapeType::Mesh;
      for (const MeshVertex &v : mesh->GetVertices())
        shape.Points.push_back(ToCP(v.Position * pose.Scale));
      if (shape.Type == CatPhysics::ShapeType::Mesh)
        shape.Indices = mesh->GetIndices();
      common(shape, c);
      desc.Shapes.push_back(shape);
    }
  }
  return true;
}

void Physics::Build(Space &space, Entity entity, const CatPhysics::BodyState *state) {
  CE_PROFILE_FUNCTION();
  m_Touching.erase((uint64_t)entity.GetUUID()); // (a new body: its old contacts ended with the old one)
  CatPhysics::BodyDesc desc;
  if (!space.World || !Describe(space, entity, desc))
    return;
  if (state) { // (carried over: where it is and how it's moving)
    desc.Position = state->Position;
    desc.Rotation = state->Rotation;
    desc.LinearVelocity = state->LinearVelocity;
    desc.AngularVelocity = state->AngularVelocity;
    desc.Awake = state->Awake;
  }
  const UUID id = entity.GetUUID();
  if (auto it = space.Bodies.find(id); it != space.Bodies.end())
    space.World->DestroyBody(it->second);
  const CatPhysics::BodyId body = space.World->CreateBody(desc);
  space.Bodies[id] = body;
  if (space.Dimension == Dimension::Two)
    entity.GetComponent<Rigidbody2DComponent>().RuntimeBody = body;
  else
    entity.GetComponent<Rigidbody3DComponent>().RuntimeBody = body;
}

void Physics::Rebuild(Space &space, Entity entity) {
  const auto it = space.Bodies.find(entity.GetUUID());
  if (it == space.Bodies.end()) {
    Build(space, entity);
    return;
  }
  CatPhysics::BodyState state = space.World->GetState(it->second);
  state.Awake = true; // (its shape or layer changed: it has to look again at what it touches)
  Build(space, entity, &state);
}

Physics::Space *Physics::SpaceFor(const Entity &entity) {
  if (entity.HasComponent<Rigidbody2DComponent>() && m_2D.World)
    return &m_2D;
  if (entity.HasComponent<Rigidbody3DComponent>() && m_3D.World)
    return &m_3D;
  return nullptr;
}

const Physics::Space *Physics::SpaceFor(const Entity &entity) const { return const_cast<Physics *>(this)->SpaceFor(entity); }

// ---- Stepping --------------------------------------------------------------------------------------

void Physics::RebuildDirty() {
  CE_PROFILE_FUNCTION();
  // A collider or body changed while running: its body again, as it was moving.
  auto check = [&](Space &space, auto view, auto &&dirty) {
    for (auto e : view) {
      Entity entity{e, m_Context};
      if (dirty(entity) && IsActive(entity))
        Rebuild(space, entity);
    }
  };
  if (m_2D.World)
    check(m_2D, m_Context->m_Registry.view<Rigidbody2DComponent>(), [](Entity entity) {
      bool dirty = false;
      if (entity.HasComponent<BoxCollider2DComponent>())
        dirty |= std::exchange(entity.GetComponent<BoxCollider2DComponent>().RuntimeDirty, false);
      if (entity.HasComponent<CircleCollider2DComponent>())
        dirty |= std::exchange(entity.GetComponent<CircleCollider2DComponent>().RuntimeDirty, false);
      return dirty;
    });
  if (m_3D.World)
    check(m_3D, m_Context->m_Registry.view<Rigidbody3DComponent>(), [](Entity entity) {
      bool dirty = std::exchange(entity.GetComponent<Rigidbody3DComponent>().RuntimeDirty, false);
      if (entity.HasComponent<BoxCollider3DComponent>())
        dirty |= std::exchange(entity.GetComponent<BoxCollider3DComponent>().RuntimeDirty, false);
      if (entity.HasComponent<SphereCollider3DComponent>())
        dirty |= std::exchange(entity.GetComponent<SphereCollider3DComponent>().RuntimeDirty, false);
      if (entity.HasComponent<CapsuleCollider3DComponent>())
        dirty |= std::exchange(entity.GetComponent<CapsuleCollider3DComponent>().RuntimeDirty, false);
      if (entity.HasComponent<MeshCollider3DComponent>())
        dirty |= std::exchange(entity.GetComponent<MeshCollider3DComponent>().RuntimeDirty, false);
      return dirty;
    });
}

void Physics::Update(Time ts) {
  CE_PROFILE_FUNCTION();
  if (!m_Context)
    return;
  RunCommands();
  RebuildDirty();
  std::vector<CatPhysics::Contact> contacts;
  for (Space *space : {&m_2D, &m_3D}) {
    if (!space->World)
      continue;
    PushMoved(*space);
    space->World->Step(ts.deltaTime(), space->SubSteps);
    WriteBack(*space);
    space->World->GetContacts(contacts);
  }
  for (const CatPhysics::Contact &c : contacts) {
    if (c.Sensor)
      continue;
    for (uint64_t body : {c.A, c.B}) {
      int &n = m_Touching[body];
      n = std::max(n + (c.Begin ? 1 : -1), 0);
      if (n == 0)
        m_Touching.erase(body);
    }
  }
  if (ScriptEngine::Exists())
    for (const CatPhysics::Contact &c : contacts)
      ScriptEngine::GetMutable().DispatchCollisionEvent(UUID(c.A), UUID(c.B), c.Begin ? CollisionType::Begin : CollisionType::End);
}

bool Physics::IsTouching(const Entity &entity) const { return entity && m_Touching.contains((uint64_t)entity.GetUUID()); }

// Bodies whose transform changed since physics last wrote it (a script turned or moved the
// object, or the editor did): moved there, so the change sticks instead of being overwritten
// by the body's old pose at the next step.
void Physics::PushMoved(Space &space) {
  CE_PROFILE_FUNCTION();
  auto differs = [](const glm::vec3 &a, const glm::vec3 &b) { return glm::any(glm::greaterThan(glm::abs(a - b), glm::vec3(1e-5f))); };
  for (const auto &[id, body] : space.Bodies) {
    Entity entity = m_Context->GetEntityByUUID(id);
    if (!entity || !IsActive(entity))
      continue;
    const auto &transform = entity.GetComponent<TransformComponent>();
    auto written = space.Written.find(id);
    if (written == space.Written.end()) {
      space.Written[id] = {transform.LocalPosition, transform.LocalRotation}; // (built from it)
      continue;
    }
    if (!differs(transform.LocalPosition, written->second.first) && !differs(transform.LocalRotation, written->second.second))
      continue;
    glm::vec3 position, euler, scale;
    Math::DecomposeTransform(entity.GetWorldTransform(), position, euler, scale);
    space.World->SetTransform(body, ToCP(position), ToCP(glm::quat(euler)));
    written->second = {transform.LocalPosition, transform.LocalRotation};
  }
}

void Physics::WriteBack(Space &space) {
  CE_PROFILE_FUNCTION();
  for (const auto &[id, body] : space.Bodies) {
    Entity entity = m_Context->GetEntityByUUID(id);
    if (!entity || !IsActive(entity))
      continue;
    const CatPhysics::BodyState state = space.World->GetState(body);
    auto &transform = entity.GetComponent<TransformComponent>();
    const glm::vec3 position = FromCP(state.Position);
    const glm::quat rotation = FromCP(state.Rotation);
    const UUID parentID = entity.GetComponent<RelationshipComponent>().Parent;
    Entity parent = parentID ? m_Context->GetEntityByUUID(parentID) : Entity{};

    if (space.Dimension == Dimension::Two) {
      const float angle = glm::eulerAngles(rotation).z;
      if (parent) {
        // The body's world pose, as the child of its parent (local).
        const glm::mat4 world = glm::translate(glm::mat4(1.0f), {position.x, position.y, 0.0f}) *
                                glm::rotate(glm::mat4(1.0f), angle, {0.0f, 0.0f, 1.0f}) * glm::scale(glm::mat4(1.0f), transform.LocalScale);
        glm::vec3 t, r, s;
        Math::DecomposeTransform(glm::inverse(parent.GetWorldTransform()) * world, t, r, s);
        transform.LocalPosition.x = t.x;
        transform.LocalPosition.y = t.y;
        transform.LocalRotation.z += WrapAngle(r.z - transform.LocalRotation.z); // (no jump at +-180)
      } else {
        transform.LocalPosition.x = position.x;
        transform.LocalPosition.y = position.y;
        transform.LocalRotation.z += WrapAngle(angle - transform.LocalRotation.z);
      }
    } else {
      if (parent) {
        const glm::mat4 world = glm::translate(glm::mat4(1.0f), position) * glm::mat4_cast(rotation) * glm::scale(glm::mat4(1.0f), transform.LocalScale);
        glm::vec3 t, r, s;
        Math::DecomposeTransform(glm::inverse(parent.GetWorldTransform()) * world, t, r, s);
        transform.LocalPosition = t;
        transform.LocalRotation = EulerNear(glm::quat(r), transform.LocalRotation);
      } else {
        transform.LocalPosition = position;
        transform.LocalRotation = EulerNear(rotation, transform.LocalRotation);
      }
    }
    space.Written[id] = {transform.LocalPosition, transform.LocalRotation};
  }
}

// ---- Commands ----------------------------------------------------------------------------------------

void Physics::RunCommands() {
  std::vector<std::function<void()>> commands;
  {
    std::scoped_lock lock(m_CommandsMutex);
    commands.swap(m_Commands);
  }
  for (auto &command : commands)
    command();
}

void Physics::EnableCollider(const Entity &entity, bool enable) {
  std::scoped_lock lock(m_CommandsMutex);
  const UUID id = entity.GetUUID();
  m_Commands.emplace_back([this, id, enable] {
    (void)enable; // (the colliders' Active flags say which shapes the body gets)
    if (!m_Context)
      return;
    if (Entity e = m_Context->GetEntityByUUID(id))
      if (Space *space = SpaceFor(e))
        Rebuild(*space, e);
  });
}

void Physics::EnableRigidbody(const Entity &entity, bool enable) {
  std::scoped_lock lock(m_CommandsMutex);
  const UUID id = entity.GetUUID();
  m_Commands.emplace_back([this, id, enable] {
    if (!m_Context)
      return;
    Entity e = m_Context->GetEntityByUUID(id);
    Space *space = e ? SpaceFor(e) : nullptr;
    if (!space)
      return;
    const auto it = space->Bodies.find(id);
    if (it == space->Bodies.end()) {
      if (enable)
        Build(*space, e); // (it was inactive when play started)
      return;
    }
    space->World->SetEnabled(it->second, enable);
  });
}

// ---- Forces and queries --------------------------------------------------------------------------------

void Physics::ApplyForce(const Entity &entity, const glm::vec3 &force, const glm::vec3 *point, bool wake) {
  if (Space *space = SpaceFor(entity))
    if (auto it = space->Bodies.find(entity.GetUUID()); it != space->Bodies.end()) {
      const CatPhysics::Vec3 p = point ? ToCP(*point) : CatPhysics::Vec3{};
      space->World->AddForce(it->second, ToCP(force), point ? &p : nullptr, wake);
    }
}

void Physics::ApplyImpulse(const Entity &entity, const glm::vec3 &impulse, const glm::vec3 *point, bool wake) {
  if (Space *space = SpaceFor(entity))
    if (auto it = space->Bodies.find(entity.GetUUID()); it != space->Bodies.end()) {
      const CatPhysics::Vec3 p = point ? ToCP(*point) : CatPhysics::Vec3{};
      space->World->AddImpulse(it->second, ToCP(impulse), point ? &p : nullptr, wake);
    }
}

void Physics::ApplyTorque(const Entity &entity, const glm::vec3 &torque, bool wake) {
  if (Space *space = SpaceFor(entity))
    if (auto it = space->Bodies.find(entity.GetUUID()); it != space->Bodies.end())
      space->World->AddTorque(it->second, ToCP(torque), wake);
}

void Physics::RebuildMoving(const Entity &entity, const glm::vec3 &linear, const glm::vec3 &angular) {
  CE_PROFILE_FUNCTION();
  Space *space = SpaceFor(entity);
  if (!space || !space->World || !IsActive(entity))
    return;
  CatPhysics::BodyState state;
  glm::vec3 position, euler, scale;
  Math::DecomposeTransform(entity.GetWorldTransform(), position, euler, scale);
  state.Position = ToCP(position);
  state.Rotation = ToCP(glm::quat(euler));
  state.LinearVelocity = ToCP(linear);
  state.AngularVelocity = ToCP(angular);
  state.Awake = true;
  Build(*space, entity, &state);
  const auto &transform = entity.GetComponent<TransformComponent>();
  space->Written[entity.GetUUID()] = {transform.LocalPosition, transform.LocalRotation};
}

void Physics::SetVelocity(const Entity &entity, const glm::vec3 &linear, const glm::vec3 &angular) {
  if (Space *space = SpaceFor(entity))
    if (auto it = space->Bodies.find(entity.GetUUID()); it != space->Bodies.end())
      space->World->SetVelocity(it->second, ToCP(linear), ToCP(angular));
}

bool Physics::GetState(const Entity &entity, CatPhysics::BodyState &state) const {
  if (const Space *space = SpaceFor(entity))
    if (auto it = space->Bodies.find(entity.GetUUID()); it != space->Bodies.end()) {
      state = space->World->GetState(it->second);
      return true;
    }
  return false;
}

bool Physics::RayCast(Dimension dimension, const glm::vec3 &from, const glm::vec3 &to, UUID &entity, glm::vec3 &point,
                      glm::vec3 &normal) const {
  const Space &space = SpaceOf(dimension);
  CatPhysics::RayHit hit;
  if (!space.World || !space.World->RayCast(ToCP(from), ToCP(to), hit))
    return false;
  entity = UUID(hit.UserData);
  point = FromCP(hit.Point);
  normal = FromCP(hit.Normal);
  return true;
}

} // namespace CatEngine
