// Copyright (c) 2025 EngineWire Contributors
// The walk check of a move of several actors (McpPlacementWalk.h).
#include "Domains/ControlActor/Placement/McpPlacementWalk.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/ControlActor/Placement/Room/McpWalkFix.h"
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
  // Declared walls (McpWalkFix.h) are walked along, not up to.
  TArray<AActor *> Pieces = Moved.FilterByPredicate([](const AActor *A) { return A && Solid(*A) && DeclaredAccess(*A) != EAccess::Wall; });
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
  // one in), at its front: its +X side, Unreal's forward, where it is used from. It is reached when walked floor lies
  // where a person against that face stands (FProbe::AtFace, the test compile_interior proves its layouts by). A front
  // with something a step out from it (set facing a wall or another piece) is not reached, except two set front to
  // front (below).
  TArray<const AActor *> Asked, Facing;
  TArray<TArray<FVector>> Points; // front, back, left, right
  TArray<TArray<bool>> Open;
  TArray<double> Areas;
  TArray<FString> Blocker; // what stands at each one's front
  TArray<FVector2D> Centers, Halves; // each one's footprint, turned by its yaw
  TArray<double> Yaws, Floors, Tops, Gaps;
  const double Step = Agent.Radius + Agent.CellSize + 10.0;
  const FVector Near(Agent.Radius + 10.0, Agent.Radius + 10.0, 150.0);
  const FBox Among = Box.ExpandBy(FVector(Step, Step, 0.0));
  // A neighbour no wider and no taller than the largest moved piece: a wall or floor the pieces stand along (a short
  // wall end beside a door is narrower than a desk, but stands over it) is not one.
  const auto Side = [](const FBox &B) { return FMath::Max(B.GetSize().X, B.GetSize().Y); };
  double Widest = 0.0, Tallest = 0.0;
  for (const AActor *A : Pieces) {
    Widest = FMath::Max(Widest, Side(A->GetComponentsBoundingBox(true)));
    Tallest = FMath::Max(Tallest, A->GetComponentsBoundingBox(true).GetSize().Z);
  }
  TArray<const AActor *> Floor;
  for (const AActor *A : Pieces) Floor.Add(A);
  for (TActorIterator<AActor> It(World); It; ++It) {
    const FBox Own = It->GetComponentsBoundingBox(true);
    // A piece in a level outside the caller's paths still stands in the probe, but is neither judged nor named.
    if (!Floor.Contains(*It) && Solid(**It) && DeclaredAccess(**It) != EAccess::Wall && McpCapabilityPrincipal::ActiveRequestPermitsObject(*It) && Among.IsInsideXY(Own.Min) && Among.IsInsideXY(Own.Max) && Side(Own) <= Widest + 1.0 && Own.GetSize().Z <= Tallest + 1.0) Floor.Add(*It);
  }
  for (const AActor *A : Floor) {
    const FBox Own = A->GetComponentsBoundingBox(true);
    const FTransform Frame(A->GetActorQuat(), A->GetActorLocation());
    const FBox Local = DrawnBoundsIn(*A, Frame);
    if (Own.Min.Z > Box.Min.Z + 30.0 || Own.Max.Z < Box.Min.Z + 30.0 || !Local.IsValid) continue;
    const FVector C = Local.GetCenter(), H = Local.GetExtent();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(McpWalkCheck), false, A);
    Asked.Add(A);
    Areas.Add(H.X * H.Y);
    Centers.Add(FVector2D(Frame.TransformPosition(FVector(C.X, C.Y, 0.0))));
    Halves.Add(FVector2D(H));
    Yaws.Add(FMath::DegreesToRadians(A->GetActorRotation().Yaw));
    Floors.Add(Own.Min.Z);
    Tops.Add(Own.GetSize().Z);
    TArray<FVector> &Mine = Points.AddDefaulted_GetRef();
    TArray<bool> &Clear = Open.AddDefaulted_GetRef();
    const AActor *Ahead = nullptr;
    double AheadGap = Step;
    for (const FVector &Dir : {FVector(1, 0, 0), FVector(-1, 0, 0), FVector(0, 1, 0), FVector(0, -1, 0)}) {
      const double Half = FMath::Abs(Dir.X) * H.X + FMath::Abs(Dir.Y) * H.Y;
      FVector Edge = Frame.TransformPosition(FVector(C.X, C.Y, 0.0) + Dir * Half), At = Frame.TransformPosition(FVector(C.X, C.Y, 0.0) + Dir * (Half + Step));
      Edge.Z = At.Z = Own.Min.Z + 40.0;
      FHitResult Hit;
      const bool bHit = World->LineTraceSingleByChannel(Hit, Edge, At, ECC_Visibility, Query);
      if (bHit && Dir.X > 0.0) Ahead = Hit.GetActor(), AheadGap = Hit.Distance;
      if (bHit && Dir.X > 0.0) Blocker.Add(!Hit.GetActor() ? FString(TEXT("the level")) : McpCapabilityPrincipal::ActiveRequestPermitsObject(Hit.GetActor()) ? Hit.GetActor()->GetActorLabel() : FString(TEXT("an actor outside this caller's paths")));
      Mine.Add(At);
      Clear.Add(!bHit);
    }
    Facing.Add(Ahead);
    Gaps.Add(AheadGap);
    if (Blocker.Num() < Asked.Num()) Blocker.Add(FString());
  }
  // Walked to at a side (AtSide: declared so, or a chair pulled up by shape to a table's side or end). The piece it is
  // pulled up to, when its own front meets the chair (a chair at a desk), is walked to through it. compile_interior
  // takes access: side.
  TArray<int32> Through, Pulled;
  Through.Init(INDEX_NONE, Asked.Num());
  Pulled.Init(0, Asked.Num());
  for (int32 I = 0; I < Asked.Num(); ++I) {
    const int32 J = Asked.IndexOfByKey(Facing[I]);
    const bool bLooks = J != INDEX_NONE && J != I;
    if (!AtSide(*Asked[I], bLooks, Gaps[I], Areas[I], bLooks ? Areas[J] : 0.0, bLooks ? Tops[J] : 0.0)) continue;
    Pulled[I] = 1;
    if (bLooks && Facing[J] == Asked[I]) Through[J] = I;
  }
  const auto Reached = [&](int32 I, const TSet<uint64> &Polys) {
    const int32 K = Through[I] != INDEX_NONE ? Through[I] : I;
    for (int32 P = Pulled[K] ? 1 : 0; P < (Pulled[K] ? 4 : 1); ++P) {
      if (Open[K][P] && Probe.AtFace(Centers[K], Halves[K], Yaws[K], P, Floors[K], &Polys, FBox2D(ForceInit))) return true;
    }
    return false;
  };
  const auto CutBy = [&](const TSet<uint64> &Polys) {
    TArray<FString> Out;
    for (int32 I = 0; I < Asked.Num(); ++I) {
      if (!Reached(I, Polys)) Out.Add(Asked[I]->GetActorLabel());
    }
    return Out;
  };
  TArray<FString> Cut = CutBy(Probe.Reachable(Starts, Extent));
  // Nothing reached from round them: the way in may be narrower than the agent passes wherever it falls on the cells
  // (a doorway is the level's), so the pieces are walked from the widest floor among them, the one most of the room is:
  // a point between them, since one at a piece's back, past a wall, is the floor outside the room.
  if (Asked.Num() > 0 && Cut.Num() == Asked.Num()) {
    Walk->SetStringField(TEXT("from"), TEXT("the widest floor among them"));
    Walk->SetStringField(TEXT("why"), FString::Printf(TEXT("no floor round them reaches any (a way in narrower than the %.0f cm this agent passes, or none): walked from the widest floor among them"), McpNavProbe::PassableGap(Agent)));
    int32 Most = 0;
    for (int32 I = 0; I < Asked.Num(); ++I) {
      for (int32 P = 0; P < 4; ++P) {
        if (!Open[I][P] || !Box.IsInsideXY(Points[I][P]) || !Probe.OnMesh(Points[I][P], Near)) continue;
        const TSet<uint64> Polys = Probe.Reachable({Points[I][P]}, Near);
        if (Polys.Num() > Most) {
          Most = Polys.Num();
          Cut = CutBy(Polys);
        }
      }
    }
  }
  Walk->SetStringField(TEXT("judged"), TEXT("each floor piece moved or among the moved ones as its access declares (front or side), else by shape: at its front (+X side), or, pulled up to a larger piece no taller than a table with its front within 30 cm (a chair at a table), at a side"));
  int32 Declared = 0;
  for (const AActor *A : Asked) Declared += DeclaredAccess(*A) != EAccess::Shape ? 1 : 0;
  Walk->SetNumberField(TEXT("declared"), Declared);
  const int32 Checked = Asked.Num();
  Walk->SetNumberField(TEXT("checked"), Checked);
  Walk->SetNumberField(TEXT("reached"), Checked - Cut.Num());
  TArray<TSharedPtr<FJsonValue>> Names;
  for (const FString &Name : Cut) Names.Add(MakeShared<FJsonValueString>(Name));
  Walk->SetArrayField(TEXT("cutOff"), Names);
  // Why each is cut off: something stands at its front, no floor lies a step out from it, or that floor is not walked to.
  const TSharedPtr<FJsonObject> Whys = MakeShared<FJsonObject>();
  for (int32 I = 0; I < Asked.Num(); ++I) {
    const int32 K = Through[I] != INDEX_NONE ? Through[I] : I;
    if (!Cut.Contains(Asked[I]->GetActorLabel())) continue;
    const FString At = Pulled[K] ? TEXT("its sides") : TEXT("its front");
    Whys->SetStringField(Asked[I]->GetActorLabel(), !Pulled[K] && !Open[K][0] ? FString::Printf(TEXT("%s stands at its front"), *Blocker[K])
                                                    : !Probe.AtFace(Centers[K], Halves[K], Yaws[K], Pulled[K] ? 1 : 0, Floors[K], nullptr, FBox2D(ForceInit)) ? TEXT("no floor this agent stands on a step out from ") + At
                                                                                                        : TEXT("the floor a step out from ") + At + TEXT(" is not walked to from the way in"));
  }
  if (Cut.Num() > 0) Walk->SetObjectField(TEXT("cutOffWhy"), Whys);
  Walk->SetNumberField(TEXT("buildMs"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
  if (Starts.Num() == 0) Walk->SetStringField(TEXT("why"), TEXT("no floor round the moved actors to walk in from"));
  if (Cut.Num() == 0 || Starts.Num() == 0) return FString();
  // The call that mends it, run as given: the room they stand in, laid again with what this layout holds kept.
  const TSharedPtr<FJsonObject> Call = WalkFixCall(Asked, Moved);
  if (Call) {
    Walk->SetObjectField(TEXT("fixCall"), Call);
    Walk->SetStringField(TEXT("fix"), TEXT("Run fixCall as it is: build_environment.compile_interior on the room these pieces stand in (its doors read from the gaps in its walls) moves these same actors so every one is walked to at its front on this nav agent, and proves it. It keeps what this layout holds: the pieces at a wall stay at a wall, a piece pulled up to a table keeps facing it and is walked to at its side, pieces side by side stay near, a piece facing another keeps facing it."));
  }
  return FString::Printf(TEXT("%d of the %d pieces on the floor round this move cannot be walked up to at their front (+X side) by the level's nav agent (%.0f cm radius): %s. %s"), Cut.Num(), Checked, Agent.Radius, *FString::Join(Cut, TEXT(", ")),
                         Call ? TEXT("Run walk.fixCall as it is: it lays these pieces again in their room with every one walked to and what this layout holds kept, and proves it.") : TEXT("build_environment.compile_interior lays a room's pieces with every one walked to, and proves it."));
}
} // namespace McpPlacement
