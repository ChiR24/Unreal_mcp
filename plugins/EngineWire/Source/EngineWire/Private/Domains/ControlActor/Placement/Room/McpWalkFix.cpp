// Copyright (c) 2025 EngineWire Contributors
// compile_interior for a hand layout the walk check cut pieces off in (McpWalkFix.h).
#include "Domains/ControlActor/Placement/Room/McpWalkFix.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/ControlActor/Placement/Room/McpRoomShape.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include MCP_HIT_RESULT_HEADER

namespace McpPlacement {
namespace {
constexpr int32 MostItems = 24;    // compile_interior's
constexpr double AtWall = 5.0;     // cm off a wall that is set against it
constexpr double SideBySide = 30.0;
constexpr double LooksAcross = 600.0;

struct FOne {
  const AActor *Actor = nullptr;
  FBox World;                         // its drawn box
  FVector Center, Forward;            // its footprint's middle and its front (+X), flat
  double HalfDepth = 0.0, Area = 0.0, Top = 0.0; // along its front; its footprint; its height off the floor
};

// The gaps between two boxes along x and along y, summed: compile_interior's near.
double Gap(const FBox &A, const FBox &B) {
  return FMath::Max(0.0, FMath::Max(A.Min.X - B.Max.X, B.Min.X - A.Max.X)) + FMath::Max(0.0, FMath::Max(A.Min.Y - B.Max.Y, B.Min.Y - A.Max.Y));
}

FString Within(double Cm) { return FString::Printf(TEXT("%.0f"), FMath::CeilToDouble(FMath::Max(Cm + 10.0, 20.0) / 5.0) * 5.0); }
} // namespace

TSharedPtr<FJsonObject> WalkFixCall(const TArray<const AActor *> &Pieces, const TArray<AActor *> &Moved) {
  if (Pieces.Num() == 0 || !Pieces[0]->GetWorld()) return nullptr;
  UWorld *World = Pieces[0]->GetWorld();
  TArray<FOne> Ones;
  FBox Box(ForceInit);
  for (const AActor *A : Pieces) {
    const FTransform Frame(A->GetActorQuat(), A->GetActorLocation());
    const FBox Local = DrawnBoundsIn(*A, Frame);
    if (!Local.IsValid) continue;
    FOne &One = Ones.AddDefaulted_GetRef();
    One.Actor = A;
    One.World = DrawnBounds(*A);
    One.Center = Frame.TransformPosition(FVector(Local.GetCenter().X, Local.GetCenter().Y, Local.Min.Z + 40.0));
    One.Forward = Frame.GetUnitAxis(EAxis::X).GetSafeNormal2D();
    One.HalfDepth = Local.GetExtent().X;
    One.Area = 4.0 * Local.GetExtent().X * Local.GetExtent().Y;
    One.Top = Local.GetSize().Z;
    Box += One.World;
  }
  if (!Box.IsValid) return nullptr;
  // The floor under them all, and the room its walls make of it.
  FHitResult Under;
  FCollisionQueryParams Down(SCENE_QUERY_STAT(McpWalkFloor), false);
  Down.AddIgnoredActors(Pieces);
  const FVector Mid(Box.GetCenter().X, Box.GetCenter().Y, Box.Min.Z + 20.0);
  const AActor *Floor = World->LineTraceSingleByChannel(Under, Mid, Mid - FVector(0.0, 0.0, 120.0), ECC_Visibility, Down) ? Under.GetActor() : nullptr;
  FRoomShape Room;
  // A floor in a level outside the caller's paths is not named in a call to make.
  if (!Floor || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Floor) || !ReadRoomShape(World, *Floor, Room) || !DrawnBounds(*Floor).ExpandBy(1.0).IsInsideXY(Box)) return nullptr;
  // On a piece: an actor moved with them whose bottom is a piece's top, over it.
  TArray<TPair<const AActor *, const AActor *>> Above;
  for (const AActor *A : Moved) {
    const FBox Own = A && !Pieces.Contains(A) ? DrawnBounds(*A) : FBox(ForceInit);
    const FOne *Host = Own.IsValid ? Ones.FindByPredicate([&](const FOne &One) { return FMath::Abs(Own.Min.Z - One.World.Max.Z) <= AtWall && One.World.IsInsideXY(Own.GetCenter()); }) : nullptr;
    if (Host) Above.Add({A, Host->Actor});
  }
  if (Ones.Num() + Above.Num() > MostItems) return nullptr;
  // What each piece's front looks at across the floor, and how far off.
  TArray<int32> Looks;
  TArray<double> Off;
  for (const FOne &One : Ones) {
    FHitResult Hit;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(McpWalkFixAhead), false, One.Actor);
    const FVector To = One.Center + One.Forward * (One.HalfDepth + LooksAcross);
    Looks.Add(World->LineTraceSingleByChannel(Hit, One.Center, To, ECC_Visibility, Query) ? Ones.IndexOfByPredicate([&](const FOne &Other) { return Other.Actor == Hit.GetActor(); }) : INDEX_NONE);
    Off.Add(Hit.Distance - One.HalfDepth);
  }
  // Walked to at a side (AtSide: declared, or pulled up by shape), as the walk check judges it. The piece it is pulled up to is not
  // asked to face it back, since its own front is then walked to beside it.
  const auto Close = [&](int32 I) { return Looks[I] != INDEX_NONE && Off[I] <= PulledUpGap; };
  TArray<bool> Side;
  for (int32 I = 0; I < Ones.Num(); ++I) {
    const int32 J = Looks[I];
    Side.Add(AtSide(*Ones[I].Actor, J != INDEX_NONE, Off[I], Ones[I].Area, J != INDEX_NONE ? Ones[J].Area : 0.0, J != INDEX_NONE ? Ones[J].Top : 0.0));
  }
  TArray<FString> Relations;
  TSet<TPair<int32, int32>> Paired;
  for (int32 I = 0; I < Ones.Num(); ++I) {
    const int32 J = Looks[I];
    if (J == INDEX_NONE || (Side[J] && Looks[J] == I)) continue;
    const FString A = Ones[I].Actor->GetActorLabel(), B = Ones[J].Actor->GetActorLabel();
    Relations.Add(A + TEXT(" facing ") + B);
    // One set with its front against another it alone faces keeps facing it, not that close: its front is walked to.
    if (Close(I)) Paired.Add({FMath::Min(I, J), FMath::Max(I, J)});
    if (Side[I]) Relations.Add(A + TEXT(" near ") + B + TEXT(" within ") + Within(Gap(Ones[I].World, Ones[J].World)));
  }
  for (int32 I = 0; I < Ones.Num(); ++I) {
    for (int32 J = I + 1; J < Ones.Num(); ++J) {
      const double Cm = Gap(Ones[I].World, Ones[J].World);
      if (Cm <= SideBySide && !Paired.Contains({I, J})) Relations.Add(Ones[I].Actor->GetActorLabel() + TEXT(" near ") + Ones[J].Actor->GetActorLabel() + TEXT(" within ") + Within(Cm));
    }
  }
  TArray<TSharedPtr<FJsonValue>> Items, Texts;
  for (int32 I = 0; I < Ones.Num(); ++I) {
    const FBox &B = Ones[I].World;
    const bool bWall = Room.WallCount > 0 && (B.Min.X - Room.Min.X <= AtWall || Room.Max.X - B.Max.X <= AtWall || B.Min.Y - Room.Min.Y <= AtWall || Room.Max.Y - B.Max.Y <= AtWall);
    const TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
    Item->SetStringField(TEXT("name"), Ones[I].Actor->GetActorLabel());
    Item->SetStringField(TEXT("actor"), Ones[I].Actor->GetActorLabel());
    if (bWall) Item->SetStringField(TEXT("place"), TEXT("wall"));
    if (Side[I]) Item->SetStringField(TEXT("access"), TEXT("side"));
    Items.Add(MakeShared<FJsonValueObject>(Item));
  }
  for (const TPair<const AActor *, const AActor *> &On : Above) {
    const TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
    Item->SetStringField(TEXT("name"), On.Key->GetActorLabel());
    Item->SetStringField(TEXT("actor"), On.Key->GetActorLabel());
    Item->SetStringField(TEXT("on"), On.Value->GetActorLabel());
    Items.Add(MakeShared<FJsonValueObject>(Item));
  }
  for (const FString &Text : Relations) Texts.Add(MakeShared<FJsonValueString>(Text));
  const TSharedPtr<FJsonObject> Call = MakeShared<FJsonObject>();
  Call->SetStringField(TEXT("action"), TEXT("compile_interior"));
  Call->SetStringField(TEXT("roomActor"), Floor->GetActorLabel());
  Call->SetArrayField(TEXT("items"), Items);
  if (Texts.Num() > 0) Call->SetArrayField(TEXT("relations"), Texts);
  return Call;
}
} // namespace McpPlacement
