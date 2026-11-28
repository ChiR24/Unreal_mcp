// Copyright (c) 2025 EngineWire Contributors
// The walk check of a move of several actors (McpPlacementWalk.h).
#include "Domains/ControlActor/Placement/McpPlacementWalk.h"

#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/Navigation/McpNavProbe.h"

#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "HAL/PlatformTime.h"

namespace McpPlacement {
namespace {
constexpr double Around = 600.0; // cm of the level round the moved actors that is built and walked in from
constexpr double MostSide = 10000.0;

// Whether any part of Actor stops a pawn.
bool Blocks(const AActor &Actor) {
  TInlineComponentArray<UPrimitiveComponent *> Parts(&Actor);
  return Parts.ContainsByPredicate([](const UPrimitiveComponent *Part) {
    return Part->IsRegistered() && Part->IsCollisionEnabled() && Part->GetCollisionResponseToChannel(ECC_Pawn) == ECR_Block && !Part->Bounds.BoxExtent.IsNearlyZero(1.0);
  });
}

// A solid the nav mesh is built round: a static mesh that stops a pawn, no pawn and no volume.
bool Solid(const AActor &Actor) {
  if (Actor.IsA<APawn>() || IsBoundsOnlyActor(&Actor) || !Blocks(Actor)) return false;
  TInlineComponentArray<UStaticMeshComponent *> Meshes(&Actor);
  return Meshes.ContainsByPredicate([](const UStaticMeshComponent *Mesh) { return Mesh->GetStaticMesh() != nullptr; });
}
} // namespace

FString WalkCheck(const TArray<AActor *> &Moved, const TSharedPtr<FJsonObject> &Out) {
  TArray<AActor *> Pieces = Moved.FilterByPredicate([](const AActor *A) { return A && Solid(*A); });
  if (Pieces.Num() < 2) return FString();
  UWorld *World = Pieces[0]->GetWorld();
  FBox Box(ForceInit);
  for (const AActor *A : Pieces) Box += A->GetComponentsBoundingBox(true);
  const FBox Area(FVector(Box.Min.X - Around, Box.Min.Y - Around, Box.Min.Z - 1.0), FVector(Box.Max.X + Around, Box.Max.Y + Around, Box.Max.Z + 250.0));
  if (!World || Area.GetSize().X > MostSide || Area.GetSize().Y > MostSide) return FString();
  const double Began = FPlatformTime::Seconds();
  const McpNavProbe::FAgent Agent = McpNavProbe::LevelAgent(World);
  const TSharedPtr<FJsonObject> Walk = MakeShared<FJsonObject>();
  Out->SetObjectField(TEXT("walk"), Walk);
  Walk->SetNumberField(TEXT("agentRadius"), Agent.Radius);
  McpNavProbe::FProbe Probe;
  FString Why;
  bool bBuilt = Probe.Begin(Area, Agent, Why);
  for (TActorIterator<AActor> It(World); bBuilt && It; ++It) {
    if (Solid(**It) && It->GetComponentsBoundingBox(true).Intersect(Area)) Probe.AddActor(**It);
  }
  bBuilt = bBuilt && Probe.Build(Why);
  if (!bBuilt) {
    Walk->SetStringField(TEXT("why"), Why);
    return FString();
  }
  // Walked in from the edge of the area: every point of its rim the nav mesh lies under.
  const FVector Extent(60.0, 60.0, Area.GetSize().Z);
  const double Inset = Agent.Radius + 50.0, Z = Box.Min.Z + 40.0;
  TArray<FVector> Starts;
  for (double T = 0.0; T <= 1.0; T += 0.05) {
    for (const FVector &At : {FVector(FMath::Lerp(Area.Min.X + Inset, Area.Max.X - Inset, T), Area.Min.Y + Inset, Z), FVector(FMath::Lerp(Area.Min.X + Inset, Area.Max.X - Inset, T), Area.Max.Y - Inset, Z),
                              FVector(Area.Min.X + Inset, FMath::Lerp(Area.Min.Y + Inset, Area.Max.Y - Inset, T), Z), FVector(Area.Max.X - Inset, FMath::Lerp(Area.Min.Y + Inset, Area.Max.Y - Inset, T), Z)}) {
      if (Probe.OnMesh(At, Extent)) Starts.Add(At);
    }
  }
  // Each piece on the floor (one on another is not asked) by the floor a step out from each of its sides, so long as
  // nothing stands between it and the side (a wall behind a piece set against it has floor beyond, no way up to it).
  TArray<const AActor *> Asked;
  TArray<TArray<FVector>> Beside;
  const double Step = Agent.Radius + Agent.CellSize + 10.0;
  const FVector Near(Agent.Radius + 10.0, Agent.Radius + 10.0, 150.0);
  for (const AActor *A : Pieces) {
    const FBox Own = A->GetComponentsBoundingBox(true);
    const FTransform Frame(A->GetActorQuat(), A->GetActorLocation());
    const FBox Local = DrawnBoundsIn(*A, Frame);
    if (Own.Min.Z > Box.Min.Z + 30.0 || !Local.IsValid) continue;
    Asked.Add(A);
    TArray<FVector> &Points = Beside.AddDefaulted_GetRef();
    const FVector C = Local.GetCenter(), H = Local.GetExtent();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(McpWalkCheck), false, A);
    for (const FVector &Dir : {FVector(1, 0, 0), FVector(-1, 0, 0), FVector(0, 1, 0), FVector(0, -1, 0)}) {
      const double Half = FMath::Abs(Dir.X) * H.X + FMath::Abs(Dir.Y) * H.Y;
      FVector Edge = Frame.TransformPosition(FVector(C.X, C.Y, 0.0) + Dir * Half), At = Frame.TransformPosition(FVector(C.X, C.Y, 0.0) + Dir * (Half + Step));
      Edge.Z = At.Z = Own.Min.Z + 40.0;
      FHitResult Hit;
      if (!World->LineTraceSingleByChannel(Hit, Edge, At, ECC_Visibility, Query)) Points.Add(At);
    }
  }
  const auto CutBy = [&](const TSet<uint64> &Polys) {
    TArray<FString> Out;
    for (int32 I = 0; I < Asked.Num(); ++I) {
      if (!Beside[I].ContainsByPredicate([&](const FVector &At) { return Probe.Over(At, Near, Polys); })) Out.Add(Asked[I]->GetActorLabel());
    }
    return Out;
  };
  TArray<FString> Cut = CutBy(Probe.Reachable(Starts, Extent));
  // Nothing reached from round them: the way in may be narrower than the agent passes wherever it falls on the cells
  // (a doorway is the level's), so the pieces are walked from the floor among them that reaches most of them.
  if (Asked.Num() > 0 && Cut.Num() == Asked.Num()) {
    Walk->SetStringField(TEXT("from"), TEXT("among them"));
    Walk->SetStringField(TEXT("why"), FString::Printf(TEXT("no floor round them reaches any (a way in narrower than the %.0f cm this agent passes, or none): walked from the floor among them that reaches most"), McpNavProbe::PassableGap(Agent)));
    for (const TArray<FVector> &Points : Beside) {
      for (const FVector &At : Points) {
        if (!Probe.OnMesh(At, Near)) continue;
        TArray<FString> Try = CutBy(Probe.Reachable({At}, Near));
        if (Try.Num() < Cut.Num()) Cut = MoveTemp(Try);
      }
    }
  }
  const int32 Checked = Asked.Num();
  Walk->SetNumberField(TEXT("checked"), Checked);
  Walk->SetNumberField(TEXT("reached"), Checked - Cut.Num());
  TArray<TSharedPtr<FJsonValue>> Names;
  for (const FString &Name : Cut) Names.Add(MakeShared<FJsonValueString>(Name));
  Walk->SetArrayField(TEXT("cutOff"), Names);
  Walk->SetNumberField(TEXT("buildMs"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
  if (Starts.Num() == 0) Walk->SetStringField(TEXT("why"), TEXT("no floor round the moved actors to walk in from"));
  if (Cut.Num() == 0 || Starts.Num() == 0) return FString();
  Walk->SetStringField(TEXT("fix"), TEXT("build_environment.compile_interior lays a room's pieces (items: [{actor}] moves those in the level) with every one walked to on this nav mesh, and proves it"));
  return FString::Printf(TEXT("%d of the %d moved actors cannot be walked up to from around them by the level's nav agent (%.0f cm radius): %s. build_environment.compile_interior lays a room's pieces with every one walked to, and proves it."),
                         Cut.Num(), Checked, Agent.Radius, *FString::Join(Cut, TEXT(", ")));
}
} // namespace McpPlacement
