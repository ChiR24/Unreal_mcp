// Copyright (c) 2025 EngineWire Contributors
//
// The puzzle placed in the level (McpPuzzleDirector.h): crates (simulating cubes tagged for the plates to find),
// plates (thin pads on their platform's spots), gates (walls standing in their pair's passage) and bridges (a plank
// held upright at A's edge, hinged there by a physics constraint whose one free axis is level and across the gap, so
// once it simulates it falls toward B and comes to rest as BridgeOf proved). Each kind wears a plain colour made
// through the material tools. A rebuild first removes what the last build with the same prefix placed.

#include "Puzzle/McpPuzzleDirector.h"

#include "McpPhysicsLook.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Materials/Material.h"
#include "Misc/PackageName.h"
#include "PhysicsEngine/PhysicsConstraintActor.h"
#include "PhysicsEngine/PhysicsConstraintComponent.h"
#include "Safety/McpSafeOperationsAssetSave.h"

namespace McpPuzzle
{
namespace
{
constexpr double PlateCm = 10.0, GateCm = 400.0;

template <typename TAsset> TAsset* PuzzleLoad(const FString& Path) { return LoadObject<TAsset>(nullptr, *(Path + TEXT(".") + FPackageName::GetShortName(Path)), nullptr, LOAD_NoWarn | LOAD_Quiet); }

UMaterial* PuzzleMaterial(UEngineWireSubsystem& Bridge, const FString& RequestId, const FString& Folder, const TCHAR* Kind, const FVector& Colour, FString& Why, FString& Code)
{
    const FString Name = FString::Printf(TEXT("M_Puzzle_%s"), Kind), Path = Folder / Name;
    if (UMaterial* Made = PuzzleLoad<UMaterial>(Path))
    {
        return Made;
    }
    const TSharedPtr<FJsonObject> Create = MakeShared<FJsonObject>();
    Create->SetStringField(TEXT("subAction"), TEXT("create_material")), Create->SetStringField(TEXT("name"), Name), Create->SetStringField(TEXT("path"), Folder);
    Create->SetBoolField(TEXT("save"), true);
    const TSharedPtr<FJsonObject> Build = MakeShared<FJsonObject>();
    Build->SetStringField(TEXT("subAction"), TEXT("build_material_graph")), Build->SetStringField(TEXT("materialPath"), Path), Build->SetBoolField(TEXT("save"), true);
    Build->SetArrayField(TEXT("operations"), {McpPhysicsLook::Colour(TEXT("tint"), TEXT("Tint"), Colour), McpPhysicsLook::Scalar(TEXT("rough"), TEXT("Roughness"), 0.8),
                                              McpPhysicsLook::Link(TEXT("$tint.RGB"), TEXT("Main.BaseColor")), McpPhysicsLook::Link(TEXT("$rough"), TEXT("Main.Roughness"))});
    const bool bOk = McpPhysicsLook::Run(Bridge, RequestId + TEXT("#puzzle_") + Kind, Create, TEXT("PUZZLE_LOOK_FAILED"), Why, Code) &&
                     McpPhysicsLook::Run(Bridge, RequestId + TEXT("#puzzle_graph_") + Kind, Build, TEXT("PUZZLE_LOOK_FAILED"), Why, Code);
    return bOk ? PuzzleLoad<UMaterial>(Path) : nullptr;
}

AStaticMeshActor* Block(UWorld& World, const FString& Label, const FVector& At, const FRotator& Turn, const FVector& SizeCm, UMaterial* Material, bool bMovable)
{
    AStaticMeshActor* Actor = SpawnActorInEditorWorld<AStaticMeshActor>(AStaticMeshActor::StaticClass(), At, Turn, Label);
    UStaticMeshComponent* Mesh = Actor ? Actor->GetStaticMeshComponent() : nullptr;
    if (!Mesh)
    {
        return nullptr;
    }
    Mesh->SetMobility(bMovable ? EComponentMobility::Movable : EComponentMobility::Static);
    Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    Mesh->SetMaterial(0, Material);
    Actor->SetActorScale3D(SizeCm / 100.0);
    Actor->Tags.AddUnique(FName(Tag));
    return Actor;
}

FVector2D Across(const FPlatform& P) { return (P.Max - P.Min).X >= (P.Max - P.Min).Y ? FVector2D(0.0, 1.0) : FVector2D(1.0, 0.0); }
} // namespace

FVector CratePoint(const FSpec& Spec, int32 Crate, int32 Location, bool bPlate)
{
    if (bPlate)
    {
        const FPlate& Q = Spec.Plates[Location];
        return SlotPoint(Spec, Q.Platform, SlotOf(Spec, Location)) + FVector(0.0, 0.0, PlateCm + 0.5 * Spec.CrateCm + 1.0);
    }
    // each crate its own place on a platform's free spot, side by side across it
    const FPlatform& P = Spec.Platforms[Location];
    const FVector2D Side = Across(P);
    const double Room = 0.5 * FVector2D::DotProduct(P.Max - P.Min, Side) - 0.5 * Spec.CrateCm - 5.0;
    const double Shift = FMath::Clamp((Crate - 0.5 * (Spec.Crates.Num() - 1)) * (Spec.CrateCm + 20.0), -FMath::Max(0.0, Room), FMath::Max(0.0, Room));
    return SlotPoint(Spec, Location, 0) + FVector(Side.X * Shift, Side.Y * Shift, 0.5 * Spec.CrateCm + 1.0);
}

UClass* ProbeClass(const FSpec& Spec, UWorld& World, const FString& Folder, FString& Why, FString& Code)
{
    UClass* Parent = Spec.Body.ClassPath.IsEmpty() ? ACharacter::StaticClass() : LoadClass<ACharacter>(nullptr, *Spec.Body.ClassPath);
    const FString Name = TEXT("BP_PuzzleProbe"), PackagePath = Folder / Name;
    UBlueprint* Blueprint = PuzzleLoad<UBlueprint>(PackagePath);
    Code = TEXT("PROBE_FAILED");
    if (!Blueprint && Parent)
    {
        FString PathCode;
        UPackage* Package = McpCreatePackageForNewAsset(PackagePath, Why, PathCode);
        Blueprint = Package ? McpNewBlueprint(Package, *Name, Parent) : nullptr;
        if (Blueprint)
        {
            FAssetRegistryModule::AssetCreated(Blueprint);
        }
    }
    ACharacter* Defaults = Blueprint && Blueprint->GeneratedClass ? Cast<ACharacter>(Blueprint->GeneratedClass->GetDefaultObject()) : nullptr;
    if (!Defaults || !Defaults->GetCharacterMovement())
    {
        Why = Why.IsEmpty() ? FString::Printf(TEXT("%s is not a probe character Blueprint."), *PackagePath) : Why;
        return nullptr;
    }
    // the heaviest body of the box, so the probe tests the jump where it is hardest; it moves with no controller
    Defaults->Modify();
    UCharacterMovementComponent* Move = Defaults->GetCharacterMovement();
    Move->GravityScale = static_cast<float>(Spec.Body.Gravity.Hi / FMath::Max(1.0, FMath::Abs(World.GetGravityZ())));
    Move->bRunPhysicsWithNoController = true;
    Defaults->GetCapsuleComponent()->InitCapsuleSize(static_cast<float>(Spec.Body.Radius), static_cast<float>(Spec.Body.HalfHeight));
    Defaults->AutoPossessAI = EAutoPossessAI::Disabled;
    Blueprint->MarkPackageDirty();
    if (!McpSafeOperations::McpSafeAssetSave(Blueprint))
    {
        Why = FString::Printf(TEXT("%s could not be saved."), *PackagePath), Code = TEXT("SAVE_FAILED");
        return nullptr;
    }
    return Blueprint->GeneratedClass;
}

bool BuildLevel(UEngineWireSubsystem& Bridge, const FString& RequestId, UWorld& World, const FSpec& Spec, const FMoves& M, const FString& Prefix, const FString& Folder,
                FBuilt& Out, FString& Why, FString& Code)
{
    // the last build's elements
    TArray<AActor*> Old;
    for (TActorIterator<AActor> It(&World); It; ++It)
    {
        if (It->Tags.Contains(FName(Tag)) && It->GetActorLabel().StartsWith(Prefix + TEXT("_")))
        {
            Old.Add(*It);
        }
    }
    for (AActor* Actor : Old)
    {
        World.EditorDestroyActor(Actor, true);
    }
    UMaterial* Wood = PuzzleMaterial(Bridge, RequestId, Folder, TEXT("Crate"), FVector(0.42, 0.25, 0.1), Why, Code);
    UMaterial* Pad = Wood ? PuzzleMaterial(Bridge, RequestId, Folder, TEXT("Plate"), FVector(0.9, 0.7, 0.05), Why, Code) : nullptr;
    UMaterial* Wall = Pad ? PuzzleMaterial(Bridge, RequestId, Folder, TEXT("Gate"), FVector(0.7, 0.08, 0.06), Why, Code) : nullptr;
    UMaterial* Plank = Wall ? PuzzleMaterial(Bridge, RequestId, Folder, TEXT("Bridge"), FVector(0.55, 0.4, 0.22), Why, Code) : nullptr;
    if (!Plank)
    {
        return false;
    }
    auto Failed = [&Why, &Code](const FString& What) { Why = FString::Printf(TEXT("%s could not be placed in the level."), *What), Code = TEXT("SPAWN_FAILED"); return false; };
    const double Pad2 = Spec.CrateCm + 30.0;
    for (int32 C = 0; C < Spec.Crates.Num(); ++C)
    {
        const FVector At = CratePoint(Spec, C, Spec.Crates[C].Platform, false);
        AStaticMeshActor* Crate = Block(World, Prefix + TEXT("_") + Spec.Crates[C].Name, At, FRotator::ZeroRotator, FVector(Spec.CrateCm), Wood, true);
        if (!Crate) return Failed(Spec.Crates[C].Name);
        Crate->Tags.AddUnique(FName(CrateTag));
        Crate->GetStaticMeshComponent()->SetSimulatePhysics(true);
        Crate->GetStaticMeshComponent()->SetMassOverrideInKg(NAME_None, 40.0f, true);
        Out.Crates.Add(Crate), Out.CrateStart.Add(At);
    }
    for (int32 Q = 0; Q < Spec.Plates.Num(); ++Q)
    {
        const FVector Top = SlotPoint(Spec, Spec.Plates[Q].Platform, SlotOf(Spec, Q));
        AStaticMeshActor* Plate = Block(World, Prefix + TEXT("_") + Spec.Plates[Q].Name, Top + FVector(0.0, 0.0, 0.5 * PlateCm), FRotator::ZeroRotator, FVector(Pad2, Pad2, PlateCm), Pad, false);
        if (!Plate) return Failed(Spec.Plates[Q].Name);
        Out.Plates.Add(Plate), Out.Data.PlateTop.Add(Top + FVector(0.0, 0.0, PlateCm));
    }
    Out.Data.PlateHalf = 0.5 * Pad2, Out.Data.CrateHalf = 0.5 * Spec.CrateCm;
    for (const FGate& G : Spec.Gates)
    {
        // the wall the planner knows (GateWall), standing from the lower top
        FVector2D Mid, Dir, WallSize;
        GateWall(Spec, M, G.A, G.B, Mid, Dir, WallSize);
        const double Base = FMath::Min(Spec.Platforms[G.A].Top, Spec.Platforms[G.B].Top);
        const FVector At(Mid.X, Mid.Y, Base + 0.5 * GateCm);
        const FRotator Turn(0.0, FMath::RadiansToDegrees(FMath::Atan2(Dir.Y, Dir.X)), 0.0);
        const FVector Size(WallSize.X, WallSize.Y, GateCm);
        AStaticMeshActor* Gate = Block(World, Prefix + TEXT("_") + G.Name, At, Turn, Size, Wall, true);
        if (!Gate) return Failed(G.Name);
        Out.Gates.Add(Gate), Out.Data.GateClosed.Add(At), Out.Data.GateDrop.Add(GateCm + 20.0), Out.Data.GatePlates.Add(G.Plates);
    }
    for (const FBridge& R : Spec.Bridges)
    {
        const FBridgeFit Fit = BridgeOf(Spec, R.A, R.B, R.Length);
        Out.Fits.Add(Fit);
        // upright, leaning a little toward B, its lower face through the hinge
        const FRotator Up(85.0, Fit.YawDeg, 0.0);
        const FVector Centre = Fit.Hinge + Up.RotateVector(FVector(0.5 * Fit.Length, 0.0, 0.5 * Spec.PlankCm));
        AStaticMeshActor* Board = Block(World, Prefix + TEXT("_") + R.Name, Centre, Up, FVector(Fit.Length, Spec.PlankWidthCm, Spec.PlankCm), Plank, true);
        if (!Board) return Failed(R.Name);
        Board->GetStaticMeshComponent()->SetMassOverrideInKg(NAME_None, 30.0f, true);
        APhysicsConstraintActor* Hinge = SpawnActorInEditorWorld<APhysicsConstraintActor>(APhysicsConstraintActor::StaticClass(), Fit.Hinge, FRotator(0.0, Fit.YawDeg, 0.0),
                                                                                           Prefix + TEXT("_") + R.Name + TEXT("_Hinge"));
        UPhysicsConstraintComponent* Joint = Hinge ? Hinge->GetConstraintComp() : nullptr;
        if (!Joint) return Failed(R.Name + TEXT(" hinge"));
        Hinge->Tags.AddUnique(FName(Tag));
        Joint->ConstraintActor1 = Board;
        Joint->SetAngularSwing1Limit(EAngularConstraintMotion::ACM_Locked, 0.0f);
        Joint->SetAngularTwistLimit(EAngularConstraintMotion::ACM_Locked, 0.0f);
        Joint->SetAngularSwing2Limit(EAngularConstraintMotion::ACM_Free, 0.0f);
        Joint->SetLinearXLimit(ELinearConstraintMotion::LCM_Locked, 0.0f);
        Joint->SetLinearYLimit(ELinearConstraintMotion::LCM_Locked, 0.0f);
        Joint->SetLinearZLimit(ELinearConstraintMotion::LCM_Locked, 0.0f);
        Out.Planks.Add(Board), Out.PlankBodies.Add(Board->GetStaticMeshComponent()), Out.Data.BridgePlate.Add(R.Plate);
    }
    return true;
}

void ReplayOf(const FSpec& Spec, const FMoves& M, const FPlan& Plan, const FBuilt& Built, double StepSeconds, double WorldG, FDirectorData& Data, TArray<FVector>& Parks)
{
    // a plank, a uniform rod hinged at one end, falls from its upright lean to rest: theta'' = -(3 g / 2 L) cos(theta)
    auto Fall = [WorldG](const FBridgeFit& Fit) {
        double Theta = FMath::DegreesToRadians(85.0), Rate = 0.0, T = 0.0;
        const double Rest = FMath::DegreesToRadians(Fit.PitchDeg.Hi), K = 1.5 * WorldG / FMath::Max(1.0, Fit.Length);
        for (; Theta > Rest && T < 30.0; T += 1e-3)
        {
            Rate -= K * FMath::Cos(Theta) * 1e-3, Theta += Rate * 1e-3;
        }
        return T;
    };
    TSet<int32> Dropped;
    TArray<FVector> Crate = Built.CrateStart;
    int32 Probes = 0;
    double Highest = -HUGE_VAL;
    for (const FPlatform& P : Spec.Platforms)
    {
        Highest = FMath::Max(Highest, P.Top);
    }
    const FPlatform& First = Spec.Platforms[0];
    for (int32 K = 0; K < Plan.Steps.Num(); ++K)
    {
        const FAction& A = Plan.Steps[K];
        FReplayStep S;
        S.At = 1.0 + K * StepSeconds;
        if (A.Kind == FAction::Shove && Crate.IsValidIndex(A.Crate))
        {
            S.bMovesCrate = true, S.CrateFrom = Crate[A.Crate], S.CrateTo = CratePoint(Spec, A.Crate, A.To, A.bToPlate);
            Crate[A.Crate] = S.CrateTo;
            for (int32 R = 0; A.bToPlate && R < Spec.Bridges.Num(); ++R)
            {
                if (Spec.Bridges[R].Plate == A.To && !Dropped.Contains(R) && Built.Fits.IsValidIndex(R))
                {
                    Dropped.Add(R);
                    Data.SettleAt = FMath::Max(Data.SettleAt, S.At + Fall(Built.Fits[R]));
                }
            }
        }
        else if (A.Kind == FAction::Jump || A.Kind == FAction::Step)
        {
            const FGap& G = M.G(A.From, A.To);
            const bool bStep = A.Kind == FAction::Step;
            const FJump& J = bStep ? M.Step[A.From * M.N + A.To] : M.Jump[A.From * M.N + A.To];
            const double Floor = Spec.Platforms[A.From].Top + (bStep ? Spec.CrateCm : 0.0);
            if (bStep && Crate.IsValidIndex(A.Crate))
            {
                const FVector2D Edge = G.From - G.Dir * (0.5 * Spec.CrateCm + 1.0);
                S.bMovesCrate = true, S.CrateFrom = Crate[A.Crate], S.CrateTo = FVector(Edge.X, Edge.Y, Spec.Platforms[A.From].Top + 0.5 * Spec.CrateCm + 1.0);
                Crate[A.Crate] = S.CrateTo;
            }
            const FVector2D Off = G.From - G.Dir * J.BackCm;
            S.bJump = true, S.Probe = Probes++;
            S.Takeoff = FVector(Off.X, Off.Y, Floor + Spec.Body.HalfHeight + 2.0);
            S.Launch = FVector(G.Dir.X * J.LaunchSpeed, G.Dir.Y * J.LaunchSpeed, Spec.Body.Jump.Lo);
            Parks.Add(FVector(First.Min.X + 300.0 * S.Probe, First.Min.Y, Highest + 2000.0));
        }
        Data.Steps.Add(S);
    }
    Data.Probes = Probes;
}
} // namespace McpPuzzle
