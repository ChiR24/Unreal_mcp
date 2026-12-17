// Copyright (c) 2025 EngineWire Contributors
//
// The probe character a puzzle's kept Play test replays the plan with (McpPuzzleDirector.h): one per director
// Blueprint, next to it (<director>_Probe), a child of the body's class whose movement in the air is the model's. Like
// the director it is claimed before anything is written: a probe already placed in a level, or used by any asset but
// its own director's Blueprint, is not changed. It is written only where it differs from what the compile needs, and
// what it was is kept, so a step of the compile that fails after it can put it back.

#include "Puzzle/McpPuzzleDirector.h"

#include "McpPhysicsDirector.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperationsAssetSave.h"

namespace McpPuzzle
{
namespace
{
constexpr const TCHAR* ProbeRole = TEXT("puzzle probe");

ACharacter* ProbeDefaults(const UBlueprint& Blueprint)
{
    ACharacter* Defaults = Blueprint.GeneratedClass ? Cast<ACharacter>(Blueprint.GeneratedClass->GetDefaultObject()) : nullptr;
    return Defaults && Defaults->GetCharacterMovement() && Defaults->GetCapsuleComponent() ? Defaults : nullptr;
}

/** The probe's tuning, in one order: gravity scale, run speed, acceleration, air control, its boost threshold, falling
 *  braking, falling friction, separate braking friction, braking friction factor, moving with no controller, capsule
 *  radius and half height, and auto possession. */
TArray<double> ProbeTuneOf(const ACharacter& Defaults)
{
    const UCharacterMovementComponent& Move = *Defaults.GetCharacterMovement();
    const UCapsuleComponent& Capsule = *Defaults.GetCapsuleComponent();
    return {Move.GravityScale, Move.MaxWalkSpeed, Move.MaxAcceleration, Move.AirControl, Move.AirControlBoostVelocityThreshold, Move.BrakingDecelerationFalling,
            Move.FallingLateralFriction, Move.bUseSeparateBrakingFriction ? 1.0 : 0.0, Move.BrakingFrictionFactor, Move.bRunPhysicsWithNoController ? 1.0 : 0.0,
            Capsule.GetUnscaledCapsuleRadius(), Capsule.GetUnscaledCapsuleHalfHeight(), static_cast<double>(static_cast<uint8>(Defaults.AutoPossessAI))};
}

/** One body of the box, flying as the model does: the heaviest gravity and the slowest run, the air control proven with,
 *  and the falling braking as one friction (factor 1) and one deceleration; it moves with no controller and is
 *  possessed by none. Each value as the engine keeps it (a float; the capsule's half height at least its radius). */
TArray<double> ProbeTuneFor(const FBody& Body, const UWorld& World)
{
    auto Kept = [](double Value) { return static_cast<double>(static_cast<float>(Value)); };
    return {Kept(Body.Gravity.Hi / FMath::Max(1.0, FMath::Abs(static_cast<double>(World.GetGravityZ())))), Kept(Body.Speed.Lo), Kept(Body.Accel.Lo), Kept(Body.AirControl),
            Kept(Body.BoostBelow), Kept(Body.AirBrake), Kept(Body.AirFriction), 0.0, 1.0, 1.0, Kept(Body.Radius), Kept(FMath::Max(Body.HalfHeight, Body.Radius)),
            static_cast<double>(static_cast<uint8>(EAutoPossessAI::Disabled))};
}

void ProbeTune(ACharacter& Defaults, const TArray<double>& Tune)
{
    UCharacterMovementComponent& Move = *Defaults.GetCharacterMovement();
    UCapsuleComponent& Capsule = *Defaults.GetCapsuleComponent();
    Defaults.Modify(), Move.Modify(), Capsule.Modify();
    Move.GravityScale = static_cast<float>(Tune[0]), Move.MaxWalkSpeed = static_cast<float>(Tune[1]), Move.MaxAcceleration = static_cast<float>(Tune[2]);
    Move.AirControl = static_cast<float>(Tune[3]), Move.AirControlBoostVelocityThreshold = static_cast<float>(Tune[4]);
    Move.BrakingDecelerationFalling = static_cast<float>(Tune[5]), Move.FallingLateralFriction = static_cast<float>(Tune[6]);
    Move.bUseSeparateBrakingFriction = Tune[7] != 0.0, Move.BrakingFrictionFactor = static_cast<float>(Tune[8]);
    Move.bRunPhysicsWithNoController = Tune[9] != 0.0;
    Capsule.InitCapsuleSize(static_cast<float>(Tune[10]), static_cast<float>(Tune[11]));
    Defaults.AutoPossessAI = static_cast<EAutoPossessAI>(static_cast<uint8>(Tune[12]));
}

/** Reparented as the editor's Reparent does it. */
void ProbeReparent(UBlueprint& Blueprint, UClass* Parent)
{
    Blueprint.Modify();
    Blueprint.ParentClass = Parent;
    FBlueprintEditorUtils::RefreshAllNodes(&Blueprint);
    FKismetEditorUtilities::CompileBlueprint(&Blueprint);
}

/** False with Why and Code BLUEPRINT_IN_USE when an asset other than Director's Blueprint, and other than a level (which
 *  Claim judges), uses the probe's class: writing it would change that asset's probe too. */
bool ProbeOnlyFor(const FString& Probe, const FString& Director, FString& Why, FString& Code)
{
    TArray<FAssetIdentifier> Refs;
    FAssetRegistryModule::GetRegistry().GetReferencers(FAssetIdentifier(FName(*Probe)), Refs, UE::AssetRegistry::EDependencyCategory::Package);
    TArray<FString> Named;
    int32 Hidden = 0;
    for (const FAssetIdentifier& Ref : Refs)
    {
        const FString Package = Ref.PackageName.ToString();
        FString File;
        const bool bLevel = Package.Contains(TEXT("/__ExternalActors__/")) || (FPackageName::DoesPackageExist(Package, &File) && File.EndsWith(FPackageName::GetMapPackageExtension()));
        if (Package.IsEmpty() || Package == Probe || Package == Director || bLevel)
        {
            continue;
        }
        if (McpCapabilityPrincipal::ActiveRequestPermitsPath(Package))
        {
            Named.Add(Package);
        }
        else
        {
            ++Hidden;
        }
    }
    if (Named.IsEmpty() && Hidden == 0)
    {
        return true;
    }
    FString Users = FString::Join(Named, TEXT(", "));
    Users += Hidden > 0 ? FString::Printf(TEXT("%s%d more outside the paths this caller may see"), Named.IsEmpty() ? TEXT("") : TEXT(", and "), Hidden) : FString();
    Why = FString::Printf(TEXT("%s, the probe of the puzzle director %s, is also used by %s, so this compile would change it there too: give the puzzle director "
                               "another Blueprint (blueprintPath)."),
                          *Probe, *Director, *Users);
    Code = TEXT("BLUEPRINT_IN_USE");
    return false;
}
} // namespace

bool CheckProbe(const FSpec& Spec, UWorld& World, const FString& DirectorPath, FAssets& Out, FString& Why, FString& Code)
{
    const FString Director = FPackageName::ObjectPathToPackageName(DirectorPath);
    Out.Probe = Director + TEXT("_Probe");
    UObject* Found = nullptr;
    if (!PuzzleAssetSlot(Out.Probe, *UBlueprint::StaticClass(), TEXT("give blueprintPath another path, or actorName another name"), Found, Why, Code))
    {
        return false;
    }
    Out.ProbeFound = Cast<UBlueprint>(Found);
    const UClass* Own = Out.ProbeFound ? Out.ProbeFound->GeneratedClass.Get() : nullptr;
    if (Out.ProbeFound && !(Own && Own->IsChildOf(ACharacter::StaticClass()) && ProbeDefaults(*Out.ProbeFound)))
    {
        Why = FString::Printf(TEXT("%s is not a character Blueprint, where the puzzle keeps its director's probe: give blueprintPath another path, or actorName another name."),
                              *Out.Probe);
        Code = TEXT("ASSET_TYPE_MISMATCH");
        return false;
    }
    if (Out.ProbeFound && (!McpPhysicsDirector::Claim(*Out.ProbeFound, World, [](const AActor&) { return false; }, ProbeRole, Why, Code) ||
                           !ProbeOnlyFor(Out.Probe, Director, Why, Code)))
    {
        return false;
    }
    Out.ProbeParent = Spec.Body.ClassPath.IsEmpty() ? ACharacter::StaticClass() : ResolveClassByName(Spec.Body.ClassPath);
    if (!Out.ProbeParent || (Own && Out.ProbeParent->IsChildOf(Own)))
    {
        Why = Out.ProbeParent ? FString::Printf(TEXT("character.classPath %s is the puzzle's own probe, or derives from it."), *Spec.Body.ClassPath)
                              : FString::Printf(TEXT("character.classPath %s no longer loads."), *Spec.Body.ClassPath);
        Code = Out.ProbeParent ? TEXT("INVALID_ARGUMENT") : TEXT("PROBE_FAILED");
        return false;
    }
    return true;
}

UClass* MakeProbe(const FSpec& Spec, UWorld& World, const FAssets& Assets, FProbeBefore& Before, TArray<FString>& Saved, FString& Why, FString& Code)
{
    UBlueprint* Blueprint = Assets.ProbeFound;
    const TArray<double> Wanted = ProbeTuneFor(Spec.Body, World);
    if (Blueprint && Blueprint->ParentClass == Assets.ProbeParent && ProbeTuneOf(*ProbeDefaults(*Blueprint)) == Wanted)
    {
        return Blueprint->GeneratedClass;
    }
    if (!Blueprint)
    {
        UPackage* Package = McpCreatePackageForNewAsset(Assets.Probe, Why, Code);
        Blueprint = Package ? McpNewBlueprint(Package, *FPackageName::GetShortName(Assets.Probe), Assets.ProbeParent) : nullptr;
        if (!Blueprint)
        {
            Why = Why.IsEmpty() ? FString::Printf(TEXT("No probe character Blueprint could be made at %s."), *Assets.Probe) : Why;
            Code = Code.IsEmpty() ? TEXT("PROBE_FAILED") : Code;
            return nullptr;
        }
        FAssetRegistryModule::AssetCreated(Blueprint);
    }
    else
    {
        // what it was, for a later failure to put back
        Before.Blueprint = Blueprint, Before.Parent = Blueprint->ParentClass.Get(), Before.Tune = ProbeTuneOf(*ProbeDefaults(*Blueprint));
        if (Blueprint->ParentClass != Assets.ProbeParent)
        {
            ProbeReparent(*Blueprint, Assets.ProbeParent);
        }
    }
    ACharacter* Defaults = ProbeDefaults(*Blueprint);
    if (!Defaults)
    {
        Why = FString::Printf(TEXT("%s is not a probe character Blueprint."), *Assets.Probe), Code = TEXT("PROBE_FAILED");
        return nullptr;
    }
    ProbeTune(*Defaults, Wanted);
    Blueprint->MarkPackageDirty();
    if (!McpSafeOperations::McpSafeAssetSave(Blueprint))
    {
        Why = FString::Printf(TEXT("The probe character Blueprint %s could not be saved."), *Assets.Probe), Code = TEXT("SAVE_FAILED");
        return nullptr;
    }
    Saved.Add(Assets.Probe);
    return Blueprint->GeneratedClass;
}

FString FProbeBefore::PutBack()
{
    UBlueprint* Probe = Blueprint.Get();
    UClass* Was = Parent.Get();
    if (!Probe || !Was || Tune.Num() == 0)
    {
        return FString();
    }
    if (Probe->ParentClass != Was)
    {
        ProbeReparent(*Probe, Was);
    }
    ACharacter* Defaults = ProbeDefaults(*Probe);
    if (Defaults)
    {
        ProbeTune(*Defaults, Tune);
        Probe->MarkPackageDirty();
    }
    const bool bBack = Defaults && McpSafeOperations::McpSafeAssetSave(Probe);
    Tune.Reset();
    return bBack ? FString::Printf(TEXT(" %s was put back as it was."), *Probe->GetPathName())
                 : FString::Printf(TEXT(" %s could not be put back: it holds this compile's body."), *Probe->GetPathName());
}
} // namespace McpPuzzle
