// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_EIGEN_HEADERS

#include "Domains/Audio/Modal/McpModalSteps.h"

#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpScopedEditorTransaction.h"

namespace McpModalSteps
{
#if MCP_HAS_MODAL_GRAPH
namespace
{
void AddRule(FJudged& Judged, const TCHAR* Rule, bool bPass, const FString& Detail)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("rule"), Rule);
    Out->SetBoolField(TEXT("pass"), bPass);
    Out->SetStringField(TEXT("detail"), Detail);
    Judged.Rules.Add(MakeShared<FJsonValueObject>(Out));
    Judged.Failed += bPass ? 0 : 1;
}
} // namespace

double PlayedSeconds(const McpModalSynth::FBank& Bank)
{
    return Bank.Seconds + 0.05;
}

McpModalMeasure::FSpan MeasuredSpan(const McpModalSynth::FBank& Bank, const TArray<float>& Samples)
{
    const int32 Frames = FMath::CeilToInt32((FMath::Min(Bank.Seconds, 4.0) + 0.05) * RenderRate);
    return McpModalMeasure::FSpan{TConstArrayView<float>(Samples), FMath::Min(Samples.Num(), Frames), Bank.ContactS};
}

// The rules: solve (the modes satisfy K phi = lambda M phi to 1e-4), discretization (the first mode's estimated
// error under 2%, Richardson's estimate from two voxel sizes), modes (every resonator within 40 dB of the loudest is
// heard), pitch (each within 0.5% of its mode, about a twelfth of a semitone), decay (T60 within 10%), balance (levels
// re the loudest within 1.5 dB, for the modes within 40 dB of it), all fitted past the contact on MeasuredSpan; fit
// (the fitted modes explain 99% of the sound's energy from there to the end of the render: nothing else rings);
// headroom (peak between -12 and -1 dBFS) over the whole render. A render with nothing to read past the strike fails
// every rule read from it, saying so.
FJudged Judge(const FDerived& Derived, const TArray<float>& Samples)
{
    FJudged Judged;
    const TArray<McpModalSynth::FTarget>& Targets = Derived.Bank.Targets;
    const McpModalMeasure::FReading Reading = McpModalMeasure::Measure(MeasuredSpan(Derived.Bank, Samples), RenderRate, Targets);
    Judged.Heard = Reading.Modes;
    Judged.PeakDb = McpModalMeasure::PeakDb(Samples);
    AddRule(Judged, TEXT("solve"), Derived.Fem.LargestResidual <= 1e-4, FString::Printf(TEXT("largest relative residual of K phi = lambda M phi over %d modes: %.1e (%d degrees of freedom, %d rigid modes left out)"),
            Derived.Fem.Modes.Num(), Derived.Fem.LargestResidual, Derived.Fem.Dofs, Derived.Fem.RigidModes));
    const double FirstHz = Derived.Fem.Modes.Num() ? Derived.Fem.Modes[0].Hz : 0.0, EdgeCm = Derived.Shape.Voxels.SizeM * 100.0;
    const FString Unrefined = Derived.Unrefined.IsEmpty() ? FString() : TEXT("; not refined further: ") + Derived.Unrefined;
    AddRule(Judged, TEXT("discretization"), Derived.CoarseHz > 0.0 && Derived.DiscretizationError <= 0.02, Derived.CoarseHz > 0.0
            ? FString::Printf(TEXT("first mode %.1f Hz at %.2f cm voxels, %.1f Hz at %.2f cm: estimated error %.2f%%%s"), FirstHz, EdgeCm, Derived.CoarseHz, Derived.CoarseEdgeCm, 100.0 * Derived.DiscretizationError, *Unrefined)
            : FString::Printf(TEXT("first mode %.1f Hz at %.2f cm voxels; no second voxel size to estimate its error from%s"), FirstHz, EdgeCm, *Unrefined));
    if (!Reading.Unread.IsEmpty())
    {
        for (const TCHAR* Rule : {TEXT("modes"), TEXT("pitch"), TEXT("decay"), TEXT("balance"), TEXT("fit")})
        {
            AddRule(Judged, Rule, false, TEXT("not measured: ") + Reading.Unread);
        }
        AddRule(Judged, TEXT("headroom"), Judged.PeakDb <= -1.0 && Judged.PeakDb >= -12.0, FString::Printf(TEXT("peak %.1f dBFS over all %.2f s played"), Judged.PeakDb, Samples.Num() / RenderRate));
        return Judged;
    }
    int32 Found = 0, Audible = 0, AudibleFound = 0, PitchWorst = INDEX_NONE, DecayWorst = INDEX_NONE, BalanceWorst = INDEX_NONE;
    double Pitch = 0.0, Decay = 0.0, Balance = 0.0;
    for (int32 I = 0; I < Targets.Num(); ++I)
    {
        const McpModalMeasure::FHeard& Heard = Judged.Heard[I];
        Audible += Targets[I].Db >= -40.0 ? 1 : 0;
        if (!Heard.bFound)
        {
            continue;
        }
        ++Found;
        AudibleFound += Targets[I].Db >= -40.0 ? 1 : 0;
        const double P = FMath::Abs(Heard.Hz / Targets[I].Hz - 1.0), D = FMath::Abs(Heard.T60 / Targets[I].T60 - 1.0);
        if (P > Pitch) { Pitch = P; PitchWorst = I; }
        if (D > Decay) { Decay = D; DecayWorst = I; }
        if (Targets[I].Db >= -40.0)
        {
            const double B = FMath::Abs(Heard.Db - Targets[I].Db);
            if (B > Balance) { Balance = B; BalanceWorst = I; }
        }
    }
    AddRule(Judged, TEXT("modes"), AudibleFound == Audible, FString::Printf(TEXT("%d of the %d resonators within 40 dB of the loudest heard in the played sound (%d of all %d)"),
            AudibleFound, Audible, Found, Targets.Num()));
    auto Worst = [&](int32 I, const TCHAR* What, double Heard, double Wanted)
    {
        return I == INDEX_NONE ? FString(TEXT("exact")) : FString::Printf(TEXT("furthest at mode %d (%.1f Hz): %s %.3f, the model's %.3f"), I + 1, Targets[I].Hz, What, Heard, Wanted);
    };
    AddRule(Judged, TEXT("pitch"), Found > 0 && Pitch <= 0.005, FString::Printf(TEXT("every mode within %.3f%% of its frequency; %s"), 100.0 * Pitch,
            *Worst(PitchWorst, TEXT("Hz"), PitchWorst >= 0 ? Judged.Heard[PitchWorst].Hz : 0.0, PitchWorst >= 0 ? Targets[PitchWorst].Hz : 0.0)));
    AddRule(Judged, TEXT("decay"), Found > 0 && Decay <= 0.10, FString::Printf(TEXT("every mode's T60 within %.1f%%; %s"), 100.0 * Decay,
            *Worst(DecayWorst, TEXT("T60 s"), DecayWorst >= 0 ? Judged.Heard[DecayWorst].T60 : 0.0, DecayWorst >= 0 ? Targets[DecayWorst].T60 : 0.0)));
    AddRule(Judged, TEXT("balance"), Found > 0 && Balance <= 1.5, FString::Printf(TEXT("levels re the loudest within %.2f dB; %s"), Balance,
            *Worst(BalanceWorst, TEXT("dB"), BalanceWorst >= 0 ? Judged.Heard[BalanceWorst].Db : 0.0, BalanceWorst >= 0 ? Targets[BalanceWorst].Db : 0.0)));
    AddRule(Judged, TEXT("fit"), Reading.ResidualShare <= 0.01, FString::Printf(TEXT("the modes fitted from %.0f ms over %.0f ms leave %.3f%% of the sound's energy from %.0f ms to the end (%.2f s) unexplained"),
            1000.0 * Reading.FitFromS, 1000.0 * Reading.FitSeconds, 100.0 * Reading.ResidualShare, 1000.0 * Reading.FitFromS, Reading.ResidualSeconds));
    AddRule(Judged, TEXT("headroom"), Judged.PeakDb <= -1.0 && Judged.PeakDb >= -12.0, FString::Printf(TEXT("peak %.1f dBFS over all %.2f s played"), Judged.PeakDb, Samples.Num() / RenderRate));
    return Judged;
}
#endif

