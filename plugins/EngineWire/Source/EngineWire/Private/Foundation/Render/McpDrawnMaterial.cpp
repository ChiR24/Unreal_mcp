// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Render/McpDrawnMaterial.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include MCP_MATERIAL_DOMAIN_HEADER
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "RHI.h"

namespace McpDrawnMaterial
{
namespace
{
const TCHAR* DomainName(EMaterialDomain Domain)
{
    switch (Domain)
    {
    case MD_LightFunction:
        return TEXT("light function");
    case MD_PostProcess:
        return TEXT("post process");
    case MD_UI:
        return TEXT("user interface");
    default:
        return TEXT("non-surface");
    }
}
} // namespace

FDrawn Read(const UMaterialInterface* Material)
{
    FDrawn Out;
    const UMaterial* Base = Material ? Material->GetMaterial() : nullptr;
    if (!Material || !Base)
    {
        Out.bNone = true;
        return Out;
    }
    Out.bGridBase = Base == UMaterial::GetDefaultMaterial(MD_Surface);
    Out.Domain = StaticEnum<EMaterialDomain>()->GetNameStringByValue(int64(Base->MaterialDomain));
    const FMaterialResource* Resource = MCP_GET_MATERIAL_RESOURCE(const_cast<UMaterialInterface*>(Material));
    if (Resource && Resource->IsCompilationFinished())
    {
        Out.bCompiled = true;
        Out.Errors = Resource->GetCompileErrors().Num();
        Out.bShaderMap = Resource->GetGameThreadShaderMap() != nullptr;
    }
    return Out;
}

FString GridSentence(const FString& Cause, const UMaterialInterface* Material)
{
    if (Cause == TEXT("no_material"))
    {
        return TEXT("has no material, so Unreal draws its default grid there: give it one.");
    }
    if (Cause == TEXT("grid_material"))
    {
        return FString::Printf(TEXT("draws the engine's default grid material (%s), the checker of an unfinished asset: give it a material."),
                               *Material->GetName());
    }
    if (Cause == TEXT("wrong_domain"))
    {
        return FString::Printf(TEXT("names %s, a %s material, which a mesh cannot draw: Unreal draws its default grid there. Give "
                                    "the slot a surface material."), *Material->GetPathName(), DomainName(Material->GetMaterial()->MaterialDomain));
    }
    const FMaterialResource* Resource = MCP_GET_MATERIAL_RESOURCE(const_cast<UMaterialInterface*>(Material));
    const TArray<FString> Errors = Resource ? Resource->GetCompileErrors() : TArray<FString>();
    return FString::Printf(TEXT("names %s, whose shaders failed to compile, so Unreal draws its default grid there%s. Fix the "
                                "material (manage_asset compile_material lists its errors)."),
                           *Material->GetPathName(), Errors.Num() > 0 ? *(TEXT(" (") + Errors[0] + TEXT(")")) : TEXT(""));
}
} // namespace McpDrawnMaterial
