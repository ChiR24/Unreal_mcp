// Copyright (c) 2025 EngineWire Contributors
//
// share_material_parents' instances: one MaterialInstanceConstant of the parent per member, setting the member's values
// for the parent's new parameters and the member's own parameter defaults that differ from the parent's.

#include "Domains/AssetWorkflow/EGraph/Instance/McpMaterialSharedParentShare.h"

#include "AssetToolsModule.h"
#include "Factories/MaterialInstanceConstantFactoryNew.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "IAssetTools.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetToolsCreate.h"

namespace McpMaterialEGraph
{
namespace
{
// The member's own parameters (by name) whose defaults differ from the parent's: what its instance must set. The
// parent's new parameters are the member's constants, set from the match, and are not the member's to read. Only
// parameters the parent has: one of the member's that reaches no output (so the match never saw it) sets nothing.
void ParameterOverrides(UMaterial& Parent, UMaterial& Member, UMaterialInstanceConstant& Instance, TArray<FString>& OutSet)
{
	auto Shared = [&Parent, &Member](void (*GetNames)(UMaterialInterface*, TArray<FName>&))
	{
		TArray<FName> Mine, Theirs;
		GetNames(&Member, Mine);
		GetNames(&Parent, Theirs);
		const TSet<FName> InParent(Theirs);
		return Mine.FilterByPredicate([&InParent](const FName& Name) { return InParent.Contains(Name); });
	};
	for (const FName& Name : Shared(&UMaterialEditingLibrary::GetScalarParameterNames))
	{
		const float Mine = UMaterialEditingLibrary::GetMaterialDefaultScalarParameterValue(&Member, Name);
		if (Mine != UMaterialEditingLibrary::GetMaterialDefaultScalarParameterValue(&Parent, Name))
		{
			UMaterialEditingLibrary::SetMaterialInstanceScalarParameterValue(&Instance, Name, Mine);
			OutSet.Add(Name.ToString());
		}
	}
	for (const FName& Name : Shared(&UMaterialEditingLibrary::GetVectorParameterNames))
	{
		const FLinearColor Mine = UMaterialEditingLibrary::GetMaterialDefaultVectorParameterValue(&Member, Name);
		if (Mine != UMaterialEditingLibrary::GetMaterialDefaultVectorParameterValue(&Parent, Name))
		{
			UMaterialEditingLibrary::SetMaterialInstanceVectorParameterValue(&Instance, Name, Mine);
			OutSet.Add(Name.ToString());
		}
	}
	for (const FName& Name : Shared(&UMaterialEditingLibrary::GetTextureParameterNames))
	{
		UTexture* Mine = UMaterialEditingLibrary::GetMaterialDefaultTextureParameterValue(&Member, Name);
		if (Mine != UMaterialEditingLibrary::GetMaterialDefaultTextureParameterValue(&Parent, Name))
		{
			UMaterialEditingLibrary::SetMaterialInstanceTextureParameterValue(&Instance, Name, Mine);
			OutSet.Add(Name.ToString());
		}
	}
}

// The parent's new parameters the member's match gives other values than their defaults, set on its instance.
void SharedValues(const TArray<FSharedParameter>& Parameters, const FSiteMatch& Match, UMaterialInstanceConstant& Instance, TArray<FString>& OutSet)
{
	for (const FSharedParameter& Parameter : Parameters)
	{
		const TArray<double> Value = MemberValue(Parameter, Match.Values);
		if (Value == Parameter.Default)
		{
			continue;
		}
		if (Parameter.bVector)
		{
			UMaterialEditingLibrary::SetMaterialInstanceVectorParameterValue(&Instance, FName(*Parameter.Name),
				FLinearColor(static_cast<float>(Value[0]), static_cast<float>(Value[1]), static_cast<float>(Value[2]), static_cast<float>(Value[3])));
		}
		else
		{
			UMaterialEditingLibrary::SetMaterialInstanceScalarParameterValue(&Instance, FName(*Parameter.Name), static_cast<float>(Value[0]));
		}
		OutSet.Add(Parameter.Name);
	}
}
} // namespace

bool MakeInstances(const FGroup& Group, const TArray<FRead>& Reads, UMaterial& Parent, const TArray<FSharedParameter>& Parameters,
	const TArray<FSiteMatch>& Matches, const FString& Folder, FJsonObject& Row, TArray<TSharedPtr<FJsonValue>>& OutInstances,
	TArray<TSharedPtr<FJsonValue>>& OutChanged, int32& OutOwnPermutations)
{
	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	for (int32 Index = 0; Index < Group.Members.Num(); ++Index)
	{
		UMaterial* Member = Reads[Group.Members[Index]].Material;
		FString PackageName, AssetName;
		AssetTools.CreateUniqueAssetName(Folder / TEXT("MI_") + Member->GetName(), FString(), PackageName, AssetName);
		UMaterialInstanceConstantFactoryNew* Factory = NewObject<UMaterialInstanceConstantFactoryNew>();
		Factory->InitialParent = &Parent;
		FString MakeError, MakeCode;
		UMaterialInstanceConstant* Instance = Cast<UMaterialInstanceConstant>(McpCreateAssetChecked(AssetName, Folder, UMaterialInstanceConstant::StaticClass(), Factory, MakeError, MakeCode));
		if (!Instance)
		{
			Row.SetStringField(TEXT("error"), FString::Printf(TEXT("the instance of %s was not made: %s"), *Member->GetName(), *MakeError));
			return false;
		}
		TArray<FString> Set;
		SharedValues(Parameters, Matches[Index], *Instance, Set);
		ParameterOverrides(Parent, *Member, *Instance, Set);
		UMaterialEditingLibrary::UpdateMaterialInstance(Instance);
		Instance->MarkPackageDirty();
		const bool bOwnShaders = Instance->bHasStaticPermutationResource;
		TSharedPtr<FJsonObject> Made = MakeShared<FJsonObject>();
		Made->SetStringField(TEXT("instance"), Instance->GetPathName());
		Made->SetStringField(TEXT("replaces"), Member->GetPathName());
		Made->SetArrayField(TEXT("sets"), McpHandlerUtils::ToJsonStringArray(Set));
		Made->SetBoolField(TEXT("ownShaderPermutation"), bOwnShaders);
		OutInstances.Add(MakeShared<FJsonValueObject>(Made));
		OutChanged.Add(MakeShared<FJsonValueString>(Instance->GetPathName()));
		OutOwnPermutations += bOwnShaders ? 1 : 0;
	}
	return true;
}
} // namespace McpMaterialEGraph
