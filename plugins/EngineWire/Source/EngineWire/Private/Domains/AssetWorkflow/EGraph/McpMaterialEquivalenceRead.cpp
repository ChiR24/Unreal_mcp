// Copyright (c) 2025 EngineWire Contributors
//
// Reading materials for find_equivalent_materials (McpMaterialEquivalence.h).

#include "Domains/AssetWorkflow/EGraph/McpMaterialEquivalence.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Domains/AssetWorkflow/Analysis/McpAssetAnalysisShared.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLive.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrHandlers.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMaterial.h"
#include "Materials/Material.h"

namespace McpMaterialEGraph
{
// The material settings the shader depends on, as text: every editable property of the material that is not the
// graph itself or editor bookkeeping.
FString ShaderSettings(UMaterial& Material)
{
	static const TSet<FName> Skip = {TEXT("ThumbnailInfo"), TEXT("AssetImportData"), TEXT("PreviewMesh"), TEXT("AssetUserData"),
		TEXT("LightmassSettings"), TEXT("MaterialGraph"), TEXT("EditorComments"), TEXT("ParameterGroupData"), TEXT("bUsedAsSpecialEngineMaterial"),
		TEXT("EditorX"), TEXT("EditorY"), TEXT("EditorPitch"), TEXT("EditorYaw")};
	TArray<FString> Parts;
	for (TFieldIterator<FProperty> It(Material.GetClass()); It; ++It)
	{
		const FProperty* Property = *It;
		if (!Property->HasAnyPropertyFlags(CPF_Edit) || Property->HasAnyPropertyFlags(CPF_Transient) || Skip.Contains(Property->GetFName()))
		{
			continue;
		}
		const FStructProperty* Struct = CastField<FStructProperty>(Property);
		if (Struct && Struct->Struct->GetFName() == TEXT("ExpressionInput"))
		{
			continue;
		}
		// An object the material owns (its editor-only data, which holds the graph) is named by the material's own path:
		// every material differs there, and what it holds is not a setting.
		if (const FObjectPropertyBase* Reference = CastField<FObjectPropertyBase>(Property))
		{
			const UObject* Value = Reference->GetObjectPropertyValue(Reference->ContainerPtrToValuePtr<void>(&Material));
			if (Value && Value->IsIn(&Material))
			{
				continue;
			}
		}
		FString Text;
		MCP_PROPERTY_EXPORT_TEXT(Property, Text, Property->ContainerPtrToValuePtr<void>(&Material), nullptr, &Material, PPF_None);
		Parts.Add(Property->GetName() + TEXT("=") + Text);
	}
	return FString::Join(Parts, TEXT(";"));
}

FString SignatureOf(const FMcpEGraph& Graph, const FRead& Read)
{
	TArray<FString> Parts;
	for (const McpIrEGraph::FConsumer& Consumer : Read.Lowering.Consumers)
	{
		if (Consumer.Node == TEXT("Material"))
		{
			Parts.Add(Consumer.Pin + TEXT("=e") + FString::FromInt(Graph.Find(Consumer.Class)));
		}
	}
	Parts.Sort();
	return FString::Join(Parts, TEXT(",")) + TEXT("|") + Read.Settings;
}

TArray<TSharedPtr<FJsonValue>> Groups(const FMcpEGraph& Graph, TArray<FRead>& Reads, int32& OutDuplicates)
{
	TMap<FString, TArray<int32>> BySignature;
	for (int32 Index = 0; Index < Reads.Num(); ++Index)
	{
		Reads[Index].Signature = SignatureOf(Graph, Reads[Index]);
		BySignature.FindOrAdd(Reads[Index].Signature).Add(Index);
	}
	TArray<TSharedPtr<FJsonValue>> Out;
	OutDuplicates = 0;
	for (const TPair<FString, TArray<int32>>& Group : BySignature)
	{
		if (Group.Value.Num() < 2)
		{
			continue;
		}
		TArray<FString> Paths;
		for (int32 Index : Group.Value)
		{
			Paths.Add(Reads[Index].Material->GetPathName());
		}
		Paths.Sort();
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetArrayField(TEXT("materials"), McpHandlerUtils::ToJsonStringArray(Paths));
		Row->SetNumberField(TEXT("shaderMapsSaved"), Group.Value.Num() - 1);
		Out.Add(MakeShared<FJsonValueObject>(Row));
		OutDuplicates += Group.Value.Num() - 1;
	}
	return Out;
}

bool Collect(const TSharedPtr<FJsonObject>& Payload, TArray<UMaterial*>& Out, FString& OutError, int32& OutNotRead)
{
	OutNotRead = 0;
	const TArray<TSharedPtr<FJsonValue>>* Paths = nullptr;
	if (Payload->TryGetArrayField(TEXT("assetPaths"), Paths))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Paths)
		{
			const FString Safe = SanitizeProjectRelativePath(Value->AsString());
			UMaterial* Material = Safe.IsEmpty() ? nullptr : Cast<UMaterial>(McpLoadAsset(Safe));
			if (!Material)
			{
				OutError = FString::Printf(TEXT("%s is not a Material"), *Value->AsString());
				return false;
			}
			Out.AddUnique(Material);
		}
	}
	const FString Folder = GetJsonStringField(Payload, TEXT("folder"));
	if (!Folder.IsEmpty())
	{
		const FString Safe = SanitizeProjectRelativePath(Folder);
		if (Safe.IsEmpty())
		{
			OutError = McpPathRefusalMessage(TEXT("folder"), Folder);
			return false;
		}
		FARFilter Filter;
		Filter.PackagePaths.Add(FName(*Safe));
		Filter.bRecursivePaths = GetJsonBoolField(Payload, TEXT("recursive"), true);
		MCP_AR_FILTER_ADD_CLASS(Filter, UMaterial::StaticClass());
		TArray<FAssetData> Assets;
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().GetAssets(Filter, Assets);
		const int32 Limit = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("limit"), 200)), 1, 2000);
		for (int32 Index = 0; Index < Assets.Num(); ++Index)
		{
			const FAssetData& Data = Assets[Index];
			if (Out.Num() >= Limit)
			{
				OutNotRead = Assets.Num() - Index; // reported as materialsNotRead (ReportNotRead)
				break;
			}
			if (UMaterial* Material = Cast<UMaterial>(Data.GetAsset()))
			{
				Out.AddUnique(Material);
			}
		}
	}
	if (Out.Num() == 0)
	{
		OutError = TEXT("give assetPaths or a folder holding Materials");
		return false;
	}
	return true;
}

