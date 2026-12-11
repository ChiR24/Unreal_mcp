// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics audit_weather_surfaces and compile_weather_surfaces (McpWeather.h): the precipitation read from the
// call, the surfaces gathered (the actors named, or every static mesh in the level that blocks traces), the launch
// sites built and the snow or wetness laid; compile also bakes it into a map per mesh shown by an overlay
// material (McpWeatherBake.cpp, McpWeatherLook.cpp) and, with keepPlayTest, places the probes and keeps their Play test.
// Compile refuses what it can before its first write (the probe sites, the probe Blueprint's path), writes and saves
// the maps, materials and probe Blueprint, and only then edits the level, as one undo step: the overlays set and the
// probes placed, taken back when a probe cannot be placed, so a refusal never leaves the level part changed.

#include "Weather/McpWeatherProbe.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "GameFramework/Actor.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Misc/PackageName.h"

namespace McpWeather
{
namespace
{
/** The surfaces: the named actors' static meshes, or every one in the level; those that block no trace are skipped. */
bool Gather(UWorld& World, const TSharedPtr<FJsonObject>& Payload, FField& Field, TArray<FString>& Skipped, FString& Why)
{
    TArray<AActor*> Actors;
    const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
    if (Payload->TryGetArrayField(TEXT("actorNames"), Names) && Names->Num() > 0)
    {
        for (const TSharedPtr<FJsonValue>& Each : *Names)
        {
            AActor* Found = FindActorByNameInWorldForMcp(&World, Each->AsString(), false);
            if (!Found)
            {
                Why = FString::Printf(TEXT("No actor %s in the editor level."), *Each->AsString());
                return false;
            }
            Actors.Add(Found);
        }
    }
    else
    {
        for (TActorIterator<AActor> It(&World); It; ++It)
        {
            Actors.Add(*It);
        }
    }
    for (AActor* Actor : Actors)
    {
        TArray<UStaticMeshComponent*> Meshes;
        Actor->GetComponents(Meshes);
        for (UStaticMeshComponent* Mesh : Meshes)
        {
            if (!Mesh->GetStaticMesh() || Mesh->IsA<UInstancedStaticMeshComponent>() || !Mesh->IsQueryCollisionEnabled()
                || Mesh->GetCollisionResponseToChannel(ECC_Visibility) != ECR_Block)
            {
                Skipped.Add(FString::Printf(TEXT("%s.%s"), *Actor->GetActorLabel(), *Mesh->GetName()));
                continue;
            }
            Field.Components.Add(Mesh);
        }
    }
    if (Field.Components.Num() == 0)
    {
        Why = TEXT("No static mesh that blocks visibility traces to lay weather on (instanced meshes are not laid).");
        return false;
    }
    return true;
}

/** The weather over Payload's surfaces into Field, and the report of it. Null with Why, Code on a fault. */
TSharedPtr<FJsonObject> Lay(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const FPrecip& Precip, const FSampling& Sampling, FField& Field, FString& Why, FString& Code)
{
    TArray<FString> Skipped;
    if (!Gather(World, Payload, Field, Skipped, Why) || !BuildSites(World, Precip, Sampling, Field, Why))
    {
        Code = Why.StartsWith(TEXT("No actor")) ? TEXT("ACTOR_NOT_FOUND") : Why.StartsWith(TEXT("maxSites")) ? TEXT("INVALID_ARGUMENT") : TEXT("NO_SURFACES");
        return nullptr;
    }
    Accumulate(World, Precip, Sampling, Field);
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    TArray<double> Area, Covered, Exposure, Most;
    Area.SetNumZeroed(Field.Components.Num()), Covered.SetNumZeroed(Field.Components.Num()), Exposure.SetNumZeroed(Field.Components.Num()), Most.SetNumZeroed(Field.Components.Num());
    double CoveredArea = 0.0, UpArea = 0.0;
    for (const FSite& S : Field.Sites)
    {
        Area[S.Component] += S.Area, Exposure[S.Component] += S.Area * S.Exposure;
        Covered[S.Component] += S.Exposure == 0.0 ? S.Area : 0.0;
        Most[S.Component] = FMath::Max(Most[S.Component], Precip.bSnow ? S.SnowCm : S.Wetness);
        UpArea += S.Normal.Z > 0.7 ? S.Area : 0.0;
        CoveredArea += S.Normal.Z > 0.7 && S.Exposure == 0.0 ? S.Area : 0.0;
    }
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 C = 0; C < Field.Components.Num(); ++C)
    {
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("actor"), Field.Components[C]->GetOwner()->GetActorLabel());
        Row->SetStringField(TEXT("component"), Field.Components[C]->GetName());
        Row->SetNumberField(TEXT("areaM2"), McpFindings::Round(Area[C] * 1e-4, 1e-3));
        Row->SetNumberField(TEXT("meanExposure"), McpFindings::Round(Area[C] > 0.0 ? Exposure[C] / Area[C] : 0.0, 1e-4));
        Row->SetNumberField(TEXT("coveredPct"), McpFindings::Round(Area[C] > 0.0 ? 100.0 * Covered[C] / Area[C] : 0.0, 1e-2));
        Row->SetNumberField(Precip.bSnow ? TEXT("maxSnowCm") : TEXT("maxWetness"), McpFindings::Round(Most[C], 1e-3));
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    Out->SetArrayField(TEXT("surfaces"), Rows);
    Out->SetStringField(TEXT("precipitation"), Precip.bSnow ? TEXT("snow") : TEXT("rain"));
    Out->SetArrayField(TEXT("fallDirection"), {MakeShared<FJsonValueNumber>(McpFindings::Round(Precip.Fall.X, 1e-4)), MakeShared<FJsonValueNumber>(McpFindings::Round(Precip.Fall.Y, 1e-4)),
                                                MakeShared<FJsonValueNumber>(McpFindings::Round(Precip.Fall.Z, 1e-4))});
    Out->SetNumberField(TEXT("sites"), Field.Sites.Num());
    Out->SetNumberField(TEXT("siteCm"), McpFindings::Round(Field.Spacing, 0.01));
    Out->SetNumberField(TEXT("traces"), Field.Traces);
    Out->SetNumberField(TEXT("skyZ"), McpFindings::Round(Field.SkyZ, 0.01));
    Out->SetNumberField(TEXT("coveredUpwardPct"), McpFindings::Round(UpArea > 0.0 ? 100.0 * CoveredArea / UpArea : 0.0, 1e-2));
    if (Precip.bSnow)
    {
        const TSharedPtr<FJsonObject> Snow = MakeShared<FJsonObject>();
        Snow->SetNumberField(TEXT("fallenM3"), McpFindings::Round(Field.FallenCm3 * 1e-6, 1e-6));
        Snow->SetNumberField(TEXT("slidM3"), McpFindings::Round(Field.SlidCm3 * 1e-6, 1e-6));
        Snow->SetNumberField(TEXT("lostM3"), McpFindings::Round(Field.LostCm3 * 1e-6, 1e-6));
        Snow->SetNumberField(TEXT("openDepthCm"), McpFindings::Round(Precip.RateMmH * Precip.Hours * 100.0 / Precip.SnowDensity, 1e-3));
        Out->SetObjectField(TEXT("snow"), Snow);
    }
    if (Skipped.Num() > 0)
    {
        TArray<TSharedPtr<FJsonValue>> Names;
        for (const FString& Each : Skipped)
        {
            Names.Add(MakeShared<FJsonValueString>(Each));
        }
        Out->SetArrayField(TEXT("skipped"), Names);
    }
    // the sites nearest the points asked about
    const TArray<TSharedPtr<FJsonValue>>* Points = nullptr;
    if (Payload->TryGetArrayField(TEXT("points"), Points))
    {
        TArray<TSharedPtr<FJsonValue>> At;
        for (const TSharedPtr<FJsonValue>& Each : *Points)
        {
            const TSharedPtr<FJsonObject>* P = nullptr;
            if (!Each->TryGetObject(P))
            {
                continue;
            }
            const FVector Where(GetJsonNumberField(*P, TEXT("x"), 0.0), GetJsonNumberField(*P, TEXT("y"), 0.0), GetJsonNumberField(*P, TEXT("z"), 0.0));
            int32 Best = 0;
            for (int32 I = 1; I < Field.Sites.Num(); ++I)
            {
                Best = FVector::DistSquared(Field.Sites[I].Pos, Where) < FVector::DistSquared(Field.Sites[Best].Pos, Where) ? I : Best;
            }
            const FSite& S = Field.Sites[Best];
            const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("actor"), Field.Components[S.Component]->GetOwner()->GetActorLabel());
            Row->SetNumberField(TEXT("distanceCm"), McpFindings::Round(FVector::Dist(S.Pos, Where), 0.01));
            Row->SetNumberField(TEXT("exposure"), McpFindings::Round(S.Exposure, 1e-4));
            Row->SetNumberField(TEXT("catch"), McpFindings::Round(S.Catch, 1e-4));
            Row->SetNumberField(Precip.bSnow ? TEXT("snowCm") : TEXT("wetness"), McpFindings::Round(Precip.bSnow ? S.SnowCm : S.Wetness, 1e-4));
            At.Add(MakeShared<FJsonValueObject>(Row));
        }
        Out->SetArrayField(TEXT("points"), At);
    }
    return Out;
}

