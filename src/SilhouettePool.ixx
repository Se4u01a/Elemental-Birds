module;

#include "PCH.h"

export module Firebird.SilhouettePool;
import Firebird.Coverage;
import Firebird.Materials;

namespace Firebird::Silhouettes
{
  using Flag       = RE::NiAVObject::Flag;
  using ShaderFlag = RE::BSShaderProperty::EShaderPropertyFlag;
  using CloneMap   = std::unordered_map<RE::NiAVObject*, RE::NiAVObject*>;

  namespace Address
  {
    constexpr auto ObjectNetCopy    = REL::VariantID(69139, 70500, 0xCA5580);
    constexpr auto ObjectNetProcess = REL::VariantID(69162, 70523, 0xCA6A50);
  }

  thread_local RE::NiCloningProcess* snapshotProcess{ nullptr };
  bool                               installed{ false };

  using CopyFunction    = RE::NiObject*(RE::NiObject*, RE::NiCloningProcess&);
  using ProcessFunction = void(RE::NiObject*, RE::NiCloningProcess&);
  REL::Relocation<CopyFunction>    previousCopy;
  REL::Relocation<ProcessFunction> previousProcess;

  RE::NiObject* NativeCopyController(RE::NiObject* controller, RE::NiCloningProcess& process)
  {
    return controller->CreateClone(process);
  }

  void NativeProcessController(RE::NiObject* controller, RE::NiCloningProcess& process)
  {
    controller->ProcessClone(process);
  }

  RE::NiObject* CopyController(RE::NiObject* controller, RE::NiCloningProcess& process)
  {
    return snapshotProcess == &process ? nullptr : previousCopy(controller, process);
  }

  void ProcessController(RE::NiObject* controller, RE::NiCloningProcess& process)
  {
    if (snapshotProcess != &process) {
      previousProcess(controller, process);
    }
  }

  bool IsAuditedRuntime() noexcept
  {
    const auto version = REL::Module::get().version();
    return (REL::Module::IsSE() && version == REL::Version{ 1, 5, 97, 0 }) ||
           (REL::Module::IsAE() && version == REL::Version{ 1, 6, 1170, 0 }) ||
           (REL::Module::IsVR() && version == REL::Version{ 1, 4, 15, 0 });
  }

  // Repair the 8-byte array cookie allocated by BSFlattenedBoneTree's clone path before
  // any caller can destroy the cloned tree.
  void NormalizeBoneTree(RE::BSFlattenedBoneTree& tree) noexcept
  {
    auto& data = tree.GetRuntimeData();
    if (!data.boneEntries) {
      return;
    }

    auto* allocation = reinterpret_cast<std::byte*>(data.boneEntries) - sizeof(std::uint64_t);
    if (data.numBones == 0) {
      RE::free(allocation);
      data.boneEntries = nullptr;
      return;
    }

    const auto bytes = static_cast<std::size_t>(data.numBones) * sizeof(RE::BSFlattenedBoneTree::BoneEntry);
    std::memmove(allocation, data.boneEntries, bytes);
    data.boneEntries = reinterpret_cast<RE::BSFlattenedBoneTree::BoneEntry*>(allocation);
  }

  struct CloneResult
  {
    RE::NiPointer<RE::NiNode> root;
    CloneMap                  pairs;
  };

  CloneResult CopyTree(RE::NiNode& root)
  {
    RE::NiCloningProcess process{};
    process.copyType = 1;
    process.scale = { 1.0f, 1.0f, 1.0f };

    struct Scope
    {
      RE::NiCloningProcess* previous;
      ~Scope() noexcept { snapshotProcess = previous; }
    } scope{ std::exchange(snapshotProcess, &process) };

    RE::NiPointer<RE::NiObject> holder{ root.CreateClone(process) };
    if (holder) {
      root.ProcessClone(process);
    }

    CloneResult result;
    std::unordered_set<RE::BSFlattenedBoneTree*> normalized;
    for (const auto& [original, copied] : process.cloneMap) {
      if (original == copied) {
        continue;
      }
      auto* from = netimmerse_cast<RE::NiAVObject*>(original);
      auto* to = netimmerse_cast<RE::NiAVObject*>(copied);
      if (!from || !to) {
        continue;
      }
      if (auto* tree = netimmerse_cast<RE::BSFlattenedBoneTree*>(to); tree && normalized.insert(tree).second) {
        NormalizeBoneTree(*tree);
      }
      result.pairs.emplace(from, to);
    }
    if (holder) {
      result.root.reset(holder->AsNode());
    }
    return result;
  }

  bool Collect(RE::NiNode* root, std::vector<RE::NiAVObject*>& output)
  {
    output.clear();
    if (!root) {
      return false;
    }

    std::unordered_set<RE::NiAVObject*> visited;
    std::vector<RE::NiAVObject*>        pending{ root };
    while (!pending.empty()) {
      auto* object = pending.back();
      pending.pop_back();
      if (!visited.insert(object).second) {
        return false;
      }
      output.push_back(object);

      if (auto* node = object->AsNode()) {
        const auto& children = node->GetChildren();
        for (std::size_t i = children.capacity(); i > 0; --i) {
          const auto& child = children[static_cast<std::uint16_t>(i - 1)];
          if (child) {
            pending.push_back(child.get());
          }
        }
      }
    }
    return true;
  }

  const char* SafeName(const RE::NiAVObject& object) noexcept
  {
    return object.name.c_str() ? object.name.c_str() : "<unnamed>";
  }

  bool SameTransform(const RE::NiTransform& lhs, const RE::NiTransform& rhs) noexcept
  {
    constexpr float epsilon = 1.0e-4f;
    const auto close = [](float a, float b) noexcept {
      return std::abs(a - b) < epsilon;
    };
    if (!close(lhs.scale, rhs.scale) ||
        !close(lhs.translate.x, rhs.translate.x) ||
        !close(lhs.translate.y, rhs.translate.y) ||
        !close(lhs.translate.z, rhs.translate.z)) {
      return false;
    }
    for (std::size_t row = 0; row < 3; ++row) {
      for (std::size_t col = 0; col < 3; ++col) {
        if (!close(lhs.rotate.entry[row][col], rhs.rotate.entry[row][col])) {
          return false;
        }
      }
    }
    return true;
  }

