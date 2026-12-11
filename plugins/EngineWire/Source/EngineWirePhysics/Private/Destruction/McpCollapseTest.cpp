// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics test_collapse: the proof of verify_destruction's prediction in the running game. One piece of a
// placed geometry collection is taken out of the simulation (released from its clusters without passing strain to its
// neighbours, then disabled, so it neither holds nor knocks anything); the support graph predicts which pieces lose
// their path to an anchor or the ground; then every piece is watched for some seconds of game time and the pieces
// that moved are set against the prediction.

#include "Destruction/McpDestruction.h"

#include "EngineWireSubsystem.h"

#if MCP_HAS_DESTRUCTION
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "HAL/PlatformTime.h"
#include "PBDRigidsSolver.h"
#include "PhysicsProxy/GeometryCollectionPhysicsProxy.h"

namespace McpDestruction
{
namespace
{
struct FWatch
{
	TWeakObjectPtr<UEngineWireSubsystem> Bridge;
	FString RequestId;
	TSharedPtr<FMcpBridgeWebSocket> Socket;
	TWeakObjectPtr<UGeometryCollectionComponent> Component;
	FModel Model;
	int32 Removed = INDEX_NONE;
	TSet<int32> Predicted;  // pieces predicted to fall
	TArray<FVector> Start;  // each piece's centre of mass, component space
	double MoveCm = 20.0;
	double Seconds = 3.0;
	double StartedGame = 0.0;
	double StartedWall = 0.0;
};

TArray<FVector> Centres(UGeometryCollectionComponent& Component, const FModel& Model)
{
#if MCP_HAS_GC_CURRENT_TRANSFORMS
	const TArray<FTransform> Current = Component.GetCurrentTransforms();
#else
	// As the later GetCurrentTransforms reads them: each piece's mass frame (MassToLocal) after its bone's transform.
	TArray<FTransform> Current;
#if MCP_HAS_GC_COMPONENT_SPACE_TRANSFORMS_3F
	const TArray<FTransform3f>& Bones = Component.GetComponentSpaceTransforms3f();
#else
	const TArray<FTransform> Bones = Component.GetComponentSpaceTransforms();
#endif
	const UGeometryCollection* Rest = Component.GetRestCollection();
	const TManagedArray<FTransform>* MassToLocal = Rest && Rest->GetGeometryCollection()
		? Rest->GetGeometryCollection()->FindAttribute<FTransform>("MassToLocal", FGeometryCollection::TransformGroup) : nullptr;
	for (int32 Bone = 0; Bone < Bones.Num(); ++Bone)
	{
		const FTransform Local(Bones[Bone]);
		Current.Add(MassToLocal && MassToLocal->IsValidIndex(Bone) ? (*MassToLocal)[Bone] * Local : Local);
	}
#endif
	TArray<FVector> Out;
	for (const FPiece& Piece : Model.Pieces)
	{
		Out.Add(Current.IsValidIndex(Piece.Bone) ? Current[Piece.Bone].GetLocation() : FVector::ZeroVector);
	}
	return Out;
}

TArray<TSharedPtr<FJsonValue>> Names(const FModel& Model, const TArray<int32>& Pieces)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const int32 Index : Pieces)
	{
		Out.Add(MakeShared<FJsonValueString>(Model.Pieces[Index].Name));
	}
	return Out;
}