void ReportNotRead(const TSharedPtr<FJsonObject>& Out, int32 NotRead)
{
	Out->SetBoolField(TEXT("truncated"), NotRead > 0);
	if (NotRead > 0)
	{
		Out->SetNumberField(TEXT("materialsNotRead"), NotRead);
	}
}

// Lowers every material into Graph and saturates it; false with an error.
bool ReadAll(const TArray<UMaterial*>& Materials, const FLowerOptions& Options, const FMcpRunnerLimits& Limits, FMcpEGraph& Graph,
	TArray<FRead>& Out, FMcpRunReport& OutReport, TArray<FString>& OutSkipped)
{
	IMcpGraphIrAdapter* Adapter = nullptr;
	for (UMaterial* Material : Materials)
	{
		Adapter = Adapter ? Adapter : IMcpGraphIrAdapter::Find(*Material);
		FMcpIrDocument Document;
		FString Error;
		FRead Read;
		Read.Material = Material;
		if (!Adapter || !Adapter->Export(*Material, Document, Error) || !Lower(Document, LiveWidths(*Material), Graph, Read.Lowering, Error, Options))
		{
			OutSkipped.Add(FString::Printf(TEXT("%s: %s"), *Material->GetPathName(), *Error));
			continue;
		}
		Read.Settings = ShaderSettings(*Material);
		Out.Add(MoveTemp(Read));
	}
	OutReport = McpRunEqualitySaturation(Graph, Rules(), Limits);
	return true;
}
} // namespace McpMaterialEGraph
