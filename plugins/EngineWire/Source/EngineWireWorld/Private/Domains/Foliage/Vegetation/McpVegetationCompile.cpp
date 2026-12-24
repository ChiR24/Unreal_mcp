// Copyright (c) 2025 EngineWire Contributors
//
// compile_vegetation (McpVegetation.h): the competition grown over the area's ground from what stands there, the
// survivors written as foliage instances in one undo step with each species' cull and wind distances and the level's
// wind, and the proof: audit_vegetation on the instances read back.

#include "Domains/Foliage/Vegetation/McpVegetation.h"

#include "Foundation/McpCapabilityPrincipal.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Components/WindDirectionalSourceComponent.h"
#include "Domains/Foliage/McpFoliagePrivate.h"
#include "Engine/WindDirectionalSource.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include MCP_HIT_RESULT_HEADER
#include "Math/RandomStream.h"

namespace McpVegetation
{
namespace
{
// Each species' cullDistanceCm {min, max} and wpoDisableDistanceCm written onto its foliage type.
void SetDistances(const FAsk& Ask)
{
    for (int32 Kind = 0; Kind < Ask.Types.Num(); ++Kind)
    {
        const TSharedPtr<FJsonObject> Entry = Ask.Entries[Kind];
        const TSharedPtr<FJsonObject>* Cull = nullptr;
        const bool bCull = Entry && Entry->TryGetObjectField(TEXT("cullDistanceCm"), Cull) && Cull;
        double Wpo = -1.0;
        const bool bWpo = Entry && Entry->TryGetNumberField(TEXT("wpoDisableDistanceCm"), Wpo);
        if (!bCull && !bWpo)
        {
            continue;
        }
        UFoliageType* Type = Ask.Types[Kind];
        Type->Modify();
        if (bCull)
        {
            Type->CullDistance.Min = FMath::Max(0, FMath::RoundToInt(GetJsonNumberField(*Cull, TEXT("min"), Type->CullDistance.Min)));
            Type->CullDistance.Max = FMath::Max(Type->CullDistance.Min, FMath::RoundToInt(GetJsonNumberField(*Cull, TEXT("max"), Type->CullDistance.Max)));
        }
#if MCP_HAS_FOLIAGE_WPO_DISABLE_DISTANCE
        Type->WorldPositionOffsetDisableDistance = bWpo ? FMath::Max(0, FMath::RoundToInt(Wpo)) : Type->WorldPositionOffsetDisableDistance;
#endif
        Type->MarkPackageDirty();
        // As the details panel does: the foliage type's own change handler updates every loaded foliage actor's
        // instances of it (AInstancedFoliageActor::NotifyFoliageTypeChanged is not exported on every engine).
        FPropertyChangedEvent Changed(UFoliageType::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UFoliageType, CullDistance)), EPropertyChangeType::ValueSet);
        Type->PostEditChangeProperty(Changed);
    }
}

// The level's wind: the named directional wind source (default Wind), made when missing, set to what wind asks.
AWindDirectionalSource* SetWind(UWorld* World, const TSharedPtr<FJsonObject>& Wind)
{
    const FString Label = GetJsonStringField(Wind, TEXT("name"), TEXT("Wind"));
    AWindDirectionalSource* Source = nullptr;
    for (TActorIterator<AWindDirectionalSource> It(World); It && !Source; ++It)
    {
        if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
        {
            continue;
        }
        Source = It->GetActorLabel() == Label ? *It : nullptr;
    }
    if (!Source)
    {
        Source = World->SpawnActor<AWindDirectionalSource>(FVector::ZeroVector, FRotator::ZeroRotator);
        if (!Source)
        {
            return nullptr;
        }
        Source->SetActorLabel(Label);
    }
    UWindDirectionalSourceComponent* Component = Source->GetComponent();
    Source->Modify();
    Component->Modify();
    Source->SetActorRotation(FRotator(0.0, GetJsonNumberField(Wind, TEXT("yawDeg"), Source->GetActorRotation().Yaw), 0.0));
    Component->Strength = FMath::Clamp(GetJsonNumberField(Wind, TEXT("strength"), Component->Strength), 0.0, 10.0);
    Component->Speed = FMath::Clamp(GetJsonNumberField(Wind, TEXT("speed"), Component->Speed), 0.0, 100.0);
    Component->MinGustAmount = FMath::Clamp(GetJsonNumberField(Wind, TEXT("minGust"), Component->MinGustAmount), 0.0, 10.0);
    Component->MaxGustAmount = FMath::Clamp(GetJsonNumberField(Wind, TEXT("maxGust"), Component->MaxGustAmount), Component->MinGustAmount, 10.0);
    Component->MarkRenderStateDirty();
    return Source;
}