  // Pointer-free structural node signature so multiple live projectiles of the same
  // base BGSProjectile safely share a single pool without retaining live NiNode pointers.
  struct NodeSignature
  {
    bool          isNode{ false };
    bool          isGeometry{ false };
    bool          isDynamicTriShape{ false };
    bool          isBoneTree{ false };
    bool          hasSkin{ false };
    std::uint16_t vertexFlags{ 0 };
    std::uint16_t vertexCount{ 0 };
    std::uint16_t triangleCount{ 0 };
    std::uint32_t boneCount{ 0 };
    std::uint32_t dynamicBytes{ 0 };

    bool operator==(const NodeSignature&) const = default;
  };

  NodeSignature InspectSignature(RE::NiAVObject& object)
  {
    NodeSignature sig{};
    sig.isNode = object.AsNode() != nullptr;
    if (auto* geometry = object.AsGeometry()) {
      sig.isGeometry = true;
      const auto& data = geometry->GetGeometryRuntimeData();
      sig.hasSkin = data.skinInstance != nullptr;
      sig.vertexFlags = static_cast<std::uint16_t>(data.vertexDesc.GetFlags());
    }
    if (auto* tree = netimmerse_cast<RE::BSFlattenedBoneTree*>(&object)) {
      sig.isBoneTree = true;
      sig.boneCount = tree->GetRuntimeData().numBones;
    }
    if (auto* tri = object.AsTriShape()) {
      const auto& data = tri->GetTrishapeRuntimeData();
      sig.vertexCount = data.vertexCount;
      sig.triangleCount = data.triangleCount;
    }
    if (auto* dynamic = object.AsDynamicTriShape()) {
      sig.isDynamicTriShape = true;
      auto& data = dynamic->GetDynamicTrishapeRuntimeData();
      RE::BSSpinLockGuard guard(data.lock);
      sig.dynamicBytes = data.dataSize;
    }
    return sig;
  }

  Coverage::Normals VertexNormals(const RE::BSGraphics::VertexDesc& description) noexcept
  {
    constexpr auto noAttributes = static_cast<RE::BSGraphics::Vertex::Flags>(0);
    if (description.GetFlags() == noAttributes) {
      return Coverage::Normals::Unknown;
    }
    return description.HasFlag(RE::BSGraphics::Vertex::VF_NORMAL)
             ? Coverage::Normals::Present
             : Coverage::Normals::Absent;
  }

  bool IsUnderBillboard(const RE::NiAVObject& object, const RE::NiNode& root) noexcept
  {
    const auto* cursor = object.parent;
    while (cursor) {
      if (netimmerse_cast<const RE::NiBillboardNode*>(cursor) != nullptr) {
        return true;
      }
      if (cursor == &root) {
        break;
      }
      cursor = cursor->parent;
    }
    return false;
  }

  const char* ClassifyExclusion(RE::BSGeometry& geometry, const RE::NiNode& root)
  {
    const auto& data = geometry.GetGeometryRuntimeData();
    Coverage::SourceSurface source{
      .name = SafeName(geometry),
      .shading = Coverage::Shading::Unsupported,
      .skinning = data.skinInstance ? Coverage::Skinning::Skinned : Coverage::Skinning::Rigid,
      .role = Coverage::Role::Ordinary,
      .propertyAlpha = 1.0f,
      .materialAlpha = 1.0f,
      .normals = VertexNormals(data.vertexDesc)
    };

    if (geometry.AsParticlesGeom() != nullptr || IsUnderBillboard(geometry, root)) {
      source.role = Coverage::Role::ParticleBillboard;
    }

    if (const auto* lit = netimmerse_cast<RE::BSLightingShaderProperty*>(data.shaderProperty.get());
        lit && lit->material) {
      source.shading = Coverage::Shading::Lighting;
      source.propertyAlpha = lit->alpha;
      source.materialAlpha = static_cast<RE::BSLightingShaderMaterialBase*>(lit->material)->materialAlpha;
      if (source.role == Coverage::Role::Ordinary) {
        if (lit->flags.all(ShaderFlag::kWeaponBlood)) {
          source.role = Coverage::Role::WeaponBlood;
        } else if (lit->flags.all(ShaderFlag::kDecal)) {
          source.role = Coverage::Role::Decal;
        }
      }
    } else if (auto* effect = netimmerse_cast<RE::BSEffectShaderProperty*>(data.shaderProperty.get());
               effect && effect->GetMaterial()) {
      source.shading = Coverage::Shading::Effect;
      source.propertyAlpha = effect->alpha;
      source.materialAlpha = effect->GetMaterial()->baseColor.alpha;
    }

    const auto excluded = Coverage::Exclude(source, Coverage::SurfacePolicy::Projectile);
    if (!excluded) {
      return nullptr;
    }
    switch (*excluded) {
      case Coverage::Exclusion::Overlay:
        return "overlay surface";
      case Coverage::Exclusion::Invisible:
        return "invisible source surface";
      case Coverage::Exclusion::NoNormals:
        return "rigid lit surface without vertex normals";
      case Coverage::Exclusion::Decal:
        return "blood/rigid decal";
      case Coverage::Exclusion::AuxiliaryEffect:
        return "auxiliary effect";
      case Coverage::Exclusion::ParticleBillboard:
        return "particle system or billboard";
      case Coverage::Exclusion::Unsupported:
        return "unsupported shader property";
    }
    return "unsupported shader property";
  }

  using TransformMap = std::unordered_map<const RE::NiTransform*, const RE::NiTransform*>;

  bool BindTransforms(const CloneMap& pairs, TransformMap& transforms)
  {
    for (const auto& [source, target] : pairs) {
      transforms.emplace(&source->local, &target->local);
      transforms.emplace(&source->world, &target->world);
      auto* sourceTree = netimmerse_cast<RE::BSFlattenedBoneTree*>(source);
      if (!sourceTree) {
        continue;
      }
      auto* targetTree = netimmerse_cast<RE::BSFlattenedBoneTree*>(target);
      if (!targetTree) {
        return false;
      }

      const auto& original = sourceTree->GetRuntimeData();
      const auto& copy = targetTree->GetRuntimeData();
      if (original.numBones != copy.numBones ||
          (original.numBones && (!original.boneEntries || !copy.boneEntries))) {
        return false;
      }
      for (std::uint32_t i = 0; i < original.numBones; ++i) {
        transforms.emplace(&original.boneEntries[i].local, &copy.boneEntries[i].local);
        transforms.emplace(&original.boneEntries[i].world, &copy.boneEntries[i].world);
      }
    }
    return true;
  }