void Finish(FWatch& Watch, UGeometryCollectionComponent& Component, double Played)
{
	const TArray<FVector> End = Centres(Component, Watch.Model);
	TArray<int32> FellAsPredicted, StoodAsPredicted, FellUnexpected, StoodUnexpected;
	double FallenMass = 0.0;
	for (int32 Index = 0; Index < Watch.Model.Pieces.Num(); ++Index)
	{
		if (Index == Watch.Removed)
		{
			continue;
		}
		const bool bMoved = FVector::Dist(End[Index], Watch.Start[Index]) > Watch.MoveCm;
		const bool bPredicted = Watch.Predicted.Contains(Index);
		(bMoved ? (bPredicted ? FellAsPredicted : FellUnexpected) : (bPredicted ? StoodUnexpected : StoodAsPredicted)).Add(Index);
		FallenMass += bMoved ? Watch.Model.Pieces[Index].Mass : 0.0;
	}
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	const bool bMatches = FellUnexpected.IsEmpty() && StoodUnexpected.IsEmpty();
	Result->SetStringField(TEXT("verdict"), bMatches ? TEXT("matches") : TEXT("differs"));
	Result->SetStringField(TEXT("actorName"), Component.GetOwner()->GetActorLabel());
	Result->SetStringField(TEXT("removedPiece"), Watch.Model.Pieces[Watch.Removed].Name);
	Result->SetNumberField(TEXT("pieces"), Watch.Model.Pieces.Num());
	Result->SetNumberField(TEXT("predictedFalls"), Watch.Predicted.Num());
	Result->SetNumberField(TEXT("fell"), FellAsPredicted.Num() + FellUnexpected.Num());
	Result->SetNumberField(TEXT("fellAsPredicted"), FellAsPredicted.Num());
	Result->SetNumberField(TEXT("stoodAsPredicted"), StoodAsPredicted.Num());
	Result->SetArrayField(TEXT("fellUnexpectedly"), Names(Watch.Model, FellUnexpected));
	Result->SetArrayField(TEXT("stoodUnexpectedly"), Names(Watch.Model, StoodUnexpected));
	Result->SetNumberField(TEXT("fallenMassKg"), FMath::RoundToDouble(FallenMass));
	Result->SetNumberField(TEXT("watchedSeconds"), FMath::RoundToDouble(Played * 100.0) / 100.0);  // the game time played, at least what was asked
	Result->SetNumberField(TEXT("moveCm"), Watch.MoveCm);
	if (UEngineWireSubsystem* Bridge = Watch.Bridge.Get())
	{
		Bridge->ClearAutomationRequestCancellation(Watch.RequestId);
		// Answered from the core ticker, after the dispatch ended: inside the request's brackets again (principal, change
		// watch, undo block, journal), which a reply sent straight from here would skip.
		const FString Message = FString::Printf(TEXT("%s taken out of %s: %d pieces predicted to fall, %d fell (%d as predicted); %s."),
			*Watch.Model.Pieces[Watch.Removed].Name, *Result->GetStringField(TEXT("actorName")), Watch.Predicted.Num(), FellAsPredicted.Num() + FellUnexpected.Num(),
			FellAsPredicted.Num(), *Result->GetStringField(TEXT("verdict")));
		Bridge->RunLatentReply(Watch.RequestId, TEXT("animation_physics test_collapse"), [Bridge, Socket = Watch.Socket, RequestId = Watch.RequestId, Message, Result]()
		{
			Bridge->SendAutomationResponse(Socket, RequestId, true, Message, Result);
		});
	}
}

bool Tick(const TSharedRef<FWatch>& Watch, const TSharedRef<bool>& bCancelled)
{
	UEngineWireSubsystem* Bridge = Watch->Bridge.Get();
	UGeometryCollectionComponent* Component = Watch->Component.Get();
	UWorld* World = Component ? Component->GetWorld() : nullptr;
	if (!Bridge || *bCancelled || !World || !GEditor || McpHandlerUtils::GetPlayWorld() != World)
	{
		if (Bridge)
		{
			Bridge->ClearAutomationRequestCancellation(Watch->RequestId);
			// From the core ticker, after the dispatch ended: inside the request's brackets again, as every answer here.
			const bool bWasCancelled = *bCancelled;
			Bridge->RunLatentReply(Watch->RequestId, TEXT("animation_physics test_collapse"), [Bridge, Watch, bWasCancelled]()
			{
				Bridge->SendAutomationError(Watch->Socket, Watch->RequestId, bWasCancelled ? TEXT("Cancelled.") : TEXT("Play stopped before the watch ended."), bWasCancelled ? TEXT("CANCELLED") : TEXT("NOT_PLAYING"));
			});
		}
		return false;
	}
	const double Played = World->GetTimeSeconds() - Watch->StartedGame;
	if (Played < Watch->Seconds)
	{
		const double Waited = FPlatformTime::Seconds() - Watch->StartedWall;
		if (Waited < Watch->Seconds * 10.0 + 60.0)
		{
			return true;
		}
		// The game is paused or barely advancing: a collapse watched for less than its time is no answer.
		Bridge->ClearAutomationRequestCancellation(Watch->RequestId);
		Bridge->RunLatentReply(Watch->RequestId, TEXT("animation_physics test_collapse"), [Bridge, Watch, Played, Waited]()
		{
			Bridge->SendAutomationError(Watch->Socket, Watch->RequestId, FString::Printf(TEXT("The game advanced %.2f of the %.2f s watched in %.0f s of wall time (paused, or far below real time): the collapse was not seen through."),
				Played, Watch->Seconds, Waited), TEXT("PLAY_TIMEOUT"));
		});
		return false;
	}
	Finish(*Watch, *Component, Played);
	return false;
}
} // namespace

