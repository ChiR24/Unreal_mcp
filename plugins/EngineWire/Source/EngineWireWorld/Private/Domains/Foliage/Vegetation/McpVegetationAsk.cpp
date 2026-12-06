// Copyright (c) 2025 EngineWire Contributors
//
// The request compile_vegetation and audit_vegetation share (McpVegetation.h): species, area, rules and ground.

#include "Domains/Foliage/Vegetation/McpVegetation.h"

#include "Domains/Foliage/McpFoliagePrivate.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"

namespace McpVegetation
{
namespace
{
void ReadRange(const TSharedPtr<FJsonObject>& Entry, const TCHAR* Field, double& InOutMin, double& InOutMax)
{
    const TSharedPtr<FJsonObject>* Range = nullptr;
    if (Entry->TryGetObjectField(Field, Range) && Range)
    {
        (*Range)->TryGetNumberField(TEXT("min"), InOutMin);
        (*Range)->TryGetNumberField(TEXT("max"), InOutMax);
    }
}

// The request's changes over the type's own ecology.
void Change(const TSharedPtr<FJsonObject>& Entry, FSpecies& Species)
{
    double Number = 0.0;
    Species.Layer = Entry->TryGetNumberField(TEXT("layer"), Number) ? FMath::Clamp(FMath::RoundToInt(Number), 0, 15) : Species.Layer;
    Entry->TryGetNumberField(TEXT("collisionRadiusCm"), Species.CollisionRadiusCm);
    Entry->TryGetNumberField(TEXT("shadeRadiusCm"), Species.ShadeRadiusCm);
    Entry->TryGetBoolField(TEXT("growsInShade"), Species.bGrowsInShade);
    Entry->TryGetNumberField(TEXT("priority"), Species.Priority);
    Entry->TryGetNumberField(TEXT("minScale"), Species.MinScale);
    Entry->TryGetNumberField(TEXT("maxScale"), Species.MaxScale);
    Entry->TryGetNumberField(TEXT("maxAge"), Species.MaxAge);
    Entry->TryGetNumberField(TEXT("lifespanYears"), Species.LifespanYears);
    Species.SeedsPerYear = Entry->TryGetNumberField(TEXT("seedsPerYear"), Number) ? FMath::Clamp(FMath::RoundToInt(Number), 0, 50) : Species.SeedsPerYear;
    Entry->TryGetNumberField(TEXT("spreadCm"), Species.SpreadCm);
    Entry->TryGetNumberField(TEXT("spreadVarianceCm"), Species.SpreadVarianceCm);
    Entry->TryGetNumberField(TEXT("initialPerHectare"), Species.InitialPerHectare);
    ReadRange(Entry, TEXT("slopeDeg"), Species.MinSlopeDeg, Species.MaxSlopeDeg);
    ReadRange(Entry, TEXT("heightCm"), Species.MinHeightCm, Species.MaxHeightCm);
    Species.CollisionRadiusCm = FMath::Max(1.0, Species.CollisionRadiusCm);
    Species.ShadeRadiusCm = FMath::Max(0.0, Species.ShadeRadiusCm);
    Species.MinScale = FMath::Max(0.01, Species.MinScale);
    Species.MaxScale = FMath::Max(Species.MinScale, Species.MaxScale);
    Species.InitialPerHectare = FMath::Clamp(Species.InitialPerHectare, 0.0, 1.0e6);
}
} // namespace

bool ReadAsk(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& Payload,
             UWorld* World, bool bNeedArea, bool bNeedSpecies, FAsk& Out)
{
    const TSharedPtr<FJsonObject>* Area = nullptr;
    if (Payload->TryGetObjectField(TEXT("area"), Area) && Area && (*Area)->HasField(TEXT("min")) && (*Area)->HasField(TEXT("max")))
    {
        const FVector Min = ExtractVectorField(*Area, TEXT("min"), FVector::ZeroVector), Max = ExtractVectorField(*Area, TEXT("max"), FVector::ZeroVector);
        Out.Rules.Area = FBox2D(FVector2D(FMath::Min(Min.X, Max.X), FMath::Min(Min.Y, Max.Y)), FVector2D(FMath::Max(Min.X, Max.X), FMath::Max(Min.Y, Max.Y)));
    }
    if (bNeedArea && (!Out.Rules.Area.bIsValid || Out.Rules.Area.GetArea() < 1.0e4 || Out.Rules.Area.GetArea() > 1.0e12))
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("area is {min, max} in world cm, from 1 m x 1 m to 10 km x 10 km."), TEXT("INVALID_ARGUMENT"));
        return false;
    }
    Out.Rules.AllowedOverlap = FMath::Clamp(GetJsonNumberField(Payload, TEXT("allowedOverlap"), 0.0), 0.0, 0.9);
    for (const FString& Name : McpGetStringListField(Payload, TEXT("groundActors"), TEXT("")))
    {
        AActor* Actor = FindActorByNameInWorldForMcp(World, Name, true);
        if (!Actor)
        {
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No actor '%s' to grow on."), *Name), TEXT("ACTOR_NOT_FOUND"));
            return false;
        }
        Out.Ground.Add(Actor);
    }
    const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
    Payload->TryGetArrayField(TEXT("species"), Entries);
    for (int32 Index = 0; Entries && Index < Entries->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject> Entry = (*Entries)[Index].IsValid() ? (*Entries)[Index]->AsObject() : nullptr;
        // A bare foliage type name lives in /Game/Foliage, as for every foliage action; a mesh path makes its auto type.
        FString Path;
        if (Entry && !McpFoliageHandlers::ReadFoliageTypePath(Bridge, RequestId, Socket, Entry, Path))
        {
            return false;
        }
        Path = Path.IsEmpty() && Entry ? GetJsonStringField(Entry, TEXT("meshPath")) : Path;
        if (Path.IsEmpty())
        {
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("species[%d] needs foliageType (or meshPath)."), Index), TEXT("INVALID_ARGUMENT"));
            return false;
        }
        // Only a compile that writes makes and saves a mesh's auto type; the audit and a dry run read one made in memory.
        UFoliageType* Type = McpFoliageHandlers::ResolveFoliageTypeOrMesh(Bridge, RequestId, Socket, Path, bNeedSpecies && !GetJsonBoolField(Payload, TEXT("dryRun"), false));
        if (!Type)
        {
            return false;
        }
        FSpecies Species = SpeciesOf(Type);
        Change(Entry, Species);
        Out.Types.Add(Type);
        Out.TypePaths.Add(Path);
        Out.Species.Add(Species);
        Out.Entries.Add(Entry);
        Out.Rules.MinPerHectare.Add(GetJsonNumberField(Entry, TEXT("minPerHectare"), -1.0));
        Out.Rules.MaxPerHectare.Add(GetJsonNumberField(Entry, TEXT("maxPerHectare"), -1.0));
    }
    // Zones: the area laid out first; a species entry's zones name where it may grow.
    const TSharedPtr<FJsonObject>* Zones = nullptr;
    if (Payload->TryGetObjectField(TEXT("zones"), Zones) && Zones)
    {
        FString Why;
        if (!McpZones::ReadSpec(*Zones, Out.Zones, Why))
        {
            Bridge.SendAutomationError(Socket, RequestId, Why + TEXT("."), TEXT("INVALID_ARGUMENT"));
            return false;
        }
        Out.bZones = true;
    }
    for (const TSharedPtr<FJsonObject>& Entry : Out.Entries)
    {
        uint64 Mask = 0;
        for (const FString& Name : Entry ? McpGetStringListField(Entry, TEXT("zones"), TEXT("")) : TArray<FString>())
        {
            const int32 Zone = McpZones::Find(Out.Zones, Name);
            if (!Out.bZones || Zone == INDEX_NONE)
            {
                Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("A species names zone '%s', which zones does not ask for."), *Name), TEXT("INVALID_ARGUMENT"));
                return false;
            }
            Mask |= uint64(1) << Zone;
        }
        Out.SpeciesZones.Add(Mask);
    }
    if (bNeedSpecies && Out.Types.Num() == 0)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("species lists at least one {foliageType} to grow."), TEXT("INVALID_ARGUMENT"));
        return false;
    }
    if (Out.Types.Num() == 0)
    {
        // Every type with an instance in the area, judged on its own fields.
        for (AInstancedFoliageActor* IFA : McpFoliageHandlers::AllFoliageActors(World))
        {
            IFA->ForEachFoliageInfo([&](UFoliageType* Type, FFoliageInfo& Info) {
                const bool bIn = Info.Instances.ContainsByPredicate([&](const FFoliageInstance& Instance) {
                    return !Out.Rules.Area.bIsValid || Out.Rules.Area.IsInside(FVector2D(Instance.Location.X, Instance.Location.Y));
                });
                if (Type && bIn && !Out.Types.Contains(Type))
                {
                    Out.Types.Add(Type);
                    Out.TypePaths.Add(Type->GetPathName());
                    Out.Species.Add(SpeciesOf(Type));
                    Out.Entries.Add(nullptr);
                    Out.Rules.MinPerHectare.Add(-1.0);
                    Out.Rules.MaxPerHectare.Add(-1.0);
                    Out.SpeciesZones.Add(0);
                }
                return true;
            });
        }
    }
    return true;
}

bool HandleAuditVegetation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    FAsk Ask;
    if (!World)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("No level is open to audit."), TEXT("NO_WORLD"));
        return true;
    }
    if (!ReadAsk(Bridge, RequestId, Socket, Payload, World, false, false, Ask))
    {
        return true;
    }
    const TSharedPtr<FJsonObject> Result = Audit(World, Ask, ReadStanding(World, Ask.Types, Ask.Rules.Area), Payload);
    const FString Verdict = Result->GetStringField(TEXT("verdict"));
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Audited %d instance(s) of %d species: %s (%d rule(s) broken, %d undecided)."),
        static_cast<int32>(Result->GetNumberField(TEXT("instances"))), Ask.Types.Num(), *Verdict, static_cast<int32>(Result->GetNumberField(TEXT("failed"))),
        static_cast<int32>(Result->GetNumberField(TEXT("inconclusive")))), Result);
    return true;
}
} // namespace McpVegetation