  bool BindSkin(
    RE::BSGeometry&     source,
    RE::BSGeometry&     target,
    const CloneMap&     pairs,
    const TransformMap& transforms,
    RE::NiNode&         clonedRoot)
  {
    const auto* original = source.GetGeometryRuntimeData().skinInstance.get();
    auto* copy = target.GetGeometryRuntimeData().skinInstance.get();
    if (!original) {
      return !copy;
    }
    if (!copy || original == copy || !original->skinData || !copy->skinData) {
      return false;
    }

    const auto count = original->skinData->GetBoneCount();
    if (copy->skinData->GetBoneCount() != count) {
      return false;
    }
    if (count && (!copy->bones || !copy->boneWorldTransforms ||
                  original->bones == copy->bones ||
                  original->boneWorldTransforms == copy->boneWorldTransforms)) {
      return false;
    }

    for (std::uint32_t i = 0; i < count; ++i) {
      const auto* transform = original->boneWorldTransforms ? original->boneWorldTransforms[i] : nullptr;
      auto* bone = original->bones ? original->bones[i] : nullptr;
      if (!transform && bone) {
        transform = &bone->world;
      }
      const auto found = transforms.find(transform);
      if (found == transforms.end()) {
        return false;
      }
      copy->boneWorldTransforms[i] = found->second;
      const auto targetBone = pairs.find(bone);
      copy->bones[i] = targetBone == pairs.end() ? nullptr : targetBone->second;
    }

    const auto parent = pairs.find(original->rootParent);
    copy->rootParent = parent == pairs.end() ? &clonedRoot : parent->second;
    copy->frameID = (std::numeric_limits<std::uint32_t>::max)();
    return true;
  }

  struct NodeSlot
  {
    std::size_t     sourceIndex{ 0 };
    RE::NiAVObject* target{ nullptr };  // Borrows from GhostSlot::root (never from live projectile).
    bool            hidden{ false };
    bool            ignoreSourceHidden{ false };
  };

  struct TreeSlot
  {
    std::size_t              sourceIndex{ 0 };
    RE::BSFlattenedBoneTree* target{ nullptr };
    std::uint32_t            boneCount{ 0 };
  };

  struct GhostSlot
  {
    // Declared first so cloned scene graph and shader borrows die before the detached fade node.
    RE::NiPointer<RE::BSFadeNode>    fade;
    RE::NiPointer<RE::NiNode>        root;
    RE::NiPointer<RE::NiNode>        parent;
    std::vector<NodeSlot>            nodes;
    std::vector<TreeSlot>            trees;
    std::vector<Materials::Surface>  surfaces;
    std::vector<RE::NiSkinInstance*> skins;

    static constexpr float visibleStep = 1.0f / 255.0f;

    struct Applied
    {
      float red{};
      float green{};
      float blue{};
      float intensity{};
      float rimPower{};
      float opacity{};

      static bool WithinOneStep(const Applied& lhs, const Applied& rhs) noexcept
      {
        const bool sameRim = (lhs.rimPower > 0.0f) == (rhs.rimPower > 0.0f);
        return sameRim &&
               std::abs(lhs.red - rhs.red) < visibleStep &&
               std::abs(lhs.green - rhs.green) < visibleStep &&
               std::abs(lhs.blue - rhs.blue) < visibleStep &&
               std::abs(lhs.intensity - rhs.intensity) < visibleStep &&
               std::abs(lhs.rimPower - rhs.rimPower) < visibleStep &&
               std::abs(lhs.opacity - rhs.opacity) < visibleStep;
      }
    };

    struct Active
    {
      double                    born{ 0.0 };
      float                     lifetime{ 0.35f };
      Coverage::CoolingGradient gradient{};
      std::uint32_t             birdHandle{ 0 };
    };

    struct PhantomOwner
    {
      std::uint32_t birdHandle{ 0 };
      std::uint32_t echoIndex{ 0 };
      bool          initializedPose{ false };
    };

    std::optional<Active>       active;
    std::optional<PhantomOwner> phantomOwner;
    std::optional<Applied>      applied;

    [[nodiscard]] bool IsOccupied() const noexcept
    {
      return active.has_value() || phantomOwner.has_value();
    }

    GhostSlot() = default;
    GhostSlot(const GhostSlot&) = delete;
    GhostSlot& operator=(const GhostSlot&) = delete;
    GhostSlot(GhostSlot&&) = default;
    GhostSlot& operator=(GhostSlot&&) = delete;

    ~GhostSlot()
    {
      Detach();
    }

    void Detach() noexcept
    {
      if (root) {
        root->GetFlags().set(Flag::kHidden);
        if (parent && root->parent == parent.get()) {
          parent->DetachChild(root.get());
        }
      }
      parent.reset();
      active.reset();
      phantomOwner.reset();
      applied.reset();
    }

    std::size_t ReconcileLocals() noexcept
    {
      std::size_t rewritten = 0;
      for (const auto& slot : nodes) {
        if (slot.hidden || !slot.target) {
          continue;
        }
        auto& target = *slot.target;
        auto* parentNode = target.parent;
        if (!parentNode) {
          continue;
        }
        if (SameTransform(parentNode->world * target.local, target.world)) {
          continue;
        }
        target.local = parentNode->world.Invert() * target.world;
        ++rewritten;
      }
      for (const auto& tree : trees) {
        auto& data = tree.target->GetRuntimeData();
        if (!data.boneEntries) {
          continue;
        }
        for (std::uint32_t i = 0; i < tree.boneCount; ++i) {
          auto& entry = data.boneEntries[i];
          if (entry.parentIndex >= 0 && static_cast<std::uint32_t>(entry.parentIndex) >= tree.boneCount) {
            continue;
          }
          const auto& parentWorld =
            entry.parentIndex < 0 ? tree.target->world : data.boneEntries[entry.parentIndex].world;
          if (SameTransform(parentWorld * entry.local, entry.world)) {
            continue;
          }
          entry.local = parentWorld.Invert() * entry.world;
          ++rewritten;
        }
      }
      return rewritten;
    }