bool HandleTestCollapse(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = McpHandlerUtils::GetPlayWorld();
	if (!World)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("Start Play first: the collapse is simulated in the game."), TEXT("NOT_PLAYING"));
		return true;
	}
	const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
	AActor* Actor = ActorName.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(World, ActorName, false);
	UGeometryCollectionComponent* Component = Actor ? Actor->FindComponentByClass<UGeometryCollectionComponent>() : nullptr;
	const UGeometryCollection* Asset = Component ? Component->GetRestCollection() : nullptr;
	if (!Asset)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No geometry collection actor '%s' in the game."), *ActorName), Actor ? TEXT("NOT_A_GEOMETRY_COLLECTION") : TEXT("ACTOR_NOT_FOUND"));
		return true;
	}
	const TSharedRef<FWatch> Watch = MakeShared<FWatch>();
	FString Error;
	if (!Read(*Asset, Component, FMath::Clamp(GetJsonNumberField(Payload, TEXT("groundCm"), 5.0), 0.0, 200.0), Watch->Model, Error))
	{
		Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("NOT_A_GEOMETRY_COLLECTION"));
		return true;
	}
	const FString Piece = GetJsonStringField(Payload, TEXT("piece"));
	if (Piece.IsEmpty())
	{
		const McpSupportGraph::FSupport Before = McpSupportGraph::Analyse(Graph(Watch->Model));
		Watch->Removed = Before.Bearing.Num() ? Before.Bearing[0].Piece : INDEX_NONE;
	}
	else
	{
		Watch->Removed = Watch->Model.Find(Piece);
	}
	if (Watch->Removed == INDEX_NONE)
	{
		Bridge.SendAutomationError(Socket, RequestId, Piece.IsEmpty() ? TEXT("No piece holds another up: name the piece to take out (piece).")
			: *FString::Printf(TEXT("No piece '%s' in %s."), *Piece, *Watch->Model.Collection), Piece.IsEmpty() ? TEXT("NOTHING_BEARS") : TEXT("NOT_FOUND"));
		return true;
	}
	for (const int32 Index : McpSupportGraph::Analyse(Graph(Watch->Model, Watch->Removed)).Unsupported)
	{
		if (Index != Watch->Removed)
		{
			Watch->Predicted.Add(Index);
		}
	}
	Watch->Bridge = &Bridge;
	Watch->RequestId = RequestId;
	Watch->Socket = Socket;
	Watch->Component = Component;
	Watch->MoveCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("moveCm"), 20.0), 1.0, 1000.0);
	Watch->Seconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("seconds"), 3.0), 0.5, 60.0);
	Watch->Start = Centres(*Component, Watch->Model);
	Watch->StartedGame = World->GetTimeSeconds();
	Watch->StartedWall = FPlatformTime::Seconds();

	FGeometryCollectionPhysicsProxy* Proxy = Component->GetPhysicsProxy();
	Chaos::FPhysicsSolver* Solver = Proxy ? Proxy->GetSolver<Chaos::FPhysicsSolver>() : nullptr;
	if (!Solver)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is not simulating."), *ActorName), TEXT("NOT_SIMULATING"));
		return true;
	}
	// Out: forced free of every cluster above it (a forced release sets the piece's own strain as its threshold, so no
	// strain spreads to its neighbours, unlike a strain applied from outside), then disabled.
	Solver->EnqueueCommandImmediate([Proxy, Solver, Bone = Watch->Model.Pieces[Watch->Removed].Bone]()
	{
#if MCP_HAS_GC_PROXY_PARTICLE_INTERNAL
		if (Chaos::FPBDRigidClusteredParticleHandle* Handle = Proxy->GetParticle_Internal(Bone))
#else
		const TArray<FGeometryCollectionPhysicsProxy::FClusterHandle*>& Handles = Proxy->GetSolverParticleHandles();
		if (Chaos::FPBDRigidClusteredParticleHandle* Handle = Handles.IsValidIndex(Bone) ? Handles[Bone] : nullptr)
#endif
		{
			Solver->GetEvolution()->GetRigidClustering().ForceReleaseChildParticleAndParents(Handle, false);
			Solver->GetEvolution()->DisableParticleWithRemovalEvent(Handle);
			Solver->GetParticles().MarkTransientDirtyParticle(Handle);
		}
	});

	const TSharedRef<bool> bCancelled = MakeShared<bool>(false);
	Bridge.RegisterAutomationRequestCancellation(RequestId, [bCancelled]() { *bCancelled = true; });
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Watch, bCancelled](float) { return Tick(Watch, bCancelled); }));
	return true;
}
} // namespace McpDestruction
#else
namespace McpDestruction
{
bool HandleTestCollapse(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine's geometry collections have no anchoring and connection graph facades to read a structure from."), TEXT("DESTRUCTION_NOT_BUILT"));
	return true;
}
} // namespace McpDestruction
#endif
