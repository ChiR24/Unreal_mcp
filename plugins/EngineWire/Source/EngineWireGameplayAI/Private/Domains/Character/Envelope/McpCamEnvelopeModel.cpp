// Copyright (c) 2025 EngineWire Contributors
// The camera envelope model: USpringArmComponent's placement replayed at every stand point and view, and the rig and
// area it is judged on.
#include "Domains/AI/Reach/McpReachGraph.h"
#include "Domains/Character/Envelope/McpCamEnvelope.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

#include "Components/CapsuleComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/SpringArmComponent.h"

namespace McpCamEnvelope {
FVector EndOf(const UWorld &World, const FRig &Rig, const FVector &Pawn, const FRotator &View, const AActor *Ignore, double &OutLength) {
  const FVector Origin = Pawn + Rig.ArmRelative + Rig.TargetOffset;
  const FVector Desired = Origin - View.Vector() * Rig.ArmLength + FRotationMatrix(View).TransformVector(Rig.SocketOffset);
  FVector End = Desired;
  if (Rig.bCollision && Rig.ArmLength != 0.0) {
    FCollisionQueryParams Query(SCENE_QUERY_STAT(McpCamEnvelope), false, Ignore);
    FHitResult Hit;
    World.SweepSingleByChannel(Hit, Origin, Desired, FQuat::Identity, Rig.Channel, FCollisionShape::MakeSphere(Rig.Probe), Query);
    End = Hit.bBlockingHit ? Hit.Location : Desired;
  }
  OutLength = (End - Origin).Size();
  return End;
}

FTally Evaluate(const UWorld &World, const FRig &Rig, const TArray<FVector> &Pawns, const FOptions &O, const AActor *Ignore) {
  FTally T;
  T.Points = Pawns.Num();
  const double Full = (Rig.SocketOffset - FVector(Rig.ArmLength, 0, 0)).Size();
  double Sum = 0;
  FCollisionQueryParams Query(SCENE_QUERY_STAT(McpCamEnvelopeSight), true, Ignore);
  auto Fault = [&T](const TCHAR *Rule, const FString &Where) {
    if (T.Faults.FilterByPredicate([Rule](const TPair<FString, FString> &F) { return F.Key == Rule; }).Num() < 8) {
      T.Faults.Add({Rule, Where});
    }
  };
  for (int32 P = 0; P < Pawns.Num(); ++P) {
    for (const double Pitch : O.Pitches) {
      double First = -1, Last = -1;
      for (int32 Y = 0; Y < O.Yaws; ++Y) {
        const FRotator View(Pitch, 360.0 * Y / O.Yaws, 0);
        double Length = 0;
        const FVector End = EndOf(World, Rig, Pawns[P], View, Ignore, Length);
        const FString Where = FString::Printf(TEXT("standing at (%.0f, %.0f, %.0f) looking %.0f, pitch %.0f"), Pawns[P].X, Pawns[P].Y, Pawns[P].Z, View.Yaw, Pitch);
        ++T.Views;
        Sum += Length;
        if (Length < O.MinFraction * Full) {
          ++T.Crushed;
          Fault(TEXT("crush"), FString::Printf(TEXT("%s: the arm keeps %.0f of %.0f cm"), *Where, Length, Full));
        }
        const FVector Head = Pawns[P] + FVector(0, 0, Rig.HalfHeight * 0.8);
        if (World.LineTraceTestByChannel(End, Head, ECC_Visibility, Query)) {
          ++T.Occluded;
          Fault(TEXT("sight"), FString::Printf(TEXT("%s: the head is hidden from the camera"), *Where));
        }
        if (World.OverlapBlockingTestByChannel(End, FQuat::Identity, Rig.Channel, FCollisionShape::MakeSphere(O.NearClip * 0.5), Query)) {
          ++T.Clipping;
          Fault(TEXT("clip"), FString::Printf(TEXT("%s: the camera is inside something"), *Where));
        }
        if (Last >= 0) {
          ++T.PopPairs;
          T.Pops += FMath::Abs(Length - Last) > O.PopCm ? 1 : 0;
          if (FMath::Abs(Length - Last) > O.PopCm) {
            Fault(TEXT("pops"), FString::Printf(TEXT("%s: the arm jumps %.0f cm from the last yaw"), *Where, FMath::Abs(Length - Last)));
          }
        }
        First = First < 0 ? Length : First;
        Last = Length;
      }
      if (O.Yaws > 2) {
        ++T.PopPairs;
        T.Pops += FMath::Abs(First - Last) > O.PopCm ? 1 : 0;
      }
    }
  }
  T.MeanLength = T.Views > 0 ? Sum / T.Views : 0;
  return T;
}

USpringArmComponent *ArmOf(UBlueprint &Blueprint, FString &OutWhy, bool *bOutOwn) {
  // Its own components first, then a parent Blueprint's, then the native class's.
  for (UBlueprint *Each = &Blueprint; Each; Each = Each->ParentClass ? Cast<UBlueprint>(Each->ParentClass->ClassGeneratedBy) : nullptr) {
    for (USCS_Node *Node : Each->SimpleConstructionScript ? Each->SimpleConstructionScript->GetAllNodes() : TArray<USCS_Node *>()) {
      if (USpringArmComponent *Arm = Node ? Cast<USpringArmComponent>(Node->ComponentTemplate) : nullptr) {
        if (bOutOwn) {
          *bOutOwn = Each == &Blueprint;
        }
        return Arm;
      }
    }
  }
  const AActor *Defaults = Blueprint.GeneratedClass ? Cast<AActor>(Blueprint.GeneratedClass->GetDefaultObject()) : nullptr;
  USpringArmComponent *Native = Defaults ? Defaults->FindComponentByClass<USpringArmComponent>() : nullptr;
  if (bOutOwn) {
    *bOutOwn = Native != nullptr;
  }
  OutWhy = Native ? FString() : FString::Printf(TEXT("%s has no spring arm"), *Blueprint.GetName());
  return Native;
}

FRig RigOf(UBlueprint &Blueprint, const USpringArmComponent &Arm) {
  FRig Rig;
  Rig.ArmLength = Arm.TargetArmLength;
  Rig.Probe = Arm.ProbeSize;
  Rig.SocketOffset = Arm.SocketOffset;
  Rig.TargetOffset = Arm.TargetOffset;
  Rig.ArmRelative = Arm.GetRelativeLocation();
  Rig.Channel = Arm.ProbeChannel;
  Rig.bCollision = Arm.bDoCollisionTest;
  const ACharacter *Defaults = Blueprint.GeneratedClass ? Cast<ACharacter>(Blueprint.GeneratedClass->GetDefaultObject()) : nullptr;
  const UCapsuleComponent *Capsule = Defaults ? Defaults->GetCapsuleComponent() : nullptr;
  Rig.HalfHeight = Capsule ? Capsule->GetScaledCapsuleHalfHeight() : Rig.HalfHeight;
  Rig.Radius = Capsule ? Capsule->GetScaledCapsuleRadius() : Rig.Radius;
  return Rig;
}

bool AreaOf(UWorld &World, const TSharedPtr<FJsonObject> &Payload, FBox &OutArea, FString &OutWhy, FString &OutCode) {
  const FString Named = GetJsonStringField(Payload, TEXT("area"));
  if (!Named.IsEmpty()) {
    const AActor *Area = FindActorByNameInWorldForMcp(&World, Named, true);
    if (!Area) {
      OutWhy = FString::Printf(TEXT("No actor named %s in the level"), *Named);
      OutCode = TEXT("ACTOR_NOT_FOUND");
      return false;
    }
    FVector Origin, Extent;
    Area->GetActorBounds(false, Origin, Extent);
    // Raised so that a pawn standing on the actor's own top (a floor slab named as the area) is inside it.
    OutArea = FBox(Origin - Extent - FVector(0, 0, 10), Origin + Extent + FVector(0, 0, 400));
    return true;
  }
  if (Payload->HasField(TEXT("center"))) {
    const FVector Center = ExtractVectorField(Payload, TEXT("center"), FVector::ZeroVector);
    const FVector Extent = ExtractVectorField(Payload, TEXT("extent"), FVector(1500, 1500, 500));
    OutArea = FBox(Center - Extent, Center + Extent);
    return true;
  }
  OutWhy = TEXT("Name the area: area (a volume or actor whose bounds it is) or center with extent");
  OutCode = TEXT("INVALID_ARGUMENT");
  return false;
}

TArray<bool> Reached(const McpReach::FGraph &Graph, const TArray<int32> &From) {
  TArray<bool> Out;
  Out.Init(From.Num() == 0 || Graph.bBudget, Graph.GroupCount);
  TArray<int32> Queue;
  for (const int32 Node : From) {
    if (!Out[Graph.Group[Node]]) {
      Out[Graph.Group[Node]] = true;
      Queue.Add(Graph.Group[Node]);
    }
  }
  for (int32 Head = 0; Head < Queue.Num(); ++Head) {
    for (const TPair<int32, McpReach::FJump> &Move : Graph.Out[Queue[Head]]) {
      if (!Out[Move.Key]) {
        Out[Move.Key] = true;
        Queue.Add(Move.Key);
      }
    }
  }
  return Out;
}

namespace {
// The graph's nodes where the pawn starts: from (an actor or [x, y, z]) or the player starts in Area, each on the floor
// under its feet (McpReach::StartNode); false with why when from stands on nothing the graph sampled.
bool Starts(UWorld &World, const McpReach::FGraph &Graph, const FBox &Area, const McpReach::FMover &Mover, const TSharedPtr<FJsonObject> &Payload,
            TArray<int32> &Out, FStandNote &Note, FString &OutWhy) {
  const TSharedPtr<FJsonValue> From = Payload->TryGetField(TEXT("from"));
  if (From.IsValid()) {
    FVector Point;
    FString Name;
    const int32 Node = McpReachDetail::PointOf(&World, From, Point, Name) ? McpReach::StartNode(&World, Graph, Mover, Point, {}) : INDEX_NONE;
    if (Node == INDEX_NONE) {
      OutWhy = FString::Printf(TEXT("from (%s) stands on no surface in the area: nothing lies within %.0f cm under it, or no surface sampled is a walk "
                                    "from where it stands"),
                               Name.IsEmpty() ? TEXT("?") : *Name, 2.5 * Mover.HalfHeight);
      return false;
    }
    Out.Add(Node);
    Note.From.Add(Name);
    return true;
  }
  for (TActorIterator<APlayerStart> It(&World); It; ++It) {
    FVector Bottom, Top;
    McpReachDetail::FeetOf(**It, Bottom, Top);
    const int32 Node = Area.ExpandBy(FVector(0, 0, Mover.HalfHeight * 2)).IsInside(Bottom) ? McpReach::StartNode(&World, Graph, Mover, Bottom, {}) : INDEX_NONE;
    if (Node != INDEX_NONE) {
      Out.Add(Node);
      Note.From.Add(It->GetActorLabel());
    }
  }
  return true;
}
} // namespace

bool StandPoints(UWorld &World, UBlueprint &Blueprint, const TSharedPtr<FJsonObject> &Payload, TArray<FVector> &Out, FBox &OutArea, FString &OutWhy, FString &OutCode,
                 FStandNote *OutNote) {
  if (!AreaOf(World, Payload, OutArea, OutWhy, OutCode)) {
    return false;
  }
  const ACharacter *Defaults = Blueprint.GeneratedClass ? Cast<ACharacter>(Blueprint.GeneratedClass->GetDefaultObject()) : nullptr;
  if (!Defaults) {
    OutWhy = TEXT("A camera envelope is judged for a Character Blueprint");
    OutCode = TEXT("NOT_A_CHARACTER_BLUEPRINT");
    return false;
  }
  const McpReach::FMover Mover = McpReachDetail::MoverOf(*Defaults, World);
  const McpReach::FGraph Graph = McpReach::Build(&World, Mover, OutArea, FMath::Clamp(GetJsonIntField(Payload, TEXT("maxPoints"), 400), 16, 4000), FPlatformTime::Seconds() + 10.0, {});
  FStandNote Note;
  TArray<int32> From;
  if (!Starts(World, Graph, OutArea, Mover, Payload, From, Note, OutWhy)) {
    OutCode = TEXT("INVALID_ARGUMENT");
    return false;
  }
  const TArray<bool> Reach = Reached(Graph, From);
  for (int32 Node = 0; Node < Graph.Feet.Num(); ++Node) {
    if (Reach[Graph.Group[Node]]) {
      Out.Add(Graph.Feet[Node] + FVector(0, 0, Mover.HalfHeight + 2.0));
    }
  }
  if (Graph.bBudget) {
    // Every surface was judged, as with no start: from comes back empty.
    Note.From.Reset();
    Note.bBudget = true;
  }
  Note.Unreached = Graph.Feet.Num() - Out.Num();
  if (OutNote) {
    *OutNote = Note;
  }
  if (Out.Num() == 0) {
    OutWhy = TEXT("The pawn stands nowhere in the area");
    OutCode = TEXT("NO_STAND_POINTS");
    return false;
  }
  return true;
}

FOptions OptionsOf(const TSharedPtr<FJsonObject> &Payload) {
  FOptions O;
  const TArray<TSharedPtr<FJsonValue>> *Pitches = nullptr;
  if (Payload->TryGetArrayField(TEXT("pitches"), Pitches) && Pitches->Num() > 0) {
    O.Pitches.Reset();
    for (const TSharedPtr<FJsonValue> &P : *Pitches) {
      O.Pitches.Add(FMath::Clamp(P->AsNumber(), -89.0, 89.0));
    }
  }
  O.Yaws = FMath::Clamp(GetJsonIntField(Payload, TEXT("yaws"), O.Yaws), 4, 64);
  O.MinFraction = FMath::Clamp(GetJsonNumberField(Payload, TEXT("minArmFraction"), O.MinFraction), 0.05, 1.0);
  O.Coverage = FMath::Clamp(GetJsonNumberField(Payload, TEXT("coverage"), O.Coverage), 0.0, 1.0);
  O.PopCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("popCm"), O.PopCm), 10.0, 5000.0);
  return O;
}
} // namespace McpCamEnvelope