    void ApplyLook(const Coverage::SampledLook& look)
    {
      const Applied requested{
        look.red,
        look.green,
        look.blue,
        look.intensity,
        look.rimPower,
        look.opacity
      };
      if (applied && Applied::WithinOneStep(*applied, requested)) {
        return;
      }
      applied = requested;

      auto& fadeState = fade->GetRuntimeData();
      fadeState.currentFade = look.opacity;
      fadeState.unk14C = 1.0f;

      for (const auto& surface : surfaces) {
        surface.ApplyColor({ look.red, look.green, look.blue });
        surface.property->emissiveMult = look.intensity;
        const bool rim = look.rimPower > 0.0f;
        if (surface.property->flags.all(ShaderFlag::kRimLighting) != rim) {
          surface.property->SetFlags(RE::BSShaderProperty::EShaderPropertyFlag8::kRimLighting, rim);
        }
        surface.material->rimLightPower = look.rimPower;
      }
    }

    // Dreamsleeve-style continuous pose application: updates previousWorld from last rendered world
    // (preventing TAA motion-vector strobe), writes interpolated world/bounds, reconciles locals,
    // resets skinning frameID, and attaches to the live scene parent.
    bool ApplyInterpolatedPose(
      const Coverage::PoseSample&  sample,
      RE::NiNode&                  attachParent,
      const Coverage::SampledLook& look)
    {
      if (!root) {
        return false;
      }

      const bool firstPose = !phantomOwner || !phantomOwner->initializedPose;
      for (const auto& slot : nodes) {
        if (!slot.target || slot.sourceIndex >= sample.nodes.size()) {
          return false;
        }
        const auto& pose = sample.nodes[slot.sourceIndex];
        auto& target = *slot.target;

        RE::NiTransform nextWorld{};
        nextWorld.translate = { pose.position.x, pose.position.y, pose.position.z };
        nextWorld.scale = pose.scale;
        const auto m = Coverage::QuatToMat3(pose.rotation);
        nextWorld.rotate.entry[0][0] = m[0];
        nextWorld.rotate.entry[0][1] = m[1];
        nextWorld.rotate.entry[0][2] = m[2];
        nextWorld.rotate.entry[1][0] = m[3];
        nextWorld.rotate.entry[1][1] = m[4];
        nextWorld.rotate.entry[1][2] = m[5];
        nextWorld.rotate.entry[2][0] = m[6];
        nextWorld.rotate.entry[2][1] = m[7];
        nextWorld.rotate.entry[2][2] = m[8];

        target.previousWorld = firstPose ? nextWorld : target.world;
        target.world = nextWorld;

        if (slot.sourceIndex < sample.bounds.size()) {
          const auto& b = sample.bounds[slot.sourceIndex];
          target.worldBound.center = { b.center.x, b.center.y, b.center.z };
          target.worldBound.radius = b.radius;
        }

        const bool hidden = slot.hidden || (!slot.ignoreSourceHidden && pose.hidden);
        target.GetFlags().set(hidden, Flag::kHidden);
      }

      ReconcileLocals();
      for (auto* skin : skins) {
        skin->frameID = (std::numeric_limits<std::uint32_t>::max)();
      }

      ApplyLook(look);

      if (parent.get() != &attachParent || root->parent != &attachParent) {
        if (parent && root->parent == parent.get()) {
          parent->DetachChild(root.get());
        }
        parent.reset(&attachParent);
        parent->AttachChild(root.get(), true);
        if (root->parent != parent.get()) {
          Detach();
          return false;
        }
      }

      const bool hideInvisible = look.opacity <= 0.002f;
      root->GetFlags().set(hideInvisible, Flag::kHidden);
      if (phantomOwner) {
        phantomOwner->initializedPose = true;
      }
      return true;
    }
  };

  struct ProjectilePool
  {
    std::vector<NodeSignature> topology;
    std::vector<GhostSlot>     slots;
    double                     lastActivityTime{ 0.0 };
    bool                       permanentlyUnsupported{ false };

    [[nodiscard]] bool HasActive() const noexcept
    {
      return std::any_of(slots.begin(), slots.end(), [](const GhostSlot& slot) {
        return slot.IsOccupied();
      });
    }

    [[nodiscard]] std::size_t ActiveCount() const noexcept
    {
      std::size_t count = 0;
      for (const auto& slot : slots) {
        if (slot.IsOccupied()) {
          ++count;
        }
      }
      return count;
    }

    void DetachPhantomsForBird(std::uint32_t birdHandle, std::uint32_t minEchoIndex = 0) noexcept
    {
      for (auto& slot : slots) {
        if (slot.phantomOwner &&
            slot.phantomOwner->birdHandle == birdHandle &&
            slot.phantomOwner->echoIndex >= minEchoIndex) {
          slot.Detach();
        }
      }
    }

    [[nodiscard]] bool Matches(const std::vector<RE::NiAVObject*>& liveNodes) const
    {
      if (liveNodes.size() != topology.size()) {
        return false;
      }
      for (std::size_t i = 0; i < liveNodes.size(); ++i) {
        if (InspectSignature(*liveNodes[i]) != topology[i]) {
          return false;
        }
      }
      return true;
    }

    void InitializeTopology(const std::vector<RE::NiAVObject*>& liveNodes, double now)
    {
      slots.clear();
      topology.clear();
      topology.reserve(liveNodes.size());
      for (auto* node : liveNodes) {
        topology.push_back(InspectSignature(*node));
      }
      lastActivityTime = now;
      permanentlyUnsupported = false;
    }

