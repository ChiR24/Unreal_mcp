// Copyright (c) 2025 EngineWire Contributors
//
// build_environment build_lane_graph: ZoneGraph lanes made from road splines, and proven with verify_lane_graph. The
// roads are planned (PlanRoads): each piece between cuts becomes a spline Zone Shape with a lane profile of the size
// asked for (added to the project's ZoneGraph settings when it has none like it), each intersection a polygon Zone Shape
// whose connectors meet the pieces' trimmed ends, so the builder links every lane across them; then ZoneGraph is built.

#include "Lanes/McpLanes.h"

#if MCP_HAS_ZONEGRAPH // the engine plugin this file reads is linked (EngineWireZoneGraph.Build.cs)

#include "Components/SplineComponent.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "ScopedTransaction.h"
#include "ZoneGraphDelegates.h"
#include "ZoneGraphSettings.h"
#include "ZoneGraphSubsystem.h"
#include "ZoneShapeActor.h"
#include "ZoneShapeComponent.h"

namespace McpLanes
{
namespace
{
const FName LaneGraphTag(TEXT("McpLaneGraph"));

FName ProfileName(int32 Lanes, double Width, bool bOneWay)
{
	return FName(*FString::Printf(TEXT("EngineWire %d%s x %.0f cm"), Lanes, bOneWay ? TEXT(" one way") : TEXT(" each way"), Width));
}

const FZoneLaneProfile* FindProfile(const FName Name)
{
	return GetDefault<UZoneGraphSettings>()->GetLaneProfiles().FindByPredicate([Name](const FZoneLaneProfile& Each) { return Each.Name == Name; });
}

// The project's lane profile of Lanes lanes of Width each way (one way: all forward), added when it has none, and
// written to the project's ZoneGraph config, which bAdded reports. The settings hear of it as an edit of their lane
// profiles (so ZoneGraph takes the new profile in); being a config file, the addition is not part of the level's undo step.
FZoneLaneProfileRef EnsureProfile(int32 Lanes, double Width, bool bOneWay, bool& bAdded)
{
	bAdded = false;
	const FName Name = ProfileName(Lanes, Width, bOneWay);
	UZoneGraphSettings* Settings = GetMutableDefault<UZoneGraphSettings>();
	if (const FZoneLaneProfile* Existing = FindProfile(Name))
	{
		return FZoneLaneProfileRef(*Existing);
	}
	FZoneLaneProfile Profile;
	Profile.Name = Name;
	Profile.ID = FGuid::NewGuid();
	for (int32 Index = 0; Index < Lanes * (bOneWay ? 1 : 2); ++Index)
	{
		FZoneLaneDesc& Lane = Profile.Lanes.AddDefaulted_GetRef();
		Lane.Width = Width;
		Lane.Direction = bOneWay || Index >= Lanes ? EZoneLaneDirection::Forward : EZoneLaneDirection::Backward;
	}
	FArrayProperty* Property = FindFProperty<FArrayProperty>(UZoneGraphSettings::StaticClass(), TEXT("LaneProfiles"));
	if (!Property)
	{
		return FZoneLaneProfileRef(Profile); // refused before the build (NOT_SUPPORTED): not reached
	}
	FScriptArrayHelper Array(Property, Property->ContainerPtrToValuePtr<void>(Settings));
	*reinterpret_cast<FZoneLaneProfile*>(Array.GetRawPtr(Array.AddValue())) = Profile;
	FPropertyChangedEvent Changed(Property, EPropertyChangeType::ArrayAdd);
	Settings->PostEditChangeProperty(Changed);
	bAdded = Settings->TryUpdateDefaultConfigFile();
	return FZoneLaneProfileRef(Profile);
}

UZoneShapeComponent* Place(UWorld* World, const FVector& Origin, const FString& Label)
{
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transactional; // the build's undo step takes it back
	AZoneShape* Actor = World->SpawnActor<AZoneShape>(Origin, FRotator::ZeroRotator, Params);
	if (!Actor)
	{
		return nullptr;
	}
	Actor->SetActorLabel(Label);
	Actor->Tags.AddUnique(LaneGraphTag);
	return Actor->FindComponentByClass<UZoneShapeComponent>();
}

FZoneShapePoint MakePoint(const FVector& At, const FVector& Forward, FZoneShapePointType Type, double Tangent)
{
	FZoneShapePoint Point(At);
	Point.Type = Type;
	Point.TangentLength = static_cast<float>(Tangent);
	Point.SetRotationFromForwardAndUp(Forward, FVector::UpVector);
	return Point;
}

// A piece's points about Spacing apart, each turned along the road, as Bezier points a third of the way to the next.
void Shape(UZoneShapeComponent& Comp, const TArray<FVector>& P, const FVector& Origin, double Spacing)
{
	TArray<int32> Keep{0};
	double Run = 0.0;
	for (int32 I = 1; I + 1 < P.Num(); ++I)
	{
		Run += FVector::Dist(P[I - 1], P[I]);
		if (Run >= Spacing)
		{
			Keep.Add(I);
			Run = 0.0;
		}
	}
	Keep.Add(P.Num() - 1);
	TArray<FZoneShapePoint>& Points = Comp.GetMutablePoints();
	Points.Reset();
	for (int32 K = 0; K < Keep.Num(); ++K)
	{
		const int32 I = Keep[K];
		const FVector Forward = (P[FMath::Min(I + 1, P.Num() - 1)] - P[FMath::Max(I - 1, 0)]).GetSafeNormal();
		const double Gap = FMath::Min(K > 0 ? FVector::Dist(P[Keep[K - 1]], P[I]) : TNumericLimits<double>::Max(), K + 1 < Keep.Num() ? FVector::Dist(P[I], P[Keep[K + 1]]) : TNumericLimits<double>::Max());
		Points.Add(MakePoint(P[I] - Origin, Forward, FZoneShapePointType::Bezier, Gap / 3.0));
	}
}
} // namespace

bool HandleBuildLaneGraph(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const auto Refuse = [&](const TCHAR* Code, const FString& Message)
	{
		Bridge.SendAutomationError(Socket, RequestId, Message, Code);
		return true;
	};
	if (GEditor && GEditor->PlayWorld)
	{
		return Refuse(TEXT("PIE_ACTIVE"), TEXT("Stop Play first: lanes are built in the editor's level."));
	}
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
	if (!World || !Payload->TryGetArrayField(TEXT("roads"), Names) || Names->IsEmpty())
	{
		return Refuse(TEXT("INVALID_ARGUMENT"), TEXT("roads names the actors whose splines are roads."));
	}
	const int32 Lanes = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("lanesEachWay"), 1.0)), 1, 8);
	const double Width = FMath::Clamp(GetJsonNumberField(Payload, TEXT("laneWidthCm"), 350.0), 50.0, 2000.0);
	const bool bOneWay = GetJsonBoolField(Payload, TEXT("oneWay"), false);
	const double Half = Width * Lanes * (bOneWay ? 0.5 : 1.0);
	const double Join = FMath::Clamp(GetJsonNumberField(Payload, TEXT("joinCm"), FMath::Max(300.0, Half)), 10.0, 10000.0);
	const double TrimCm = Half + FMath::Max(300.0, Half);
	const FString Name = GetJsonStringField(Payload, TEXT("name"), TEXT("Roads"));
	TArray<FRoad> Roads;
	for (const TSharedPtr<FJsonValue>& Each : *Names)
	{
		AActor* Actor = FindActorByNameInWorldForMcp(World, Each->AsString(), false);
		Actor = Actor && McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor) ? Actor : nullptr; // another level's road is not this caller's
		const USplineComponent* Spline = Actor ? Actor->FindComponentByClass<USplineComponent>() : nullptr;
		if (!Spline)
		{
			return Refuse(Actor ? TEXT("NO_SPLINE") : TEXT("ACTOR_NOT_FOUND"), FString::Printf(TEXT("roads: '%s' is %s."), *Each->AsString(), Actor ? TEXT("an actor with no spline") : TEXT("no actor in the level")));
		}
		FRoad& Road = Roads.AddDefaulted_GetRef();
		Road.Name = Actor->GetActorNameOrLabel();
		Road.bClosed = Spline->IsClosedLoop();
		const double Length = Spline->GetSplineLength();
		const int32 Steps = FMath::Max(2, FMath::CeilToInt(Length / 100.0));
		for (int32 Step = 0; Step <= Steps - (Road.bClosed ? 1 : 0); ++Step)
		{
			Road.Points.Add(Spline->GetLocationAtDistanceAlongSpline(Length * Step / Steps, ESplineCoordinateSpace::World));
		}
	}
	UZoneGraphSubsystem* ZoneGraph = World->GetSubsystem<UZoneGraphSubsystem>();
	if (!ZoneGraph)
	{
		return Refuse(TEXT("ZONEGRAPH_UNAVAILABLE"), TEXT("This world has no ZoneGraph subsystem to build lanes in. Nothing was changed."));
	}
	FPlan Plan;
	PlanRoads(Roads, Join, TrimCm, Plan);
	if (!Plan.TooShort.IsEmpty())
	{
		return Refuse(TEXT("ROAD_TOO_SHORT"), FString::Printf(TEXT("%s: a stretch keeps under 1 m once each intersection at its ends takes its %.0f cm: move the intersections apart or narrow the roads."), *FString::Join(Plan.TooShort, TEXT(", ")), TrimCm));
	}
	// Every write is checked before the first: the level the shapes go into, this graph's old shapes, and a new lane
	// profile, which is written to the project's config (outside any restricted caller's paths).
	if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(World->GetCurrentLevel()))
	{
		return Refuse(TEXT("PATH_NOT_PERMITTED"), TEXT("The current level is outside this caller's paths. Nothing was changed."));
	}
	if (!FindProfile(ProfileName(Lanes, Width, bOneWay)) && McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
	{
		return Refuse(TEXT("PATH_NOT_PERMITTED"), TEXT("No lane profile of this size exists, and adding one writes the project's ZoneGraph settings, outside this caller's paths. Nothing was changed."));
	}
	// A new profile is added through the settings' LaneProfiles array: an engine that renamed it is refused here, before
	// anything changes, rather than stopping the editor.
	if (!FindProfile(ProfileName(Lanes, Width, bOneWay)) && !FindFProperty<FArrayProperty>(UZoneGraphSettings::StaticClass(), TEXT("LaneProfiles")))
	{
		return Refuse(TEXT("NOT_SUPPORTED"), TEXT("This engine's ZoneGraph settings have no LaneProfiles array to add a lane profile to. Nothing was changed."));
	}
	const FString Prefix = FString::Printf(TEXT("LaneGraph_%s_"), *Name);
	TArray<AActor*> Old;
	for (TActorIterator<AZoneShape> It(World); It; ++It)
	{
		// This graph's own shapes only: Prefix, then Road_<n> or Junction_<n>, so "Roads" never takes "Roads_2"'s.
		const FString Rest = It->GetActorLabel().StartsWith(Prefix) ? It->GetActorLabel().RightChop(Prefix.Len()) : FString();
		FString Kind, Index;
		const bool bOwn = Rest.Split(TEXT("_"), &Kind, &Index) && (Kind == TEXT("Road") || Kind == TEXT("Junction")) && Index.IsNumeric() && !Index.Contains(TEXT("."));
		if (It->ActorHasTag(LaneGraphTag) && bOwn)
		{
			if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
			{
				return Refuse(TEXT("PATH_NOT_PERMITTED"), FString::Printf(TEXT("%s of this lane graph is in a level outside this caller's paths. Nothing was changed."), *It->GetActorLabel()));
			}
			Old.Add(*It);
		}
	}
	const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "BuildLaneGraph", "Build Lane Graph"));
	for (AActor* Each : Old)
	{
		World->EditorDestroyActor(Each, true);
	}
	bool bProfileAdded = false;
	const FZoneLaneProfileRef Profile = EnsureProfile(Lanes, Width, bOneWay, bProfileAdded);
	int32 Shapes = 0, Junctions = 0, DeadEnds = 0;
	TArray<UZoneShapeComponent*> Made;
	for (int32 Index = 0; Index < Plan.Pieces.Num(); ++Index)
	{
		const TArray<FVector>& P = Plan.Pieces[Index].Points;
		if (UZoneShapeComponent* Comp = Place(World, P[0], FString::Printf(TEXT("%sRoad_%d"), *Prefix, Index)))
		{
			Comp->SetCommonLaneProfile(Profile);
			Shape(*Comp, P, P[0], 600.0);
			Comp->UpdateShape();
			Made.Add(Comp);
			++Shapes;
		}
	}
	for (int32 Index = 0; Index < Plan.Nodes.Num(); ++Index)
	{
		const FNode& Node = Plan.Nodes[Index];
		DeadEnds += Node.Ends.Num() == 1;
		UZoneShapeComponent* Comp = Node.bJunction ? Place(World, Node.At, FString::Printf(TEXT("%sJunction_%d"), *Prefix, Index)) : nullptr;
		if (!Comp)
		{
			continue;
		}
		Comp->SetShapeType(FZoneShapeType::Polygon);
		Comp->SetCommonLaneProfile(Profile);
		Comp->GetMutablePoints().Reset();  // a new shape comes with two points
		for (const FConnector& Connector : Node.Connectors)
		{
			// A connector's profile faces into the shape; a one-way road leaving the intersection runs the other way.
			FZoneShapePoint& Point = Comp->GetMutablePoints().Add_GetRef(MakePoint(Connector.At - Node.At, Connector.Inward, FZoneShapePointType::LaneProfile, 0.0));
			Point.bReverseLaneProfile = bOneWay && !Connector.bEnters;
		}
		Comp->UpdateShape();
		Made.Add(Comp);
		++Junctions;
	}
	// A shape registers with the builder when placed, before it has points: tell the builder where each now lies, then
	// let each find the shapes its connectors meet.
	for (UZoneShapeComponent* Comp : Made)
	{
		ZoneGraph->GetBuilder().OnZoneShapeComponentChanged(*Comp);
	}
	for (UZoneShapeComponent* Comp : Made)
	{
		Comp->UpdateShape();
	}
	// As the editor's Build ZoneGraph button does: every editor world's ZoneGraph subsystem rebuilds its lanes.
	UE::ZoneGraphDelegates::OnZoneGraphRequestRebuild.Broadcast();
	FAgent Agent;
	Agent.WidthCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("agentWidthCm"), FMath::Min(Agent.WidthCm, Width)), 1.0, 10000.0);
	Agent.TurnRadiusCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("turnRadiusCm"), 0.0), 0.0, 100000.0);
	TSharedPtr<FJsonObject> Verdict;
	FString Error;
	const bool bJudged = Judge(World, Agent, GetJsonBoolField(Payload, TEXT("checkGround"), true), Verdict, Error);
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetNumberField(TEXT("roadShapes"), Shapes);
	Result->SetNumberField(TEXT("intersections"), Junctions);
	Result->SetNumberField(TEXT("deadEnds"), DeadEnds);
	Result->SetStringField(TEXT("laneProfile"), Profile.Name.ToString());
	Result->SetBoolField(TEXT("laneProfileAdded"), bProfileAdded); // written to the project's DefaultEngine.ini
	Result->SetStringField(TEXT("prefix"), Prefix);
	if (bJudged)
	{
		Result->SetObjectField(TEXT("verification"), Verdict);
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d road shapes and %d intersections from %d roads; verify_lane_graph: %s."), Shapes, Junctions, Roads.Num(),
		bJudged ? *Verdict->GetStringField(TEXT("verdict")) : *Error), Result);
	return true;
}
} // namespace McpLanes

#endif // MCP_HAS_ZONEGRAPH
