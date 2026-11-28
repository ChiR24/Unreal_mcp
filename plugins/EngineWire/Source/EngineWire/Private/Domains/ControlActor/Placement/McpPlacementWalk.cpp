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
  // Each piece on the floor (one on another is not asked), moved or standing among the moved ones (a move can shut
  // one in), by the floor a step out from its front: its +X side, Unreal's forward, where it is used from. A front
  // with something between it and that floor (set facing a wall or another piece) is not reached.
  TArray<const AActor *> Asked;
  TArray<FVector> Fronts;
  TArray<bool> Open;
  const double Step = Agent.Radius + Agent.CellSize + 10.0;
  const FVector Near(Agent.Radius + 10.0, Agent.Radius + 10.0, 150.0);
  const FBox Among = Box.ExpandBy(FVector(Step, Step, 0.0));
  // A neighbour no wider than the widest moved piece: a wall or floor the pieces stand along is not one.
  const auto Side = [](const FBox &B) { return FMath::Max(B.GetSize().X, B.GetSize().Y); };
  double Widest = 0.0;
  for (const AActor *A : Pieces) Widest = FMath::Max(Widest, Side(A->GetComponentsBoundingBox(true)));
  TArray<const AActor *> Floor;
  for (const AActor *A : Pieces) Floor.Add(A);
  for (TActorIterator<AActor> It(World); It; ++It) {
    const FBox Own = It->GetComponentsBoundingBox(true);
    if (!Floor.Contains(*It) && Solid(**It) && Among.IsInsideXY(Own.Min) && Among.IsInsideXY(Own.Max) && Side(Own) <= Widest + 1.0) Floor.Add(*It);
  }
  for (const AActor *A : Floor) {
    const FBox Own = A->GetComponentsBoundingBox(true);
    const FTransform Frame(A->GetActorQuat(), A->GetActorLocation());
    const FBox Local = DrawnBoundsIn(*A, Frame);
    if (Own.Min.Z > Box.Min.Z + 30.0 || Own.Max.Z < Box.Min.Z + 30.0 || !Local.IsValid) continue;
    const FVector C = Local.GetCenter(), H = Local.GetExtent();
    FVector Edge = Frame.TransformPosition(FVector(C.X + H.X, C.Y, 0.0)), At = Frame.TransformPosition(FVector(C.X + H.X + Step, C.Y, 0.0));
    Edge.Z = At.Z = Own.Min.Z + 40.0;
    FHitResult Hit;
    Asked.Add(A);
    Fronts.Add(At);
    Open.Add(!World->LineTraceSingleByChannel(Hit, Edge, At, ECC_Visibility, FCollisionQueryParams(SCENE_QUERY_STAT(McpWalkCheck), false, A)));
  }
  const auto CutBy = [&](const TSet<uint64> &Polys) {
    TArray<FString> Out;
    for (int32 I = 0; I < Asked.Num(); ++I) {
      if (!Open[I] || !Probe.Over(Fronts[I], Near, Polys)) Out.Add(Asked[I]->GetActorLabel());
    }
    return Out;
  };
  TArray<FString> Cut = CutBy(Probe.Reachable(Starts, Extent));
  // Nothing reached from round them: the way in may be narrower than the agent passes wherever it falls on the cells
  // (a doorway is the level's), so the pieces are walked from the widest floor among them, the one most of the room is.
  if (Asked.Num() > 0 && Cut.Num() == Asked.Num()) {
    Walk->SetStringField(TEXT("from"), TEXT("the widest floor among them"));
    Walk->SetStringField(TEXT("why"), FString::Printf(TEXT("no floor round them reaches any (a way in narrower than the %.0f cm this agent passes, or none): walked from the widest floor among them"), McpNavProbe::PassableGap(Agent)));
    int32 Most = 0;
    for (const FVector &At : Fronts) {
      if (!Probe.OnMesh(At, Near)) continue;
      const TSet<uint64> Polys = Probe.Reachable({At}, Near);
      if (Polys.Num() > Most) {
        Most = Polys.Num();
        Cut = CutBy(Polys);
      }
    }
  }
  Walk->SetStringField(TEXT("judged"), TEXT("each floor piece moved or among the moved ones, at its front (+X side)"));
  const int32 Checked = Asked.Num();
  Walk->SetNumberField(TEXT("checked"), Checked);
  Walk->SetNumberField(TEXT("reached"), Checked - Cut.Num());
  TArray<TSharedPtr<FJsonValue>> Names;
  for (const FString &Name : Cut) Names.Add(MakeShared<FJsonValueString>(Name));
  Walk->SetArrayField(TEXT("cutOff"), Names);
  Walk->SetNumberField(TEXT("buildMs"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
  if (Starts.Num() == 0) Walk->SetStringField(TEXT("why"), TEXT("no floor round the moved actors to walk in from"));
  if (Cut.Num() == 0 || Starts.Num() == 0) return FString();
  Walk->SetStringField(TEXT("fix"), TEXT("build_environment.compile_interior lays these pieces where they are (items: [{name, actor}] moves those in the level) with every one walked to at its front on this nav agent, and proves it: fixCall is that call for them, to add the room's doors and the request's relations and places to"));
  // The call that lays them: the pieces asked, in the room they stand on when one floor holds them all.
  const TSharedPtr<FJsonObject> Call = MakeShared<FJsonObject>();
  Call->SetStringField(TEXT("action"), TEXT("compile_interior"));
  FHitResult Under;
  FCollisionQueryParams Down(SCENE_QUERY_STAT(McpWalkFloor), false);
  Down.AddIgnoredActors(Asked);
  if (World->LineTraceSingleByChannel(Under, FVector(Box.GetCenter().X, Box.GetCenter().Y, Box.Min.Z + 20.0), FVector(Box.GetCenter().X, Box.GetCenter().Y, Box.Min.Z - 100.0), ECC_Visibility, Down) && Under.GetActor() &&
      Under.GetActor()->GetComponentsBoundingBox(true).ExpandBy(1.0).IsInsideXY(Box.Min) && Under.GetActor()->GetComponentsBoundingBox(true).ExpandBy(1.0).IsInsideXY(Box.Max)) {
    Call->SetStringField(TEXT("roomActor"), Under.GetActor()->GetActorLabel());
  }
  TArray<TSharedPtr<FJsonValue>> Items;
  for (const AActor *A : Asked) {
    const TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
    Item->SetStringField(TEXT("name"), A->GetActorLabel());
    Item->SetStringField(TEXT("actor"), A->GetActorLabel());
    Items.Add(MakeShared<FJsonValueObject>(Item));
  }
  Call->SetArrayField(TEXT("items"), Items);
  Walk->SetObjectField(TEXT("fixCall"), Call);
  return FString::Printf(TEXT("%d of the %d pieces on the floor round this move cannot be walked up to at their front (+X side) by the level's nav agent (%.0f cm radius): %s. build_environment.compile_interior lays a room's pieces with every one walked to, and proves it."),
                         Cut.Num(), Checked, Agent.Radius, *FString::Join(Cut, TEXT(", ")));
}
} // namespace McpPlacement