    bool Grow(
      RE::NiNode&                               liveRoot,
      const std::vector<RE::NiAVObject*>&       liveNodes,
      const RE::NiPointer<RE::NiSourceTexture>& white)
    {
      auto clone = CopyTree(liveRoot);
      if (!clone.root) {
        logger::warn("Firebird: ghost clone failed (CreateClone returned null)");
        return false;
      }

      std::vector<RE::NiAVObject*> copied;
      if (!Collect(clone.root.get(), copied)) {
        logger::warn("Firebird: ghost clone rejected (invalid cloned topology)");
        return false;
      }

      std::unordered_map<RE::NiAVObject*, std::size_t> sourceIndexByPtr;
      sourceIndexByPtr.reserve(liveNodes.size());
      for (std::size_t i = 0; i < liveNodes.size(); ++i) {
        sourceIndexByPtr.emplace(liveNodes[i], i);
      }

      for (auto* node : copied) {
        if (sourceIndexByPtr.contains(node)) {
          logger::warn("Firebird: ghost clone rejected (retained live node '{}')", SafeName(*node));
          return false;
        }
      }

      const std::unordered_set<RE::NiAVObject*> copiedNodes(copied.begin(), copied.end());
      std::erase_if(clone.pairs, [&](const auto& pair) {
        return !sourceIndexByPtr.contains(pair.first) || !copiedNodes.contains(pair.second);
      });

      TransformMap transforms;
      if (!BindTransforms(clone.pairs, transforms)) {
        logger::warn("Firebird: ghost clone rejected (flattened bone tree mismatch)");
        return false;
      }

      auto fade = Materials::CreateFadeControl();
      if (!fade) {
        logger::warn("Firebird: ghost fade control failed: {}", Materials::Describe(fade.error));
        return false;
      }

      GhostSlot ghost;
      ghost.fade = std::move(fade.value);
      ghost.root = std::move(clone.root);
      ghost.root->GetFlags().set(Flag::kHidden);

      std::unordered_map<RE::NiAVObject*, RE::NiAVObject*> sourceByTarget;
      sourceByTarget.reserve(clone.pairs.size());
      for (const auto& [source, target] : clone.pairs) {
        sourceByTarget.emplace(target, source);
      }

      std::size_t omitted = 0;
      std::vector<RE::NiAVObject*> detachedAddons;
      for (auto* target : copied) {
        target->SetUserData(nullptr);
        target->collisionObject.reset();
        target->controllers.reset();
        target->RemoveAllExtraData();

        const auto foundSource = sourceByTarget.find(target);
        if (foundSource == sourceByTarget.end()) {
          target->GetFlags().set(Flag::kHidden);
          ++omitted;
          continue;
        }

        auto* source = foundSource->second;
        const auto indexIt = sourceIndexByPtr.find(source);
        if (indexIt == sourceIndexByPtr.end()) {
          target->GetFlags().set(Flag::kHidden);
          ++omitted;
          continue;
        }

        NodeSlot slot{
          .sourceIndex = indexIt->second,
          .target = target,
          .hidden = false,
          .ignoreSourceHidden = (source == &liveRoot)
        };

        if (auto* sourceTree = netimmerse_cast<RE::BSFlattenedBoneTree*>(source)) {
          if (auto* targetTree = netimmerse_cast<RE::BSFlattenedBoneTree*>(target)) {
            ghost.trees.push_back(TreeSlot{
              .sourceIndex = slot.sourceIndex,
              .target = targetTree,
              .boneCount = sourceTree->GetRuntimeData().numBones
            });
          }
        }

        if (netimmerse_cast<RE::BSValueNode*>(target) != nullptr) {
          target->GetFlags().set(Flag::kHidden);
          detachedAddons.push_back(target);
          ++omitted;
          continue;
        }

        if (auto* geometry = target->AsGeometry()) {
          auto* original = source->AsGeometry();
          const char* exclusion =
            original ? ClassifyExclusion(*original, liveRoot) : "cloned geometry missing source";
          if (exclusion) {
            slot.hidden = true;
#ifdef FIREBIRD_DIAGNOSTICS
            logger::debug("Firebird: ghost surface '{}' excluded: {}", SafeName(*target), exclusion);
#endif
          } else if (!BindSkin(*original, *geometry, clone.pairs, transforms, *ghost.root)) {
            slot.hidden = true;
            logger::warn("Firebird: ghost surface '{}' omitted (invalid skin binding)", SafeName(*target));
          } else if (auto surface = Materials::MakeSurface(*original, *geometry, white, *ghost.fade)) {
            ghost.surfaces.push_back(surface.value);
            if (auto* skin = geometry->GetGeometryRuntimeData().skinInstance.get()) {
              ghost.skins.push_back(skin);
            }
          } else {
            slot.hidden = true;
            logger::warn(
              "Firebird: ghost surface '{}' omitted: {}",
              SafeName(*target),
              Materials::Describe(surface.error));
          }

          if (slot.hidden) {
            target->GetFlags().set(Flag::kHidden);
            ++omitted;
          }
        }

        ghost.nodes.push_back(slot);
      }

      for (auto* addon : detachedAddons) {
        if (addon && addon->parent) {
          addon->parent->DetachChild(addon);
        }
      }

      if (ghost.surfaces.empty()) {
        logger::warn("Firebird: ghost clone produced no usable surfaces ({} omitted)", omitted);
        permanentlyUnsupported = true;
        return false;
      }

      slots.push_back(std::move(ghost));
#ifdef FIREBIRD_DIAGNOSTICS
      logger::debug(
        "Firebird: cold clone complete (slots={}, nodes={}, surfaces={}, omitted={})",
        slots.size(),
        copied.size(),
        slots.back().surfaces.size(),
        omitted);
#endif
      return true;
    }

