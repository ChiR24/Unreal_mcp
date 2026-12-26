// Copyright (c) 2025 EngineWire Contributors
//
// audit_materials' asset_ranges check: each lit, opaque surface material under path judged by FPbrJudge from
// the asset itself, without drawing it. Base colour, metallic and roughness are read where the material graph gives
// them plainly: a constant, a parameter (with the instance's override), or a texture sample (its source pixels on a
// 32 x 32 grid, in the channel the graph takes). An input built by other nodes is not static, and is not judged.

#include "Domains/Perception/McpPerception.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Engine/Texture.h"
#include MCP_MATERIAL_DOMAIN_HEADER
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionTextureSampleParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInterface.h"

namespace McpPerception
{
namespace
{
constexpr int32 RangeGrid = 32;
constexpr int32 RangeMaxMaterials = 300;

// One input read: a linear colour, or a texture sampled in one channel (0 RGB, 1 R, 2 G, 3 B, 4 A as the pins are).
struct FRangeInput
{
    bool bKnown = false;
    FLinearColor Constant = FLinearColor::Black;
    UTexture* Texture = nullptr;
    int32 Channel = 0;
    FString Source;
    TArray64<uint8> Pixels; // the texture's mip 0, BGRA8 or G8
    int32 Bytes = 0;
    int32 Width = 0;
    int32 Height = 0;
};

FRangeInput ReadInput(const UMaterialInterface& Material, const FExpressionInput& Input)
{
    FRangeInput Out;
    const UMaterialExpression* Expression = Input.Expression;
    Out.Channel = Input.OutputIndex == 5 ? 0 : Input.OutputIndex; // 5 is RGBA where a node has it: the colour
    Out.bKnown = PlainInput(Material, Input, Out.Constant, &Out.Source);
    if (const UMaterialExpressionTextureSample* Sample = Cast<UMaterialExpressionTextureSample>(Expression))
    {
        Out.Texture = Sample->Texture;
        if (const UMaterialExpressionTextureSampleParameter* Parameter = Cast<UMaterialExpressionTextureSampleParameter>(Sample))
        {
            Material.GetTextureParameterValue(FHashedMaterialParameterInfo(Parameter->ParameterName), Out.Texture);
        }
        const ETextureSourceFormat Format = Out.Texture && Out.Texture->Source.IsValid() ? Out.Texture->Source.GetFormat() : TSF_Invalid;
        Out.Bytes = Format == TSF_BGRA8 ? 4 : Format == TSF_G8 ? 1 : 0;
        Out.Width = Out.Bytes ? Out.Texture->Source.GetSizeX() : 0;
        Out.Height = Out.Bytes ? Out.Texture->Source.GetSizeY() : 0;
        Out.bKnown = Out.Width > 0 && Out.Height > 0 && Out.Texture->Source.GetMipData(Out.Pixels, 0) &&
                     Out.Pixels.Num() >= int64(Out.Width) * Out.Height * Out.Bytes;
        Out.Source = Out.Texture ? Out.Texture->GetPathName() : FString(TEXT("no texture"));
    }
    return Out;
}

// The input's linear colour at grid cell Cell (a constant everywhere), its channel picked.
FLinearColor At(const FRangeInput& Input, int32 Cell)
{
    FLinearColor Color = Input.Constant;
    if (Input.Texture)
    {
        const int32 X = (Cell % RangeGrid) * (Input.Width - 1) / (RangeGrid - 1);
        const int32 Y = (Cell / RangeGrid) * (Input.Height - 1) / (RangeGrid - 1);
        const uint8* Pixel = Input.Pixels.GetData() + (int64(Y) * Input.Width + X) * Input.Bytes;
        const FColor Stored = Input.Bytes == 1 ? FColor(Pixel[0], Pixel[0], Pixel[0], 255) : FColor(Pixel[2], Pixel[1], Pixel[0], Pixel[3]);
        Color = Input.Texture->SRGB ? FLinearColor::FromSRGBColor(Stored) : Stored.ReinterpretAsLinear();
    }
    const float Channels[5] = {Color.R, Color.R, Color.G, Color.B, Color.A};
    return Input.Channel <= 0 ? Color : FLinearColor(Channels[FMath::Min(Input.Channel, 4)], Channels[FMath::Min(Input.Channel, 4)], Channels[FMath::Min(Input.Channel, 4)]);
}

FString SkipReason(const UMaterial* Base)
{
    if (!Base || Base->MaterialDomain != MD_Surface)
    {
        return TEXT("not a surface material");
    }
    if (Base->GetShadingModels().HasOnlyShadingModel(MSM_Unlit))
    {
        return TEXT("unlit");
    }
    const EBlendMode Blend = Base->GetBlendMode();
    return Blend != BLEND_Opaque && Blend != BLEND_Masked ? TEXT("translucent") : FString();
}
} // namespace

bool PlainInput(const UMaterialInterface& Material, const FExpressionInput& Input, FLinearColor& Out, FString* OutSource)
{
    const UMaterialExpression* Expression = Input.Expression;
    FString Source = TEXT("constant");
    bool bKnown = true;
    if (const UMaterialExpressionConstant* Scalar = Cast<UMaterialExpressionConstant>(Expression))
    {
        Out = FLinearColor(Scalar->R, Scalar->R, Scalar->R);
    }
    else if (const UMaterialExpressionConstant3Vector* Vector = Cast<UMaterialExpressionConstant3Vector>(Expression))
    {
        Out = Vector->Constant;
    }
    else if (const UMaterialExpressionVectorParameter* VectorParameter = Cast<UMaterialExpressionVectorParameter>(Expression))
    {
        bKnown = Material.GetVectorParameterValue(FHashedMaterialParameterInfo(VectorParameter->ParameterName), Out);
        Source = FString::Printf(TEXT("parameter %s"), *VectorParameter->ParameterName.ToString());
    }
    else if (const UMaterialExpressionScalarParameter* ScalarParameter = Cast<UMaterialExpressionScalarParameter>(Expression))
    {
        float Value = 0.f;
        bKnown = Material.GetScalarParameterValue(FHashedMaterialParameterInfo(ScalarParameter->ParameterName), Value);
        Out = FLinearColor(Value, Value, Value);
        Source = FString::Printf(TEXT("parameter %s"), *ScalarParameter->ParameterName.ToString());
    }
    else
    {
        return false;
    }
    if (OutSource)
    {
        *OutSource = Source;
    }
    return bKnown;
}

TSharedPtr<FJsonObject> AssetRanges(const FString& Root, FString& OutError)
{
    FARFilter Filter;
    Filter.PackagePaths.Add(FName(*Root));
    Filter.bRecursivePaths = true;
    Filter.bRecursiveClasses = true;
    MCP_AR_FILTER_ADD_CLASS(Filter, UMaterialInterface::StaticClass());
    TArray<FAssetData> Assets;
    FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().GetAssets(Filter, Assets);
    TArray<TSharedPtr<FJsonValue>> Rows;
    FPbrJudge Judge;
    TArray<TPair<TSharedPtr<FJsonObject>, int32>> Judged; // each judged row and its surface, filled once all are judged
    int32 Flagged = 0, Skipped = 0;
    for (int32 Index = 0; Index < Assets.Num() && Index < RangeMaxMaterials; ++Index)
    {
        const UMaterialInterface* Material = Cast<UMaterialInterface>(Assets[Index].GetAsset());
        const UMaterial* Base = Material ? Material->GetMaterial() : nullptr;
        FString Skip = Material ? SkipReason(Base) : FString(TEXT("does not load"));
        FRangeInput Inputs[3];
        if (Skip.IsEmpty())
        {
            Inputs[0] = ReadInput(*Material, MCP_GET_MATERIAL_INPUT(Base, BaseColor));
            Inputs[1] = ReadInput(*Material, MCP_GET_MATERIAL_INPUT(Base, Metallic));
            Inputs[2] = ReadInput(*Material, MCP_GET_MATERIAL_INPUT(Base, Roughness));
            const bool bUnplugged = !MCP_GET_MATERIAL_INPUT(Base, BaseColor).Expression;
            Skip = bUnplugged ? TEXT("base colour not connected") : !Inputs[0].bKnown ? TEXT("base colour built by other nodes") : FString();
            // An input left unplugged takes the engine's default: metallic 0, roughness 0.5.
            if (!MCP_GET_MATERIAL_INPUT(Base, Metallic).Expression)
            {
                Inputs[1] = FRangeInput();
                Inputs[1].bKnown = true;
            }
            if (!MCP_GET_MATERIAL_INPUT(Base, Roughness).Expression)
            {
                Inputs[2] = FRangeInput();
                Inputs[2].bKnown = true;
                Inputs[2].Constant = FLinearColor(0.5f, 0.5f, 0.5f);
            }
        }
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("material"), Assets[Index].PackageName.ToString());
        if (!Skip.IsEmpty())
        {
            Row->SetStringField(TEXT("skipped"), Skip);
            Rows.Add(MakeShared<FJsonValueObject>(Row));
            ++Skipped;
            continue;
        }
        const bool bGrid = Inputs[0].Texture || (Inputs[1].bKnown && Inputs[1].Texture) || (Inputs[2].bKnown && Inputs[2].Texture);
        TArray<FColor> Colors;
        TArray<float> Metal, Rough;
        for (int32 Cell = 0; Cell < (bGrid ? RangeGrid * RangeGrid : 1); ++Cell)
        {
            Colors.Add(At(Inputs[0], Cell).ToFColor(true));
            Metal.Add(Inputs[1].bKnown ? At(Inputs[1], Cell).R : 0.f);
            Rough.Add(Inputs[2].bKnown ? At(Inputs[2], Cell).R : 0.5f);
        }
        Judged.Add({Row, Judge.Add(Colors, Metal, Rough)});
        Row->SetStringField(TEXT("baseColor"), Inputs[0].Source);
        Row->SetStringField(TEXT("metallic"), Inputs[1].bKnown ? (Inputs[1].Source.IsEmpty() ? TEXT("default 0") : *Inputs[1].Source) : TEXT("not static"));
        Row->SetStringField(TEXT("roughness"), Inputs[2].bKnown ? (Inputs[2].Source.IsEmpty() ? TEXT("default 0.5") : *Inputs[2].Source) : TEXT("not static"));
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    if (!Judge.Run(OutError))
    {
        return nullptr;
    }
    for (const TPair<TSharedPtr<FJsonObject>, int32>& Entry : Judged)
    {
        const TArray<FString>& Findings = Judge.Findings(Entry.Value);
        Flagged += Findings.Num() > 0 ? 1 : 0;
        Entry.Key->SetArrayField(TEXT("findings"), McpHandlerUtils::ToJsonStringArray(Findings));
    }
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetArrayField(TEXT("materials"), Rows);
    Out->SetNumberField(TEXT("judged"), Judged.Num());
    Out->SetNumberField(TEXT("flagged"), Flagged);
    Out->SetNumberField(TEXT("skipped"), Skipped);
    Out->SetBoolField(TEXT("truncated"), Assets.Num() > RangeMaxMaterials);
    return Out;
}
} // namespace McpPerception
