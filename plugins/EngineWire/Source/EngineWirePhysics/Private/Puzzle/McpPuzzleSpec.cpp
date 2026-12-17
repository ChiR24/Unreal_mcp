// Copyright (c) 2025 EngineWire Contributors
//
// What a puzzle call asks for (McpPuzzlePlan.h): the platforms (actors named by label; each one's footprint and top from
// its colliding bounds), where the body starts and must get to, the body (a character class's own movement and capsule,
// or numbers; each of jump speed, gravity, run speed and acceleration a number or a [low, high] range; its air control
// and falling braking), and the elements: given, or to be generated (counts and a seed). A gate is refused between
// platforms that do not face each other along an edge, and where its wall would come near a third platform (WallMeets).

#include "Puzzle/McpPuzzlePlan.h"

#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/WorldSettings.h"
#include "PhysicsEngine/PhysicsSettings.h"

namespace McpPuzzle
{
namespace
{
/** Payload's Name as a number or [low, high] inside [Least, Most]; absent leaves Out. */
bool ReadRange(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Name, double Least, double Most, FInterval& Out, FString& Why)
{
    const TSharedPtr<FJsonValue> V = Payload.IsValid() ? Payload->TryGetField(Name) : nullptr;
    if (!V.IsValid())
    {
        return true;
    }
    double Lo = 0.0, Hi = 0.0;
    const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
    if (V->TryGetNumber(Lo))
    {
        Hi = Lo;
    }
    else if (!V->TryGetArray(Pair) || Pair->Num() != 2 || !(*Pair)[0]->TryGetNumber(Lo) || !(*Pair)[1]->TryGetNumber(Hi) || Hi < Lo)
    {
        Why = FString::Printf(TEXT("character.%s takes a number or [low, high] with low <= high."), Name);
        return false;
    }
    if (Lo < Least || Hi > Most)
    {
        Why = FString::Printf(TEXT("character.%s must lie in [%g, %g]."), Name, Least, Most);
        return false;
    }
    Out = FInterval(Lo, Hi);
    return true;
}

bool ReadBody(UWorld& World, const TSharedPtr<FJsonObject>& Given, FBody& Out, FString& Why)
{
    const FString ClassPath = Given.IsValid() ? GetJsonStringField(Given, TEXT("classPath")) : FString();
    Out.Terminal = UPhysicsSettings::Get()->DefaultTerminalVelocity;
    if (!ClassPath.IsEmpty())
    {
        UClass* Class = ResolveClassByName(ClassPath);
        const ACharacter* Cdo = Class && Class->IsChildOf(ACharacter::StaticClass()) ? Class->GetDefaultObject<ACharacter>() : nullptr;
        const UCharacterMovementComponent* Move = Cdo ? Cdo->GetCharacterMovement() : nullptr;
        if (!Move || !Cdo->GetCapsuleComponent())
        {
            Why = FString::Printf(TEXT("character.classPath %s is not a Character class with character movement."), *ClassPath);
            return false;
        }
        Out.ClassPath = Class->GetPathName();
        Out.Jump = FInterval(Move->JumpZVelocity), Out.Speed = FInterval(Move->MaxWalkSpeed), Out.Accel = FInterval(Move->MaxAcceleration);
        Out.Gravity = FInterval(FMath::Abs(World.GetGravityZ()) * Move->GravityScale);
        Out.Radius = Cdo->GetCapsuleComponent()->GetUnscaledCapsuleRadius(), Out.HalfHeight = Cdo->GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight();
        Out.StepCm = Move->MaxStepHeight, Out.WalkableDeg = Move->GetWalkableFloorAngle();
        // in the air: the push a held input gives, and the braking with none (ApplyVelocityBraking's friction is the
        // falling friction, or BrakingFriction when kept separate, times BrakingFrictionFactor)
        Out.AirControl = Move->AirControl, Out.AirBrake = FMath::Max(0.0f, Move->BrakingDecelerationFalling);
        Out.AirFriction = FMath::Max(0.0f, Move->bUseSeparateBrakingFriction ? Move->BrakingFriction : Move->FallingLateralFriction) * FMath::Max(0.0f, Move->BrakingFrictionFactor);
        Out.BoostBelow = Move->AirControlBoostMultiplier > 0.0f ? FMath::Max(0.0f, Move->AirControlBoostVelocityThreshold) : 0.0;
        // the longest step a frame is moved in: MaxSimulationTimeStep, but the last of MaxSimulationIterations takes
        // what is left of the longest frame the world runs
        const AWorldSettings* Settings = World.GetWorldSettings();
        const double Frame = Settings ? Settings->MaxUndilatedFrameTime : 0.4;
        Out.StepSeconds = FMath::Max<double>(Move->MaxSimulationTimeStep, Frame - (FMath::Max(1, Move->MaxSimulationIterations) - 1) * Move->MaxSimulationTimeStep);
    }
    if (!Given.IsValid())
    {
        return true;
    }
    Out.Radius = GetJsonNumberField(Given, TEXT("radiusCm"), Out.Radius), Out.HalfHeight = GetJsonNumberField(Given, TEXT("halfHeightCm"), Out.HalfHeight);
    Out.StepCm = GetJsonNumberField(Given, TEXT("stepCm"), Out.StepCm), Out.WalkableDeg = GetJsonNumberField(Given, TEXT("walkableDeg"), Out.WalkableDeg);
    Out.MarginCm = GetJsonNumberField(Given, TEXT("marginCm"), Out.MarginCm);
    Out.AirControl = FMath::Clamp(GetJsonNumberField(Given, TEXT("airControl"), Out.AirControl), 0.0, 10.0);
    Out.AirBrake = FMath::Clamp(GetJsonNumberField(Given, TEXT("brakingDecelerationFalling"), Out.AirBrake), 0.0, 100000.0);
    Out.AirFriction = FMath::Clamp(GetJsonNumberField(Given, TEXT("fallingLateralFriction"), Out.AirFriction), 0.0, 100.0);
    // the ranges the record gives each
    return ReadRange(Given, TEXT("jumpZVelocity"), 1.0, 5000.0, Out.Jump, Why) && ReadRange(Given, TEXT("gravity"), 1.0, 20000.0, Out.Gravity, Why) &&
           ReadRange(Given, TEXT("runSpeed"), 1.0, 10000.0, Out.Speed, Why) && ReadRange(Given, TEXT("acceleration"), 1.0, 100000.0, Out.Accel, Why);
}

/** The platform Value names: a label in the list, or its index in it; -1 with Why when it is neither. */
int32 PlatformOf(const FSpec& Spec, const TSharedPtr<FJsonValue>& Value, const TCHAR* Where, FString& Why)
{
    double Given = 0.0;
    if (Value.IsValid() && Value->Type == EJson::Number && Value->TryGetNumber(Given))
    {
        const bool bIndex = Given == FMath::FloorToDouble(Given) && Given >= 0.0 && Given < Spec.Platforms.Num();
        Why = bIndex ? FString() : FString::Printf(TEXT("%s: %g is not a platform index (0 to %d)."), Where, Given, Spec.Platforms.Num() - 1);
        return bIndex ? static_cast<int32>(Given) : -1;
    }
    const FString Name = Value.IsValid() ? Value->AsString() : FString();
    const int32 Index = Spec.Platforms.IndexOfByPredicate([&Name](const FPlatform& P) { return P.Name.Equals(Name, ESearchCase::IgnoreCase); });
    Why = Index < 0 ? FString::Printf(TEXT("%s: '%s' is not one of the platforms."), Where, *Name) : FString();
    return Index;
}

TArray<TSharedPtr<FJsonObject>> Rows(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field)
{
    TArray<TSharedPtr<FJsonObject>> Out;
    const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
    if (Payload->TryGetArrayField(Field, Items))
    {
        for (const TSharedPtr<FJsonValue>& Item : *Items)
        {
            Out.Add(Item->Type == EJson::Object ? Item->AsObject() : MakeShared<FJsonObject>());
        }
    }
    return Out;
}

/** The pair a row's "between" names, as two platforms. */
bool Between(const FSpec& Spec, const TSharedPtr<FJsonObject>& Row, const TCHAR* Where, int32& A, int32& B, FString& Why)
{
    const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
    if (!Row->TryGetArrayField(TEXT("between"), Pair) || Pair->Num() != 2)
    {
        Why = FString::Printf(TEXT("%s: between takes two platforms."), Where);
        return false;
    }
    A = PlatformOf(Spec, (*Pair)[0], Where, Why);
    B = A >= 0 ? PlatformOf(Spec, (*Pair)[1], Where, Why) : -1;
    return B >= 0 && A != B;
}

int32 PlateNamed(const FSpec& Spec, const FString& Name) { return Spec.Plates.IndexOfByPredicate([&Name](const FPlate& Q) { return Q.Name.Equals(Name, ESearchCase::IgnoreCase); }); }
} // namespace

bool ReadSpec(UWorld& World, const TSharedPtr<FJsonObject>& Payload, FSpec& Out, FAsk& Ask, bool& bGenerate, FString& Why, FString& Code)
{
    Code = TEXT("INVALID_ARGUMENT");
    const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
    if (!Payload->TryGetArrayField(TEXT("platforms"), Names) || Names->Num() < 2 || Names->Num() > 24)
    {
        Why = TEXT("platforms takes 2 to 24 actor labels.");
        return false;
    }
    for (const TSharedPtr<FJsonValue>& Each : *Names)
    {
        const FString Label = Each->Type == EJson::Object ? GetJsonStringField(Each->AsObject(), TEXT("actorName")) : Each->AsString();
        AActor* Actor = FindActorByNameInWorldForMcp(&World, Label, true);
        FVector Origin, Extent;
        if (!Actor || (Actor->GetActorBounds(true, Origin, Extent), Extent.IsNearlyZero()))
        {
            Why = Actor ? FString::Printf(TEXT("platform %s has no colliding bounds to stand on."), *Label) : FString::Printf(TEXT("No actor %s in the editor level."), *Label);
            Code = Actor ? TEXT("INVALID_ARGUMENT") : TEXT("ACTOR_NOT_FOUND");
            return false;
        }
        FPlatform P;
        P.Name = Actor->GetActorLabel();
        P.Min = FVector2D(Origin.X - Extent.X, Origin.Y - Extent.Y), P.Max = FVector2D(Origin.X + Extent.X, Origin.Y + Extent.Y), P.Top = Origin.Z + Extent.Z;
        Out.Platforms.Add(P);
    }
    Out.Start = Payload->HasField(TEXT("start")) ? PlatformOf(Out, Payload->TryGetField(TEXT("start")), TEXT("start"), Why) : 0;
    Out.Goal = Payload->HasField(TEXT("goal")) ? PlatformOf(Out, Payload->TryGetField(TEXT("goal")), TEXT("goal"), Why) : Out.Platforms.Num() - 1;
    if (Out.Start < 0 || Out.Goal < 0 || Out.Start == Out.Goal)
    {
        Why = Why.IsEmpty() ? TEXT("start and goal must be two different platforms.") : Why;
        return false;
    }
    const TSharedPtr<FJsonObject>* Character = nullptr;
    if (!ReadBody(World, Payload->TryGetObjectField(TEXT("character"), Character) ? *Character : nullptr, Out.Body, Why))
    {
        return false;
    }
    Out.Horizon = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("horizon"), 20.0)), 2, 60);
    Out.CrateCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("crateCm"), 80.0), 30.0, 300.0);
    Out.ToleranceCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("toleranceCm"), 2.0), 0.0, 50.0);
    Out.TakeoffCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("takeoffToleranceCm"), 5.0), 1.0, 1000.0);
    Out.MinOverlapCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("minOverlapCm"), 30.0), 5.0, 500.0);
    Out.BudgetSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("budgetSeconds"), 20.0), 1.0, 120.0);
    for (const TSharedPtr<FJsonObject>& Row : Rows(Payload, TEXT("crates")))
    {
        const FCrate C{GetJsonStringField(Row, TEXT("name"), FString::Printf(TEXT("Crate%d"), Out.Crates.Num() + 1)), PlatformOf(Out, Row->TryGetField(TEXT("platform")), TEXT("crates"), Why)};
        if (C.Platform < 0) return false;
        Out.Crates.Add(C);
    }
    for (const TSharedPtr<FJsonObject>& Row : Rows(Payload, TEXT("plates")))
    {
        const FPlate Q{GetJsonStringField(Row, TEXT("name"), FString::Printf(TEXT("Plate%d"), Out.Plates.Num() + 1)), PlatformOf(Out, Row->TryGetField(TEXT("platform")), TEXT("plates"), Why)};
        if (Q.Platform < 0) return false;
        Out.Plates.Add(Q);
    }
    for (const TSharedPtr<FJsonObject>& Row : Rows(Payload, TEXT("gates")))
    {
        FGate G;
        G.Name = GetJsonStringField(Row, TEXT("name"), FString::Printf(TEXT("Gate%d"), Out.Gates.Num() + 1));
        if (!Between(Out, Row, TEXT("gates"), G.A, G.B, Why)) return false;
        if (GapOf(Out.Platforms[G.A], Out.Platforms[G.B]).Facing <= 0.0)
        {
            // a gate's wall stands across the span two edges share: corner to corner, or one over the other, there is none
            Why = FString::Printf(TEXT("gate %s: %s and %s do not face each other along an edge, so no wall can stand between them."), *G.Name,
                                  *Out.Platforms[G.A].Name, *Out.Platforms[G.B].Name);
            return false;
        }
        // the wall spans both platforms' whole edges and a capsule beyond, or a hop gets around its end: it may come near
        // no other platform, whose walks and shoves it would block
        const int32 Third = WallMeets(Out, G.A, G.B);
        if (Third >= 0)
        {
            Why = FString::Printf(TEXT("gate %s: its wall must span the whole facing edges of %s and %s and a capsule beyond, so no hop gets around it, and it would stand on "
                                       "or within a capsule of %s, blocking that platform's moves too: gate another pair, or move %s clear of that edge."),
                                  *G.Name, *Out.Platforms[G.A].Name, *Out.Platforms[G.B].Name, *Out.Platforms[Third].Name, *Out.Platforms[Third].Name);
            return false;
        }
        const TArray<TSharedPtr<FJsonValue>>* Plates = nullptr;
        for (const TSharedPtr<FJsonValue>& Q : Row->TryGetArrayField(TEXT("plates"), Plates) ? *Plates : TArray<TSharedPtr<FJsonValue>>())
        {
            G.Plates.Add(PlateNamed(Out, Q->AsString()));
        }
        if (G.Plates.Num() == 0 || G.Plates.Contains(INDEX_NONE))
        {
            Why = FString::Printf(TEXT("gate %s: plates takes the names of one or more plates."), *G.Name);
            return false;
        }
        Out.Gates.Add(G);
    }
    for (const TSharedPtr<FJsonObject>& Row : Rows(Payload, TEXT("bridges")))
    {
        FBridge R;
        R.Name = GetJsonStringField(Row, TEXT("name"), FString::Printf(TEXT("Bridge%d"), Out.Bridges.Num() + 1));
        R.Plate = PlateNamed(Out, GetJsonStringField(Row, TEXT("plate")));
        R.Length = GetJsonNumberField(Row, TEXT("lengthCm"), 0.0);
        if (!Between(Out, Row, TEXT("bridges"), R.A, R.B, Why)) return false;
        if (R.Plate < 0)
        {
            Why = FString::Printf(TEXT("bridge %s: plate takes the name of a plate."), *R.Name);
            return false;
        }
        Out.Bridges.Add(R);
    }
    const TSharedPtr<FJsonObject>* Gen = nullptr;
    bGenerate = Payload->TryGetObjectField(TEXT("generate"), Gen);
    if (bGenerate)
    {
        const TSharedPtr<FJsonObject>& G = *Gen;
        Ask.Crates = FMath::Clamp(static_cast<int32>(GetJsonNumberField(G, TEXT("crates"), 1.0)), 0, 6);
        Ask.Plates = FMath::Clamp(static_cast<int32>(GetJsonNumberField(G, TEXT("plates"), 1.0)), 0, 8);
        Ask.Gates = FMath::Clamp(static_cast<int32>(GetJsonNumberField(G, TEXT("gates"), 1.0)), 0, 6);
        Ask.Bridges = FMath::Clamp(static_cast<int32>(GetJsonNumberField(G, TEXT("bridges"), 0.0)), 0, 4);
        const double Seed = GetJsonNumberField(G, TEXT("seed"), 1.0);
        if (Seed < 0.0 || Seed > MAX_int32 || Seed != FMath::FloorToDouble(Seed))
        {
            Why = TEXT("generate.seed takes a whole number from 0.");
            return false;
        }
        Ask.Seed = static_cast<int32>(Seed);
        if (Out.Crates.Num() + Out.Plates.Num() + Out.Gates.Num() + Out.Bridges.Num() > 0)
        {
            Why = TEXT("generate places every element itself: give it counts, or give the elements without it.");
            return false;
        }
    }
    return true;
}
} // namespace McpPuzzle
