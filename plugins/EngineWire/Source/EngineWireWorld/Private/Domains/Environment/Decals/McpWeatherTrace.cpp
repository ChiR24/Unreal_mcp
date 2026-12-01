// Copyright (c) 2025 EngineWire Contributors
//
// Gamma-ton tracing (McpWeathering.h): particles of an agent shot at the actors asked, the deposits where they land.

#include "Domains/Environment/Decals/McpWeathering.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include MCP_HIT_RESULT_HEADER
#include "Math/RandomStream.h"

namespace McpWeathering
{
namespace
{
struct FShooter
{
    UWorld* World;
    const TSet<const AActor*>& Targets;
    FBins& Bins;
    FCollisionQueryParams Params{SCENE_QUERY_STAT(McpWeathering), true};

    // The first thing the line meets; true with the hit when it is one of the targets.
    bool Land(const FVector& From, const FVector& To, FHitResult& OutHit) const
    {
        return World->LineTraceSingleByChannel(OutHit, From, To, ECC_Visibility, Params) && Targets.Contains(OutHit.GetActor());
    }

    bool Shoot(const FVector& From, const FVector& To, FHitResult& OutHit)
    {
        ++Bins.Shot;
        const bool bHit = World->LineTraceSingleByChannel(OutHit, From, To, ECC_Visibility, Params);
        if (bHit && !Targets.Contains(OutHit.GetActor()))
        {
            ++Bins.Sheltered;
            return false;
        }
        Bins.Landed += bHit ? 1 : 0;
        return bHit;
    }

    // Rain runs down a face it cannot sit on, a cell at a time, back onto the surface each step, leaving a streak; it
    // stops where the face levels out (and stands there) or where the surface ends (and drips off).
    void Flow(FHitResult Hit, int32 Steps)
    {
        for (int32 Step = 0; Step < Steps; ++Step)
        {
            const FVector Down = Downhill(Hit.ImpactNormal);
            if (Down.IsZero())
            {
                // Run onto a level face, it stands there (where it fell on one, its landing already counted).
                Bins.Deposit(Hit.ImpactPoint, Hit.ImpactNormal, Step > 0 ? 1.0 : 0.0, Hit.GetActor());
                return;
            }
            const FVector Next = Hit.ImpactPoint + Down * Bins.CellCm;
            const FVector Normal = Hit.ImpactNormal;
            if (!Land(Next + Normal * 20.0, Next - Normal * 40.0, Hit))
            {
                return;
            }
            Bins.Deposit(Hit.ImpactPoint, Hit.ImpactNormal, 1.0, Hit.GetActor());
        }
    }
};
} // namespace

FBins Trace(UWorld* World, const TArray<AActor*>& Targets, const FTraceSpec& Spec)
{
    FBins Bins;
    Bins.CellCm = FMath::Max(Spec.CellCm, 5.0);
    TSet<const AActor*> Set;
    FBox Bounds(ForceInit);
    for (const AActor* Actor : Targets)
    {
        Set.Add(Actor);
        FVector Origin, Extent;
        Actor->GetActorBounds(false, Origin, Extent);
        Bounds += FBox(Origin - Extent, Origin + Extent);
    }
    if (!Bounds.IsValid)
    {
        return Bins;
    }
    FShooter Shooter{World, Set, Bins};
    FRandomStream Random(Spec.Seed);
    const FVector Size = Bounds.GetSize();
    const double Reach = Size.Size() + 2000.0;
    const FVector Rain = Spec.RainDirection.GetSafeNormal(SMALL_NUMBER, FVector(0.0, 0.0, -1.0));
    for (int32 Index = 0; Index < Spec.Particles; ++Index)
    {
        if (Spec.Deadline > 0.0 && (Index & 63) == 0 && FPlatformTime::Seconds() > Spec.Deadline)
        {
            Bins.bTimedOut = true;
            break;
        }
        const FVector Aim(Random.FRandRange(Bounds.Min.X, Bounds.Max.X), Random.FRandRange(Bounds.Min.Y, Bounds.Max.Y), Random.FRandRange(Bounds.Min.Z, Bounds.Max.Z));
        FHitResult Hit;
        if (Spec.Agent == EAgent::Rain)
        {
            // Along the rain, a little scattered, aimed through the bounds from well above them.
            const FVector Direction = (Rain + 0.05 * Random.GetUnitVector()).GetSafeNormal();
            if (Shooter.Shoot(Aim - Direction * Reach, Aim + Direction * Reach, Hit))
            {
                Bins.Deposit(Hit.ImpactPoint, Hit.ImpactNormal, 1.0, Hit.GetActor());
                Shooter.Flow(Hit, Spec.FlowSteps);
            }
        }
        else if (Spec.Agent == EAgent::Dust)
        {
            // From anywhere in the sky; it stays on what faces up and falls off what does not, to settle below.
            FVector Direction = Random.GetUnitVector();
            Direction.Z = -FMath::Abs(Direction.Z);
            if (!Shooter.Shoot(Aim - Direction * Reach, Aim + Direction * Reach, Hit))
            {
                continue;
            }
            if (Hit.ImpactNormal.Z < 0.3)
            {
                const FVector From = Hit.ImpactPoint + Hit.ImpactNormal * 5.0;
                if (!Shooter.Land(From, From - FVector(0.0, 0.0, Size.Z + 100.0), Hit))
                {
                    continue;
                }
            }
            Bins.Deposit(Hit.ImpactPoint, Hit.ImpactNormal, FMath::Max(0.0, static_cast<double>(Hit.ImpactNormal.Z)), Hit.GetActor());
        }
        else
        {
            // Splash: from the ground round the actors, low and inward, fading over the first metre and a half up.
            const double Ground = Bounds.Min.Z;
            const double Angle = Random.FRandRange(0.0, 2.0 * DOUBLE_PI);
            const FVector Centre = Bounds.GetCenter();
            const double Ring = 0.5 * FVector2D(Size.X, Size.Y).Size() + 200.0;
            const FVector From(Centre.X + Ring * FMath::Cos(Angle), Centre.Y + Ring * FMath::Sin(Angle), Ground + 5.0);
            const FVector To(Aim.X, Aim.Y, Ground + Random.FRandRange(0.0, 150.0));
            if (Shooter.Shoot(From, From + (To - From) * 2.0, Hit))
            {
                Bins.Deposit(Hit.ImpactPoint, Hit.ImpactNormal, FMath::Exp(-(Hit.ImpactPoint.Z - Ground) / 100.0), Hit.GetActor());
            }
        }
    }
    return Bins;
}
} // namespace McpWeathering
