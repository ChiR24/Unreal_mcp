// Copyright (c) 2025 EngineWire Contributors
// audit_arena: the area sampled with the pawn's movement and judged (McpArena.h).
#include "Domains/AI/Reach/McpReachGraph.h"
#include "Domains/Character/Envelope/McpCamEnvelope.h"
#include "Domains/LevelStructure/Arena/McpArena.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/SpringArmComponent.h"

namespace McpArena {
namespace {
FString At(const FVector &V) { return FString::Printf(TEXT("(%.0f, %.0f, %.0f)"), V.X, V.Y, V.Z); }

// Where the player starts: start (an actor or point), else the first PlayerStart in the area; false when neither.
// OutUnresolved names a start that was given but names no actor or point (the caller refuses it).
bool StartOf(UWorld &World, const TSharedPtr<FJsonObject> &Payload, const FBox &Area, FVector &Out, FString &OutUnresolved) {
  FString Name;
  const TSharedPtr<FJsonValue> Given = Payload->TryGetField(TEXT("start"));
  if (Given.IsValid()) {
    if (!McpReachDetail::PointOf(&World, Given, Out, Name)) {
      OutUnresolved = Name.IsEmpty() ? TEXT("(not a name or point)") : Name;
      return false;
    }
    return true;
  }
  for (TActorIterator<APlayerStart> It(&World); It; ++It) {
    if (Area.ExpandBy(FVector(0, 0, 200)).IsInside(It->GetActorLocation())) {
      FVector Top;
      McpReachDetail::FeetOf(**It, Out, Top);
      return true;
    }
  }
  return false;
}
} // namespace

bool HandleAuditArena(UEngineWireSubsystem *Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket) {
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  FBox Area(ForceInit);
  FString Why, Code, PawnName;
  if (!World || !McpCamEnvelope::AreaOf(*World, Payload, Area, Why, Code)) {
    Bridge->SendAutomationError(Socket, RequestId, World ? Why : TEXT("No editor world"), World ? Code : TEXT("EDITOR_NOT_READY"));
    return true;
  }
  const ACharacter *Pawn = McpReachDetail::PawnDefaults(World, Payload, PawnName);
  if (!Pawn) {
    Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The pawn (%s) is no Character: give pawnClass"), *PawnName), TEXT("INVALID_ARGUMENT"));
    return true;
  }
  FVector Start = FVector::ZeroVector;
  FString Unresolved;
  const bool bStart = StartOf(*World, Payload, Area, Start, Unresolved);
  if (!Unresolved.IsEmpty()) {
    Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("start %s is no actor in the level and no point [x, y, z]"), *Unresolved), TEXT("ACTOR_NOT_FOUND"));
    return true;
  }
  const McpReach::FMover Mover = McpReachDetail::MoverOf(*Pawn, *World);
  const McpReach::FGraph Graph = McpReach::Build(World, Mover, Area, FMath::Clamp(GetJsonIntField(Payload, TEXT("maxCells"), 6000), 100, 100000),
                                                 FPlatformTime::Seconds() + FMath::Clamp(GetJsonNumberField(Payload, TEXT("budgetMs"), 8000.0), 500.0, 20000.0) / 1000.0, {});
  if (Graph.Feet.Num() == 0) {
    Bridge->SendAutomationError(Socket, RequestId, TEXT("The pawn stands nowhere in the area"), TEXT("NO_STAND_POINTS"));
    return true;
  }
  // The main floor: the start's surface, else the largest.
  const int32 StartNode = bStart ? McpReach::NearestNode(Graph, Start, Mover.HalfHeight) : INDEX_NONE;
  TArray<int32> Size;
  Size.Init(0, Graph.GroupCount);
  for (const int32 G : Graph.Group) {
    ++Size[G];
  }
  int32 Main = StartNode != INDEX_NONE ? Graph.Group[StartNode] : 0;
  for (int32 G = 0; StartNode == INDEX_NONE && G < Graph.GroupCount; ++G) {
    Main = Size[G] > Size[Main] ? G : Main;
  }
  FMcpRuleJudge Judge;
  const double CellM2 = Graph.Cell * Graph.Cell / 10000.0;
  const double MinFloor = GetJsonNumberField(Payload, TEXT("minFloor"), 100.0);
  Judge(TEXT("start"), !bStart || StartNode != INDEX_NONE, FString::Printf(TEXT("the start %s stands on no surface sampled"), *At(Start)));
  Judge(TEXT("floor"), Size[Main] * CellM2 >= MinFloor, FString::Printf(TEXT("the main floor is %.0f m2, under %.0f"), Size[Main] * CellM2, MinFloor));

  TArray<TArray<int32>> Edges;
  for (const TMap<int32, McpReach::FJump> &Out : Graph.Out) {
    TArray<int32> &To = Edges.AddDefaulted_GetRef();
    Out.GetKeys(To);
  }
  const TArray<int32> Trap = Trapped(Edges, Main);
  for (int32 G = 0; G < Graph.GroupCount; ++G) {
    if (G != Main && Edges.IsValidIndex(Main)) {
      const int32 Node = Graph.Group.IndexOfByKey(G);
      Judge(TEXT("traps"), !Trap.Contains(G), FString::Printf(TEXT("a surface of %.0f m2 at %s can be fallen or jumped to from the main floor but has no way back"), Size[G] * CellM2, *At(Graph.Feet[Node])));
    }
  }

  // Room to fight: the main floor's cells on the sampling grid, and their clearance.
  const int32 Nx = FMath::Max(1, FMath::CeilToInt(Area.GetSize().X / Graph.Cell)), Ny = FMath::Max(1, FMath::CeilToInt(Area.GetSize().Y / Graph.Cell));
  TArray<bool> Floor;
  Floor.Init(false, Nx * Ny);
  TArray<int32> CellOf;
  for (int32 N = 0; N < Graph.Feet.Num(); ++N) {
    const int32 X = FMath::Clamp(FMath::FloorToInt((Graph.Feet[N].X - Area.Min.X) / Graph.Cell), 0, Nx - 1);
    const int32 Y = FMath::Clamp(FMath::FloorToInt((Graph.Feet[N].Y - Area.Min.Y) / Graph.Cell), 0, Ny - 1);
    CellOf.Add(Y * Nx + X);
    Floor[Y * Nx + X] = Floor[Y * Nx + X] || Graph.Group[N] == Main;
  }
  const TArray<double> Clear = Clearance(Floor, Nx, Ny);
  int32 Widest = INDEX_NONE;
  for (int32 N = 0; N < Graph.Feet.Num(); ++N) {
    Widest = Graph.Group[N] == Main && (Widest == INDEX_NONE || Clear[CellOf[N]] > Clear[CellOf[Widest]]) ? N : Widest;
  }
  const double Room = Widest == INDEX_NONE ? 0.0 : FMath::Max(0.0, (Clear[CellOf[Widest]] - 0.5) * Graph.Cell);
  const double ClearRadius = GetJsonNumberField(Payload, TEXT("clearRadius"), 300.0);
  Judge(TEXT("room"), Room >= ClearRadius, FString::Printf(TEXT("the widest clear disc on the main floor is %.0f cm across its radius, under %.0f"), Room, ClearRadius));

  // Headroom for a jump over the main floor.
  const double Need = GetJsonNumberField(Payload, TEXT("headroom"), McpReach::Apex(Mover) + 2.0 * Mover.HalfHeight + 20.0);
  int32 Low = 0;
  FCollisionQueryParams Query(SCENE_QUERY_STAT(McpArenaHeadroom), false);
  TArray<FVector> MainPoints;
  for (int32 N = 0; N < Graph.Feet.Num(); ++N) {
    if (Graph.Group[N] == Main) {
      MainPoints.Add(Graph.Feet[N] + FVector(0, 0, Mover.HalfHeight + 2.0));
      Low += World->LineTraceTestByChannel(Graph.Feet[N] + FVector(0, 0, 2.0 * Mover.HalfHeight), Graph.Feet[N] + FVector(0, 0, Need), ECC_Pawn, Query) ? 1 : 0;
    }
  }
  const double HeadroomShare = GetJsonNumberField(Payload, TEXT("headroomShare"), 0.1);
  Judge(TEXT("headroom"), Low <= HeadroomShare * Size[Main], FString::Printf(TEXT("%d of %d cells of the main floor have under %.0f cm of headroom"), Low, Size[Main], Need));

  // Spawns: each stands where it can come to the main floor, apart from the others and away from the start.
  const TArray<bool> Home = ComesBack(Edges, Main);
  TArray<TPair<FString, FVector>> Spawns;
  const TArray<TSharedPtr<FJsonValue>> *Given = nullptr;
  if (Payload->TryGetArrayField(TEXT("spawns"), Given)) {
    for (const TSharedPtr<FJsonValue> &Value : *Given) {
      FVector Point;
      FString Name;
      if (!McpReachDetail::PointOf(World, Value, Point, Name)) {
        Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The spawn %s is no actor or point"), *Name), TEXT("ACTOR_NOT_FOUND"));
        return true;
      }
      Spawns.Add({Name.IsEmpty() ? At(Point) : Name, Point});
    }
  }
  for (TActorIterator<AActor> It(World); It; ++It) {
    if (It->ActorHasTag(TEXT("mcp.spawn")) && Area.ExpandBy(FVector(0, 0, 200)).IsInside(It->GetActorLocation())) {
      FVector Bottom, Top;
      McpReachDetail::FeetOf(**It, Bottom, Top);
      Spawns.Add({It->GetActorLabel(), Bottom});
    }
  }
  const double Spacing = GetJsonNumberField(Payload, TEXT("spawnSpacing"), 400.0), Safe = GetJsonNumberField(Payload, TEXT("safeRadius"), 600.0);
  for (int32 S = 0; S < Spawns.Num(); ++S) {
    const int32 Node = McpReach::NearestNode(Graph, Spawns[S].Value, Mover.HalfHeight);
    Judge(TEXT("spawns"), Node != INDEX_NONE && Home[Graph.Group[Node]], FString::Printf(TEXT("%s stands where it cannot come to the main floor"), *Spawns[S].Key));
    Judge(TEXT("spawns"), !bStart || FVector::Dist2D(Spawns[S].Value, Start) >= Safe,
          FString::Printf(TEXT("%s is %.0f cm from the start, under %.0f"), *Spawns[S].Key, FVector::Dist2D(Spawns[S].Value, Start), Safe));
    for (int32 T = S + 1; T < Spawns.Num(); ++T) {
      Judge(TEXT("spawns"), FVector::Dist(Spawns[S].Value, Spawns[T].Value) >= Spacing,
            FString::Printf(TEXT("%s and %s are %.0f cm apart, under %.0f"), *Spawns[S].Key, *Spawns[T].Key, FVector::Dist(Spawns[S].Value, Spawns[T].Value), Spacing));
    }
  }

  // Camera: the given Character's spring arm over the main floor.
  const FString CameraPath = GetJsonStringField(Payload, TEXT("camera"));
  TSharedPtr<FJsonObject> CameraRow;
  if (!CameraPath.IsEmpty()) {
    UBlueprint *Blueprint = LoadObject<UBlueprint>(nullptr, *CameraPath);
    FString ArmWhy;
    USpringArmComponent *Arm = Blueprint ? McpCamEnvelope::ArmOf(*Blueprint, ArmWhy) : nullptr;
    if (!Arm) {
      Bridge->SendAutomationError(Socket, RequestId, Blueprint ? ArmWhy : FString::Printf(TEXT("No Blueprint at %s"), *CameraPath), Blueprint ? TEXT("COMPONENT_NOT_FOUND") : TEXT("BLUEPRINT_NOT_FOUND"));
      return true;
    }
    TArray<FVector> Sampled;
    const int32 Every = FMath::Max(1, MainPoints.Num() / 200);
    for (int32 I = 0; I < MainPoints.Num(); I += Every) {
      Sampled.Add(MainPoints[I]);
    }
    const McpCamEnvelope::FOptions Options = McpCamEnvelope::OptionsOf(Payload);
    const McpCamEnvelope::FTally T = McpCamEnvelope::Evaluate(*World, McpCamEnvelope::RigOf(*Blueprint, *Arm), Sampled, Options, nullptr);
    Judge(TEXT("camera"), T.Holds(Options), FString::Printf(TEXT("the camera keeps %.0f%% of its arm, with %d occluded, %d clipping and %d pops of %d views"), 100.0 * T.Kept(), T.Occluded,
                                                             T.Clipping, T.Pops, T.Views));
    CameraRow = MakeShared<FJsonObject>();
    CameraRow->SetNumberField(TEXT("points"), T.Points);
    CameraRow->SetNumberField(TEXT("views"), T.Views);
    CameraRow->SetNumberField(TEXT("kept"), T.Kept());
    CameraRow->SetNumberField(TEXT("occluded"), T.Occluded);
    CameraRow->SetNumberField(TEXT("clipping"), T.Clipping);
    CameraRow->SetNumberField(TEXT("pops"), T.Pops);
  }

  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  const FString Verdict = Judge.Failed() > 0 ? TEXT("fail") : Graph.bBudget ? TEXT("inconclusive") : TEXT("pass");
  Out->SetStringField(TEXT("verdict"), Verdict);
  Out->SetNumberField(TEXT("floorArea"), Size[Main] * CellM2);
  Out->SetNumberField(TEXT("groups"), Graph.GroupCount);
  Out->SetNumberField(TEXT("trapped"), Trap.Num());
  Out->SetNumberField(TEXT("room"), Room);
  if (Widest != INDEX_NONE) {
    Out->SetArrayField(TEXT("widest"), {MakeShared<FJsonValueNumber>(Graph.Feet[Widest].X), MakeShared<FJsonValueNumber>(Graph.Feet[Widest].Y), MakeShared<FJsonValueNumber>(Graph.Feet[Widest].Z)});
  }
  Out->SetNumberField(TEXT("headroom"), Need);
  Out->SetNumberField(TEXT("lowCeiling"), Low);
  Out->SetNumberField(TEXT("spawns"), Spawns.Num());
  Out->SetNumberField(TEXT("cells"), Graph.Feet.Num());
  if (CameraRow.IsValid()) {
    Out->SetObjectField(TEXT("camera"), CameraRow);
  }
  Judge.WriteInto(Out, {TEXT("start"), TEXT("floor"), TEXT("traps"), TEXT("room"), TEXT("headroom"), TEXT("spawns"), TEXT("camera")});
  const FString Message = Verdict == TEXT("pass") ? FString::Printf(TEXT("The arena holds: %.0f m2 of floor, room %.0f cm, %d spawns"), Size[Main] * CellM2, Room, Spawns.Num())
                          : Verdict == TEXT("fail") ? FString::Printf(TEXT("The arena fails %d checks"), Judge.Failed())
                                                    : TEXT("The arena passed what was tried, but budgetMs ran out before every jump was tried");
  Bridge->SendAutomationResponse(Socket, RequestId, true, Message, Out);
  return true;
}
} // namespace McpArena
