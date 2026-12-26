// Copyright (c) 2025 EngineWire Contributors
//
// bind_groom: a groom put on a character. A binding asset ties the groom's roots to the triangles of the actor's
// skeletal mesh (built here, so a groom whose roots miss the mesh fails now and not at runtime), and a groom component
// on the actor, attached to that mesh, draws the groom through the binding.

#include "Groom/McpGroom.h"

#if MCP_HAS_GROOM
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "UObject/UObjectGlobals.h"
#include "Engine/SkeletalMesh.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"
#if MCP_HAS_GROOM_BINDING_BUILD && MCP_HAS_GROOM_BINDING_FINISH_COMPILATION
#include "GroomBindingCompiler.h"
#elif !MCP_HAS_GROOM_BINDING_CACHE
#include "GroomBindingBuilder.h"
#endif
#include "GroomComponent.h"
#include "Misc/PackageName.h"
#include "ScopedTransaction.h"
#include "Safety/McpSafeOperations.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"

namespace McpGroom
{
bool HandleBindGroom(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const McpHandlerUtils::FEditorEdit Edit = McpHandlerUtils::EditorEdit(true, TEXT("A groom is put on a character in the editor, not during Play: stop Play first."));
	if (Edit.Code)
	{
		Bridge.SendAutomationError(Socket, RequestId, Edit.Message, Edit.Code);
		return true;
	}
	UWorld* World = Edit.World;
	const FString GroomPath = GetJsonStringField(Payload, TEXT("groomPath"));
	UGroomAsset* Groom = Cast<UGroomAsset>(McpLoadAsset(GroomPath));
	if (!Groom)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No groom asset at '%s'."), *GroomPath), TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
	AActor* Actor = FindActorByNameInWorldForMcp(World, ActorName, true);
	if (!Actor)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("Name one character by its exact label, object name or actor path."), TEXT("NOT_FOUND"));
		return true;
	}
	const FString Wanted = GetJsonStringField(Payload, TEXT("componentName"), TEXT("Groom"));
	if (Wanted.IsEmpty() || Wanted.Len() >= NAME_SIZE || Wanted.Equals(TEXT("None"), ESearchCase::IgnoreCase) || !FName::IsValidXName(Wanted, INVALID_OBJECTNAME_CHARACTERS))
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("componentName must be a valid object name."), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	// NewObject shares the actor's namespace with every subobject, including ones awaiting collection.
	const FName ComponentName(*Wanted);
	UObject* Existing = StaticFindObjectFast(nullptr, Actor, ComponentName);
	UGroomComponent* Component = Cast<UGroomComponent>(Existing);
	if (Existing && (!IsValid(Component) || Component->GetOwner() != Actor || !Component->IsRegistered()))
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("componentName is taken by an object that cannot be reused. Choose another name."), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	USkeletalMeshComponent* Body = Actor->FindComponentByClass<USkeletalMeshComponent>();
	USkeletalMesh* Mesh = Body ? Body->GetSkeletalMeshAsset() : nullptr;
	if (!IsValid(Mesh) || (Component && Component->GetAttachParent() != Body))
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("The actor needs a skeletal mesh and an existing groom must already be attached to it."), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	if (!McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo(Mesh) || !McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo(Groom))
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("The binding would reference content outside the caller's paths."), TEXT("PATH_NOT_PERMITTED"));
		return true;
	}

	// Building and saving the binding can pump editor callbacks. A captured component may have been replaced.
	const TWeakObjectPtr<AActor> Target(Actor);
	const TWeakObjectPtr<USkeletalMeshComponent> TargetBody(Body);
	const TWeakObjectPtr<UGroomComponent> Previous(Component);
	FString PackageName = GetJsonStringField(Payload, TEXT("bindingPath"), Groom->GetPackage()->GetName() + TEXT("_Binding"));
	if (!FPackageName::IsValidLongPackageName(PackageName))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is no asset path (/Game/...)."), *PackageName), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	FString AssetName = FPackageName::GetShortName(PackageName);
	if (FPackageName::DoesPackageExist(PackageName) || FindPackage(nullptr, *PackageName))
	{
		FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get().CreateUniqueAssetName(PackageName, TEXT(""), PackageName, AssetName);
	}
	FString NewError, NewCode;
	UGroomBindingAsset* Binding = McpNewObjectInNewPackage<UGroomBindingAsset>(PackageName, FName(*AssetName), NewError, NewCode);
	if (!Binding)
	{
		Bridge.SendAutomationError(Socket, RequestId, NewError, *NewCode);
		return true;
	}
	Binding->SetGroomBindingType(EGroomBindingMeshType::SkeletalMesh);
	Binding->SetGroom(Groom);
	Binding->SetTargetSkeletalMesh(Mesh);
	Binding->SetNumInterpolationPoints(FMath::Clamp(FMath::RoundToInt(GetJsonNumberField(Payload, TEXT("interpolationPoints"), 100.0)), 1, 1000));
	// The binding is built now, so a groom whose roots miss the mesh fails here. Where the asset builds itself (FeatureDetection.json
	// GROOM_BINDING_BUILD; the builder's BuildBinding is deprecated from it) the build runs asynchronously and is waited for.
