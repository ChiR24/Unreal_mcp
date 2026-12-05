// Copyright (c) 2025 EngineWire Contributors
//
// build_environment predict_streaming: what World Partition streams in along a route travelled at a speed, asked of the
// running level's own runtime hash (ForEachStreamingCellsSources: the cells a streaming source at a place would load),
// changing nothing unless confirm is asked. A cell is needed when the route comes within corridorCm of its content; its
// lead is the time from the first moment a source on the route targets it to the moment it is needed. Cells targeted at
// the start count as loaded before play. Problems: late (lead under leadSeconds: the content may pop in, or the traveller
// fall through it) and not_streamed (needed, never targeted: in a grid or data layer the source does not load). With
// confirm, a streaming source is put at that many places along the route and the level streamed until done there; every
// cell predicted for a place must then be loaded.

#include "EngineWireSubsystem.h"

#if MCP_HAS_WP_STREAMING_CONTEXT // FeatureDetection.json WP_STREAMING_CONTEXT
#include "Components/WorldPartitionStreamingSourceComponent.h"
#include "Components/SplineComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionRuntimeCell.h"
#include "WorldPartition/WorldPartitionRuntimeHash.h"

namespace McpStreaming
{
namespace
{
struct FSeen
{
	double Targeted = -1.0;
	double Needed = -1.0;
	FVector NeededAt = FVector::ZeroVector;
};

TSharedPtr<FJsonValue> Xyz(const FVector& At)
{
	return MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(FMath::RoundToDouble(At.X)),
		MakeShared<FJsonValueNumber>(FMath::RoundToDouble(At.Y)), MakeShared<FJsonValueNumber>(FMath::RoundToDouble(At.Z))});
}

// The route: points ([x, y, z] or actors), or the spline of the actor named by spline, in the running level or, for an
// actor Play has not streamed in, the editor's.
bool ReadRoute(UWorld* Play, const TSharedPtr<FJsonObject>& Payload, TArray<FVector>& Route, FString& Error)
{
	UWorld* Placed = GEditor->GetEditorWorldContext().World();
	const auto Find = [&](const FString& Name) { AActor* Found = FindActorByNameInWorldForMcp(Play, Name, false); return Found ? Found : FindActorByNameInWorldForMcp(Placed, Name, false); };
	const FString SplineName = GetJsonStringField(Payload, TEXT("spline"));
	if (!SplineName.IsEmpty())
	{
		const AActor* Actor = Find(SplineName);
		const USplineComponent* Spline = Actor ? Actor->FindComponentByClass<USplineComponent>() : nullptr;
		if (!Spline)
		{
			Error = FString::Printf(TEXT("spline: '%s' is no actor with a spline."), *SplineName);
			return false;
		}
		for (double S = 0.0; S <= Spline->GetSplineLength(); S += 100.0)
		{
			Route.Add(Spline->GetLocationAtDistanceAlongSpline(S, ESplineCoordinateSpace::World));
		}
		Route.Add(Spline->GetLocationAtDistanceAlongSpline(Spline->GetSplineLength(), ESplineCoordinateSpace::World));
		return true;
	}
	const TArray<TSharedPtr<FJsonValue>>* Points = nullptr;
	if (!Payload->TryGetArrayField(TEXT("route"), Points) || Points->Num() < 2)
	{
		Error = TEXT("route takes two or more places ([x, y, z] or actors), or spline names an actor with a spline.");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Each : *Points)
	{
		const TArray<TSharedPtr<FJsonValue>>* P = nullptr;
		if (Each->TryGetArray(P) && P->Num() == 3)
		{
			Route.Add(FVector((*P)[0]->AsNumber(), (*P)[1]->AsNumber(), (*P)[2]->AsNumber()));
			continue;
		}
		const AActor* Actor = Find(Each->AsString());
		if (!Actor)
		{
			Error = FString::Printf(TEXT("route: '%s' is no actor in the level, nor an [x, y, z] point."), *Each->AsString());
			return false;
		}
		Route.Add(Actor->GetActorLocation());
	}
	return true;
}
} // namespace