    bool Spawn(
      RE::NiNode&                         liveRoot,
      const std::vector<RE::NiAVObject*>& liveNodes,
      double                              now,
      float                               lifetime,
      const Coverage::CoolingGradient&    gradient,
      std::uint32_t                       birdHandle = 0)
    {
      if (!liveRoot.parent) {
        return false;
      }
      const auto found = std::find_if(slots.begin(), slots.end(), [](const GhostSlot& slot) {
        return !slot.IsOccupied();
      });
      if (found == slots.end()) {
        return false;
      }
      auto& ghost = *found;

      for (const auto& tree : ghost.trees) {
        if (tree.sourceIndex >= liveNodes.size()) {
          return false;
        }
        auto* sourceTree = netimmerse_cast<RE::BSFlattenedBoneTree*>(liveNodes[tree.sourceIndex]);
        if (!sourceTree) {
          return false;
        }
        const auto& sourceData = sourceTree->GetRuntimeData();
        const auto& targetData = tree.target->GetRuntimeData();
        if (sourceData.numBones != tree.boneCount || targetData.numBones != tree.boneCount ||
            (tree.boneCount > 0 && (!sourceData.boneEntries || !targetData.boneEntries))) {
          return false;
        }
      }

      for (const auto& slot : ghost.nodes) {
        if (slot.sourceIndex >= liveNodes.size()) {
          return false;
        }
        auto& source = *liveNodes[slot.sourceIndex];
        auto& target = *slot.target;
        target.local = source.local;
        target.world = source.world;
        target.previousWorld = source.world;
        target.worldBound = source.worldBound;
        const bool hidden = slot.hidden || (!slot.ignoreSourceHidden && source.GetFlags().all(Flag::kHidden));
        target.GetFlags().set(hidden, Flag::kHidden);

        if (auto* dynamic = source.AsDynamicTriShape(); dynamic && !slot.hidden) {
          auto* targetDynamic = target.AsDynamicTriShape();
          if (!targetDynamic) {
            return false;
          }
          auto& sourceData = dynamic->GetDynamicTrishapeRuntimeData();
          auto& targetData = targetDynamic->GetDynamicTrishapeRuntimeData();
          RE::BSSpinLockGuard guard(sourceData.lock);
          if (sourceData.dataSize != targetData.dataSize ||
              (sourceData.dataSize &&
               (!sourceData.dynamicData || !targetData.dynamicData ||
                sourceData.dynamicData == targetData.dynamicData))) {
            return false;
          }
          if (sourceData.dataSize) {
            std::memcpy(targetData.dynamicData, sourceData.dynamicData, sourceData.dataSize);
          }
          targetData.frameCount = (std::numeric_limits<std::uint32_t>::max)();
        }
      }

      for (const auto& tree : ghost.trees) {
        auto* sourceTree = netimmerse_cast<RE::BSFlattenedBoneTree*>(liveNodes[tree.sourceIndex]);
        const auto& sourceData = sourceTree->GetRuntimeData();
        auto& targetData = tree.target->GetRuntimeData();
        for (std::uint32_t i = 0; i < tree.boneCount; ++i) {
          targetData.boneEntries[i].local = sourceData.boneEntries[i].local;
          targetData.boneEntries[i].world = sourceData.boneEntries[i].world;
        }
      }

      ghost.ReconcileLocals();
      for (auto* skin : ghost.skins) {
        skin->frameID = (std::numeric_limits<std::uint32_t>::max)();
      }

      ghost.ApplyLook(Coverage::SampleCoolingGradient(gradient, 0.0f));
      ghost.active = GhostSlot::Active{ now, lifetime, gradient, birdHandle };
      ghost.parent.reset(liveRoot.parent);
      ghost.parent->AttachChild(ghost.root.get(), true);
      if (ghost.root->parent != ghost.parent.get()) {
        logger::warn("Firebird: ghost spawn failed (parent rejected detached clone)");
        ghost.Detach();
        return false;
      }
      ghost.root->GetFlags().reset(Flag::kHidden);
      lastActivityTime = now;
      return true;
    }
  };

  Coverage::PoseSample CapturePoseSample(const std::vector<RE::NiAVObject*>& liveNodes, double timestamp)
  {
    Coverage::PoseSample sample;
    sample.timestamp = timestamp;
    sample.nodes.resize(liveNodes.size());
    sample.bounds.resize(liveNodes.size());
    for (std::size_t i = 0; i < liveNodes.size(); ++i) {
      const auto& src = *liveNodes[i];
      const auto& r = src.world.rotate.entry;
      const std::array<float, 9> mat{
        r[0][0], r[0][1], r[0][2],
        r[1][0], r[1][1], r[1][2],
        r[2][0], r[2][1], r[2][2]
      };
      sample.nodes[i] = Coverage::PoseTransform{
        .position = { src.world.translate.x, src.world.translate.y, src.world.translate.z },
        .rotation = Coverage::Mat3ToQuat(mat),
        .scale = src.world.scale,
        .hidden = src.GetFlags().all(Flag::kHidden)
      };
      sample.bounds[i] = Coverage::PoseBound{
        .center = { src.worldBound.center.x, src.worldBound.center.y, src.worldBound.center.z },
        .radius = src.worldBound.radius
      };
    }
    return sample;
  }
}

export namespace Firebird::Silhouettes
{
  bool Install()
  {
    if (installed) {
      return true;
    }
    if (!IsAuditedRuntime()) {
      logger::error(
        "Firebird: ghost controller hooks skipped on unaudited runtime {}",
        REL::Module::get().version().string());
      return false;
    }

    const auto copySite = Address::ObjectNetCopy.address() + REL::Relocate(0x259, 0x25B, 0x259);
    const auto processSite = Address::ObjectNetProcess.address() + 0x64;
    auto& trampoline = SKSE::GetTrampoline();

    const auto patch = [&](std::uintptr_t site, auto hook, auto native, auto& previous) {
      previous = reinterpret_cast<std::uintptr_t>(native);
      const auto* instruction = reinterpret_cast<const std::uint8_t*>(site);
      if (instruction[0] == 0xE8) {
        previous = trampoline.write_call<5>(site, hook);
      } else {
        const bool indirect = instruction[0] == 0xFF && instruction[1] == 0x15;
        const auto slot = trampoline.write_call<6>(site, hook, true);
        if (indirect) {
          previous = *reinterpret_cast<const std::uintptr_t*>(slot);
        }
      }
    };

    patch(copySite, CopyController, NativeCopyController, previousCopy);
    patch(processSite, ProcessController, NativeProcessController, previousProcess);
    installed = true;
    logger::info("Firebird: ghost controller hooks installed at {:X}/{:X}", copySite, processSite);
    return true;
  }

  [[nodiscard]] bool IsInstalled() noexcept
  {
    return installed;
  }

  // Game-thread owner of pooled 3D ghost silhouettes keyed by base BGSProjectile FormID.
  // Never retains raw RE::Projectile* or live scene NiNode* pointers between frames.
  class SilhouettePoolManager
  {
  public:
    SilhouettePoolManager() = default;
    SilhouettePoolManager(const SilhouettePoolManager&) = delete;
    SilhouettePoolManager& operator=(const SilhouettePoolManager&) = delete;

    ~SilhouettePoolManager()
    {
      Reset();
    }

    void Reset()
    {
      phantoms_.clear();
      pools_.clear();
      white_.reset();
      scratchNodes_.clear();
    }

    void DetachPhantomsForBird(std::uint32_t birdHandle) noexcept
    {
      if (const auto it = phantoms_.find(birdHandle); it != phantoms_.end()) {
        if (const auto poolIt = pools_.find(it->second.baseProjectileId); poolIt != pools_.end()) {
          poolIt->second.DetachPhantomsForBird(birdHandle);
        }
        phantoms_.erase(it);
      }
    }

