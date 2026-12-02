module;

#include "PCH.h"

export module Firebird.Materials;
import Firebird.Coverage;

namespace Firebird::Materials
{
  using ShaderFlag = RE::BSShaderProperty::EShaderPropertyFlag;

  namespace Address
  {
    constexpr auto AlphaFactory    = REL::VariantID(69311, 70684, 0xCADF10);
    constexpr auto LightingFactory = REL::VariantID(99847, 106492, 0x1302ED0);
  }

  RE::NiPointer<RE::BSLightingShaderProperty> CreateProperty()
  {
    static const REL::Relocation<RE::BSLightingShaderProperty*()> create{ Address::LightingFactory };
    return RE::NiPointer<RE::BSLightingShaderProperty>{ create() };
  }

  export struct Surface
  {
    // Pointers borrow the ghost slot's owned scene graph.
    // Shader/material ownership never changes after a successful build.
    RE::BSLightingShaderProperty*     property{ nullptr };
    RE::BSLightingShaderMaterialBase* material{ nullptr };
    RE::NiColor*                      emissive{ nullptr };
    RE::NiColor*                      hairTint{ nullptr };

    void ApplyColor(const RE::NiColor& color) const noexcept
    {
      *emissive = color;
      if (hairTint) {
        *hairTint = color;
      }
    }
  };

  export enum class SurfaceError : std::uint8_t
  {
    None = 0,
    MissingMaterial,
    SharedMaterial,
    Allocation,
    FadeControl,
    SetupFailed,
    MissingRimTexture
  };

  export struct FadeControlResult
  {
    RE::NiPointer<RE::BSFadeNode> value;
    SurfaceError                  error{ SurfaceError::None };

    [[nodiscard]] explicit operator bool() const noexcept
    {
      return error == SurfaceError::None && value != nullptr;
    }
  };

  export struct SurfaceResult
  {
    Surface      value{};
    SurfaceError error{ SurfaceError::None };

    [[nodiscard]] explicit operator bool() const noexcept
    {
      return error == SurfaceError::None && value.property != nullptr;
    }
  };

  export const char* Describe(SurfaceError error) noexcept
  {
    switch (error) {
      case SurfaceError::None:
        return "ok";
      case SurfaceError::MissingMaterial:
        return "lighting/effect material unavailable";
      case SurfaceError::SharedMaterial:
        return "native material copy aliases a source/default material";
      case SurfaceError::Allocation:
        return "material or property allocation failed";
      case SurfaceError::FadeControl:
        return "native empty fade-node prototype could not be cloned independently";
      case SurfaceError::SetupFailed:
        return "native geometry setup failed";
      case SurfaceError::MissingRimTexture:
        return "native geometry setup left the rim texture empty";
    }
    return "unknown surface error";
  }

  export FadeControlResult CreateFadeControl()
  {
    const auto property = CreateProperty();
    if (!property) {
      return { {}, SurfaceError::Allocation };
    }
    auto* prototype = property->fadeNode;
    if (!prototype || prototype->GetChildren().size() != 0 || prototype->controllers) {
      return { {}, SurfaceError::FadeControl };
    }

    RE::NiCloningProcess process{};
    process.copyType = 1;
    process.scale = { 1.0f, 1.0f, 1.0f };
    RE::NiPointer<RE::NiObject> clone{ prototype->CreateClone(process) };
    if (clone) {
      prototype->ProcessClone(process);
    }
    auto* node = netimmerse_cast<RE::BSFadeNode*>(clone.get());
    if (!node || node == prototype) {
      return { {}, SurfaceError::FadeControl };
    }

    auto& state = node->GetRuntimeData();
    state.currentFade = 1.0f;
    state.unk14C = 1.0f;
    // Audited on SE/AE (+0x154) and VR (+0x17C): zero selects ordinary depth + colour fade.
    // The controller stays detached so scene traversal cannot overwrite it.
    state.unk154 = 0;
    return { RE::NiPointer<RE::BSFadeNode>{ node }, SurfaceError::None };
  }