bool HandlePredictStreaming(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const auto Refuse = [&](const TCHAR* Code, const FString& Message)
	{
		Bridge.SendAutomationError(Socket, RequestId, Message, Code);
		return true;
	};
	UWorld* World = GEditor ? GEditor->PlayWorld.Get() : nullptr;
	if (!World)
	{
		return Refuse(TEXT("NOT_PLAYING"), TEXT("Streaming cells are made when Play starts: start Play (control_editor play) first."));
	}
	UWorldPartition* Partition = World->GetWorldPartition();
	const UWorldPartitionRuntimeHash* Hash = Partition ? Partition->RuntimeHash.Get() : nullptr;
	if (!Hash)
	{
		return Refuse(TEXT("NOT_WORLD_PARTITION"), TEXT("The level is not a World Partition level: it streams by sublevels, not cells."));
	}
	TArray<FVector> Route;
	FString Error;
	if (!ReadRoute(World, Payload, Route, Error))
	{
		return Refuse(TEXT("INVALID_ARGUMENT"), Error);
	}
	const double Speed = FMath::Clamp(GetJsonNumberField(Payload, TEXT("speedCmS"), 600.0), 1.0, 1000000.0);
	const double Lead = FMath::Clamp(GetJsonNumberField(Payload, TEXT("leadSeconds"), 3.0), 0.0, 600.0);
	const double Corridor = FMath::Clamp(GetJsonNumberField(Payload, TEXT("corridorCm"), 300.0), 0.0, 100000.0);
	const int32 Confirm = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("confirm"), 0.0)), 0, 20);
	// The route every half second of travel (at most 4000 places), each with its time and heading.
	double Length = 0.0;
	for (int32 I = 1; I < Route.Num(); ++I)
	{
		Length += FVector::Dist(Route[I - 1], Route[I]);
	}
	const double Step = FMath::Max(Speed * 0.5, Length / 4000.0);
	TArray<TPair<double, FVector>> Samples;
	TArray<FVector> Heading;
	double Start = 0.0;  // distance at the start of the current piece
	for (int32 I = 1, K = 0; I < Route.Num(); ++I)
	{
		const double Piece = FVector::Dist(Route[I - 1], Route[I]);
		for (; K * Step <= Start + Piece; ++K)
		{
			Samples.Add({K * Step / Speed, FMath::Lerp(Route[I - 1], Route[I], Piece > 0.0 ? (K * Step - Start) / Piece : 0.0)});
			Heading.Add((Route[I] - Route[I - 1]).GetSafeNormal());
		}
		Start += Piece;
	}
	Samples.Add({Length / Speed, Route.Last()});
	Heading.Add((Route.Last() - Route[Route.Num() - 2]).GetSafeNormal());
	const FWorldPartitionStreamingContext Context = FWorldPartitionStreamingContext::Create(World);
	TMap<const UWorldPartitionRuntimeCell*, FSeen> Seen;
	TArray<TArray<const UWorldPartitionRuntimeCell*>> TargetedAt;
	int32 PeakCells = 0, PeakActors = 0;
	for (int32 I = 0; I < Samples.Num(); ++I)
	{
		const TArray<FWorldPartitionStreamingSource> Sources{FWorldPartitionStreamingSource(TEXT("McpStreamingOracle"), Samples[I].Value, Heading[I].Rotation(),
			EStreamingSourceTargetState::Activated, false, EStreamingSourcePriority::Normal, false, Heading[I] * Speed)};
		int32 Cells = 0, Actors = 0;
		TArray<const UWorldPartitionRuntimeCell*>& Here = TargetedAt.AddDefaulted_GetRef();
		Hash->ForEachStreamingCellsSources(Sources, [&](const UWorldPartitionRuntimeCell* Cell, EStreamingSourceTargetState)
		{
			FSeen& Each = Seen.FindOrAdd(Cell);
			Each.Targeted = Each.Targeted < 0.0 ? Samples[I].Key : Each.Targeted;
			Here.Add(Cell);
			++Cells;
			Actors += Cell->GetActorCount();
			return true;
		}, Context);
		PeakCells = FMath::Max(PeakCells, Cells);
		PeakActors = FMath::Max(PeakActors, Actors);
	}
	// When the route first comes within the corridor of each streamed cell's content.
	int32 Streaming = 0;
	Hash->ForEachStreamingCells([&](const UWorldPartitionRuntimeCell* Cell)
	{
		++Streaming;
		if (Cell->IsAlwaysLoaded() || Cell->GetIsHLOD() || !Cell->GetContentBounds().IsValid)
		{
			return true;
		}
		for (const TPair<double, FVector>& Sample : Samples)
		{
			if (Cell->GetContentBounds().ComputeSquaredDistanceToPoint(Sample.Value) <= Corridor * Corridor)
			{
				FSeen& Each = Seen.FindOrAdd(Cell);
				Each.Needed = Sample.Key;
				Each.NeededAt = Sample.Value;
				break;
			}
		}
		return true;
	});
	TArray<TSharedPtr<FJsonValue>> Late, Unstreamed, Problems;
	int32 Needed = 0;
	for (const TPair<const UWorldPartitionRuntimeCell*, FSeen>& Pair : Seen)
	{
		const FSeen& Each = Pair.Value;
		if (Each.Needed < 0.0)
		{
			continue;
		}
		++Needed;
		const double CellLead = Each.Targeted <= 0.0 ? TNumericLimits<double>::Max() : Each.Needed - Each.Targeted;
		if (Each.Targeted >= 0.0 && CellLead >= Lead)
		{
			continue;
		}
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("cell"), Pair.Key->GetDebugName());
		Row->SetField(TEXT("at"), Xyz(Each.NeededAt));
		Row->SetNumberField(TEXT("neededAtSeconds"), FMath::RoundToDouble(Each.Needed * 10.0) / 10.0);
		Row->SetNumberField(TEXT("actors"), Pair.Key->GetActorCount());
		if (Each.Targeted >= 0.0)
		{
			Row->SetNumberField(TEXT("leadSeconds"), FMath::RoundToDouble(CellLead * 100.0) / 100.0);
		}
		(Each.Targeted < 0.0 ? Unstreamed : Late).Add(MakeShared<FJsonValueObject>(Row));
	}
	const auto Add = [&](const TCHAR* Check, const FString& Text, const TArray<TSharedPtr<FJsonValue>>& At)
	{
		if (!At.IsEmpty())
		{
			const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("check"), Check);
			Row->SetNumberField(TEXT("count"), At.Num());
			Row->SetStringField(TEXT("text"), Text);
			Row->SetArrayField(TEXT("at"), At);
			Problems.Add(MakeShared<FJsonValueObject>(Row));
		}
	};
	Add(TEXT("late"), FString::Printf(TEXT("Cells the route reaches less than %.1f s after they start to stream in at %.0f cm/s: the content may pop in, or the traveller fall through it."), Lead, Speed), Late);
	Add(TEXT("not_streamed"), TEXT("Cells the route reaches that no source on it loads (their grid or data layer is not loaded by it)."), Unstreamed);
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	// Confirm: a real streaming source at places along the route, the level streamed until done, the cells checked.
	if (Confirm > 0)
	{
		AActor* Probe = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform(Samples[0].Value));
		UWorldPartitionStreamingSourceComponent* Source = Probe ? NewObject<UWorldPartitionStreamingSourceComponent>(Probe) : nullptr;
		USceneComponent* Root = Probe ? NewObject<USceneComponent>(Probe) : nullptr;
		int32 Places = 0, Missing = 0;
		if (Source && Root)
		{
			Probe->SetRootComponent(Root);
			Root->RegisterComponent();
			Source->RegisterComponent();
			for (int32 K = 0; K < Confirm; ++K)
			{
				const int32 I = Confirm == 1 ? Samples.Num() - 1 : K * (Samples.Num() - 1) / (Confirm - 1);
				Probe->SetActorLocation(Samples[I].Value);
				World->BlockTillLevelStreamingCompleted();
				++Places;
				Missing += TargetedAt[I].FilterByPredicate([](const UWorldPartitionRuntimeCell* Cell) { return Cell->GetCurrentState() == EWorldPartitionRuntimeCellState::Unloaded; }).Num();
			}
			Probe->Destroy();
		}
		Result->SetNumberField(TEXT("confirmedPlaces"), Places);
		Result->SetNumberField(TEXT("predictedButNotLoaded"), Missing);
	}
	Result->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Result->SetArrayField(TEXT("problems"), Problems);
	Result->SetNumberField(TEXT("routeSeconds"), FMath::RoundToDouble(Length / Speed * 10.0) / 10.0);
	Result->SetNumberField(TEXT("streamingCells"), Streaming);
	Result->SetNumberField(TEXT("cellsAlongRoute"), Seen.FilterByPredicate([](const TPair<const UWorldPartitionRuntimeCell*, FSeen>& P) { return P.Value.Targeted >= 0.0; }).Num());
	Result->SetNumberField(TEXT("cellsNeeded"), Needed);
	Result->SetNumberField(TEXT("peakCells"), PeakCells);
	Result->SetNumberField(TEXT("peakActors"), PeakActors);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%.0f s of route at %.0f cm/s: %d cells needed, at most %d cells (%d actors) streamed at once; %s."), Length / Speed, Speed, Needed, PeakCells, PeakActors,
		Problems.IsEmpty() ? TEXT("no problems") : *FString::Printf(TEXT("%d late, %d not streamed"), Late.Num(), Unstreamed.Num())), Result);
	return true;
}
} // namespace McpStreaming

#else // !MCP_HAS_WP_STREAMING_CONTEXT

namespace McpStreaming
{
// This engine's World Partition runtime hash cannot be asked which cells a streaming source would target, so there is
// nothing to predict from.
bool HandlePredictStreaming(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Bridge.SendAutomationError(Socket, RequestId, TEXT("predict_streaming needs UE 5.5 or later: it asks World Partition's runtime hash which cells a streaming source targets in a streaming context, which this engine cannot answer. Nothing was changed."), TEXT("UNSUPPORTED_VERSION"));
	return true;
}
} // namespace McpStreaming

#endif // MCP_HAS_WP_STREAMING_CONTEXT
