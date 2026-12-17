// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence fix_replay_coverage: the level's actors that will move in Play (a simulating body, a movement
// component, a pawn) but do not replicate, or do not replicate their movement, are what verify_replay finds missing or
// frozen in a replay. They are listed and, unless apply is false, set to replicate with their movement (a static mesh
// actor through its own Static Mesh Replicate Movement switch, which sets both).

#include "Replay/McpReplay.h"

#include "Components/PrimitiveComponent.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/MovementComponent.h"
#include "GameFramework/Pawn.h"
#include "McpCinematicsFindings.h"
#include "ScopedTransaction.h"

#define LOCTEXT_NAMESPACE "McpReplay"

namespace McpReplay
{
namespace
{
// Why the actor will move in Play, or empty when nothing makes it move.
FString Mover(const AActor& Actor)
{
	const UPrimitiveComponent* Root = Cast<UPrimitiveComponent>(Actor.GetRootComponent());
	if (!Actor.GetRootComponent() || Actor.GetRootComponent()->Mobility != EComponentMobility::Movable)
	{
		return FString();
	}
	if (Root && Root->BodyInstance.bSimulatePhysics)
	{
		return TEXT("simulates physics");
	}
	if (Actor.IsA<APawn>())
	{
		return TEXT("is a pawn");
	}
	const UMovementComponent* Movement = Actor.FindComponentByClass<UMovementComponent>();
	return Movement ? FString::Printf(TEXT("has a %s"), *Movement->GetClass()->GetName()) : FString();
}

void Replicate(AActor& Actor)
{
	Actor.Modify();
	if (AStaticMeshActor* Mesh = Cast<AStaticMeshActor>(&Actor))
	{
		Mesh->bStaticMeshReplicateMovement = true;
		// The actor applies the switch in its chain-property edit, as the details panel sends it.
		FProperty* Switch = FindFProperty<FProperty>(AStaticMeshActor::StaticClass(), TEXT("bStaticMeshReplicateMovement"));
		FEditPropertyChain Chain;
		Chain.AddHead(Switch);
		Chain.SetActivePropertyNode(Switch);
		FPropertyChangedEvent Changed(Switch);
		FPropertyChangedChainEvent ChainChanged(Chain, Changed);
		static_cast<UObject*>(Mesh)->PostEditChangeChainProperty(ChainChanged);  // public on UObject
		return;
	}
	Actor.SetReplicates(true);
	Actor.SetReplicatingMovement(true);
}
} // namespace

bool HandleFixReplayCoverage(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const McpHandlerUtils::FEditorEdit Edit = McpHandlerUtils::EditorEdit(true, TEXT("Stop Play first: the level's actors are changed in the editor."));
	if (Edit.Code)
	{
		Bridge.SendAutomationError(Socket, RequestId, Edit.Message, Edit.Code);
		return true;
	}
	UWorld* World = Edit.World;
	const TArray<FString> Names = McpGetStringListField(Payload, TEXT("actorNames"), TEXT("actorName"));
	TArray<AActor*> Actors;
	for (const FString& Name : Names)
	{
		AActor* Actor = FindActorByNameInWorldForMcp(World, Name, false);
		if (!Actor)
		{
			Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No actor '%s' in the level."), *Name), TEXT("NOT_FOUND"));
			return true;
		}
		if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor))
		{
			Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is outside this caller's paths. Nothing was changed."), *Name), TEXT("PATH_NOT_PERMITTED"));
			return true;
		}
		Actors.Add(Actor);
	}
	if (Names.IsEmpty())
	{
		// The whole level, as far as this caller may see and change it.
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
			{
				Actors.Add(*It);
			}
		}
	}
	const bool bApply = GetJsonBoolField(Payload, TEXT("apply"), true);
	// Every switch set is one undo step; with nothing to change no step is left in the history.
	TUniquePtr<FScopedTransaction> Transaction;
	TArray<TSharedPtr<FJsonValue>> Rows, Problems;
	TArray<FString> Left;
	int32 Changed = 0;
	for (AActor* Actor : Actors)
	{
		const FString Why = Mover(*Actor);
		if ((Why.IsEmpty() && Names.IsEmpty()) || (Actor->GetIsReplicated() && Actor->IsReplicatingMovement()))
		{
			continue;
		}
		const bool bWas = Actor->GetIsReplicated(), bWasMovement = Actor->IsReplicatingMovement();
		if (bApply)
		{
			if (!Transaction)
			{
				Transaction = MakeUnique<FScopedTransaction>(LOCTEXT("FixReplayCoverage", "Fix Replay Coverage"));
			}
			Replicate(*Actor);
			++Changed;
		}
		if (!Actor->GetIsReplicated() || !Actor->IsReplicatingMovement())
		{
			Left.Add(FString::Printf(TEXT("%s (%s)"), *Actor->GetActorLabel(), Why.IsEmpty() ? TEXT("named") : *Why));
		}
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("actor"), Actor->GetActorLabel());
		Row->SetStringField(TEXT("class"), Actor->GetClass()->GetName());
		Row->SetStringField(TEXT("moves"), Why);
		Row->SetBoolField(TEXT("replicated"), bWas);
		Row->SetBoolField(TEXT("replicatedMovement"), bWasMovement);
		Row->SetBoolField(TEXT("replicates"), Actor->GetIsReplicated());
		Row->SetBoolField(TEXT("replicatesMovement"), Actor->IsReplicatingMovement());
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Transaction.Reset();
	McpCinematicsFindings::Finding(Problems, TEXT("not_in_replays"), Left.Num(),
		TEXT("Actors that move in Play without replicating with their movement: a replay misses them or shows them standing still."), Left);
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Result->SetArrayField(TEXT("problems"), Problems);
	Result->SetNumberField(TEXT("found"), Rows.Num());
	Result->SetNumberField(TEXT("changed"), Changed);
	Result->SetArrayField(TEXT("rows"), Rows);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d moving actors outside replays; %d changed; %s."), Rows.Num(), Changed,
		*Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpReplay

#undef LOCTEXT_NAMESPACE
