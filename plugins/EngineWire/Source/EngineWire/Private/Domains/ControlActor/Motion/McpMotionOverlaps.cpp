#include "Domains/ControlActor/Motion/McpMotionPoints.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "CollisionQueryParams.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "UObject/Package.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include MCP_HIT_RESULT_HEADER

void McpTrackMotionPasses(FMcpMotionPasses &Passes, AActor *Actor) {
  UWorld *World = Actor ? Actor->GetWorld() : nullptr;
  if (!World) {
    return;
  }
  const double Now = World->GetTimeSeconds();
  const FVector Here = Actor->GetActorLocation();
  const TOptional<FVector> From = Passes.From;
  const double Dt = Now - Passes.FromTime;
  const double Pace = Actor->GetVelocity().Size();
  const double Fastest = FMath::Max(Pace, Passes.FromPace);
  const double Step = From.IsSet() ? FVector::Dist(From.GetValue(), Here) : 0.0;
  Passes.FromPace = Dt > 0.0 ? FMath::Max(Pace, Step / Dt) : Pace;
  Passes.FirstTime = Passes.FirstTime < 0.0 ? Now : Passes.FirstTime;
  Passes.From = Here;
  Passes.FromTime = Now;
  // Only a body that collides can go through anything: a pawn whose death switched its collision off falls on freely.
  const UPrimitiveComponent *Body = Cast<UPrimitiveComponent>(Actor->GetRootComponent());
  if (!From.IsSet() || Dt <= 0.0 || Passes.Found.Num() >= 3 || !Body ||
      Body->GetCollisionEnabled() == ECollisionEnabled::NoCollision) {
    return;
  }
  // A step longer than the actor's speed explains, before it or after, is a teleport or a respawn, not a pass: a pawn just
  // put somewhere had gone through the wall beside it.
  if (Step < 1.0 || Step > Fastest * Dt * 2.0 + 5.0) {
    return;
  }
  // Traced as the body itself collides: its own object channel against what blocks it, so a floor it falls through
  // counts and a trigger it may pass does not.
  FCollisionQueryParams Params(SCENE_QUERY_STAT(McpMotionPass), false, Actor);
  TArray<AActor *> Attached;
  Actor->GetAttachedActors(Attached);
  Params.AddIgnoredActors(Attached);
  FHitResult Hit;
  if (!World->LineTraceSingleByChannel(Hit, From.GetValue(), Here, Body->GetCollisionObjectType(), Params,
                                       FCollisionResponseParams(Body->GetCollisionResponseToChannels()))) {
    return;
  }
  if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Hit.GetActor()) || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Hit.GetComponent())) return;
  const FString Name = Hit.GetActor() ? McpActorRef(Hit.GetActor()) : FString(TEXT("the level"));
  const FString Part = Hit.GetComponent() ? Hit.GetComponent()->GetName() : FString();
  const double Speed = FMath::RoundToDouble(Step / Dt);
  const double At = McpRoundTo(Now - Passes.FirstTime, 1000.0);
  TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
  Entry->SetNumberField(TEXT("t"), At);
  Entry->SetStringField(TEXT("actorName"), Name);
  Entry->SetStringField(TEXT("componentName"), Part);
  Entry->SetArrayField(TEXT("location"), McpHandlerUtils::RoundedVectorToJsonArray(Hit.ImpactPoint));
  Entry->SetNumberField(TEXT("speed"), Speed);
  Passes.Found.Add(MakeShared<FJsonValueObject>(Entry));
  if (Passes.Warning.IsEmpty()) {
    // A surface the middle crosses in a step no longer than the body's half width along it was in the body the frame before:
    // no speed took it through, and continuous collision would change nothing.
    const double HalfWidth = FVector::DotProduct((Here - From.GetValue()).GetSafeNormal().GetAbs(), Body->Bounds.BoxExtent);
    Passes.Warning = FString::Printf(TEXT("%s went through %s (%s) %.2f s into the run at %.0f cm/s, "), *McpActorRef(Actor), *Name, *Part, At, Speed);
    Passes.Warning += Step > HalfWidth
        ? TEXT("between two frames: a fast physics body crosses a thin surface between physics steps. Turn on continuous "
               "collision (bUseCCD on its body), or give the surface thickness (a Plane mesh has none).")
        : TEXT("in steps shorter than itself, so it was in it before: each blocks the other, so one of them is moved without "
               "a sweep or ignores the other.");
  }
}

