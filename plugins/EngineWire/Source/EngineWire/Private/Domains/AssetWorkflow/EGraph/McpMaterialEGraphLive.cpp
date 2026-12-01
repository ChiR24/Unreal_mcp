// Copyright (c) 2025 EngineWire Contributors
//
// The material e-graph tools on live assets: the calibrated cost table, output widths read from the live expressions,
// compiled shader statistics (UMaterialEditingLibrary::GetStatistics) and saturation limits from a request.

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLive.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/AssetWorkflow/Analysis/McpAssetAnalysisShared.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMaterial.h"
#include "MaterialEditingLibrary.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpression.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
// The shader platform and its format name: RHIShaderPlatform.h and RHIStrings.h, before them RHI.h.
#if __has_include("RHIShaderPlatform.h")
#include "RHIShaderPlatform.h"
#endif
#if __has_include("RHIStrings.h")
#include "RHIStrings.h"
#else
#include "RHI.h"
#endif
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace McpMaterialEGraph
{
FString CostFile()
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EngineWire"), TEXT("material-op-costs.json"));
}

FString PlatformName()
{
	return LegacyShaderPlatformToShaderFormat(GMaxRHIShaderPlatform).ToString();
}

// The calibrated model for this shader platform, or the defaults.
FCostModel LoadCosts()
{
	FCostModel Model = DefaultCosts();
	FString Text;
	TSharedPtr<FJsonObject> Json;
	if (!FFileHelper::LoadFileToString(Text, *CostFile()) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) || !Json.IsValid())
	{
		return Model;
	}
	if (Json->GetStringField(TEXT("platform")) != PlatformName())
	{
		return Model;
	}
	const TSharedPtr<FJsonObject>* Ops = nullptr;
	if (Json->TryGetObjectField(TEXT("ops"), Ops))
	{
		for (const auto& Item : (*Ops)->Values)
		{
			Model.Ops.Add(FName(*Item.Key), FMath::Max(Item.Value->AsNumber(), 0.0));
		}
	}
	const TSharedPtr<FJsonObject>* Opaque = nullptr;
	if (Json->TryGetObjectField(TEXT("opaque"), Opaque))
	{
		for (const auto& Item : (*Opaque)->Values)
		{
			Model.Opaque.Add(FString(*Item.Key), FMath::Max(Item.Value->AsNumber(), 0.0));
		}
	}
	Model.bMeasured = true;
	Model.Source = FString::Printf(TEXT("measured on %s (%s)"), *PlatformName(), *Json->GetStringField(TEXT("measuredAt")));
	return Model;
}

int32 WidthOfType(EMaterialValueType Type)
{
	switch (Type)
	{
	case MCT_Float1: return 1;
	case MCT_Float2: return 2;
	case MCT_Float3: return 3;
	case MCT_Float4: return 4;
	default: return 0;
	}
}

// Width of an expression output: its mask when it has one, else the type the expression says it returns.
FWidthOf LiveWidths(UObject& Asset)
{
	TWeakObjectPtr<UObject> Weak(&Asset);
	return [Weak](const FString& Node, int32 Output) -> int32
	{
		UObject* Asset = Weak.Get();
		UMaterialExpression* Expression = Asset ? McpGraphIrMaterial::FindExpression(*Asset, Node) : nullptr;
		if (!Expression)
		{
			return 0;
		}
		TArray<FExpressionOutput>& Outputs = Expression->GetOutputs();
		if (Outputs.IsValidIndex(Output) && Outputs[Output].Mask)
		{
			return Outputs[Output].MaskR + Outputs[Output].MaskG + Outputs[Output].MaskB + Outputs[Output].MaskA;
		}
		const int32 Width = WidthOfType(MCP_MATERIAL_OUTPUT_VALUE_TYPE(Expression, Output));
		if (Width > 0)
		{
			return Width;
		}
		// Expressions that report a generic float output although their translator always emits a fixed width.
		static const TMap<FName, int32> Fixed = {{TEXT("MaterialExpressionTextureCoordinate"), 2}, {TEXT("MaterialExpressionPanner"), 2},
			{TEXT("MaterialExpressionRotator"), 2}, {TEXT("MaterialExpressionScreenPosition"), 2}, {TEXT("MaterialExpressionPixelDepth"), 1},
			{TEXT("MaterialExpressionSceneDepth"), 1}, {TEXT("MaterialExpressionTime"), 1},
			// A scalar parameter reports MCT_Float, so x * 0 on one had no width and was never folded.
			{TEXT("MaterialExpressionScalarParameter"), 1}, {TEXT("MaterialExpressionConstant"), 1}};
		const int32* Known = Output == 0 ? Fixed.Find(Expression->GetClass()->GetFName()) : nullptr;
		return Known ? *Known : 0;
	};
}

FStats Measure(UMaterial& Material)
{
	FStats Out;
	const FMaterialStatistics Stats = UMaterialEditingLibrary::GetStatistics(&Material);
	Out.Pixel = Stats.NumPixelShaderInstructions;
	Out.Vertex = Stats.NumVertexShaderInstructions;
	Out.Samplers = Stats.NumSamplers;
	Out.PixelSamples = Stats.NumPixelTextureSamples;
	Out.VertexSamples = Stats.NumVertexTextureSamples;
	if (FMaterialResource* Resource = MCP_GET_MATERIAL_RESOURCE(&Material))
	{
		Out.Errors = Resource->GetCompileErrors();
	}
	Out.bCompiled = Out.Errors.Num() == 0 && (Out.Pixel > 0 || Out.Vertex > 0);
	return Out;
}

TSharedPtr<FJsonObject> StatsJson(const FStats& Stats)
{
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetBoolField(TEXT("compiled"), Stats.bCompiled);
	Out->SetNumberField(TEXT("pixelInstructions"), Stats.Pixel);
	Out->SetNumberField(TEXT("vertexInstructions"), Stats.Vertex);
	Out->SetNumberField(TEXT("samplers"), Stats.Samplers);
	Out->SetNumberField(TEXT("pixelTextureSamples"), Stats.PixelSamples);
	Out->SetNumberField(TEXT("vertexTextureSamples"), Stats.VertexSamples);
	if (Stats.Errors.Num() > 0)
	{
		Out->SetArrayField(TEXT("errors"), McpHandlerUtils::ToJsonStringArray(Stats.Errors));
	}
	return Out;
}
FMcpRunnerLimits LimitsFrom(const TSharedPtr<FJsonObject>& Payload, int32 DefaultIterations, int32 DefaultNodes, double DefaultSeconds)
{
	FMcpRunnerLimits Limits;
	Limits.MaxIterations = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("maxIterations"), DefaultIterations)), 1, 200);
	Limits.MaxNodes = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("maxNodes"), DefaultNodes)), 100, 2000000);
	Limits.MaxSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("maxSeconds"), DefaultSeconds), 0.1, 300.0);
	return Limits;
}
} // namespace McpMaterialEGraph
