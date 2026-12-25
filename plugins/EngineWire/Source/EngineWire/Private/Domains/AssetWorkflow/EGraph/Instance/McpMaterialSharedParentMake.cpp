// Copyright (c) 2025 EngineWire Contributors
//
// share_material_parents for one group: the parent is a copy of the first member, read again as a pattern (its own
// expression ids) and matched again against every member; the sites whose values differ become parameters. With apply,
// the parent is made and its instances, and shader maps, shaders and instructions are measured before and after. A group
// that fails after its parent was made deletes what it made, so a failed group leaves no assets behind.

#include "Domains/AssetWorkflow/EGraph/Instance/McpMaterialSharedParentShare.h"

#include "AssetToolsModule.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphHandlers.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLive.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMaterial.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "IAssetTools.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Safety/McpSafeOperationsAssetDelete.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetToolsCreate.h"

namespace McpMaterialEGraph
{
int32 ShaderCount(UMaterialInterface& Material)
{
	const FMaterialResource* Resource = MCP_GET_MATERIAL_RESOURCE(&Material);
	if (!Resource)
	{
		return 0;
	}
	const_cast<FMaterialResource*>(Resource)->FinishCompilation();
	const FMaterialShaderMap* Map = Resource->GetGameThreadShaderMap();
	return Map ? static_cast<int32>(Map->GetShaderNum()) : 0;
}

namespace
{
FString FolderOf(const UObject& Asset)
{
	return FPackageName::GetLongPackagePath(Asset.GetOutermost()->GetName());
}

TSharedPtr<FJsonObject> ParameterJson(const FSharedParameter& Parameter, const TArray<FString>& Members, const TArray<TArray<double>>& Values)
{
	TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("name"), Parameter.Name);
	Row->SetStringField(TEXT("type"), Parameter.bVector ? TEXT("vector") : TEXT("scalar"));
	Row->SetStringField(TEXT("replaces"), Parameter.Pin.IsEmpty() ? Parameter.Node : Parameter.Node + TEXT(".") + Parameter.Pin);
	TSharedPtr<FJsonObject> ByMember = MakeShared<FJsonObject>();
	for (int32 Index = 0; Index < Members.Num(); ++Index)
	{
		TArray<TSharedPtr<FJsonValue>> Components;
		for (double Value : Values[Index])
		{
			Components.Add(MakeShared<FJsonValueNumber>(Value));
		}
		ByMember->SetArrayField(Members[Index], Components);
	}
	Row->SetObjectField(TEXT("values"), ByMember);
	return Row;
}

// Each member's stats before, the parent's after, and the shaders of both.
TSharedPtr<FJsonObject> Measured(const FGroup& Group, const TArray<FRead>& Reads, const TArray<FStats>& Before, UMaterial& Parent, FShareTotals& Totals)
{
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> BeforeRows;
	int32 ShadersOfGroup = 0;
	for (int32 Index = 0; Index < Before.Num(); ++Index)
	{
		TSharedPtr<FJsonObject> Stats = StatsJson(Before[Index]);
		Stats->SetStringField(TEXT("material"), Reads[Group.Members[Index]].Material->GetPathName());
		BeforeRows.Add(MakeShared<FJsonValueObject>(Stats));
		ShadersOfGroup += ShaderCount(*Reads[Group.Members[Index]].Material);
	}
	const FStats After = Measure(Parent);
	const int32 ParentShaders = ShaderCount(Parent);
	Totals.ShadersBefore += ShadersOfGroup;
	Totals.ShadersAfter += ParentShaders;
	Out->SetArrayField(TEXT("before"), BeforeRows);
	Out->SetObjectField(TEXT("parent"), StatsJson(After));
	Out->SetNumberField(TEXT("shadersBefore"), ShadersOfGroup);
	Out->SetNumberField(TEXT("shadersAfter"), ParentShaders);
	return Out;
}

bool SaveMade(UMaterial& Parent, const TArray<TSharedPtr<FJsonValue>>& Instances)
{
	if (!McpSafeOperations::McpSafeAssetSave(&Parent)) return false;
	for (const TSharedPtr<FJsonValue>& Made : Instances)
	{
		FString Path;
		UObject* Instance = Made->AsObject()->TryGetStringField(TEXT("instance"), Path) ? FindObject<UObject>(nullptr, *Path) : nullptr;
		if (!Instance || !McpSafeOperations::McpSafeAssetSave(Instance)) return false;
    }
    return true;
}
// A group that failed after its parent was made: its instances and parent deleted again; what could not be is named.
void TakeBackMade(UMaterial* Parent, const TArray<TSharedPtr<FJsonValue>>& Instances, FJsonObject& Row)
{
	if (!Parent)
	{
		return;
	}
	TArray<FString> Made;
	for (const TSharedPtr<FJsonValue>& Instance : Instances)
	{
		Made.Add(Instance->AsObject()->GetStringField(TEXT("instance")));
	}
	Made.Add(Parent->GetPathName());
	TArray<FString> Kept;
	for (const FString& Path : Made)
	{
		if (!McpSafeOperations::McpDeleteAssetAndFile(Path))
		{
			Kept.Add(Path);
		}
	}
	Row.SetBoolField(TEXT("madeAssetsRemoved"), Kept.IsEmpty());
	if (!Kept.IsEmpty())
	{
		Row.SetArrayField(TEXT("leftBehind"), McpHandlerUtils::ToJsonStringArray(Kept));
	}
}
} // namespace