FString McpStandsAgainst(const AActor &Actor) {
  const UPrimitiveComponent *Body = Cast<UPrimitiveComponent>(Actor.GetRootComponent());
  const UWorld *World = Actor.GetWorld();
  if (!World || !Body || !Body->IsCollisionEnabled()) {
    return FString();
  }
  FCollisionQueryParams Params(SCENE_QUERY_STAT(McpStandsAgainst), false, &Actor);
  TArray<AActor *> Attached;
  Actor.GetAttachedActors(Attached);
  Params.AddIgnoredActors(Attached);
  const FVector Here = Body->GetComponentLocation() + FVector(0.0, 0.0, 3.0); // off the floor it stands on
  const TPair<const TCHAR *, FVector> Sides[] = {{TEXT("+X"), FVector::ForwardVector}, {TEXT("-X"), FVector::BackwardVector},
                                                 {TEXT("+Y"), FVector::RightVector}, {TEXT("-Y"), FVector::LeftVector}};
  TArray<FString> Found;
  for (const TPair<const TCHAR *, FVector> &Side : Sides) {
    FHitResult Hit;
    // As the body itself collides, and only what faces it on that side: a slope it can walk on is no wall, and one it stands
    // a little way in is met by every sweep.
    if (World->SweepSingleByChannel(Hit, Here, Here + Side.Value * 5.0, Body->GetComponentQuat(), Body->GetCollisionObjectType(),
                                    Body->GetCollisionShape(), Params, FCollisionResponseParams(Body->GetCollisionResponseToChannels())) &&
        (Hit.ImpactNormal | Side.Value) < -0.71) {
      const UPrimitiveComponent *Part = Hit.GetComponent();
      if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Hit.GetActor()) || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Part)) continue;
      Found.Add(FString::Printf(TEXT("%s (%s%s) on its %s side"), Hit.GetActor() ? *McpActorRef(Hit.GetActor()) : TEXT("the level"), Part ? *Part->GetName() : TEXT("?"),
                                Part && McpPlacement::DrawsNothing(*Part, Hit.ImpactPoint) ? TEXT(", which draws nothing") : TEXT(""), Side.Key));
    }
  }
  return FString::Join(Found, TEXT(", "));
}

void McpAddMotionOverlapResult(const FMcpMotionOverlaps &Overlaps, FJsonObject &Data) {
  if (Overlaps.bOn) {
    Data.SetArrayField(TEXT("overlapped"), McpHandlerUtils::ToJsonStringArray(Overlaps.Ever));
  }
  if (Overlaps.Passes.Found.Num() > 0) {
    Data.SetArrayField(TEXT("passedThrough"), Overlaps.Passes.Found);
  }
}

void McpStartMotionOverlaps(FMcpMotionOverlaps &Overlaps, AActor *Actor, const TSharedPtr<FJsonObject> &Payload) {
  Payload->TryGetBoolField(TEXT("overlaps"), Overlaps.bOn);
  if (Overlaps.bOn) {
    Overlaps.Probe.Reset(NewObject<UMcpMotionOverlapProbe>(GetTransientPackage()));
    Overlaps.Watched = Actor;
    Actor->OnActorBeginOverlap.AddDynamic(Overlaps.Probe.Get(), &UMcpMotionOverlapProbe::OnBegin);
  }
}

FMcpMotionOverlaps::~FMcpMotionOverlaps() {
  AActor *Actor = Watched.Get();
  if (Actor && Probe) {
    Actor->OnActorBeginOverlap.RemoveDynamic(Probe.Get(), &UMcpMotionOverlapProbe::OnBegin);
  }
}

void McpTrackMotionOverlaps(FMcpMotionOverlaps &Overlaps, AActor *Actor) {
  McpTrackMotionPasses(Overlaps.Passes, Actor);
  if (!Overlaps.bOn) {
    return;
  }
  // Named only when a touch begins: McpActorRef walks the level to keep the name unique.
  TMap<AActor *, FString> Begun;
  const auto Begin = [&Overlaps, &Begun](AActor *Other) -> FString {
    if (const FString *Name = Begun.Find(Other)) {
      return *Name;
    }
    const FString Name = Begun.Add(Other, McpActorRef(Other));
    Overlaps.Began.Add(Name);
    Overlaps.Ever.AddUnique(Name);
    return Name;
  };
  // A touch the actor's own event announced counts even when it ended within the same frame.
  if (Overlaps.Probe) {
    for (const TWeakObjectPtr<AActor> &Heard : Overlaps.Probe->Heard) {
      if (Heard.IsValid() && !Overlaps.Touching.Contains(Heard) && McpCapabilityPrincipal::ActiveRequestPermitsObject(Heard.Get())) {
        Begin(Heard.Get());
      }
    }
    Overlaps.Probe->Heard.Reset();
  }
  TArray<AActor *> Now;
  Actor->GetOverlappingActors(Now);
  TMap<TWeakObjectPtr<AActor>, FString> Current;
  for (AActor *Other : Now) {
    const FString *Known = Other ? Overlaps.Touching.Find(Other) : nullptr;
    if (Other && McpCapabilityPrincipal::ActiveRequestPermitsObject(Other)) {
      Current.Add(Other, Known ? *Known : Begin(Other));
    }
  }
  for (const TPair<TWeakObjectPtr<AActor>, FString> &Was : Overlaps.Touching) {
    if (!Current.Contains(Was.Key)) {
      Overlaps.Ended.Add(Was.Value);
    }
  }
  Overlaps.Touching = MoveTemp(Current);
}

void McpSampleMotionOverlaps(FMcpMotionOverlaps &Overlaps, AActor *Actor, FJsonObject &Sample) {
  McpTrackMotionOverlaps(Overlaps, Actor);
  if (Overlaps.Began.Num() > 0) {
    Sample.SetArrayField(TEXT("overlapsBegan"), McpHandlerUtils::ToJsonStringArray(Overlaps.Began));
  }
  if (Overlaps.Ended.Num() > 0) {
    Sample.SetArrayField(TEXT("overlapsEnded"), McpHandlerUtils::ToJsonStringArray(Overlaps.Ended));
  }
  Overlaps.Began.Reset();
  Overlaps.Ended.Reset();
}
