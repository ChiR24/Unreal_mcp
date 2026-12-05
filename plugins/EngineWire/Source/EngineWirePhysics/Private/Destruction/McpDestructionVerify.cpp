// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics verify_destruction: whether a geometry collection holds up as a structure, changing nothing. The
// support graph (McpSupportGraph) of its pieces says which pieces have no glued path to what holds them (they fall as
// soon as their cluster breaks), which pieces hold the rest up and how much each holds. The settings that decide how
// it breaks and what stays behind are read beside it.

#include "Destruction/McpDestruction.h"

#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "McpPhysicsFindings.h"

namespace McpDestruction
{
TSharedPtr<FJsonObject> Verify(const FModel& Model, int32 MaxBearing)
{
	using McpPhysicsFindings::Finding;
	const McpSupportGraph::FSupport Support = McpSupportGraph::Analyse(Graph(Model));
	TArray<TSharedPtr<FJsonValue>> Problems, Notes;
	const int32 Num = Model.Pieces.Num();
	int32 Anchored = 0, Ground = 0, Tiny = 0;
	TArray<FString> InAir;
	for (const FPiece& Piece : Model.Pieces)
	{
		Anchored += Piece.bAnchored ? 1 : 0;
		Ground += Piece.bGround ? 1 : 0;
		Tiny += Piece.Bounds.GetSize().GetMax() < 5.0 ? 1 : 0;
		if (Model.bPlaced && Piece.bAnchored && !Piece.bGround)
		{
			InAir.Add(Piece.Name);
		}
	}
	const int32 Supports = Model.Pieces.FilterByPredicate([](const FPiece& Each) { return Each.bAnchored || Each.bGround; }).Num();

	Finding(Problems, TEXT("not_fractured"), Num <= 1 ? 1 : 0, TEXT("The collection is one piece: nothing can break off it."), {Model.Collection});
	Finding(Problems, TEXT("loose_at_start"), !Model.bClustering && Num > 1 ? Num : 0,
		TEXT("Clustering is off, so every piece simulates on its own from the start: nothing glues the structure together."));
	TArray<FString> Falling;
	for (const int32 Index : Support.Unsupported)
	{
		Falling.Add(Model.Pieces[Index].Name);
	}
	Finding(Problems, TEXT("unsupported"), Supports > 0 ? Support.Unsupported.Num() : 0, FString::Printf(TEXT("Pieces (%.0f kg) with no glued path to an anchored piece or to the ground: they fall as soon as their cluster breaks."),
		Support.UnsupportedMass), Falling);
	Finding(Notes, TEXT("no_support"), Supports == 0 && Num > 1 ? 1 : 0, Model.bPlaced
		? TEXT("No piece is anchored and none rests on the ground beneath: the whole collection falls as one body.")
		: TEXT("No piece is anchored; placed on the ground, the pieces touching it hold the rest."), {Model.Collection});
	Finding(Notes, TEXT("unanchored"), Supports > 0 && Anchored == 0 ? 1 : 0,
		TEXT("The structure stands on the ground without an anchor: a hit can push or topple it as one body before it breaks (make_destructible anchors the pieces that rest on the ground)."));
	Finding(Notes, TEXT("anchored_in_air"), InAir.Num(), TEXT("Anchored pieces that rest on nothing: they hang where they are however the rest breaks."), InAir);
	if (Support.Bearing.Num() && Model.TotalMass > 0.0 && Support.Bearing[0].HeldMass >= 0.5 * Model.TotalMass)
	{
		const FPiece& Key = Model.Pieces[Support.Bearing[0].Piece];
		Finding(Notes, TEXT("single_point_of_failure"), 1, FString::Printf(TEXT("%s alone holds %.0f%% of the structure (%.0f kg): breaking it brings that down."),
			*Key.Name, 100.0 * Support.Bearing[0].HeldMass / Model.TotalMass, Support.Bearing[0].HeldMass), {Key.Name});
	}
	Finding(Notes, TEXT("islands"), Support.Components > 1 ? Support.Components : 0,
		TEXT("Groups of pieces that touch no other group: the cluster alone holds them together until the first break."));
	Finding(Notes, TEXT("tiny_pieces"), Tiny, TEXT("Pieces under 5 cm across: they cost as much to simulate as large ones and jitter."));
	Finding(Notes, TEXT("debris_kept"), !Model.bRemoveOnBreak && !Model.bRemoveOnSleep && Num > 50 ? Num : 0,
		TEXT("Neither remove-on-break nor remove-on-sleep is set, so every broken piece stays simulated for good."));
	Finding(Notes, TEXT("many_pieces"), Num > 1000 ? Num : 0, TEXT("More than 1000 pieces in one collection: break it into several, or cluster the pieces."));

	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetStringField(TEXT("collection"), Model.Collection);
	Out->SetNumberField(TEXT("pieces"), Num);
	Out->SetNumberField(TEXT("clusters"), Model.Clusters);
	Out->SetNumberField(TEXT("levels"), Model.Levels);
	Out->SetNumberField(TEXT("massKg"), McpPhysicsFindings::Round(Model.TotalMass));
	Out->SetNumberField(TEXT("anchoredPieces"), Anchored);
	Out->SetNumberField(TEXT("groundPieces"), Ground);
	Out->SetNumberField(TEXT("supportPieces"), Supports);
	Out->SetNumberField(TEXT("contacts"), Model.Contacts.Num());
	Out->SetNumberField(TEXT("groups"), Support.Components);
	Out->SetStringField(TEXT("connectionGraph"), Model.bStoredGraph ? TEXT("stored") : TEXT("built_at_start"));
	Out->SetStringField(TEXT("damageModel"), Model.DamageModel);
	TArray<TSharedPtr<FJsonValue>> Thresholds;
	for (const float Each : Model.Thresholds)
	{
		Thresholds.Add(MakeShared<FJsonValueNumber>(Each));
	}
	Out->SetArrayField(TEXT("damageThresholds"), Thresholds);
	if (Model.TensileMPa >= 0.0)
	{
		Out->SetNumberField(TEXT("tensileStrengthMPa"), Model.TensileMPa);
	}
	TArray<double> AreaOf;
	AreaOf.Init(0.0, Num);
	for (int32 Contact = 0; Contact < Model.Contacts.Num(); ++Contact)
	{
		AreaOf[Model.Contacts[Contact].Key] += Model.ContactArea[Contact];
		AreaOf[Model.Contacts[Contact].Value] += Model.ContactArea[Contact];
	}
	TArray<TSharedPtr<FJsonValue>> Bearing;
	for (int32 Index = 0; Index < Support.Bearing.Num() && Index < MaxBearing; ++Index)
	{
		const McpSupportGraph::FBearing& Each = Support.Bearing[Index];
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("piece"), Model.Pieces[Each.Piece].Name);
		Row->SetNumberField(TEXT("bone"), Model.Pieces[Each.Piece].Bone);
		Row->SetNumberField(TEXT("heldMassKg"), McpPhysicsFindings::Round(Each.HeldMass));
		Row->SetNumberField(TEXT("heldPieces"), Each.HeldPieces);
		Row->SetNumberField(TEXT("contactAreaCm2"), McpPhysicsFindings::Round(AreaOf[Each.Piece]));
		if (Model.DamageModel == TEXT("material_strength") && Model.TensileMPa >= 0.0)
		{
			// Chaos breaks a piece whose strain passes its tensile strength times its contact area (its own units).
			Row->SetNumberField(TEXT("breakThreshold"), McpPhysicsFindings::Round(Model.TensileMPa * AreaOf[Each.Piece]));
		}
		Bearing.Add(MakeShared<FJsonValueObject>(Row));
	}
	Out->SetArrayField(TEXT("bearing"), Bearing);
	return Out;
}

