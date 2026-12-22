// Copyright (c) 2025 EngineWire Contributors
//
// compile_weather_surfaces's keepPlayTest (McpWeatherProbe.h), once it is planned (McpWeatherProbePlan.cpp): the probe
// Blueprint written, then the share of flakes each patch should get predicted by the same flight the probe flies (down
// and back up), the probes placed (each reused, replaced or new, as McpPhysicsDirector::PlaceDirector places a
// director), and the Play test's facts. Only probes in levels the caller may see are found or removed.

#include "Weather/McpWeatherProbe.h"

#include "Algo/AnyOf.h"
#include "Async/ParallelFor.h"
#include "CollisionQueryParams.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "McpPhysicsDirector.h"
#include "UObject/Package.h"

namespace McpWeather
{
namespace
{
constexpr int32 PatchGrid = 16, PatchRays = 64;

FRotator PatchRotation(const FVector& Normal) { return FRotationMatrix::MakeFromZ(Normal).Rotator(); }

/** The middle of the patch's Cell (of PatchGrid x PatchGrid) on a patch of half side Half about Pos. */
FVector PatchCell(const FVector& Pos, const FVector& Fwd, const FVector& Right, double Half, int32 Cell)
{
    const double U = ((Cell % PatchGrid) + 0.5) / PatchGrid * 2.0 - 1.0, V = ((Cell / PatchGrid) + 0.5) / PatchGrid * 2.0 - 1.0;
    return Pos + Fwd * (U * Half) + Right * (V * Half);
}

/** The points the patch fit checks, half a cell apart over the whole patch, its edges included: the patch's four
 *  corners first, then every cell's corners, edge middles and middle ((2 PatchGrid + 1)^2 points). */
constexpr int32 FitSide = 2 * PatchGrid + 1;
FVector PatchFitPoint(const FVector& Pos, const FVector& Fwd, const FVector& Right, double Half, int32 Index)
{
    static constexpr int32 Corners[4][2] = {{0, 0}, {FitSide - 1, 0}, {0, FitSide - 1}, {FitSide - 1, FitSide - 1}};
    const int32 I = Index < 4 ? Corners[Index][0] : (Index - 4) % FitSide, J = Index < 4 ? Corners[Index][1] : (Index - 4) / FitSide;
    const double U = double(I) / PatchGrid - 1.0, V = double(J) / PatchGrid - 1.0;
    return Pos + Fwd * (U * Half) + Right * (V * Half);
}

/** Where a flake falling along Dir (pointing up) onto Point starts, as the probe starts it: on the sky plane. */
FVector FlakeStart(const FVector& Point, const FVector& Dir, double SkyZ) { return Point + Dir * ((SkyZ - Point.Z) / FMath::Max(Dir.Z, 0.001)); }

void SetProbeNumber(AActor& Actor, const TCHAR* Name, double Value)
{
    if (const FDoubleProperty* P = CastField<FDoubleProperty>(Actor.GetClass()->FindPropertyByName(Name)))
    {
        P->SetPropertyValue_InContainer(&Actor, Value);
    }
    else if (const FIntProperty* I = CastField<FIntProperty>(Actor.GetClass()->FindPropertyByName(Name)))
    {
        I->SetPropertyValue_InContainer(&Actor, FMath::RoundToInt(Value));
    }
}

void SetProbeVector(AActor& Actor, const TCHAR* Name, const FVector& Value)
{
    const FStructProperty* P = CastField<FStructProperty>(Actor.GetClass()->FindPropertyByName(Name));
    if (P && P->Struct == TBaseStructure<FVector>::Get())
    {
        *P->ContainerPtrToValuePtr<FVector>(&Actor) = Value;
    }
}
} // namespace

bool PatchOnSurface(const UWorld& World, const FField& Field, const FSite& Site, int32 Channel)
{
    const UPrimitiveComponent* Own = Field.Components.IsValidIndex(Site.Component) ? Field.Components[Site.Component] : nullptr;
    const FRotationMatrix Frame(PatchRotation(Site.Normal));
    const FVector Fwd = Frame.GetScaledAxis(EAxis::X), Right = Frame.GetScaledAxis(EAxis::Y);
    const FCollisionQueryParams Params(SCENE_QUERY_STAT(McpWeatherProbeFit), true);
    // the probe aims its flakes anywhere on the patch, edges included, so the fit covers them: a straight edge of the
    // surface that crosses the patch leaves one of its corners off it, and what lies between the points is a cell's
    // quarter, too small to move the share the Play test checks
    for (int32 Index = 0; Own && Index < 4 + FitSide * FitSide; ++Index)
    {
        // each point a flake is aimed at is on the site's own surface: straight below it along the normal, within LandCm
        const FVector Point = PatchFitPoint(Site.Pos, Fwd, Right, ProbeHalfCm(Site), Index);
        FHitResult Hit;
        if (!World.LineTraceSingleByChannel(Hit, Point + Site.Normal * LandCm, Point - Site.Normal * LandCm, static_cast<ECollisionChannel>(Channel), Params)
            || Hit.GetComponent() != Own || FVector::Dist(Hit.Location, Point) >= LandCm)
        {
            return false;
        }
    }
    return Own != nullptr;
}

bool FlightsClear(const FPrecip& Precip, const FField& Field, const FSite& Site, int32 Channel)
{
    const FRotationMatrix Frame(PatchRotation(Site.Normal));
    const FVector Fwd = Frame.GetScaledAxis(EAxis::X), Right = Frame.GetScaledAxis(EAxis::Y);
    const TArray<FVector> Dirs = SkyDirections(Precip, PatchRays);
    for (int32 Corner = 0; Corner < 4 && Field.SkyIgnore.Num() > 0; ++Corner)
    {
        // over the patch by as far as a flake may land off its point, clear of the site's own surface when that is passed too
        const FVector Point = PatchFitPoint(Site.Pos, Fwd, Right, ProbeHalfCm(Site), Corner) + Site.Normal * LandCm;
        for (const FVector& Dir : Dirs)
        {
            const FVector Start = FlakeStart(Point, Dir, Field.SkyZ);
            if (Algo::AnyOf(Field.SkyIgnore, [&](const AActor* Each) { return Meets(*Each, Channel, Start, Point) || Meets(*Each, Channel, Point, Start); }))
            {
                return false;
            }
        }
    }
    return true;
}

void PredictProbe(const UWorld& World, const FPrecip& Precip, double SkyZ, int32 Channel, FProbe& Probe)
{
    const FRotationMatrix Frame(PatchRotation(Probe.Normal));
    const FVector Fwd = Frame.GetScaledAxis(EAxis::X), Right = Frame.GetScaledAxis(EAxis::Y);
    const TArray<FVector> Dirs = SkyDirections(Precip, PatchRays);
    TArray<double> Share;
    Share.SetNumZeroed(PatchGrid * PatchGrid);
    ParallelFor(Share.Num(), [&](int32 Cell) {
        const FVector Point = PatchCell(Probe.Pos, Fwd, Right, Probe.HalfCm, Cell);
        const FCollisionQueryParams Params(SCENE_QUERY_STAT(McpWeatherProbe), true);
        const ECollisionChannel Traced = static_cast<ECollisionChannel>(Channel);
        int32 Landed = 0;
        for (const FVector& Dir : Dirs)
        {
            // down from the sky plane to its point, then back up from where it landed to where it started: a ceiling
            // facing down, passed on its back on the way down, stops it on the way up
            FHitResult Hit;
            const FVector Start = FlakeStart(Point, Dir, SkyZ);
            Landed += World.LineTraceSingleByChannel(Hit, Start, Point - Dir * 5.0, Traced, Params) && FVector::Dist(Hit.Location, Point) < LandCm
                && !World.LineTraceTestByChannel(Hit.Location + Hit.ImpactNormal * SiteLiftCm, Start, Traced, Params) ? 1 : 0;
        }
        Share[Cell] = double(Landed) / Dirs.Num();
    });
    double Mean = 0.0, Var = 0.0;
    for (const double S : Share)
    {
        Mean += S / Share.Num();
    }
    for (const double S : Share)
    {
        Var += FMath::Square(S - Mean) / FMath::Max(1, Share.Num() - 1);
    }
    Probe.Predicted = Mean;
    Probe.SpreadVar = Var / Share.Num() + Mean * (1.0 - Mean) / (Share.Num() * Dirs.Num());
    Probe.bCovered = Mean == 0.0;
}

bool WriteProbes(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, FProbeTest& Test, TArray<FString>& Saved,
                 FString& Why, FString& Code)
{
    if (!Test.bKeep)
    {
        return true;
    }
    Test.Blueprint = McpPhysicsDirector::ActorBlueprint(Test.Path, true, TEXT("weather probe"), Why, Code);
    if (!Test.Blueprint)
    {
        return false;
    }
    // the recipe the probes placed before run, put back when this compile fails after writing it
    Test.Before.Emplace(Test.Blueprint);
    const McpBlueprintBehaviour::FAuthorResult Authored =
        McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Test.Blueprint->GetPathName(), ProbeRecipe(Test.Flakes), Test.Before->Snapshot());
    // Author saves the Blueprint once: applied, or put back as it was after a failure; its report says whether it was
    bool bSaved = false;
    if (Authored.Report.IsValid())
    {
        Authored.Report->TryGetBoolField(TEXT("saved"), bSaved);
    }
    if (bSaved)
    {
        Saved.Add(Test.Blueprint->GetOutermost()->GetName());
    }
    if (!McpPhysicsDirector::AuthoredAndSaved(Authored, *Test.Blueprint, Why, Code))
    {
        // Author takes its own failure back in the open Blueprint, but a replaced recipe is only on disk: put back either way
        Why += Test.Before->PutBack();
        return false;
    }
    return true;
}

