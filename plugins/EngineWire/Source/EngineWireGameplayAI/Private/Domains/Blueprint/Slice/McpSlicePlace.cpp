// Copyright (c) 2025 EngineWire Contributors
// compile_vertical_slice's place read from the level (McpSlicePlace.h): the level's rooms as verify_lock_and_key reads
// them, the spots the player stands on (a grid's worth, clear of the doors and the start), each item's spots kept to
// its relations, the layout solved, and the actors moved there.
#include "Domains/Blueprint/Slice/McpSlicePlace.h"

#include "Domains/AI/LockKey/McpLevelLocks.h"
#include "Domains/AI/Reach/McpReachGraph.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerStart.h"
#include "HAL/PlatformTime.h"

namespace McpSlice {
namespace {
const TCHAR *const KindNames[] = {TEXT("key"), TEXT("lock"), TEXT("goal"), TEXT("treasure")};

double NumberOr(const TSharedPtr<FJsonObject> &Object, const TCHAR *Field, double Default) {
  double Value = Default;
  Object->TryGetNumberField(Field, Value);
  return Value;
}

FVector FeetOf(const AActor *Actor) {
  FVector Bottom, Top;
  McpReachDetail::FeetOf(*Actor, Bottom, Top);
  return Bottom;
}


bool ReadAsked(UWorld &World, FSpec &Spec, const TSharedPtr<FJsonObject> &Place, TArray<FAsked> &Out, FString &Why) {
  const auto Actor = [&](const TSharedPtr<FJsonObject> &Row, const TCHAR *Field, AActor *&Into) {
    FString Name;
    if (!Row->TryGetStringField(Field, Name)) return true;
    Into = FindActorByNameInWorldForMcp(&World, Name, true);
    Why = Into ? FString() : FString::Printf(TEXT("place: %s names no actor %s"), Field, *Name);
    return Into != nullptr;
  };
  const TArray<TSharedPtr<FJsonValue>> *Items = nullptr;
  bool bAll = false;
  Place->TryGetBoolField(TEXT("all"), bAll);
  const TArray<TSharedPtr<FJsonValue>> Rows = Place->TryGetArrayField(TEXT("items"), Items) ? *Items : TArray<TSharedPtr<FJsonValue>>();
  TArray<TPair<EKindOf, TArray<FEntity> *>> Kinds = {{EKindOf::Key, &Spec.Keys}, {EKindOf::Goal, &Spec.Goals}, {EKindOf::Treasure, &Spec.Treasures}};
  for (const TSharedPtr<FJsonValue> &Value : Rows) {
    const TSharedPtr<FJsonObject> Row = Value->AsObject();
    FString Name;
    FAsked &A = Out.AddDefaulted_GetRef();
    if (Row.IsValid()) Row->TryGetStringField(TEXT("actor"), Name);
    for (TPair<EKindOf, TArray<FEntity> *> &Kind : Kinds) {
      for (FEntity &E : *Kind.Value) {
        if (E.Name.Equals(Name, ESearchCase::IgnoreCase)) {
          A.Entity = &E;
          A.Kind = Kind.Key;
        }
      }
    }
    if (!A.Entity) {
      Why = FString::Printf(TEXT("place.items: %s is no key, goal or treasure of the slice"), *Name);
      return false;
    }
    FString From;
    A.bFarFromStart = Row->TryGetStringField(TEXT("farFrom"), From) && From.Equals(TEXT("start"), ESearchCase::IgnoreCase);
    if (!Actor(Row, TEXT("near"), A.Near) || (!A.bFarFromStart && !Actor(Row, TEXT("farFrom"), A.FarFrom)) || !Actor(Row, TEXT("in"), A.In) || !Actor(Row, TEXT("faces"), A.Faces)) return false;
    Row->TryGetBoolField(TEXT("againstWall"), A.bWall);
    Row->TryGetBoolField(TEXT("far"), A.bFar);
    A.Within = NumberOr(Row, TEXT("withinCm"), 300.0);
    A.AtLeast = NumberOr(Row, TEXT("atLeastCm"), 1000.0);
    if (Out.FilterByPredicate([&](const FAsked &O) { return O.Entity == A.Entity; }).Num() > 1) {
      Why = FString::Printf(TEXT("place.items names %s twice"), *Name);
      return false;
    }
  }
  for (TPair<EKindOf, TArray<FEntity> *> &Kind : Kinds) {
    for (FEntity &E : *Kind.Value) {
      if (bAll && !Out.ContainsByPredicate([&](const FAsked &O) { return O.Entity == &E; })) Out.Add({&E, Kind.Key});
    }
  }
  if (Out.Num() == 0) Why = TEXT("place names no item: list place.items, or set place.all");
  return Out.Num() > 0;
}

FIntVector Whole(const FVector &V) { return FIntVector(FMath::RoundToInt(V.X), FMath::RoundToInt(V.Y), FMath::RoundToInt(V.Z)); }
} // namespace

bool ReadPlace(UWorld &World, FPlaceJob &Job, FString &Why, FString &Code) {
  Code = TEXT("INVALID_ARGUMENT");
  FSpec &Spec = Job.Spec;
  const TSharedPtr<FJsonObject> &Payload = Job.Payload;
  const TSharedPtr<FJsonObject> *Place = nullptr;
  TArray<FAsked> &Asked = Job.Asked;
  if (!Payload->TryGetObjectField(TEXT("place"), Place) || !ReadAsked(World, Spec, *Place, Asked, Why)) return false;
  FString PawnName;
  const ACharacter *Pawn = McpReachDetail::PawnDefaults(&World, Payload, PawnName);
  if (!Pawn) {
    Code = TEXT("NOT_A_CHARACTER");
    Why = FString::Printf(TEXT("'%s' is no Character class: the level is read with a Character's movement (pass pawnClass)."), *PawnName);
    return false;
  }
  const McpReach::FMover Mover = Job.Mover = McpReachDetail::MoverOf(*Pawn, World);
  TSharedPtr<FJsonValue> From = Payload->TryGetField(TEXT("startActor"));
  TActorIterator<APlayerStart> FirstStart(&World);
  if (!From.IsValid() && FirstStart) From = MakeShared<FJsonValueString>(FirstStart->GetActorLabel());
  if (!McpReachDetail::PointOf(&World, From, Job.Start, Job.StartName)) {
    Why = TEXT("place needs the start: give startActor, or a PlayerStart in the level.");
    return false;
  }
  // The level read round the start, the slice's actors and the actors the relations name.
  FBox Bounds(Job.Start, Job.Start);
  for (const TArray<FEntity> *Kind : {&Spec.Keys, &Spec.Locks, &Spec.Goals, &Spec.Treasures}) {
    for (const FEntity &E : *Kind) {
      Bounds += E.Actor->GetComponentsBoundingBox(true);
      if (Kind != &Spec.Locks) Job.Ignore.Add(E.Actor); // walked into, not stood on
    }
  }
  for (FAsked &A : Asked) {
    for (const AActor *Named : {A.Near, A.FarFrom, A.In}) {
      if (Named) Bounds += Named->GetComponentsBoundingBox(true);
    }
    A.NearBox = A.Near ? A.Near->GetComponentsBoundingBox(true) : FBox(ForceInit);
    A.FarBox = A.FarFrom ? A.FarFrom->GetComponentsBoundingBox(true) : FBox(Job.Start, Job.Start);
    A.InBox = A.In ? A.In->GetComponentsBoundingBox(true) : FBox(ForceInit);
    A.Home = FeetOf(A.Entity->Actor);
  }
  for (TActorIterator<APawn> It(&World); It; ++It) Job.Ignore.Add(*It);
  Job.Margin = McpReach::Reach(Mover, 0.0) + 500.0;
  const double Margin = Job.Margin;
  Job.Bounds = FBox(Bounds.Min - FVector(Margin, Margin, 2000.0), Bounds.Max + FVector(Margin, Margin, McpReach::Apex(Mover) + Mover.HalfHeight * 2.0 + 500.0));
  Job.MaxCells = FMath::Clamp(static_cast<int32>(NumberOr(Payload, TEXT("maxCells"), 20000.0)), 100, 100000);
  for (const FEntity &Lock : Spec.Locks) {
    Job.Boxes.Add(McpLevelLocks::BlockingBox(Lock.Actor));
    Job.DoorKeys.Add(Lock.Type);
    Job.DoorConsumes.Add(Lock.bConsumes);
  }
  // What stays put, where it stands.
  for (const TArray<FEntity> *Kind : {&Spec.Keys, &Spec.Goals, &Spec.Treasures}) {
    for (const FEntity &E : *Kind) {
      if (Asked.ContainsByPredicate([&](const FAsked &A) { return A.Entity == &E; })) continue;
      Job.Stays.Add({FeetOf(E.Actor), Kind == &Spec.Keys ? E.Type : INDEX_NONE});
    }
  }
  Job.Spacing = NumberOr(*Place, TEXT("spacingCm"), 200.0);
  Job.Budget = FMath::Clamp(NumberOr(*Place, TEXT("budgetSeconds"), 8.0), 0.5, 60.0);
  Job.Seed = static_cast<int32>(NumberOr(*Place, TEXT("seed"), 1.0));
  return true;
}

void SolvePlace(FPlaceJob &Job, McpAnytime::FWorldWatch *Watch) {
  const auto Fail = [&Job](const TCHAR *Code, const FString &Why) {
    Job.Code = Code;
    Job.Why = Why;
  };
  const McpReach::FMover &Mover = Job.Mover;
  const FVector &Start = Job.Start;
  const TArray<FBox> &Boxes = Job.Boxes;
  const McpReach::FGraph Graph = McpReach::Build(Job.World, Mover, Job.Bounds, Job.MaxCells, Job.Began + 8.0, Job.Ignore, Watch);
  const int32 StartNode = McpReach::NearestNode(Graph, Start, Mover.HalfHeight);
  if (StartNode == INDEX_NONE) {
    return Fail(TEXT("NO_START_SURFACE"), FString::Printf(TEXT("Nothing the pawn can stand on is found at the start (%s)."), *Job.StartName));
  }
  TArray<int32> LockOf;
  const TArray<McpLevelLocks::FDoor> Doors = McpLevelLocks::DoorSides(Graph, Boxes, Mover.Radius + Graph.Cell * 1.5, Mover.HalfHeight);
  Place::FInput &In = Job.In;
  In.Level = McpLevelLocks::Pose(Graph, Doors, Job.DoorKeys, Job.DoorConsumes, LockOf);
  In.Level.Start = Graph.Group[StartNode];
  In.Start = Whole(Start);
  In.Spacing = Job.Spacing;
  In.Budget = Job.Budget;
  In.Seed = Job.Seed;
  // The spots: one per grid square of each room the player reaches with every door open, clear of doors and start.
  const TArray<bool> Open = Place::Reachable(In.Level, -1);
  TMap<FIntPoint, TArray<int32>> ByCell;
  for (int32 N = 0; N < Graph.Feet.Num(); ++N) ByCell.FindOrAdd(FIntPoint(FMath::RoundToInt(Graph.Feet[N].X / Graph.Cell), FMath::RoundToInt(Graph.Feet[N].Y / Graph.Cell))).Add(N);
  const auto Walled = [&](int32 N) {
    const FIntPoint C(FMath::RoundToInt(Graph.Feet[N].X / Graph.Cell), FMath::RoundToInt(Graph.Feet[N].Y / Graph.Cell));
    for (const FIntPoint &D : {FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1)}) {
      const TArray<int32> *Next = ByCell.Find(C + D);
      if (!Next || !Next->ContainsByPredicate([&](int32 M) { return FMath::Abs(Graph.Feet[M].Z - Graph.Feet[N].Z) <= Mover.Step; })) return true;
    }
    return false;
  };
  TArray<bool> Wall;
  for (double Pitch = FMath::Max(Graph.Cell, 100.0); In.Spots.Num() == 0 || In.Spots.Num() > 4000; Pitch *= 1.5) {
    In.Spots.Reset();
    Wall.Reset();
    TSet<FIntVector> Taken;
    for (int32 N = 0; N < Graph.Feet.Num(); ++N) {
      const FVector &F = Graph.Feet[N];
      const bool bClear = !Boxes.ContainsByPredicate([&](const FBox &B) { return B.IsValid && B.ExpandBy(Mover.Radius + 60.0).IsInsideXY(F); }) && FVector::Dist(F, Start) > 150.0;
      if (!Open[Graph.Group[N]] || !bClear || Taken.Contains(FIntVector(FMath::FloorToInt(F.X / Pitch), FMath::FloorToInt(F.Y / Pitch), Graph.Group[N]))) continue;
      Taken.Add(FIntVector(FMath::FloorToInt(F.X / Pitch), FMath::FloorToInt(F.Y / Pitch), Graph.Group[N]));
      In.Spots.Add({Whole(F), Graph.Group[N]});
      Wall.Add(Walled(N));
    }
    if (In.Spots.Num() == 0) {
      return Fail(TEXT("NO_LAYOUT"), TEXT("the player stands nowhere clear of the doors and the start to place an item."));
    }
  }
  // Each item's spots: those its relations keep.
  for (const FAsked &A : Job.Asked) {
    Place::FItem &Item = In.Items.AddDefaulted_GetRef();
    Item.Kind = A.Kind;
    Item.KeyType = A.Kind == EKindOf::Key ? A.Entity->Type : INDEX_NONE;
    Item.Home = Whole(A.Home);
    Item.bFar = A.bFar;
    for (int32 S = 0; S < In.Spots.Num(); ++S) {
      const FVector At(In.Spots[S].At);
      if ((A.Near && A.NearBox.ComputeSquaredDistanceToPoint(At) > FMath::Square(A.Within)) || ((A.FarFrom || A.bFarFromStart) && A.FarBox.ComputeSquaredDistanceToPoint(At) < FMath::Square(A.AtLeast))
          || (A.In && !A.InBox.ExpandBy(FVector(0, 0, Mover.HalfHeight)).IsInside(At)) || (A.bWall && !Wall[S])) continue;
      Item.Domain.Add(S);
    }
    if (Item.Domain.Num() == 0) {
      return Fail(TEXT("NO_LAYOUT"), FString::Printf(TEXT("no place the player stands keeps every relation asked of %s"), *A.Entity->Name));
    }
  }
  // What stays put, in the room it stands in.
  const int32 Off = Graph.GroupCount;
  for (const TPair<FVector, int32> &Stay : Job.Stays) {
    const int32 Node = McpReach::NearestNode(Graph, Stay.Key, Mover.HalfHeight);
    In.Fixed.Add({Node != INDEX_NONE ? Graph.Group[Node] : Off, Stay.Value, Whole(Stay.Key)});
  }
  Job.Laid = Place::Solve(In);
  if (!Job.Laid.bPlaced) {
    FString Why = FString::Printf(TEXT("The slice's items could not be placed: %s"), *Job.Laid.Why);
    Why += Why.EndsWith(TEXT(".")) ? TEXT("") : TEXT(".");
    return Fail(TEXT("NO_LAYOUT"), Why);
  }
}

