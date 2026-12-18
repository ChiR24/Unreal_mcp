// Copyright (c) 2025 EngineWire Contributors
// A floor's room, walls and doorways (McpRoomShape.h).
#include "Domains/ControlActor/Placement/Room/McpRoomShape.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/ControlActor/Placement/Room/McpWalkFix.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"

namespace McpPlacement {
namespace {
constexpr double OnFloor = 5.0;   // cm a solid's bottom may sit off the floor's top and stand on it
constexpr double WallTall = 150.0;
constexpr double WallThin = 60.0;
constexpr double WallOff = 100.0; // most floor between a wall and the side it bounds
constexpr double Doorway = 60.0;  // the narrowest span a person goes through

// Sides by index: 0 the low x side, 1 the high x side, 2 the low y side, 3 the high y side.
struct FSide {
  bool bWalled = false;
  double Outer = 0.0; // the far face of its walls
};

double InnerOf(const FRoomShape &Room, int32 S) { return S == 0 ? Room.Min.X : S == 1 ? Room.Max.X : S == 2 ? Room.Min.Y : Room.Max.Y; }
} // namespace

bool ReadRoomShape(UWorld *World, const AActor &Floor, FRoomShape &Out) {
  const FBox Drawn = DrawnBounds(Floor);
  if (!World || !Drawn.IsValid) return false;
  Out = FRoomShape();
  Out.Min = FVector2D(Drawn.Min);
  Out.Max = FVector2D(Drawn.Max);
  Out.FloorZ = Drawn.Max.Z;
  const FVector2D Min = Out.Min, Max = Out.Max;
  FSide Sides[4];
  TArray<FBox> Standing; // every solid standing on the floor: what closes a span of a wall line
  for (TActorIterator<AActor> It(World); It; ++It) {
    const AActor *Wall = *It;
    const FBox B = Wall != &Floor && !IsBoundsOnlyActor(Wall) ? DrawnBounds(*Wall) : FBox(ForceInit);
    if (!B.IsValid || FMath::Abs(B.Min.Z - Out.FloorZ) > OnFloor || B.Max.X < Min.X || B.Min.X > Max.X || B.Max.Y < Min.Y || B.Min.Y > Max.Y) continue;
    Standing.Add(B);
    const bool bAlongX = B.GetSize().X >= B.GetSize().Y; // its long side runs along x: it bounds a y side
    const double Thin = bAlongX ? B.GetSize().Y : B.GetSize().X, Long = bAlongX ? B.GetSize().X : B.GetSize().Y;
    // A wall as declared (McpWalkFix.h): a declared wall whatever its shape, a declared piece never; else by shape.
    const EAccess Use = DeclaredAccess(*Wall);
    const bool bShaped = B.GetSize().Z >= WallTall && Thin <= WallThin && Long >= 3.0 * Thin;
    if (Use == EAccess::Wall ? false : Use != EAccess::Shape || !bShaped) continue;
    const double Lo = bAlongX ? Min.Y : Min.X, Hi = bAlongX ? Max.Y : Max.X, From = bAlongX ? B.Min.Y : B.Min.X, To = bAlongX ? B.Max.Y : B.Max.X;
    const bool bLow = From - Lo <= Hi - To; // nearer the low side than the high one
    if ((bLow ? From - Lo : Hi - To) > WallOff) continue;
    const int32 S = (bAlongX ? 2 : 0) + (bLow ? 0 : 1);
    double &Edge = bAlongX ? (bLow ? Out.Min.Y : Out.Max.Y) : (bLow ? Out.Min.X : Out.Max.X);
    Edge = bLow ? FMath::Max(Edge, To) : FMath::Min(Edge, From);
    Sides[S].Outer = !Sides[S].bWalled ? (bLow ? From : To) : bLow ? FMath::Min(Sides[S].Outer, From) : FMath::Max(Sides[S].Outer, To);
    Sides[S].bWalled = true;
    ++Out.WallCount;
    // A path-restricted caller is not told what stands in levels outside its prefixes: such a wall bounds the room unnamed.
    if (McpCapabilityPrincipal::ActiveRequestPermitsObject(Wall)) Out.Walls.Add(Wall->GetActorLabel());
  }
  if (Out.WallCount == 0) return true;
  for (int32 S = 0; S < 4; ++S) {
    const bool bAlongX = S >= 2; // a y side runs along x
    const double Lo = bAlongX ? Out.Min.X : Out.Min.Y, Hi = bAlongX ? Out.Max.X : Out.Max.Y, Inner = InnerOf(Out, S);
    const auto Add = [&](double From, double To) {
      const double Mid = 0.5 * (From + To);
      Out.Gaps.Add({bAlongX ? FVector2D(Mid, Inner) : FVector2D(Inner, Mid), To - From});
    };
    if (!Sides[S].bWalled) {
      if (Hi - Lo >= Doorway) Add(Lo, Hi);
      continue;
    }
    // The spans along the wall line that something standing on the floor fills, in order along it.
    const double BandLo = FMath::Min(Inner, Sides[S].Outer) + 1.0, BandHi = FMath::Max(Inner, Sides[S].Outer) - 1.0;
    TArray<FVector2D> Filled;
    for (const FBox &B : Standing) {
      if ((bAlongX ? B.Max.Y : B.Max.X) > BandLo && (bAlongX ? B.Min.Y : B.Min.X) < BandHi) Filled.Add(bAlongX ? FVector2D(B.Min.X, B.Max.X) : FVector2D(B.Min.Y, B.Max.Y));
    }
    Filled.Sort([](const FVector2D &A, const FVector2D &B) { return A.X < B.X; });
    double At = Lo;
    for (const FVector2D &Span : Filled) {
      if (FMath::Min(Span.X, Hi) - At >= Doorway) Add(At, FMath::Min(Span.X, Hi));
      At = FMath::Max(At, Span.Y);
    }
    if (Hi - At >= Doorway) Add(At, Hi);
  }
  return true;
}
} // namespace McpPlacement