bool HandleVerifyDestruction(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
#if MCP_HAS_DESTRUCTION
	const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
	const FString CollectionPath = GetJsonStringField(Payload, TEXT("collectionPath"));
	const UGeometryCollectionComponent* Component = nullptr;
	const UGeometryCollection* Asset = nullptr;
	if (!ActorName.IsEmpty())
	{
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		const AActor* Actor = World ? FindActorByNameInWorldForMcp(World, ActorName, false) : nullptr;
		if (!Actor)
		{
			Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No actor '%s' in the level."), *ActorName), TEXT("ACTOR_NOT_FOUND"));
			return true;
		}
		Component = Actor->FindComponentByClass<UGeometryCollectionComponent>();
		Asset = Component ? Component->GetRestCollection() : nullptr;
	}
	else if (!CollectionPath.IsEmpty())
	{
		Asset = Cast<UGeometryCollection>(McpHandlerUtils::ResolveObjectFromPath(CollectionPath));
	}
	else
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("Name a placed geometry collection (actorName) or the asset (collectionPath)."), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	if (!Asset)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is not a geometry collection."), ActorName.IsEmpty() ? *CollectionPath : *ActorName), TEXT("NOT_A_GEOMETRY_COLLECTION"));
		return true;
	}
	FModel Model;
	FString Error;
	if (!Read(*Asset, Component, FMath::Clamp(GetJsonNumberField(Payload, TEXT("groundCm"), 5.0), 0.0, 200.0), Model, Error))
	{
		Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("NOT_A_GEOMETRY_COLLECTION"));
		return true;
	}
	const TSharedPtr<FJsonObject> Result = Verify(Model, FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("maxBearing"), 10)), 0, 100));
	if (Component)
	{
		Result->SetStringField(TEXT("actorName"), Component->GetOwner()->GetActorLabel());
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s: %d pieces, %d anchored or on the ground; %s."), *Model.Collection, Model.Pieces.Num(),
		static_cast<int32>(Result->GetNumberField(TEXT("supportPieces"))), *Result->GetStringField(TEXT("verdict"))), Result);
#else
	Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine's geometry collections have no anchoring and connection graph facades to read a structure from."), TEXT("DESTRUCTION_NOT_BUILT"));
#endif
	return true;
}
} // namespace McpDestruction