TSharedPtr<FJsonObject> ApplyPlace(FPlaceJob &Job) {
  const TArray<FAsked> &Asked = Job.Asked;
  const Place::FInput &In = Job.In;
  const Place::FOutput &Laid = Job.Laid;
  TArray<TSharedPtr<FJsonValue>> Rows;
  for (int32 I = 0; I < Asked.Num(); ++I) {
    AActor *Actor = Asked[I].Entity->Actor;
    const FVector Was = Actor->GetActorLocation(), At(In.Spots[Laid.Chosen[I]].At);
    Actor->Modify();
    Actor->SetActorLocation(Was + (At - FeetOf(Actor)));
    if (Asked[I].Faces) {
      const FVector To = Asked[I].Faces->GetActorLocation() - Actor->GetActorLocation();
      Actor->SetActorRotation(FRotator(0.0, FMath::RadiansToDegrees(FMath::Atan2(To.Y, To.X)), 0.0));
    }
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("actor"), Asked[I].Entity->Name);
    Row->SetStringField(TEXT("kind"), KindNames[static_cast<int32>(Asked[I].Kind)]);
    Row->SetArrayField(TEXT("at"), McpReachDetail::Vec(At));
    Row->SetNumberField(TEXT("room"), In.Spots[Laid.Chosen[I]].Room);
    Row->SetNumberField(TEXT("movedCm"), FMath::RoundToDouble((Actor->GetActorLocation() - Was).Size()));
    Row->SetNumberField(TEXT("spots"), In.Items[I].Domain.Num());
    Rows.Add(MakeShared<FJsonValueObject>(Row));
  }
  const TSharedPtr<FJsonObject> OutReport = MakeShared<FJsonObject>();
  OutReport->SetStringField(TEXT("solver"), TEXT("cp-sat"));
  OutReport->SetBoolField(TEXT("optimal"), Laid.bOptimal);
  OutReport->SetNumberField(TEXT("cuts"), Laid.Cuts);
  OutReport->SetNumberField(TEXT("seconds"), FMath::RoundToDouble(Laid.Seconds * 100.0) / 100.0);
  OutReport->SetNumberField(TEXT("rooms"), In.Level.NumRooms - 1);
  OutReport->SetNumberField(TEXT("spots"), In.Spots.Num());
  OutReport->SetNumberField(TEXT("playStates"), Laid.Play.States);
  OutReport->SetArrayField(TEXT("items"), Rows);
  return OutReport;
}
} // namespace McpSlice