#if MCP_HAS_GROOM_BINDING_BUILD && MCP_HAS_GROOM_BINDING_FINISH_COMPILATION
	Binding->Build();
	FGroomBindingCompilingManager::Get().FinishCompilation({Binding});
	const bool bBuilt = Binding->IsValid();
#elif MCP_HAS_GROOM_BINDING_CACHE
	Binding->CacheDerivedDatas();
	const bool bBuilt = Binding->IsValid();
#else
	const bool bBuilt = FGroomBindingBuilder::BuildBinding(Binding, false);
#endif
	if (!bBuilt || !UGroomBindingAsset::IsCompatible(Groom, Binding, false) || !UGroomBindingAsset::IsCompatible(Mesh, Binding, false))
	{
		Binding->ClearFlags(RF_Standalone);
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The groom did not bind to %s: its roots do not map onto the mesh."), *Mesh->GetName()), TEXT("BINDING_FAILED"));
		return true;
	}
	FAssetRegistryModule::AssetCreated(Binding);
	Binding->MarkPackageDirty();
	const bool bSaved = McpSafeAssetSave(Binding);

	if (!Target.IsValid() || !TargetBody.IsValid() || Body->GetSkeletalMeshAsset() != Mesh ||
		StaticFindObjectFast(nullptr, Actor, ComponentName) != Existing ||
		(Component && (!Previous.IsValid() || !Component->IsRegistered() || Component->GetAttachParent() != Body)))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The target changed while building %s. The binding was created but no component was changed."), *Binding->GetPathName()), TEXT("STALE_STATE"));
		return true;
	}
	// The step holds the groom component. The new asset, saved, is no part of it: undo would leave it dead over its file.
	const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "BindGroom", "Bind Groom"));
	Actor->Modify();
	const bool bCreated = Component == nullptr;
	if (bCreated)
	{
		Component = NewObject<UGroomComponent>(Actor, ComponentName, RF_Transactional);
		Component->SetupAttachment(Body);
		Actor->AddInstanceComponent(Component);
		Component->RegisterComponent();
	}
	Component->Modify();
	Component->SetGroomAsset(Groom, Binding);

	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const FGoomBindingGroupInfo& Info : Binding->GetGroupInfos())
	{
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("strandRoots"), Info.RenRootCount);
		Row->SetNumberField(TEXT("guideRoots"), Info.SimRootCount);
		Row->SetNumberField(TEXT("meshLods"), Info.RenLODCount);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Result->SetStringField(TEXT("bindingPath"), Binding->GetPathName());
	Result->SetStringField(TEXT("mesh"), Mesh->GetPathName());
	Result->SetStringField(TEXT("component"), Component->GetName());
	Result->SetBoolField(TEXT("created"), bCreated);
	Result->SetBoolField(TEXT("saved"), bSaved);
	Result->SetArrayField(TEXT("groups"), Rows);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Bound %s to %s on %s."), *Groom->GetName(), *Mesh->GetName(), *Actor->GetActorLabel()), Result);
	return true;
}
} // namespace McpGroom
#endif
