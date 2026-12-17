// Copyright (c) 2025 EngineWire Contributors
// compile_hard_surface's placeActor: the asset placed in the editor level, or given to the actor an earlier compile of
// it placed there. A rerun reuses only that actor, found through the finder a path-restricted caller goes through; an
// actor of the same name that the compile did not place is left where it is.

#include "HardSurface/McpHardSurfaceRequest.h"
#include "McpCharJson.h"

#include "Components/StaticMeshComponent.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

namespace McpHardSurface
{
namespace
{
/** The tag a compile gives the actor it placed: the asset that actor shows. */
FName HsPlacedTag(const FString& AssetPath)
{
	return FName(*(FString(TEXT("mcp.hard_surface:")) + AssetPath));
}

/** Whether Actor was placed by a compile of AssetPath, or shows that asset now. */
bool HsIsPlacedBy(const AStaticMeshActor& Actor, const FString& AssetPath)
{
	if (Actor.Tags.Contains(HsPlacedTag(AssetPath))) return true;
	const UStaticMeshComponent* Component = Actor.GetStaticMeshComponent();
	const UStaticMesh* Mesh = Component ? Component->GetStaticMesh() : nullptr;
	return Mesh && Mesh->GetOutermost()->GetName().Equals(AssetPath, ESearchCase::IgnoreCase);
}
} // namespace

FPlaceRequest ReadPlaceRequest(const TSharedPtr<FJsonObject>& Payload, const FString& AssetPath)
{
	FPlaceRequest Request;
	Request.bPlace = McpCharJson::Flag(Payload, TEXT("placeActor"), false);
	const TSharedPtr<FJsonObject>* Location = nullptr;
	Request.bLocation = Payload.IsValid() && Payload->TryGetObjectField(TEXT("location"), Location) && Location && Location->IsValid();
	if (Request.bLocation)
	{
		(*Location)->TryGetNumberField(TEXT("x"), Request.Location.X);
		(*Location)->TryGetNumberField(TEXT("y"), Request.Location.Y);
		(*Location)->TryGetNumberField(TEXT("z"), Request.Location.Z);
	}
	Request.Label = McpCharJson::String(Payload, TEXT("actorLabel"), *FPackageName::GetShortName(AssetPath));
	if (UWorld* World = Request.bPlace ? McpHandlerUtils::GetEditorWorld() : nullptr)
	{
		Request.World = World;
		Request.Level = World->GetCurrentLevel();
		Request.WorldName = World->GetOutermost()->GetName();
	}
	return Request;
}

bool FindPlacedActor(const FPlaceRequest& Request, const FString& AssetPath, AStaticMeshActor*& OutActor, FString& OutError, FString& OutCode)
{
	OutActor = nullptr;
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	if (!World)
	{
		OutError = TEXT("placeActor needs the editor level, and none is open to this call. Nothing was written.");
		OutCode = TEXT("NO_WORLD");
		return false;
	}
	AActor* Taken = McpActorAnsweringTo(World, Request.Label);
	if (!Taken) return true;
	AStaticMeshActor* Found = Cast<AStaticMeshActor>(FindActorByNameInWorldForMcp(World, Request.Label, true));
	if (Found && Found == Taken && HsIsPlacedBy(*Found, AssetPath))
	{
		OutActor = Found;
		return true;
	}
	OutError = FString::Printf(TEXT("%s. placeActor reuses only the actor a compile of %s placed, so that actor was left as it is: give another actorLabel."),
		*McpActorNameTakenMessage(Request.Label, *Taken), *AssetPath);
	OutCode = TEXT("ACTOR_NAME_TAKEN");
	return false;
}

bool PlaceActor(const FPlaceRequest& Request, UStaticMesh* Written, const FString& RequestId, const TSharedPtr<FJsonObject>& Result, FString& OutError, FString& OutCode)
{
	const FString AssetPath = Written->GetOutermost()->GetName();
	// The level the call began in, still open and still taking new actors: the editor may have opened another while
	// the asset was built and proved.
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	if (!World || World != Request.World.Get() || !Request.Level.IsValid() || World->GetCurrentLevel() != Request.Level.Get())
	{
		OutError = FString::Printf(TEXT("%s was written and saved, but the editor's level changed while it was built (%s was open when the call began), so no actor was placed: open that level and compile again with placeActor."),
			*AssetPath, *Request.WorldName);
		OutCode = TEXT("WORLD_CHANGED");
		return false;
	}
	AStaticMeshActor* Actor = nullptr;
	if (!FindPlacedActor(Request, AssetPath, Actor, OutError, OutCode)) return false;
	// One undo step for the spawn, or for the reused actor's mesh and move; a batch's step is inside the batch's own.
	TUniquePtr<FMcpScopedEditorTransaction> Step;
	if (!FMcpResponseCaptureRegistry::Get().IsBatchStep(RequestId))
	{
		Step = MakeUnique<FMcpScopedEditorTransaction>(FText::FromString(TEXT("Place Hard-Surface Mesh")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
	}
	const bool bSpawned = Actor == nullptr;
	if (bSpawned)
	{
		Actor = SpawnActorInEditorWorld<AStaticMeshActor>(AStaticMeshActor::StaticClass(), Request.Location, FRotator::ZeroRotator, Request.Label);
		if (!Actor || !Actor->GetStaticMeshComponent())
		{
			if (Step) Step->Cancel();
			OutError = FString::Printf(TEXT("%s was written, but its actor could not be spawned in the editor level"), *AssetPath);
			OutCode = TEXT("SPAWN_FAILED");
			return false;
		}
	}
	else
	{
		Actor->Modify();
		if (Request.bLocation) Actor->SetActorLocation(Request.Location);
	}
	Actor->Tags.AddUnique(HsPlacedTag(AssetPath));
	UStaticMeshComponent* Component = Actor->GetStaticMeshComponent();
	Component->Modify();
	Component->SetStaticMesh(Written);
	Result->SetStringField(TEXT("actorName"), Actor->GetActorLabel());
	Result->SetBoolField(TEXT("actorSpawned"), bSpawned);
	return true;
}
} // namespace McpHardSurface
