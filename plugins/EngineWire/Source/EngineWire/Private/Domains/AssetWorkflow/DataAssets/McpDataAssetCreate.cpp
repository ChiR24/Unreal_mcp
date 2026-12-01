// Copyright (c) 2025 EngineWire Contributors
//
// create_data_asset: games keep their tuning in data assets of classes the engine, a plugin or the project declares
// (network physics settings, input actions' modifiers, a project's UPrimaryDataAsset rows). The asset is made as the
// Content Browser's Data Asset entry makes it, of the class named, with any given properties set by name from JSON
// (structs as objects, arrays as arrays, references as paths), and saved. Every refusal comes before anything is made:
// the properties are checked on a scratch object first.

#include "Domains/AssetWorkflow/DataAssets/McpDataAssets.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "Engine/DataAsset.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "JsonObjectConverter.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperations.h"
#include "UObject/Package.h"

namespace McpDataAssets
{
namespace
{
// Each given property onto Target; the first that does not fit names itself in Error.
bool ApplyProperties(UObject* Target, const FJsonObject& Given, TArray<FString>& Set, FString& Error)
{
	for (const auto& Pair : Given.Values)
	{
		FProperty* Property = FindFProperty<FProperty>(Target->GetClass(), FName(*FString(Pair.Key)));
		if (!Property || !Property->HasAnyPropertyFlags(CPF_Edit) || Property->HasAnyPropertyFlags(CPF_EditConst))
		{
			Error = FString::Printf(TEXT("'%s' is not an editable property of %s."), *FString(Pair.Key), *Target->GetClass()->GetName());
			return false;
		}
		if (!FJsonObjectConverter::JsonValueToUProperty(Pair.Value, Property, Property->ContainerPtrToValuePtr<void>(Target), 0, 0))
		{
			Error = FString::Printf(TEXT("%s does not take that value."), *Property->GetName());
			return false;
		}
		Set.Add(Property->GetName());
	}
	return true;
}

TSharedPtr<FJsonObject> ReadProperties(UObject* Asset)
{
	TSharedPtr<FJsonObject> Read = MakeShared<FJsonObject>();
	for (TFieldIterator<FProperty> It(Asset->GetClass()); It; ++It)
	{
		if (!It->HasAnyPropertyFlags(CPF_Edit) || It->GetOwnerClass() == UObject::StaticClass()) continue;
		if (TSharedPtr<FJsonValue> Value = FJsonObjectConverter::UPropertyToJsonValue(*It, It->ContainerPtrToValuePtr<void>(Asset))) Read->SetField(It->GetName(), Value);
	}
	return Read;
}
} // namespace

bool HandleCreate(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FString AssetPath, ClassName, Folder, Name, PackageName, Refusal;
	Payload->TryGetStringField(TEXT("assetPath"), AssetPath);
	Payload->TryGetStringField(TEXT("dataAssetClass"), ClassName);
	const auto Refuse = [&](const FString& Message, const TCHAR* Code)
	{
		Self->SendAutomationError(Socket, RequestId, Message + TEXT(" Nothing was created."), Code);
		return true;
	};
	if (!AssetPath.Split(TEXT("/"), &Folder, &Name, ESearchCase::CaseSensitive, ESearchDir::FromEnd) ||
		!ValidateAssetCreationPath(Folder, Name, PackageName, Refusal))
	{
		return Refuse(Refusal.IsEmpty() ? FString::Printf(TEXT("'%s' is no asset path (/Game/Folder/Name)."), *AssetPath) : Refusal, TEXT("INVALID_ARGUMENT"));
	}
	UClass* Class = ResolveClassByName(ClassName.TrimStartAndEnd());
	if (!Class)
	{
		return Refuse(FString::Printf(TEXT("No class named '%s' (a class path such as /Script/Engine.NetworkPhysicsSettingsDataAsset, a class name, or a Blueprint's _C class)."), *ClassName), TEXT("CLASS_NOT_FOUND"));
	}
	if (!Class->IsChildOf(UDataAsset::StaticClass()))
	{
		return Refuse(FString::Printf(TEXT("%s is not a data asset class (a UDataAsset subclass)."), *Class->GetPathName()), TEXT("NOT_A_DATA_ASSET_CLASS"));
	}
	if (Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
	{
		return Refuse(FString::Printf(TEXT("%s is abstract or deprecated: name a class an asset can be made of."), *Class->GetPathName()), TEXT("NOT_A_DATA_ASSET_CLASS"));
	}
	if (FPackageName::DoesPackageExist(PackageName) || FindPackage(nullptr, *PackageName))
	{
		return Refuse(FString::Printf(TEXT("%s already exists."), *PackageName), TEXT("ASSET_EXISTS"));
	}
	const TSharedPtr<FJsonObject>* Given = nullptr;
	const TSharedPtr<FJsonObject> Properties = Payload->TryGetObjectField(TEXT("properties"), Given) && Given && Given->IsValid() ? *Given : MakeShared<FJsonObject>();
	TArray<FString> Set;
	FString Error;
	if (!ApplyProperties(NewObject<UObject>(GetTransientPackage(), Class), *Properties, Set, Error))
	{
		return Refuse(Error, TEXT("INVALID_ARGUMENT"));
	}
	Set.Reset();
	UPackage* Package = McpCreatePackageOrNull(PackageName);
	if (!Package)
	{
		return Refuse(FString::Printf(TEXT("Could not create the package %s."), *PackageName), TEXT("PACKAGE_ERROR"));
	}
	UObject* Asset = NewObject<UObject>(Package, Class, FName(*FPackageName::GetShortName(PackageName)), RF_Public | RF_Standalone | RF_Transactional);
	ApplyProperties(Asset, *Properties, Set, Error);
	FAssetRegistryModule::AssetCreated(Asset);
	Asset->PostEditChange();
	Asset->MarkPackageDirty();
	const bool bSaved = McpSafeAssetSave(Asset);
	const TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
	Result->SetStringField(TEXT("assetPath"), PackageName);
	Result->SetStringField(TEXT("objectPath"), Asset->GetPathName());
	Result->SetStringField(TEXT("dataAssetClass"), Class->GetPathName());
	Result->SetArrayField(TEXT("set"), McpHandlerUtils::ToJsonStringArray(Set));
	Result->SetObjectField(TEXT("properties"), ReadProperties(Asset));
	Result->SetBoolField(TEXT("saved"), bSaved);
	if (!bSaved)
	{
		Self->SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("%s was created but could not be saved."), *PackageName), Result, TEXT("SAVE_FAILED"));
		return true;
	}
	Self->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Created %s, a %s, with %d property(s) set. Change its fields later with inspect set_property on %s."),
		*PackageName, *Class->GetName(), Set.Num(), *Asset->GetPathName()), Result);
	return true;
}
} // namespace McpDataAssets
