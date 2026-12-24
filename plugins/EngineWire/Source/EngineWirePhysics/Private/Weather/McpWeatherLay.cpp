// Copyright (c) 2025 EngineWire Contributors
//
// The weather laid (McpWeather.h), for audit_weather_surfaces and compile_weather_surfaces alike: the surfaces gathered
// (the actors named, or every static mesh of the level the caller may see, each actor judged by its own level), the
// launch sites built and their sky tested, the snow or wetness laid, all under one deadline (budgetSeconds), and the
// report of it. A surface only says where the weather is laid: what shelters it is whatever blocks the traces, but the
// sky domes found and the actors skyIgnore names, which the sky test passes through.

#include "Weather/McpWeather.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "GameFramework/Actor.h"
#include "McpPhysicsLatent.h"

namespace McpWeather
{
namespace
{
/** The surfaces: the named actors' static meshes, or every one of the level's actors the caller may see; those that
 *  block no trace are skipped. False with Why, Code. */
bool Gather(UWorld& World, const TSharedPtr<FJsonObject>& Payload, FField& Field, TArray<FString>& Skipped, FString& Why, FString& Code)
{
    TArray<AActor*> Actors;
    const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
    if (Payload->TryGetArrayField(TEXT("actorNames"), Names) && Names->Num() > 0)
    {
        for (const TSharedPtr<FJsonValue>& Each : *Names)
        {
            // only an actor in a level the caller may see is found
            AActor* Found = FindActorByNameInWorldForMcp(&World, Each->AsString(), false);
            if (!Found)
            {
                Why = FString::Printf(TEXT("No actor %s in the editor level."), *Each->AsString()), Code = TEXT("ACTOR_NOT_FOUND");
                return false;
            }
            Actors.AddUnique(Found);
        }
    }
    else
    {
        Actors = McpHandlerUtils::GetAllLevelActors();
    }
    for (AActor* Actor : Actors)
    {
        TArray<UStaticMeshComponent*> Meshes;
        Actor->GetComponents(Meshes);
        for (UStaticMeshComponent* Mesh : Meshes)
        {
            if (!Mesh->GetStaticMesh() || !Mesh->IsRegistered() || Mesh->IsA<UInstancedStaticMeshComponent>() || !Mesh->IsQueryCollisionEnabled()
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
        Why = TEXT("No static mesh that blocks visibility traces to lay weather on (instanced meshes are not laid)."), Code = TEXT("NO_SURFACES");
        return false;
    }
    // the actors the sky test passes through, as the surfaces are found: only one in a level the caller may see
    const TArray<TSharedPtr<FJsonValue>>* Ignored = nullptr;
    if (!Payload->TryGetArrayField(TEXT("skyIgnore"), Ignored))
    {
        return true;
    }
    for (const TSharedPtr<FJsonValue>& Each : *Ignored)
    {
        const AActor* Found = FindActorByNameInWorldForMcp(&World, Each->AsString(), false);
        if (!Found)
        {
            Why = FString::Printf(TEXT("No actor %s in the editor level (skyIgnore)."), *Each->AsString()), Code = TEXT("ACTOR_NOT_FOUND");
            return false;
        }
        Field.SkyIgnore.AddUnique(Found);
    }
    return true;
}
} // namespace

TSharedPtr<FJsonObject> Lay(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const FPrecip& Precip, const FSampling& Sampling, FField& Field,
                            FString& Why, FString& Code)
{
    // one deadline for the whole analysis: the sky test, its refinement, the snow's paths and its settling
    const McpPhysicsLatent::FDeadline Deadline(Sampling.BudgetSeconds);
    TArray<FString> Skipped;
    if (!Gather(World, Payload, Field, Skipped, Why, Code) || !BuildSites(World, Precip, Sampling, Deadline, Field, Why, Code))
    {
        return nullptr;
    }
    if (!Accumulate(World, Precip, Sampling, Deadline, Field, Why))
    {
        Code = TEXT("WEATHER_TIMEOUT");
        return nullptr;
    }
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
    Out->SetNumberField(TEXT("traces"), static_cast<double>(Field.Traces));
    Out->SetStringField(TEXT("refinement"), Field.Refinement);
    Out->SetNumberField(TEXT("budgetSeconds"), Sampling.BudgetSeconds);
    Out->SetNumberField(TEXT("seconds"), McpFindings::Round(Deadline.Spent(), 0.01));
    Out->SetNumberField(TEXT("coveredUpwardPct"), McpFindings::Round(UpArea > 0.0 ? 100.0 * CoveredArea / UpArea : 0.0, 1e-2));
    ReportShelter(World, Precip, Sampling, Field, *Out);
    if (Precip.bSnow)
    {
        const TSharedPtr<FJsonObject> Snow = MakeShared<FJsonObject>();
        Snow->SetNumberField(TEXT("fallenM3"), McpFindings::Round(Field.FallenCm3 * 1e-6, 1e-6));
        Snow->SetNumberField(TEXT("slidM3"), McpFindings::Round(Field.SlidCm3 * 1e-6, 1e-6));
        Snow->SetNumberField(TEXT("lostM3"), McpFindings::Round(Field.LostCm3 * 1e-6, 1e-6));
        Snow->SetNumberField(TEXT("openDepthCm"), McpFindings::Round(Precip.RateMmH * Precip.Hours * 100.0 / Precip.SnowDensity, 1e-3));
        Snow->SetBoolField(TEXT("settled"), Field.bSettled);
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
} // namespace McpWeather
