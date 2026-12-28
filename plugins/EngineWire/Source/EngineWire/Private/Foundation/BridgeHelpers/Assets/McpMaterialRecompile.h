#pragma once

#include "ComponentRecreateRenderStateContext.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialInstance.h"
#include "UObject/UObjectIterator.h"

namespace McpMaterialShaders
{
// Whether the opacity mask of the shaders Own has cuts nothing out: UE 5.9 asks that as it plans the next ones. False on an engine
// that has no such question.
template <typename T>
auto MaskCutsNothing(const T &Own, int) -> decltype(Own.ComputeOpacityMaskIsOpaque()) { return Own.ComputeOpacityMaskIsOpaque(); }
template <typename T>
bool MaskCutsNothing(const T &, long) { return false; }

inline bool MaskCutsNothing(const UMaterialInstance &Instance)
{
  const FMaterialResource *const Own = Instance.bHasStaticPermutationResource ? MCP_GET_MATERIAL_RESOURCE(&Instance) : nullptr;
  return Own && MaskCutsNothing(*Own, 0);
}
} // namespace McpMaterialShaders

// Held while a material, a function or an instance is edited; its end sees to the loaded instances that have shaders of their own (a
// static switch, a base property override, a landscape's copies). Those of a material are compiled anew, as the material editor's Apply
// does and a bare PostEditChange does not. And where the mask cuts something out only now, they are planned a second time: UE 5.9 plans
// by the shaders an instance still has, so the first plan lacks what draws a mask's shadow, and the first drawing after it ended the
// editor (MaterialShader.cpp, "is missing expected shader type"). Nothing is drawn in between.
class FMcpHoldInstances
{
public:
  explicit FMcpHoldInstances(UObject *Edited)
  {
    UMaterialInterface *const Worn = Cast<UMaterialInterface>(Edited);
    for (TObjectIterator<UMaterialInstance> It; Worn && It; ++It) {
      if (IsValid(*It) && McpMaterialShaders::MaskCutsNothing(**It) && It->IsDependent(Worn)) {
        CutNothing.Add(*It);
      }
    }
    if (CutNothing.Num() > 0) {
      Undrawn.Emplace();
    }
    UMaterial *const Material = Cast<UMaterial>(Edited);
    if (Material || Cast<UMaterialFunctionInterface>(Edited)) {
      Context.Emplace();
    }
    if (Material) {
      Context->AddMaterial(Material);
    }
  }
  ~FMcpHoldInstances()
  {
    Context.Reset();
    for (const TWeakObjectPtr<UMaterialInstance> &Each : CutNothing) {
      if (Each.IsValid() && Each->bHasStaticPermutationResource && !McpMaterialShaders::MaskCutsNothing(*Each)) {
        Each->InitStaticPermutation(EMaterialShaderPrecompileMode::None);
      }
    }
  }
  FMcpHoldInstances(const FMcpHoldInstances &) = delete;
  FMcpHoldInstances &operator=(const FMcpHoldInstances &) = delete;

private:
  TOptional<FGlobalComponentRecreateRenderStateContext> Undrawn; // the first member, so the last to end
  TOptional<FMaterialUpdateContext> Context;
  TArray<TWeakObjectPtr<UMaterialInstance>> CutNothing;
};

// PostEditChange on an edited material, function or instance, with the instances that have shaders of their own.
inline void McpRecompileMaterialHost(UObject *Host)
{
  const FMcpHoldInstances Instances(Host);
  Host->PostEditChange();
}
