// Copyright (c) 2025 EngineWire Contributors
//
// The puzzle placed in the level (McpPuzzleDirector.h): crates (simulating cubes tagged for the plates to find),
// plates (thin pads on their platform's spots), gates (the walls GateWall and GateSpan prove shut their pair, standing
// over every height a body moves at, and sunk below every top while open) and bridges (a plank held upright at A's
// edge, hinged there by a physics constraint whose one free axis is level and across the gap, so once it simulates it
// falls toward B and comes to rest as BridgeOf proved). The layout and the replay of the plan are worked out first,
// from plain data, so every label is known before the level is touched; the placing itself runs inside the compile's
// one undo step.

#include "Puzzle/McpPuzzleDirector.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Materials/MaterialInterface.h"
#include "PhysicsEngine/PhysicsConstraintActor.h"
#include "PhysicsEngine/PhysicsConstraintComponent.h"

namespace McpPuzzle
{
namespace
{
/** A plank, a uniform rod hinged at one end, falling from its upright lean to rest under WorldG: theta'' = -(3 g / 2 L)
 *  cos(theta). The seconds it takes. */
double BuildFallSeconds(const FBridgeFit& Fit, double WorldG)
{
    double Theta = FMath::DegreesToRadians(PlankUprightDeg), Rate = 0.0, T = 0.0;
    const double Rest = FMath::DegreesToRadians(Fit.PitchDeg.Hi), K = 1.5 * WorldG / FMath::Max(1.0, Fit.Length);
    for (; Theta > Rest && T < 30.0; T += 1e-3)
    {
        Rate -= K * FMath::Cos(Theta) * 1e-3, Theta += Rate * 1e-3;
    }
    return T;
}

/** The replay of Plan: each replayed step's time (a jump given its whole flight and half a second to settle, a shove
 *  half a second, or until the plank it drops is at rest), each jump's probe, takeoff, launch and park point. */
void BuildReplay(const FSpec& Spec, const FMoves& M, const FPlan& Plan, double WorldG, FLayout& L)
{
    FDirectorData& Data = L.Data;
    TSet<int32> Dropped;
    TArray<FVector> Crate;
    for (const FBlock& Block : L.Crates)
    {
        Crate.Add(Block.At);
    }
    double Highest = -HUGE_VAL, T = 1.0;
    for (const FPlatform& P : Spec.Platforms)
    {
        Highest = FMath::Max(Highest, P.Top);
    }
    const FPlatform& First = Spec.Platforms[Spec.Start];
    for (const FAction& A : Plan.Steps)
    {
        FReplayStep S;
        S.At = T;
        double Takes = 0.0;
        if (A.Kind == FAction::Shove && Crate.IsValidIndex(A.Crate))
        {
            S.bMovesCrate = true, S.CrateFrom = Crate[A.Crate], S.CrateTo = CratePoint(Spec, A.Crate, A.To, A.bToPlate);
            Crate[A.Crate] = S.CrateTo;
            Takes = 0.5;
            for (int32 R = 0; A.bToPlate && R < Spec.Bridges.Num(); ++R)
            {
                if (Spec.Bridges[R].Plate == A.To && !Dropped.Contains(R))
                {
                    Dropped.Add(R);
                    Takes = FMath::Max(Takes, BuildFallSeconds(L.Fits[R], WorldG) + 0.25);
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
                S.bMovesCrate = true, S.CrateFrom = Crate[A.Crate], S.CrateTo = StepSpot(Spec, M, A.From, A.To);
                Crate[A.Crate] = S.CrateTo;
            }
            // standing as a walking capsule does, a little over its floor (within FloorGapCm)
            const FVector2D Off = G.From - G.Dir * J.BackCm;
            S.bJump = true, S.bHold = !J.bHandsFree, S.Probe = Data.Probes++;
            S.Takeoff = FVector(Off.X, Off.Y, Floor + Spec.Body.HalfHeight + 2.0);
            S.Launch = FVector(G.Dir.X * J.LaunchSpeed, G.Dir.Y * J.LaunchSpeed, Spec.Body.Jump.Lo);
            S.Facing = FVector(G.Dir.X, G.Dir.Y, 0.0);
            S.Park = FVector(First.Min.X + 300.0 * S.Probe, First.Min.Y, Highest + 2000.0);
            L.Parks.Add(S.Park);
            Takes = J.FlightSeconds + 0.5;
        }
        T += Takes;
        Data.Steps.Add(S);
    }
    Data.EndsAt = T;
}

AStaticMeshActor* BuildBlock(UWorld& World, const FBlock& Block, UMaterialInterface* Look, bool bMovable, FName Own)
{
    AStaticMeshActor* Actor = McpSpawnActorInWorld<AStaticMeshActor>(&World, AStaticMeshActor::StaticClass(), Block.At, Block.Turn, Block.Label);
    UStaticMeshComponent* Mesh = Actor ? Actor->GetStaticMeshComponent() : nullptr;
    if (!Mesh)
    {
        return nullptr;
    }
    Mesh->Modify();
    Mesh->SetMobility(bMovable ? EComponentMobility::Movable : EComponentMobility::Static);
    Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    Mesh->SetMaterial(0, Look);
    Actor->SetActorScale3D(Block.Size / 100.0);
    Actor->Tags.AddUnique(FName(Tag));
    Actor->Tags.AddUnique(Own);
    return Actor;
}
} // namespace

TArray<FString> FLayout::Labels() const
{
    TArray<FString> Out = Hinges;
    for (const TArray<FBlock>* Kind : {&Crates, &Plates, &Gates, &Planks})
    {
        for (const FBlock& Block : *Kind)
        {
            Out.Add(Block.Label);
        }
    }
    return Out;
}

FLayout LayoutOf(const FSpec& Spec, const FMoves& M, const FPlan& Plan, const FString& Prefix, double WorldG)
{
    FLayout L;
    auto Label = [&Prefix](const FString& Name) { return Prefix + TEXT("_") + Name; };
    for (int32 C = 0; C < Spec.Crates.Num(); ++C)
    {
        L.Crates.Add(FBlock{Label(Spec.Crates[C].Name), CratePoint(Spec, C, Spec.Crates[C].Platform, false), FRotator::ZeroRotator, FVector(Spec.CrateCm)});
    }
    const double Pad = PadSide(Spec);
    for (int32 Q = 0; Q < Spec.Plates.Num(); ++Q)
    {
        const FVector Top = SlotPoint(Spec, Spec.Plates[Q].Platform, SlotOf(Spec, Q));
        L.Plates.Add(FBlock{Label(Spec.Plates[Q].Name), Top + FVector(0.0, 0.0, 0.5 * PlateCm), FRotator::ZeroRotator, FVector(Pad, Pad, PlateCm)});
        L.Data.PlateTop.Add(Top + FVector(0.0, 0.0, PlateCm));
    }
    L.Data.PlateHalf = 0.5 * Pad, L.Data.CrateHalf = 0.5 * Spec.CrateCm;
    double WallBottom = 0.0, WallTop = 0.0;
    GateSpan(Spec, WallBottom, WallTop);
    for (const FGate& G : Spec.Gates)
    {
        FVector2D Mid, Dir, WallSize;
        GateWall(Spec, G.A, G.B, Mid, Dir, WallSize);
        const FVector At(Mid.X, Mid.Y, 0.5 * (WallBottom + WallTop));
        L.Gates.Add(FBlock{Label(G.Name), At, FRotator(0.0, FMath::RadiansToDegrees(FMath::Atan2(Dir.Y, Dir.X)), 0.0), FVector(WallSize.X, WallSize.Y, WallTop - WallBottom)});
        // open, its top sinks 20 cm below its bottom, so below every platform's top
        L.Data.GateClosed.Add(At), L.Data.GateDrop.Add(WallTop - WallBottom + 20.0), L.Data.GatePlates.Add(G.Plates);
    }
    for (const FBridge& R : Spec.Bridges)
    {
        const FBridgeFit Fit = BridgeOf(Spec, R.A, R.B, R.Length);
        // upright, leaning a little toward B, its lower face through the hinge
        const FRotator Up(PlankUprightDeg, Fit.YawDeg, 0.0);
        const FVector Centre = Fit.Hinge + Up.RotateVector(FVector(0.5 * Fit.Length, 0.0, 0.5 * Spec.PlankCm));
        L.Planks.Add(FBlock{Label(R.Name), Centre, Up, FVector(Fit.Length, Spec.PlankWidthCm, Spec.PlankCm)});
        L.Hinges.Add(Label(R.Name) + TEXT("_Hinge"));
        L.Fits.Add(Fit), L.Data.BridgePlate.Add(R.Plate);
    }
    BuildReplay(Spec, M, Plan, WorldG, L);
    return L;
}

bool PlaceLayout(UWorld& World, const FLayout& L, const TArray<UMaterialInterface*>& Looks, FName Own, FBuilt& Out, FString& Why)
{
    auto Failed = [&Why](const FString& What) { Why = FString::Printf(TEXT("%s could not be placed in the level."), *What); return false; };
    for (const FBlock& Block : L.Crates)
    {
        AStaticMeshActor* Crate = BuildBlock(World, Block, Looks[LookCrate], true, Own);
        if (!Crate) return Failed(Block.Label);
        Crate->Tags.AddUnique(FName(CrateTag));
        Crate->GetStaticMeshComponent()->SetSimulatePhysics(true);
        Crate->GetStaticMeshComponent()->SetMassOverrideInKg(NAME_None, 40.0f, true);
        Out.Crates.Add(Crate);
    }
    for (const FBlock& Block : L.Plates)
    {
        AStaticMeshActor* Plate = BuildBlock(World, Block, Looks[LookPlate], false, Own);
        if (!Plate) return Failed(Block.Label);
        Out.Plates.Add(Plate);
    }
    for (const FBlock& Block : L.Gates)
    {
        AStaticMeshActor* Gate = BuildBlock(World, Block, Looks[LookGate], true, Own);
        if (!Gate) return Failed(Block.Label);
        Out.Gates.Add(Gate);
    }
    for (int32 R = 0; R < L.Planks.Num(); ++R)
    {
        const FBridgeFit& Fit = L.Fits[R];
        AStaticMeshActor* Board = BuildBlock(World, L.Planks[R], Looks[LookBridge], true, Own);
        if (!Board) return Failed(L.Planks[R].Label);
        Board->GetStaticMeshComponent()->SetMassOverrideInKg(NAME_None, 30.0f, true);
        APhysicsConstraintActor* Hinge = McpSpawnActorInWorld<APhysicsConstraintActor>(&World, APhysicsConstraintActor::StaticClass(), Fit.Hinge,
                                                                                         FRotator(0.0, Fit.YawDeg, 0.0), L.Hinges[R]);
        UPhysicsConstraintComponent* Joint = Hinge ? Hinge->GetConstraintComp() : nullptr;
        if (!Joint) return Failed(L.Hinges[R]);
        Hinge->Tags.AddUnique(FName(Tag));
        Hinge->Tags.AddUnique(Own);
        Joint->Modify();
        Joint->ConstraintActor1 = Board;
        Joint->SetAngularSwing1Limit(EAngularConstraintMotion::ACM_Locked, 0.0f);
        Joint->SetAngularTwistLimit(EAngularConstraintMotion::ACM_Locked, 0.0f);
        Joint->SetAngularSwing2Limit(EAngularConstraintMotion::ACM_Free, 0.0f);
        Joint->SetLinearXLimit(ELinearConstraintMotion::LCM_Locked, 0.0f);
        Joint->SetLinearYLimit(ELinearConstraintMotion::LCM_Locked, 0.0f);
        Joint->SetLinearZLimit(ELinearConstraintMotion::LCM_Locked, 0.0f);
        Out.Planks.Add(Board), Out.PlankBodies.Add(Board->GetStaticMeshComponent());
    }
    return true;
}
} // namespace McpPuzzle