TSharedPtr<FJsonObject> Report(const FInputs& In, const FDerived& Derived, const FJudged* Judged)
{
    TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
    TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
    Body->SetStringField(TEXT("source"), In.SourceName);
    Body->SetStringField(TEXT("material"), In.Material.Name);
    Body->SetNumberField(TEXT("voxels"), Derived.Shape.Voxels.Count());
    Body->SetNumberField(TEXT("voxelCm"), McpRoundTo(Derived.Shape.Voxels.SizeM * 100.0, 1000.0));
    Body->SetNumberField(TEXT("droppedVoxels"), Derived.Shape.Dropped);
    Body->SetNumberField(TEXT("degreesOfFreedom"), Derived.Fem.Dofs);
    Body->SetNumberField(TEXT("massKg"), McpRoundTo(Derived.Fem.MassKg, 1000.0));
    Body->SetNumberField(TEXT("solveSeconds"), McpRoundTo(Derived.FemSeconds, 100.0));
    // In strikeAt's space: the world for an actor; the mesh's own, unscaled, for a mesh asset (the solve's is scaled).
    const FVector& Struck = Derived.Bank.StrikeAtCm;
    Body->SetObjectField(TEXT("struckAt"), McpHandlerUtils::VectorToJson(In.bInWorld ? In.ToWorld.TransformPosition(Struck) : Struck / In.Scale));
    Body->SetNumberField(TEXT("contactMs"), In.Strike.ContactMs);
    Body->SetNumberField(TEXT("seconds"), McpRoundTo(Derived.Bank.Seconds, 100.0));
    Body->SetBoolField(TEXT("decayCapped"), Derived.Bank.bCapped);
    Body->SetNumberField(TEXT("modesDropped"), Derived.Bank.Dropped);
    Out->SetObjectField(TEXT("body"), Body);
    TArray<TSharedPtr<FJsonValue>> Modes;
    for (int32 I = 0; I < Derived.Bank.Targets.Num(); ++I)
    {
        const McpModalSynth::FTarget& Target = Derived.Bank.Targets[I];
        TSharedPtr<FJsonObject> Mode = MakeShared<FJsonObject>();
        Mode->SetNumberField(TEXT("hz"), McpRoundTo(Target.Hz, 100.0));
        Mode->SetNumberField(TEXT("t60"), McpRoundTo(Target.T60, 1000.0));
        Mode->SetNumberField(TEXT("db"), McpRoundTo(Target.Db, 10.0));
        if (Target.Merged > 1)
        {
            Mode->SetNumberField(TEXT("merged"), Target.Merged);
        }
        if (Judged && Judged->Heard.IsValidIndex(I) && Judged->Heard[I].bFound)
        {
            TSharedPtr<FJsonObject> Heard = MakeShared<FJsonObject>();
            Heard->SetNumberField(TEXT("hz"), McpRoundTo(Judged->Heard[I].Hz, 100.0));
            Heard->SetNumberField(TEXT("t60"), McpRoundTo(Judged->Heard[I].T60, 1000.0));
            Heard->SetNumberField(TEXT("db"), McpRoundTo(Judged->Heard[I].Db, 10.0));
            Mode->SetObjectField(TEXT("heard"), Heard);
        }
        Modes.Add(MakeShared<FJsonValueObject>(Mode));
    }
    Out->SetArrayField(TEXT("modes"), Modes);
    return Out;
}
} // namespace McpModalSteps

#endif