void ShareGroup(const FGroup& Group, const TArray<FRead>& Reads, const FMcpEGraph& Graph, const FShareOptions& Options, FShareTotals& Totals,
	FJsonObject& Row, TArray<TSharedPtr<FJsonValue>>& OutChanged)
{
	UMaterial* FirstMaterial = Reads[Group.First].Material;
	TArray<FString> Paths;
	for (int32 Member : Group.Members)
	{
		Paths.Add(Reads[Member].Material->GetPathName());
	}
	Row.SetArrayField(TEXT("materials"), McpHandlerUtils::ToJsonStringArray(Paths));
	Row.SetNumberField(TEXT("shaderMapsSaved"), Group.Members.Num() - 1);
	UMaterial* Parent = nullptr;
	const FString Home = FolderOf(*FirstMaterial);
	const FString Folder = !Options.Destination.IsEmpty() ? Options.Destination : Home.StartsWith(TEXT("/Game")) ? Home : FString(TEXT("/Game/SharedMaterials"));
	if (Options.bApply)
	{
		IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
		FString PackageName, AssetName;
		AssetTools.CreateUniqueAssetName(Folder / FirstMaterial->GetName() + TEXT("_Parent"), FString(), PackageName, AssetName);
		FString CopyError, CopyCode;
		Parent = Cast<UMaterial>(McpDuplicateAssetChecked(AssetName, Folder, FirstMaterial, CopyError, CopyCode));
		if (!Parent)
		{
			Row.SetStringField(TEXT("error"), FString::Printf(TEXT("the parent copy of %s was not made in %s: %s"), *FirstMaterial->GetName(), *Folder, *CopyError));
			return;
		}
	}
	UMaterial& PatternSource = Parent ? *Parent : *FirstMaterial;
	IMcpGraphIrAdapter* Adapter = IMcpGraphIrAdapter::Find(*FirstMaterial);
	FMcpIrDocument Document;
	FSitePattern Pattern;
	FString Error;
	if (!Adapter || !Adapter->Export(PatternSource, Document, Error) || !LowerPattern(Document, LiveWidths(PatternSource), Pattern, Error))
	{
		Row.SetStringField(TEXT("error"), FString::Printf(TEXT("the parent was not read: %s"), *Error));
		TakeBackMade(Parent, {}, Row);
		return;
	}
	TArray<FSiteMatch> Matches;
	TSet<int32> Varying;
	bool bAll = true;
	for (int32 Member : Group.Members)
	{
		FSiteMatch Match = MatchPattern(Pattern, Graph, Reads[Member].Lowering);
		bAll &= Match.bMatched;
		for (const TPair<int32, double>& Value : Match.Values)
		{
			if (!Analysis().SameConstant(TArray<double>{Value.Value}, TArray<double>{Pattern.Sites[Value.Key].Value}))
			{
				Varying.Add(Value.Key);
			}
		}
		Matches.Add(MoveTemp(Match));
	}
	TArray<FSharedParameter> Parameters;
	TArray<FMcpIrOp> Ops;
	const FMcpIrGraph* Expressions = Document.FindGraph(TEXT("Expressions"));
	if (!bAll || !Expressions || !ParentOps(*Expressions, Pattern, Varying, Parameters, Ops, Error))
	{
		Row.SetStringField(TEXT("error"), bAll ? Error : FString(TEXT("the parent copy no longer matches every member")));
		TakeBackMade(Parent, {}, Row);
		return;
	}
	TArray<TSharedPtr<FJsonValue>> ParameterRows;
	for (const FSharedParameter& Parameter : Parameters)
	{
		TArray<TArray<double>> Values;
		for (const FSiteMatch& Match : Matches)
		{
			Values.Add(MemberValue(Parameter, Match.Values));
		}
		ParameterRows.Add(MakeShared<FJsonValueObject>(ParameterJson(Parameter, Paths, Values)));
	}
	Row.SetArrayField(TEXT("newParameters"), ParameterRows);
	Row.SetNumberField(TEXT("sitesMatched"), Pattern.Sites.Num());
	if (!Options.bApply)
	{
		return;
	}

	// Before: each member compiles a shader map of its own.
	TArray<FStats> Before;
	for (int32 Member : Group.Members)
	{
		if (Options.bMeasure)
		{
			Before.Add(Measure(*Reads[Member].Material));
		}
	}
	FMcpIrApplyResult Applied;
	if (!Adapter->Apply(*Parent, Ops, Applied))
	{
		Row.SetStringField(TEXT("error"), FString::Printf(TEXT("op %d did not apply to the parent: %s"), Applied.FailedOp, *Applied.Error));
		TakeBackMade(Parent, {}, Row);
		return;
	}
	TArray<TSharedPtr<FJsonValue>> Instances, Made;
	int32 OwnPermutations = 0;
	if (!MakeInstances(Group, Reads, *Parent, Parameters, Matches, Folder, Row, Instances, Made, OwnPermutations))
	{
		TakeBackMade(Parent, Instances, Row);
		return;
	}
	Row.SetStringField(TEXT("parent"), Parent->GetPathName());
	OutChanged.Add(MakeShared<FJsonValueString>(Parent->GetPathName()));
	OutChanged.Append(Made);
	Totals.MapsBefore += Group.Members.Num();
	Totals.MapsAfter += 1 + OwnPermutations;
	Row.SetArrayField(TEXT("instances"), Instances);
	Row.SetBoolField(TEXT("instancesShareParentShaders"), OwnPermutations == 0);
	if (Options.bMeasure)
	{
		Row.SetObjectField(TEXT("measured"), Measured(Group, Reads, Before, *Parent, Totals));
	}
	if (Options.bSave)
	{
		if (!SaveMade(*Parent, Instances)) Row.SetStringField(TEXT("error"), TEXT("Some generated assets could not be saved; inspect the listed assets."));
	}
}
} // namespace McpMaterialEGraph