  export SurfaceResult MakeSurface(
    RE::BSGeometry&                           source,
    RE::BSGeometry&                           copy,
    const RE::NiPointer<RE::NiSourceTexture>& white,
    RE::BSFadeNode&                           fade)
  {
    auto* original = netimmerse_cast<RE::BSLightingShaderProperty*>(source.GetGeometryRuntimeData().shaderProperty.get());
    auto* effect = netimmerse_cast<RE::BSEffectShaderProperty*>(source.GetGeometryRuntimeData().shaderProperty.get());
    if ((!original || !original->material) && (!effect || !effect->GetMaterial())) {
      return { {}, SurfaceError::MissingMaterial };
    }

    auto property = CreateProperty();
    if (!property || !property->material) {
      return { {}, SurfaceError::Allocation };
    }
    property->fadeNode = &fade;

    // Lit meshes keep their native material subclass; effect-shaded projectile meshes
    // (such as flame wings) keep their geometry/skin and use the factory's lit material.
    auto* base = static_cast<RE::BSLightingShaderMaterialBase*>(original ? original->material : property->material);
    auto* temporary = static_cast<RE::BSLightingShaderMaterialBase*>(base->Create());
    if (!temporary) {
      return { {}, SurfaceError::Allocation };
    }
    temporary->CopyMembers(base);
    property->SetMaterial(temporary, true);
    temporary->~BSLightingShaderMaterialBase();
    RE::free(temporary);

    auto* material = static_cast<RE::BSLightingShaderMaterialBase*>(property->material);
    if (!material) {
      return { {}, SurfaceError::MissingMaterial };
    }
    if (material == base || (original && material == original->material)) {
      return { {}, SurfaceError::SharedMaterial };
    }

    const auto& originalData = source.GetGeometryRuntimeData();
    bool textureCoverage =
      originalData.alphaProperty &&
      (originalData.alphaProperty->GetAlphaTesting() || originalData.alphaProperty->GetAlphaBlending());

    if (textureCoverage) {
      if (effect) {
        if (effect->GetMaterial()->sourceTexture) {
          material->diffuseTexture = effect->GetMaterial()->sourceTexture;
        } else if (white) {
          material->diffuseTexture = white;
          textureCoverage = false;
        }
      }
    } else if (white) {
      material->diffuseTexture = white;
    }

    material->materialAlpha = 1.0f;
    if (original) {
      property->flags = original->flags;
    }
    if (effect && effect->flags.all(ShaderFlag::kTwoSided)) {
      property->flags.set(ShaderFlag::kTwoSided);
    }
    if (originalData.skinInstance) {
      property->flags.set(ShaderFlag::kSkinned);
    }
    property->flags.reset(
      ShaderFlag::kCastShadows,
      ShaderFlag::kReceiveShadows,
      ShaderFlag::kSpecular,
      ShaderFlag::kDecal,
      ShaderFlag::kDynamicDecal,
      ShaderFlag::kScreendoorAlphaFade);
    // Provision rim lighting before FinishSetupGeometry so rimSoftLightingTexture is bound.
    property->flags.set(
      ShaderFlag::kZBufferTest,
      ShaderFlag::kZBufferWrite,
      ShaderFlag::kNoFade,
      ShaderFlag::kOwnEmit,
      ShaderFlag::kRimLighting);
    property->alpha = 1.0f;

    if (!property->emissiveColor) {
      auto* color = RE::malloc<RE::NiColor>();
      if (!color) {
        return { {}, SurfaceError::Allocation };
      }
      property->emissiveColor = new (color) RE::NiColor(1.0f, 1.0f, 1.0f);
    }

    static const REL::Relocation<RE::NiAlphaProperty*()> createAlpha{ Address::AlphaFactory };
    RE::NiPointer<RE::NiAlphaProperty> alpha{ createAlpha() };
    if (!alpha) {
      return { {}, SurfaceError::Allocation };
    }
    if (originalData.alphaProperty) {
      alpha->alphaFlags = originalData.alphaProperty->alphaFlags;
    }
    alpha->SetAlphaTesting(textureCoverage);
    alpha->alphaThreshold = Coverage::silhouetteCutoutReference;
    constexpr std::uint16_t testFunctionMask = 7u << 10;
    alpha->alphaFlags =
      (alpha->alphaFlags & ~testFunctionMask) |
      (static_cast<std::uint16_t>(RE::NiAlphaProperty::TestFunction::kGreaterEqual) << 10);
    // Native object fade emits a depth prepass only when alpha blending is left off on NiAlphaProperty.
    alpha->SetAlphaBlending(false);
    alpha->SetSrcBlendMode(RE::NiAlphaProperty::AlphaFunction::kSrcAlpha);
    alpha->SetDestBlendMode(RE::NiAlphaProperty::AlphaFunction::kInvSrcAlpha);

    auto& data = copy.GetGeometryRuntimeData();
    data.alphaProperty = alpha;
    data.shaderProperty = property;
    if (!property->SetupGeometry(&copy)) {
      return { {}, SurfaceError::SetupFailed };
    }
    property->flags.reset(ShaderFlag::kVertexColors, ShaderFlag::kVertexAlpha);
    if (!property->FinishSetupGeometry(&copy)) {
      return { {}, SurfaceError::SetupFailed };
    }
    if (!material->rimSoftLightingTexture) {
      return { {}, SurfaceError::MissingRimTexture };
    }

#ifdef FIREBIRD_DIAGNOSTICS
    logger::debug(
      "Firebird: ghost material '{}' feature={} cutout={} effect={}",
      source.name.c_str() ? source.name.c_str() : "<unnamed>",
      static_cast<unsigned>(material->GetFeature()),
      textureCoverage,
      effect != nullptr);
#endif

    auto* hairTint = material->GetFeature() == RE::BSShaderMaterial::Feature::kHairTint
                       ? &static_cast<RE::BSLightingShaderMaterialHairTint*>(material)->tintColor
                       : nullptr;
    return { Surface{ property.get(), material, property->emissiveColor, hairTint }, SurfaceError::None };
  }
}