    void Tick(double now, float idlePoolSeconds)
    {
      // Advance smooth phantom records: active birds will refresh `updatedThisFrame` in EmitGhostTrails;
      // detached/detonated birds coast smoothly forward through their recorded pose buffer and fade out.
      for (auto it = phantoms_.begin(); it != phantoms_.end();) {
        const std::uint32_t birdHandle = it->first;
        auto& rec = it->second;

        const auto poolIt = pools_.find(rec.baseProjectileId);
        if (poolIt == pools_.end()) {
          it = phantoms_.erase(it);
          continue;
        }

        if (rec.updatedThisFrame) {
          rec.updatedThisFrame = false;
          poolIt->second.lastActivityTime = now;
          ++it;
          continue;
        }

        const float coastElapsed = static_cast<float>(now - rec.lastUpdatedTime);
        if (!rec.attachParent || rec.fadeOut <= 0.0f || coastElapsed >= rec.fadeOut) {
          poolIt->second.DetachPhantomsForBird(birdHandle);
          it = phantoms_.erase(it);
          continue;
        }

        const float coastFade = std::clamp(1.0f - (coastElapsed / rec.fadeOut), 0.0f, 1.0f);
        bool anyRendered = false;
        for (auto& slot : poolIt->second.slots) {
          if (!slot.phantomOwner || slot.phantomOwner->birdHandle != birdHandle) {
            continue;
          }
          const std::uint32_t k = slot.phantomOwner->echoIndex;
          const float delay = rec.baseDelay + rec.delayStep * static_cast<float>(k);
          const auto sample = rec.history.SampleAt(now - static_cast<double>(delay));
          if (!sample) {
            slot.Detach();
            continue;
          }
          const float birthRamp = Coverage::EchoBirthRamp(rec.lastUpdatedTime - rec.bornTime, delay);
          const auto look = Coverage::SampleSmoothPhantomLook(
            rec.gradient,
            k,
            rec.echoCount,
            birthRamp * coastFade);
          if (slot.ApplyInterpolatedPose(*sample, *rec.attachParent, look)) {
            anyRendered = true;
          }
        }

        if (anyRendered) {
          poolIt->second.lastActivityTime = now;
          ++it;
        } else {
          poolIt->second.DetachPhantomsForBird(birdHandle);
          it = phantoms_.erase(it);
        }
      }

      for (auto& [formId, pool] : pools_) {
        bool anyActive = false;
        for (auto& ghost : pool.slots) {
          if (ghost.phantomOwner) {
            anyActive = true;
            continue;
          }
          if (!ghost.active) {
            continue;
          }
          const float elapsed = static_cast<float>(now - ghost.active->born);
          if (elapsed >= ghost.active->lifetime || ghost.active->lifetime <= 0.0f) {
            ghost.Detach();
          } else {
            const float progress = elapsed / ghost.active->lifetime;
            ghost.ApplyLook(Coverage::SampleCoolingGradient(ghost.active->gradient, progress));
            anyActive = true;
          }
        }
        if (anyActive) {
          pool.lastActivityTime = now;
        }
      }

      std::erase_if(pools_, [now, idlePoolSeconds](const auto& item) {
        const bool expired = Coverage::IsPoolIdleExpired(
          item.second.HasActive(),
          item.second.lastActivityTime,
          now,
          idlePoolSeconds);
#ifdef FIREBIRD_DIAGNOSTICS
        if (expired) {
          logger::debug(
            "Firebird: evicted idle silhouette pool for projectile {:08X} (slots={})",
            item.first,
            item.second.slots.size());
        }
#endif
        return expired;
      });
    }

    bool TryEmit(
      RE::FormID                       baseProjectileId,
      RE::NiNode*                      liveRoot,
      double                           now,
      float                            lifetime,
      std::size_t                      profilePoolSlots,
      const Coverage::CoolingGradient& gradient,
      std::size_t                      totalSlotCap,
      Coverage::CloneBudget&           frameBudget,
      std::uint32_t                    birdHandle = 0)
    {
      if (!installed || !liveRoot || !liveRoot->parent || lifetime <= 0.0f || profilePoolSlots == 0) {
        return false;
      }

      if (!Collect(liveRoot, scratchNodes_) || scratchNodes_.empty()) {
        return false;
      }

      auto& pool = pools_[baseProjectileId];
      if (pool.topology.empty()) {
        pool.InitializeTopology(scratchNodes_, now);
      } else if (!pool.Matches(scratchNodes_)) {
        if (pool.HasActive()) {
          return false;
        }
        pool.InitializeTopology(scratchNodes_, now);
      }

      if (pool.permanentlyUnsupported) {
        return false;
      }

      const bool hasFreeSlot = std::any_of(pool.slots.begin(), pool.slots.end(), [](const GhostSlot& slot) {
        return !slot.IsOccupied();
      });

      if (!hasFreeSlot &&
          pool.slots.size() < profilePoolSlots &&
          TotalSlotCount() < totalSlotCap &&
          frameBudget.CanClone()) {
        EnsureWhiteTexture();
        const auto started = std::chrono::steady_clock::now();
        const bool grew = pool.Grow(*liveRoot, scratchNodes_, white_);
        const double elapsedMs =
          std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        frameBudget.RecordClone(elapsedMs);
        if (!grew) {
          return false;
        }
      }

      return pool.Spawn(*liveRoot, scratchNodes_, now, lifetime, gradient, birdHandle);
    }