UWorld* EditWorld(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World || McpHandlerUtils::IsPlaySessionRunning())
    {
        Bridge.SendAutomationError(Socket, RequestId, World ? TEXT("Stop Play first: weather is laid on the editor level.") : TEXT("No editor world."), World ? TEXT("PIE_ACTIVE") : TEXT("EDITOR_NOT_READY"));
        return nullptr;
    }
    return World;
}
} // namespace

bool HandleAuditWeather(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = EditWorld(Bridge, RequestId, Socket);
    if (!World)
    {
        return true;
    }
    FField Field;
    FString Why, Code;
    const TSharedPtr<FJsonObject> Report = Lay(*World, Payload, PrecipOf(Payload), SamplingOf(Payload), Field, Why, Code);
    if (!Report)
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    McpHandlerUtils::MarkNoAssetsChanged(Report);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Weather laid on %d surfaces over %d sites (nothing written)."), Field.Components.Num(), Field.Sites.Num()), Report);
    return true;
}

bool HandleCompileWeather(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = EditWorld(Bridge, RequestId, Socket);
    if (!World)
    {
        return true;
    }
    const FPrecip Precip = PrecipOf(Payload);
    const FSampling Sampling = SamplingOf(Payload);
    FField Field;
    FString Why, Code;
    const TSharedPtr<FJsonObject> Report = Lay(*World, Payload, Precip, Sampling, Field, Why, Code);
    if (!Report)
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    FProbeTest Test;
    if (!PlanProbes(Payload, Field, Test, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The weather was laid, and nothing was written: %s"), *Why), Code);
        return true;
    }
    const double DepthScale = FMath::Max(0.1, GetJsonNumberField(Payload, TEXT("depthScaleCm"), 50.0));
    // the maps and their materials beside the level, unless the call names a folder
    const FString Folder = GetJsonStringField(Payload, TEXT("weatherFolder"), TEXT("/Game/Weather/") + FPackageName::GetShortName(World->GetOutermost()->GetName()));
    TArray<FBaked> Baked;
    TArray<TSharedPtr<FJsonValue>> Looks;
    if (!Bake(Field, Precip, DepthScale, Folder, Baked, Why) || !ApplyLook(Bridge, RequestId, Baked, DepthScale, Folder, Looks, Why, Code) || !WriteProbes(Bridge, RequestId, Socket, Test, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The weather was laid but not written (the level was left as it was): %s"), *Why), Code.IsEmpty() ? TEXT("WEATHER_WRITE_FAILED") : *Code);
        return true;
    }
    Report->SetArrayField(TEXT("written"), Looks);
    Report->SetStringField(TEXT("weatherFolder"), Folder);
    Report->SetNumberField(TEXT("depthScaleCm"), DepthScale);
    {
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Weather")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        ShowLooks(Baked, Looks);
        if (!PlaceProbes(Payload, *World, Precip, Sampling, Field, Test, *Report, Why, Code))
        {
            Transaction.TakeBack();
            Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("The weather's maps, materials and probe were written, but %s; the level was left as it was."), *Why), Report, Code);
            return true;
        }
        Transaction.DescribeInto(Report);
    }
    McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("animation_physics.compile_weather_surfaces"), Test.Facts, Test.Hold);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Weather written to %d surfaces over %d sites."), Looks.Num(), Field.Sites.Num()), Report);
    return true;
}
} // namespace McpWeather