int32 ClearArea(UWorld* World, const FAsk& Ask)
{
    int32 Removed = 0;
    for (AInstancedFoliageActor* IFA : McpFoliageHandlers::AllFoliageActors(World))
    {
        for (UFoliageType* Type : Ask.Types)
        {
            FFoliageInfo* Info = IFA->FindInfo(Type);
            TArray<int32> Inside;
            for (int32 Index = 0; Info && Index < Info->Instances.Num(); ++Index)
            {
                Inside.Add(Ask.Rules.Area.IsInside(FVector2D(Info->Instances[Index].Location.X, Info->Instances[Index].Location.Y)) ? Index : INDEX_NONE);
            }
            Inside.Remove(INDEX_NONE);
            if (Inside.Num() > 0)
            {
                IFA->Modify();
                Info->RemoveInstances(Inside, true);
                Removed += Inside.Num();
            }
        }
    }
    return Removed;
}
} // namespace

bool HandleCompileVegetation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const double Start = FPlatformTime::Seconds();
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    FAsk Ask;
    if (!World || !ReadAsk(Bridge, RequestId, Socket, Payload, World, true, true, Ask))
    {
        if (!World)
        {
            Bridge.SendAutomationError(Socket, RequestId, TEXT("No level is open to grow in."), TEXT("NO_WORLD"));
        }
        return true;
    }
    double Finest = 1.0e9;
    for (const FSpecies& Species : Ask.Species)
    {
        Finest = FMath::Min(Finest, Species.CollisionRadiusCm * Species.MinScale);
    }
    FGround Ground;
    FString Why;
    if (!ReadGround(World, Ask.Rules.Area, GetJsonNumberField(Payload, TEXT("groundCellCm"), FMath::Clamp(Finest, 25.0, 200.0)), Ask.Ground, Start + 12.0, Ground, Why))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why + TEXT("; nothing was grown. Grow a smaller area or a coarser groundCellCm."), TEXT("TIMEOUT"));
        return true;
    }
    if (!Ground.Kind.Contains(1))
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("Nothing under the area counts as ground: a landscape does, or name what does in groundActors. Nothing was grown."), TEXT("NO_GROUND"));
        return true;
    }
    McpZones::FZoneMap Zones;
    if (Ask.bZones && !LayZones(Ask, Ground, Start + 10.0, Zones))
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("The area could not be zoned: ") + Zones.Why + TEXT(". Nothing was grown."), TEXT("ZONES_UNSOLVED"));
        return true;
    }
    const bool bDry = GetJsonBoolField(Payload, TEXT("dryRun"), false);
    const bool bClear = GetJsonBoolField(Payload, TEXT("clear"), false);
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    if (!bDry)
    {
        // The level (its foliage actor and wind source) and every type written must be the caller's to change.
        bool bMine = McpCapabilityPrincipal::ActiveRequestPermitsObject(World->PersistentLevel);
        for (const UFoliageType* Type : Ask.Types)
        {
            bMine = bMine && McpCapabilityPrincipal::ActiveRequestPermitsObject(Type);
        }
        if (!bMine)
        {
            Bridge.SendAutomationError(Socket, RequestId, TEXT("The level or a species' foliage type is outside the caller's allowed paths; nothing was grown."), TEXT("PATH_NOT_PERMITTED"));
            return true;
        }
    }
    // What clear takes away crowds nothing out; it goes once the new growth is known.
    TArray<FPlant> Standing;
    for (const FStanding& One : ReadStanding(World, Ask.Types, Ask.Rules.Area))
    {
        Standing.Add({FVector2D(One.Location), One.Type, 0.0, One.Scale, true});
    }
    int32 Cleared = bClear ? Standing.Num() : 0;
    Standing.SetNum(bClear ? 0 : Standing.Num());
    FGrowSpec Spec;
    Spec.Species = Ask.Species;
    Spec.Area = Ask.Rules.Area;
    Spec.Years = FMath::Clamp(GetJsonIntField(Payload, TEXT("years"), 20), 0, 500);
    Spec.Seed = GetJsonIntField(Payload, TEXT("seed"), 1);
    Spec.MaxPlants = FMath::Clamp(GetJsonIntField(Payload, TEXT("maxPlants"), 20000), 1, 50000) + Standing.Num();
    Spec.AllowedOverlap = Ask.Rules.AllowedOverlap;
    Spec.Deadline = Start + 22.0;
    Spec.Zones = Ask.bZones ? &Zones : nullptr;
    Spec.SpeciesZones = Ask.SpeciesZones;
    const FGrowth Growth = Grow(Spec, Ground, Standing);
    if (bClear && Growth.bTimedOut)
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Only %d of %d years grew in time, so nothing was cleared or placed. Grow a smaller area, fewer years or fewer plants."), Growth.Years, Spec.Years), TEXT("TIMEOUT"));
        return true;
    }
    TArray<int32> Placed;
    Placed.Init(0, Ask.Types.Num());
    int32 Unplaced = 0;
    if (!bDry)
    {
        // One undo step for the clearing, the instances, the types' distances and the wind.
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Vegetation")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        // The foliage actor before the area is cleared, so a refusal here has removed nothing.
        AInstancedFoliageActor* IFA = McpFoliageHandlers::RequireFoliageActor(Bridge, RequestId, Socket);
        if (!IFA) return true;
        Cleared = bClear ? ClearArea(World, Ask) : 0;
        IFA->Modify();
        FRandomStream Random(Spec.Seed ^ 0x5EED);
        for (const FPlant& Plant : Growth.Plants)
        {
            FHitResult Hit;
            bool bGround = false;
            if (Plant.bStanding || !TraceGround(World, Plant.At, Ask.Ground, Hit, bGround) || !bGround)
            {
                Unplaced += Plant.bStanding ? 0 : 1;
                continue;
            }
            const TSharedPtr<FJsonObject> Entry = Ask.Entries[Plant.Species];
            const FQuat Yaw(FVector::UpVector, Random.FRandRange(0.0, 2.0 * DOUBLE_PI));
            const FQuat Tilt = Entry && GetJsonBoolField(Entry, TEXT("alignToNormal"), false) ? FQuat::FindBetweenNormals(FVector::UpVector, Hit.ImpactNormal) : FQuat::Identity;
            FFoliageInstance Instance;
            Instance.Location = FVector(Plant.At, Hit.ImpactPoint.Z);
            Instance.Rotation = (Tilt * Yaw).Rotator();
            Instance.DrawScale3D = FVector3f(static_cast<float>(Plant.Scale));
            McpFoliageHandlers::AddFoliageInstance(IFA, Ask.Types[Plant.Species], Instance);
            ++Placed[Plant.Species];
        }
        SetDistances(Ask);
        const TSharedPtr<FJsonObject>* Wind = nullptr;
        if (Payload->TryGetObjectField(TEXT("wind"), Wind) && Wind)
        {
            const AWindDirectionalSource* Source = SetWind(World, *Wind);
            Result->SetStringField(TEXT("windSource"), Source ? Source->GetActorLabel() : FString());
        }
        McpFoliageHandlers::SetFoliageActorChanged(Result, IFA);
        Transaction.DescribeInto(Result);
    }
    TArray<TSharedPtr<FJsonValue>> PerSpecies;
    for (int32 Kind = 0; Kind < Ask.Types.Num(); ++Kind)
    {
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("foliageType"), Ask.TypePaths[Kind]);
        Row->SetNumberField(TEXT("placed"), Placed[Kind]);
        Row->SetNumberField(TEXT("grown"), Growth.Plants.FilterByPredicate([Kind](const FPlant& Plant) { return !Plant.bStanding && Plant.Species == Kind; }).Num());
        PerSpecies.Add(MakeShared<FJsonValueObject>(Row));
    }
    Result->SetArrayField(TEXT("perSpecies"), PerSpecies);
    Result->SetNumberField(TEXT("standing"), Standing.Num());
    Result->SetNumberField(TEXT("cleared"), Cleared);
    Result->SetNumberField(TEXT("years"), Growth.Years);
    Result->SetNumberField(TEXT("seeded"), Growth.Seeded);
    Result->SetNumberField(TEXT("crowdedOut"), Growth.Crowded);
    Result->SetNumberField(TEXT("shadedOut"), Growth.Shaded);
    Result->SetNumberField(TEXT("diedOfAge"), Growth.Aged);
    Result->SetNumberField(TEXT("seedsOnBadGround"), Growth.Unfit);
    Result->SetBoolField(TEXT("capped"), Growth.bCapped);
    Result->SetBoolField(TEXT("timedOut"), Growth.bTimedOut);
    Result->SetNumberField(TEXT("unplaced"), Unplaced);
    Result->SetNumberField(TEXT("groundCellCm"), Ground.Cell);
    int32 Total = 0;
    for (const int32 Count : Placed) Total += Count;
    // The proof: audit_vegetation on what now stands in the area (a dry run judges the growth itself).
    TArray<FStanding> After = ReadStanding(World, Ask.Types, Ask.Rules.Area);
    if (bDry)
    {
        After.Reset();
        for (const FPlant& Plant : Growth.Plants)
        {
            FHitResult Hit;
            bool bGround = false;
            const double Z = TraceGround(World, Plant.At, Ask.Ground, Hit, bGround) ? Hit.ImpactPoint.Z : 0.0;
            After.Add({FVector(Plant.At, Z), Plant.Scale, Plant.Species, nullptr, INDEX_NONE});
        }
    }
    const TSharedPtr<FJsonObject> Proof = Audit(World, Ask, After, ZoneProofAsk(Ask, Zones, Ground.Cell, Payload, Result));
    Result->SetObjectField(TEXT("proof"), Proof);
    Result->SetStringField(TEXT("verdict"), Proof->GetStringField(TEXT("verdict")));
    Result->SetNumberField(TEXT("placed"), Total);
    Result->SetNumberField(TEXT("seconds"), FMath::RoundToDouble((FPlatformTime::Seconds() - Start) * 100.0) / 100.0);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s %d plant(s) over %d year(s) beside %d standing; proof %s."), bDry ? TEXT("Grew (dryRun, nothing written)") : TEXT("Grew and placed"),
                                                                          bDry ? Growth.Plants.Num() - Standing.Num() : Total, Growth.Years, Standing.Num(), *Proof->GetStringField(TEXT("verdict"))), Result);
    return true;
}
} // namespace McpVegetation
