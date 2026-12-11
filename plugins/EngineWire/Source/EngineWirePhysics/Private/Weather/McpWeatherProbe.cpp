// Copyright (c) 2025 EngineWire Contributors
//
// compile_weather_surfaces's keepPlayTest (McpWeatherProbe.h): probe patches chosen on covered and exposed sites and
// the probe Blueprint's path checked before anything is written, the probe Blueprint written, then the share of flakes
// each patch should get predicted by the same flight the probe flies, the probes placed, and the Play test's facts.

#include "Weather/McpWeatherProbe.h"

#include "Async/ParallelFor.h"
#include "CollisionQueryParams.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "GameFramework/Actor.h"
#include "McpPhysicsDirector.h"

namespace McpWeather
{
namespace
{
constexpr int32 PatchGrid = 16, PatchRays = 64;

FRotator PatchRotation(const FVector& Normal) { return FRotationMatrix::MakeFromZ(Normal).Rotator(); }

/** Up to Count of Pool, each the farthest from those already taken (the first the largest). */
TArray<int32> ProbeSpread(const FField& Field, TArray<int32> Pool, int32 Count)
{
    TArray<int32> Out;
    Pool.Sort([&Field](int32 A, int32 B) { return Field.Sites[A].Area > Field.Sites[B].Area; });
    while (Out.Num() < Count && Pool.Num() > 0)
    {
        int32 Best = 0;
        double BestD = -1.0;
        for (int32 K = 0; K < Pool.Num(); ++K)
        {
            double D = Out.Num() == 0 ? 0.0 : TNumericLimits<double>::Max();
            for (const int32 Taken : Out)
            {
                D = FMath::Min(D, FVector::DistSquared(Field.Sites[Pool[K]].Pos, Field.Sites[Taken].Pos));
            }
            if (D > BestD)
            {
                Best = K, BestD = D;
            }
        }
        Out.Add(Pool[Best]);
        Pool.RemoveAtSwap(Best);
    }
    return Out;
}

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

void PredictProbe(const UWorld& World, const FPrecip& Precip, double SkyZ, int32 Channel, FProbe& Probe)
{
    const FRotationMatrix Frame(PatchRotation(Probe.Normal));
    const FVector Fwd = Frame.GetScaledAxis(EAxis::X), Right = Frame.GetScaledAxis(EAxis::Y);
    const TArray<FVector> Dirs = SkyDirections(Precip, PatchRays);
    TArray<double> Share;
    Share.SetNumZeroed(PatchGrid * PatchGrid);
    ParallelFor(Share.Num(), [&](int32 Cell) {
        const double U = ((Cell % PatchGrid) + 0.5) / PatchGrid * 2.0 - 1.0, V = ((Cell / PatchGrid) + 0.5) / PatchGrid * 2.0 - 1.0;
        const FVector Point = Probe.Pos + Fwd * (U * Probe.HalfCm) + Right * (V * Probe.HalfCm);
        const FCollisionQueryParams Params(SCENE_QUERY_STAT(McpWeatherProbe), true);
        int32 Landed = 0;
        for (const FVector& Dir : Dirs)
        {
            FHitResult Hit;
            const FVector Start = Point + Dir * ((SkyZ - Point.Z) / FMath::Max(Dir.Z, 0.001));
            Landed += World.LineTraceSingleByChannel(Hit, Start, Point - Dir * 5.0, static_cast<ECollisionChannel>(Channel), Params)
                && FVector::Dist(Hit.Location, Point) < LandCm ? 1 : 0;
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

bool PlanProbes(const TSharedPtr<FJsonObject>& Payload, const FField& Field, FProbeTest& Test, FString& Why, FString& Code)
{
    Test.bKeep = GetJsonBoolField(Payload, TEXT("keepPlayTest"), false);
    if (!Test.bKeep)
    {
        return true;
    }
    // covered and exposed patches facing up, spread over the level: the exposed ones those with most of a share to get
    // wrong (nearest half exposed) and the most exposed
    TArray<int32> Covered, Partial, Open;
    for (int32 I = 0; I < Field.Sites.Num(); ++I)
    {
        const FSite& S = Field.Sites[I];
        if (S.Normal.Z >= 0.7 && FMath::Sqrt(S.Area) >= 10.0)
        {
            (S.Exposure == 0.0 ? Covered : S.Exposure < 0.9 ? Partial : Open).Add(I);
        }
    }
    Partial.Sort([&Field](int32 A, int32 B) { return FMath::Abs(Field.Sites[A].Exposure - 0.5) < FMath::Abs(Field.Sites[B].Exposure - 0.5); });
    Partial.SetNum(FMath::Min(Partial.Num(), 64));
    Test.Chosen = ProbeSpread(Field, Covered, FMath::Clamp(GetJsonIntField(Payload, TEXT("probesCovered"), 2), 0, 6));
    Test.Chosen.Append(ProbeSpread(Field, Partial, FMath::Clamp(GetJsonIntField(Payload, TEXT("probesPartial"), 2), 0, 6)));
    Test.Chosen.Append(ProbeSpread(Field, Open, 1));
    if (Test.Chosen.Num() == 0)
    {
        Why = TEXT("no upward-facing site is large enough to hold a probe patch"), Code = TEXT("NO_PROBES");
        return false;
    }
    Test.Flakes = FMath::Clamp(GetJsonIntField(Payload, TEXT("probeFlakes"), 100), 10, 1000);
    Test.Hold = FMath::Clamp(GetJsonNumberField(Payload, TEXT("playTestHoldSeconds"), 6.0), 2.0, 60.0);
    Test.Path = GetJsonStringField(Payload, TEXT("probeBlueprintPath"), TEXT("/Game/Weather/BP_WeatherProbe"));
    return McpPhysicsDirector::CanHoldActorBlueprint(Test.Path, TEXT("weather probe"), Why, Code);
}

bool WriteProbes(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, FProbeTest& Test, FString& Why, FString& Code)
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
    const McpBlueprintBehaviour::FAuthorResult Authored = McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Test.Blueprint->GetPathName(), ProbeRecipe(Test.Flakes));
    if (!Authored.bApplied)
    {
        Why = Authored.Message, Code = Authored.ErrorCode;
        return false;
    }
    return true;
}

bool PlaceProbes(const TSharedPtr<FJsonObject>& Payload, UWorld& World, const FPrecip& Precip, const FSampling& Sampling, const FField& Field, FProbeTest& Test,
                 FJsonObject& Report, FString& Why, FString& Code)
{
    if (!Test.bKeep)
    {
        return true;
    }
    UBlueprint* Blueprint = Test.Blueprint;
    const FString Prefix = GetJsonStringField(Payload, TEXT("probePrefix"), TEXT("WeatherProbe"));
    // probes this prefix placed before past the ones now needed are removed
    for (TActorIterator<AActor> It(&World, Blueprint->GeneratedClass.Get()); It; ++It)
    {
        FString Index;
        if (It->GetActorLabel().Split(Prefix + TEXT("_"), nullptr, &Index) && Index.IsNumeric() && FCString::Atoi(*Index) >= Test.Chosen.Num())
        {
            World.EditorDestroyActor(*It, true);
        }
    }
    const double Fps = McpPlayTests::SteppedFps(McpPlayTests::FSpec());
    const double Hold = Test.Hold, From = 0.5 * Hold;
    const double Flown = Test.Flakes * Fps * (From - 0.5);
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 K = 0; K < Test.Chosen.Num(); ++K)
    {
        const FSite& Site = Field.Sites[Test.Chosen[K]];
        FProbe Probe;
        Probe.Pos = Site.Pos, Probe.Normal = Site.Normal, Probe.SiteExposure = Site.Exposure;
        Probe.HalfCm = FMath::Clamp(0.3 * FMath::Sqrt(Site.Area), 3.0, 10.0);
        PredictProbe(World, Precip, Field.SkyZ, Sampling.Channel, Probe);
        const FString Label = FString::Printf(TEXT("%s_%d"), *Prefix, K);
        AActor* Actor = nullptr;
        for (TActorIterator<AActor> It(&World, Blueprint->GeneratedClass.Get()); It && !Actor; ++It)
        {
            Actor = It->GetActorLabel() == Label ? *It : nullptr;
        }
        Actor = Actor ? Actor : SpawnActorInEditorWorld<AActor>(Blueprint->GeneratedClass, Probe.Pos, PatchRotation(Probe.Normal), Label);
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
    Report.SetNumberField(TEXT("probeFlakesPerTick"), Test.Flakes);
    return true;
}
} // namespace McpWeather