bool PlaceProbes(UWorld& World, const FPrecip& Precip, const FSampling& Sampling, const FField& Field, FProbeTest& Test, FJsonObject& Report, FString& Why,
                 FString& Code)
{
    if (!Test.bKeep)
    {
        return true;
    }
    UClass* Class = Test.Blueprint->GeneratedClass.Get();
    // this prefix's probes placed before, past the ones now needed, are removed (exactly <prefix>_<n>, n past them),
    // whatever Blueprint they run; hidden sublevels the caller may see too
    TArray<AActor*> Stale;
    for (TActorIterator<AActor> It(&World, AActor::StaticClass(), EActorIteratorFlags::SkipPendingKill); It; ++It)
    {
        if (IsValid(*It) && IsProbe(**It) && McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)
            && ProbeIndex(It->GetActorLabel(), Test.Prefix) >= Test.Chosen.Num())
        {
            Stale.Add(*It);
        }
    }
    for (AActor* Each : Stale)
    {
        Each->Modify();
        World.EditorDestroyActor(Each, true);
    }
    const double Fps = McpPlayTests::SteppedFps(McpPlayTests::FSpec());
    const double Hold = Test.Hold, From = 0.5 * Hold;
    const double Flown = Test.Flakes * Fps * (From - 0.5);
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 K = 0; K < Test.Chosen.Num() && K < Test.Places.Num(); ++K)
    {
        const FSite& Site = Field.Sites[Test.Chosen[K]];
        FProbe Probe;
        Probe.Pos = Site.Pos, Probe.Normal = Site.Normal, Probe.SiteExposure = Site.Exposure;
        Probe.HalfCm = ProbeHalfCm(Site);
        PredictProbe(World, Precip, Field.SkyZ, Sampling.Channel, Probe);
        const FString& Label = Test.Places[K].Name;
        // the probe there reused, or the one running another Blueprint replaced, or a new one, as a director is placed
        AActor* Actor = McpPhysicsDirector::PlaceDirector(World, Test.Places[K], Class, FTransform(PatchRotation(Probe.Normal), Probe.Pos));
        if (!Actor)
        {
            Why = TEXT("the probe Blueprint was written, but a probe could not be placed in the level"), Code = TEXT("SPAWN_FAILED");
            return false;
        }
        Actor->Modify();
        Actor->SetActorLocationAndRotation(Probe.Pos, PatchRotation(Probe.Normal));
        const FVector Sky = -Precip.Fall.GetSafeNormal();
        FVector SkyX, SkyY;
        Sky.FindBestAxisVectors(SkyX, SkyY);
        SetProbeVector(*Actor, ProbeVars::Sky, Sky);
        SetProbeVector(*Actor, ProbeVars::SkyX, SkyX);
        SetProbeVector(*Actor, ProbeVars::SkyY, SkyY);
        SetProbeNumber(*Actor, ProbeVars::CosCone, FMath::Cos(FMath::DegreesToRadians(FMath::Clamp(Precip.ConeDeg, 0.0, 89.0))));
        SetProbeNumber(*Actor, ProbeVars::SkyZ, Field.SkyZ);
        SetProbeNumber(*Actor, ProbeVars::HalfCm, Probe.HalfCm);
        SetProbeNumber(*Actor, ProbeVars::Flakes, Test.Flakes);
        Actor->MarkPackageDirty();
        // a covered patch never gets a flake; an exposed one its predicted share, within four standard deviations of the
        // flakes flown by the window's start and of the prediction, and a hundredth
        const double Tolerance = 4.0 * FMath::Sqrt(Probe.Predicted * (1.0 - Probe.Predicted) / FMath::Max(1.0, Flown) + Probe.SpreadVar) + 0.01;
        const FString Named = McpPlayTests::AssertionName(Label);
        Test.Facts.Add(Probe.bCovered ? FString::Printf(TEXT("during 0.5..%g: %s.%s <= 0"), Hold, *Named, ProbeVars::Landed)
                                 : FString::Printf(TEXT("during %g..%g: abs(%s.%s - %.5f) <= %.5f"), From, Hold, *Named, ProbeVars::Fraction, Probe.Predicted, Tolerance));
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("probe"), Label);
        Row->SetStringField(TEXT("on"), Field.Components[Site.Component]->GetOwner() ? Field.Components[Site.Component]->GetOwner()->GetActorLabel() : FString());
        Row->SetArrayField(TEXT("location"), {MakeShared<FJsonValueNumber>(McpFindings::Round(Probe.Pos.X, 0.01)), MakeShared<FJsonValueNumber>(McpFindings::Round(Probe.Pos.Y, 0.01)),
                                              MakeShared<FJsonValueNumber>(McpFindings::Round(Probe.Pos.Z, 0.01))});
        Row->SetBoolField(TEXT("covered"), Probe.bCovered);
        Row->SetNumberField(TEXT("halfCm"), McpFindings::Round(Probe.HalfCm, 0.01));
        Row->SetNumberField(TEXT("siteExposure"), McpFindings::Round(Probe.SiteExposure, 1e-4));
        Row->SetNumberField(TEXT("predictedShare"), McpFindings::Round(Probe.Predicted, 1e-4));
        Row->SetNumberField(TEXT("tolerance"), Probe.bCovered ? 0.0 : McpFindings::Round(Tolerance, 1e-4));
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    Report.SetArrayField(TEXT("probes"), Rows);
    Report.SetStringField(TEXT("probeBlueprint"), Test.Blueprint->GetPathName());
    Report.SetNumberField(TEXT("probeFlakesPerTick"), Test.Flakes);
    return true;
}
} // namespace McpWeather