    // Updates continuous Dreamsleeve-style trailing phantom echoes for a live projectile every frame.
    bool UpdateSmoothPhantom(
      std::uint32_t                    birdHandle,
      RE::FormID                       baseProjectileId,
      RE::NiNode*                      liveRoot,
      double                           now,
      std::uint32_t                    echoCount,
      float                            baseDelay,
      float                            delayStep,
      float                            fadeOut,
      std::size_t                      profilePoolSlots,
      const Coverage::CoolingGradient& gradient,
      std::size_t                      totalSlotCap,
      Coverage::CloneBudget&           frameBudget)
    {
      if (!installed || !liveRoot || !liveRoot->parent || echoCount == 0 || profilePoolSlots == 0) {
        return false;
      }

      if (!Collect(liveRoot, scratchNodes_) || scratchNodes_.empty()) {
        return false;
      }

      auto& pool = pools_[baseProjectileId];
      if (pool.topology.empty()) {
        pool.InitializeTopology(scratchNodes_, now);
      } else if (!pool.Matches(scratchNodes_)) {
        if (pool.HasActive()) {
          return false;
        }
        pool.InitializeTopology(scratchNodes_, now);
      }

      if (pool.permanentlyUnsupported) {
        return false;
      }

      const auto [recIt, inserted] = phantoms_.try_emplace(birdHandle);
      auto& rec = recIt->second;
      if (inserted || rec.baseProjectileId != baseProjectileId) {
        if (!inserted) {
          if (const auto oldPoolIt = pools_.find(rec.baseProjectileId); oldPoolIt != pools_.end()) {
            oldPoolIt->second.DetachPhantomsForBird(birdHandle);
          }
        }
        const double maxDelay =
          static_cast<double>(baseDelay) + static_cast<double>(delayStep) * static_cast<double>(echoCount);
        rec.baseProjectileId = baseProjectileId;
        rec.history = Coverage::PoseHistory(Coverage::PoseHistory::kDefaultMaxSamples, std::max(1.2, maxDelay + 0.8));
        rec.bornTime = now;
      }

      const std::size_t effectivePoolCap = profilePoolSlots;
      const std::uint32_t effectiveEchoCount = static_cast<std::uint32_t>(
        std::min<std::size_t>(static_cast<std::size_t>(echoCount), effectivePoolCap));
      if (effectiveEchoCount == 0) {
        pool.DetachPhantomsForBird(birdHandle);
        return false;
      }

      rec.echoCount = effectiveEchoCount;
      rec.baseDelay = baseDelay;
      rec.delayStep = delayStep;
      rec.fadeOut = fadeOut;
      rec.gradient = gradient;
      rec.lastUpdatedTime = now;
      rec.updatedThisFrame = true;
      rec.attachParent.reset(liveRoot->parent);
      rec.history.Push(CapturePoseSample(scratchNodes_, now));

      // Release excess echoes if echoCount or profilePoolSlots was reduced dynamically in SMF.
      pool.DetachPhantomsForBird(birdHandle, effectiveEchoCount);

      bool anyUpdated = false;
      for (std::uint32_t k = 0; k < effectiveEchoCount; ++k) {
        GhostSlot* owned = nullptr;
        for (auto& slot : pool.slots) {
          if (slot.phantomOwner &&
              slot.phantomOwner->birdHandle == birdHandle &&
              slot.phantomOwner->echoIndex == k) {
            owned = &slot;
            break;
          }
        }

        if (!owned) {
          for (auto& slot : pool.slots) {
            if (!slot.IsOccupied()) {
              owned = &slot;
              break;
            }
          }
        }

        if (!owned &&
            pool.slots.size() < effectivePoolCap &&
            TotalSlotCount() < totalSlotCap &&
            frameBudget.CanClone()) {
          EnsureWhiteTexture();
          const auto started = std::chrono::steady_clock::now();
          const bool grew = pool.Grow(*liveRoot, scratchNodes_, white_);
          const double elapsedMs =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
          frameBudget.RecordClone(elapsedMs);
          if (grew && !pool.slots.empty()) {
            owned = &pool.slots.back();
          }
        }

        if (!owned) {
          continue;
        }

        if (!owned->phantomOwner) {
          owned->phantomOwner = GhostSlot::PhantomOwner{
            .birdHandle = birdHandle,
            .echoIndex = k,
            .initializedPose = false
          };
        }

        const float delay = baseDelay + delayStep * static_cast<float>(k);
        const auto sample = rec.history.SampleAt(now - static_cast<double>(delay));
        if (!sample) {
          continue;
        }
        const float birthRamp = Coverage::EchoBirthRamp(now - rec.bornTime, delay);
        const auto look = Coverage::SampleSmoothPhantomLook(gradient, k, effectiveEchoCount, birthRamp);
        if (owned->ApplyInterpolatedPose(*sample, *liveRoot->parent, look)) {
          anyUpdated = true;
        }
      }

      if (anyUpdated) {
        pool.lastActivityTime = now;
      }
      return anyUpdated;
    }

    [[nodiscard]] std::size_t TotalSlotCount() const noexcept
    {
      std::size_t total = 0;
      for (const auto& [_, pool] : pools_) {
        total += pool.slots.size();
      }
      return total;
    }

    [[nodiscard]] std::size_t ActiveGhostCount() const noexcept
    {
      std::size_t total = 0;
      for (const auto& [_, pool] : pools_) {
        total += pool.ActiveCount();
      }
      return total;
    }

    [[nodiscard]] std::size_t PoolCount() const noexcept
    {
      return pools_.size();
    }

    // P2-02: Returns true only when this specific projectile currently has at least one attached,
    // visible ghost silhouette (Stepped or SmoothPhantom) so hideBaseMesh never leaves a bird invisible.
    [[nodiscard]] bool HasVisibleGhostForBird(std::uint32_t birdHandle, RE::FormID baseProjectileId) const noexcept
    {
      const auto it = pools_.find(baseProjectileId);
      if (it == pools_.end()) {
        return false;
      }
      for (const auto& slot : it->second.slots) {
        if (!slot.root || !slot.parent || slot.root->parent != slot.parent.get() ||
            slot.root->GetFlags().all(Flag::kHidden)) {
          continue;
        }
        if (slot.phantomOwner && slot.phantomOwner->birdHandle == birdHandle && slot.phantomOwner->initializedPose) {
          return true;
        }
        if (slot.active && slot.active->birdHandle == birdHandle) {
          return true;
        }
      }
      return false;
    }

  private:
    void EnsureWhiteTexture()
    {
      if (white_) {
        return;
      }
      RE::NiPointer<RE::NiTexture> texture;
      RE::BSShaderManager::GetTexture("textures\\effects\\fxwhite.dds", true, texture, false);
      white_.reset(netimmerse_cast<RE::NiSourceTexture*>(texture.get()));
      if (!white_) {
        logger::warn("Firebird: fxwhite.dds unavailable; silhouettes will retain source diffuse textures");
      }
    }

    struct PhantomTrailRecord
    {
      RE::FormID                baseProjectileId{ 0 };
      Coverage::PoseHistory     history{};
      double                    bornTime{ 0.0 };
      double                    lastUpdatedTime{ 0.0 };
      std::uint32_t             echoCount{ 3 };
      float                     baseDelay{ 0.045f };
      float                     delayStep{ 0.050f };
      float                     fadeOut{ 0.30f };
      Coverage::CoolingGradient gradient{};
      RE::NiPointer<RE::NiNode> attachParent{};
      bool                      updatedThisFrame{ false };
    };

    std::unordered_map<RE::FormID, ProjectilePool>       pools_;
    std::unordered_map<std::uint32_t, PhantomTrailRecord> phantoms_;
    RE::NiPointer<RE::NiSourceTexture>                   white_;
    std::vector<RE::NiAVObject*>                         scratchNodes_;
  };
}
