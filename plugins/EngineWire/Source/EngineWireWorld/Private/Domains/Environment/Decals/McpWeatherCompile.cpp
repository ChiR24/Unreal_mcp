// Copyright (c) 2025 EngineWire Contributors
//
// compile_weathering (McpWeathering.h): each layer's agent traced at the actors, its decals laid where the agent
// gathered most, one undo step for all, and the proof: audit_decals on what was laid.

#include "Domains/Environment/Decals/McpWeathering.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Environment/Decals/McpDecalPlacement.h"
#include "Engine/DecalActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "HAL/PlatformTime.h"
#include "Materials/Material.h"
#include MCP_MATERIAL_DOMAIN_HEADER
#include MCP_HIT_RESULT_HEADER
#include "Math/RandomStream.h"

namespace McpWeathering
{
namespace
{
struct FLayer
{
    EAgent Agent = EAgent::Rain;
    McpDecalPlacement::FDecalLay Lay;
    FString MaterialPath;
    int32 Count = 12;
    double MinShare = 0.3;
    double Spacing = 100.0;
};

const TCHAR* AgentName(EAgent Agent)
{
    return Agent == EAgent::Rain ? TEXT("rain") : Agent == EAgent::Dust ? TEXT("dust") : TEXT("splash");
}

// Each layer read and its material checked; false with the refusal.
bool ReadLayers(const TSharedPtr<FJsonObject>& Payload, TArray<FLayer>& Out, FString& OutWhy, FString& OutCode)
{
    const TArray<TSharedPtr<FJsonValue>>* Layers = nullptr;
    OutCode = TEXT("INVALID_ARGUMENT");
    if (!Payload->TryGetArrayField(TEXT("layers"), Layers) || !Layers || Layers->Num() < 1 || Layers->Num() > 8)
    {
        OutWhy = TEXT("layers holds 1-8 {materialPath, agent}.");
        return false;
    }
    for (int32 Index = 0; Index < Layers->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject> Entry = (*Layers)[Index].IsValid() ? (*Layers)[Index]->AsObject() : nullptr;
        const FString Agent = Entry ? GetJsonStringField(Entry, TEXT("agent"), TEXT("rain")).ToLower() : FString();
        if (!Entry || (Agent != TEXT("rain") && Agent != TEXT("dust") && Agent != TEXT("splash")))
        {
            OutWhy = FString::Printf(TEXT("layers[%d] needs materialPath and agent rain, dust or splash."), Index);
            return false;
        }
        FLayer& Layer = Out.AddDefaulted_GetRef();
        Layer.Agent = Agent == TEXT("rain") ? EAgent::Rain : Agent == TEXT("dust") ? EAgent::Dust : EAgent::Splash;
        Layer.MaterialPath = SanitizeProjectRelativePath(GetJsonStringField(Entry, TEXT("materialPath")));
        Layer.Lay.Material = Layer.MaterialPath.IsEmpty() ? nullptr : Cast<UMaterialInterface>(McpLoadAsset(Layer.MaterialPath));
        const UMaterial* Base = Layer.Lay.Material ? Layer.Lay.Material->GetMaterial() : nullptr;
        if (!Base || Base->MaterialDomain != MD_DeferredDecal)
        {
            OutWhy = FString::Printf(TEXT("layers[%d].materialPath '%s' is not a decal material: make one with material create_material kind decal."), Index, *GetJsonStringField(Entry, TEXT("materialPath")));
            OutCode = Base ? TEXT("DECAL_MATERIAL_REQUIRED") : TEXT("MATERIAL_NOT_FOUND");
            return false;
        }
        Layer.Lay.Width = FMath::Clamp(GetJsonNumberField(Entry, TEXT("widthCm"), 150.0), 1.0, 10000.0);
        Layer.Lay.Height = FMath::Clamp(GetJsonNumberField(Entry, TEXT("heightCm"), Layer.Agent == EAgent::Rain ? 300.0 : 150.0), 1.0, 10000.0);
        Layer.Lay.Depth = FMath::Clamp(GetJsonNumberField(Entry, TEXT("depthCm"), 60.0), 1.0, 1000.0);
        // Each layer its own sort order unless asked: overlapping layers never leave their draw order to chance.
        Layer.Lay.SortOrder = static_cast<int32>(GetJsonNumberField(Entry, TEXT("sortOrder"), Index));
        Layer.Lay.Folder = GetJsonStringField(Payload, TEXT("folder"), TEXT("Weathering"));
        Layer.Count = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Entry, TEXT("count"), 12.0)), 1, 100);
        Layer.MinShare = FMath::Clamp(GetJsonNumberField(Entry, TEXT("minShare"), 0.3), 0.0, 1.0);
        Layer.Spacing = FMath::Max(1.0, GetJsonNumberField(Entry, TEXT("spacingCm"), 0.8 * FMath::Min(Layer.Lay.Width, Layer.Lay.Height)));
    }
    return true;
}
} // namespace

bool HandleCompileWeathering(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const double Start = FPlatformTime::Seconds();
    const auto Fail = [&](const FString& Why, const FString& Code) {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    };
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World) return Fail(TEXT("No level is open to weather."), TEXT("NO_WORLD"));
    TArray<AActor*> Targets;
    for (const FString& Name : McpGetStringListField(Payload, TEXT("actors"), TEXT("")))
    {
        AActor* Actor = FindActorByNameInWorldForMcp(World, Name, true);
        if (!Actor) return Fail(FString::Printf(TEXT("No actor '%s' to weather."), *Name), TEXT("ACTOR_NOT_FOUND"));
        Targets.AddUnique(Actor);
    }
    if (Targets.Num() == 0) return Fail(TEXT("actors names at least one actor to weather."), TEXT("INVALID_ARGUMENT"));
    TArray<FLayer> Layers;
    FString Why, Code;
    if (!ReadLayers(Payload, Layers, Why, Code)) return Fail(Why, Code);
    FWearSpec Wear;
    bool bWear = false;
    if (!ReadWear(Payload, Wear, bWear, Why) && bWear) return Fail(Why, TEXT("INVALID_ARGUMENT"));

    FTraceSpec Spec;
    Spec.Particles = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("particles"), 6000.0)), 100, 30000);
    Spec.RainDirection = ExtractVectorField(Payload, TEXT("rainDirection"), Spec.RainDirection);
    Spec.Seed = static_cast<int32>(GetJsonNumberField(Payload, TEXT("seed"), 1.0));
    // With wear, deposits are binned on the wear map's own cells: a decal for each cell given a layer.
    Spec.CellCm = bWear ? Wear.CellCm : FMath::Clamp(GetJsonNumberField(Payload, TEXT("cellCm"), 50.0), 5.0, 1000.0);
    Spec.Deadline = Start + 18.0;
    TMap<EAgent, FBins> Traced;
    TSharedPtr<FJsonObject> Agents = MakeShared<FJsonObject>();
    for (const FLayer& Layer : Layers)
    {
        if (!Traced.Contains(Layer.Agent))
        {
            Spec.Agent = Layer.Agent;
            const FBins& Bins = Traced.Add(Layer.Agent, Trace(World, Targets, Spec));
            const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetNumberField(TEXT("shot"), Bins.Shot);
            Row->SetNumberField(TEXT("landed"), Bins.Landed);
            Row->SetNumberField(TEXT("sheltered"), Bins.Sheltered);
            Row->SetNumberField(TEXT("cells"), Bins.Cells.Num());
            Row->SetBoolField(TEXT("timedOut"), Bins.bTimedOut);
            Agents->SetObjectField(AgentName(Layer.Agent), Row);
        }
    }

    const FWearPlan Plan = bWear ? LayWear(Wear, Traced, Start + 25.0) : FWearPlan();
    if (bWear && !Plan.bSolved) return Fail(TEXT("The wear could not be laid: ") + Plan.Why + TEXT(". Nothing was laid."), TEXT("WEAR_UNSOLVED"));
    const bool bDry = GetJsonBoolField(Payload, TEXT("dryRun"), false);
    const FString Label = GetJsonStringField(Payload, TEXT("label"), TEXT("Weathering"));
    TSet<FString> Taken;
    for (TActorIterator<AActor> It(World); It; ++It) Taken.Add(It->GetActorLabel());
    int32 Counter = 0, Spotted = 0;
    FRandomStream Random(Spec.Seed + 104729);
    McpDecalPlacement::FDrawnMeshes Meshes;
    TArray<ADecalActor*> Laid;
    TArray<TSharedPtr<FJsonValue>> LayerRows;
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    {
        TOptional<FMcpScopedEditorTransaction> Transaction;
        if (!bDry) Transaction.Emplace(FText::FromString(TEXT("Compile Weathering")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        for (int32 Index = 0; Index < Layers.Num(); ++Index)
        {
            const FLayer& Layer = Layers[Index];
            TArray<TSharedPtr<FJsonValue>> Spots;
            for (const FSpot& Spot : bWear ? Plan.Spots[Index] : Pick(Traced[Layer.Agent], Layer.MinShare, Layer.Spacing, Layer.Count))
            {
                // Onto the drawn surface under the cell's mean, square to it.
                const FVector From = Spot.Position + Spot.Normal * 50.0, To = Spot.Position - Spot.Normal * 50.0;
                FHitResult Hit;
                FVector Point = Spot.Position, Normal = Spot.Normal;
                if (World->LineTraceSingleByChannel(Hit, From, To, ECC_Visibility, FCollisionQueryParams(SCENE_QUERY_STAT(McpWeatherSnap), true)) && Targets.Contains(Hit.GetActor()))
                {
                    Point = Hit.ImpactPoint;
                    Normal = Hit.ImpactNormal;
                    McpDecalPlacement::DrawnHit(Hit, From, To, Meshes, Point);
                }
                // Streaks run down: a rain decal stays upright; dust and splash turn at random about the surface.
                FRotator Rotation = McpDecalPlacement::SurfaceRotation(Normal, Layer.Agent == EAgent::Rain ? 0.0 : 360.0 * Random.FRand());
                const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
                if (!bDry)
                {
                    ADecalActor* Decal = McpDecalPlacement::SpawnDecal(World, Layer.Lay, Point, Rotation, 1.0, McpDecalPlacement::NextDecalLabel(Label, Taken, Counter));
                    if (!Decal) continue;
                    Laid.Add(Decal);
                    Row->SetStringField(TEXT("name"), Decal->GetActorLabel());
                }
                Row->SetArrayField(TEXT("location"), McpHandlerUtils::RoundedVectorToJsonArray(Point));
                Row->SetArrayField(TEXT("normal"), McpHandlerUtils::RoundedVectorToJsonArray(Normal));
                Row->SetNumberField(TEXT("share"), FMath::RoundToDouble(Spot.Share * 1000.0) / 1000.0);
                Row->SetStringField(TEXT("on"), Spot.Actor ? Spot.Actor->GetActorLabel() : FString());
                Spots.Add(MakeShared<FJsonValueObject>(Row));
                ++Spotted;
            }
            const TSharedPtr<FJsonObject> LayerRow = MakeShared<FJsonObject>();
            LayerRow->SetStringField(TEXT("materialPath"), Layer.MaterialPath);
            LayerRow->SetStringField(TEXT("agent"), AgentName(Layer.Agent));
            LayerRow->SetNumberField(TEXT("sortOrder"), Layer.Lay.SortOrder.GetValue());
            LayerRow->SetNumberField(TEXT("count"), Spots.Num());
            LayerRow->SetArrayField(TEXT("spots"), Spots);
            LayerRows.Add(MakeShared<FJsonValueObject>(LayerRow));
        }
        if (Transaction.IsSet() && Laid.Num() > 0) Transaction->DescribeInto(Result);
    }
    Result->SetObjectField(TEXT("agents"), Agents);
    if (bWear)
    {
        const TSharedPtr<FJsonObject> WearRow = MakeShared<FJsonObject>();
        WearRow->SetNumberField(TEXT("planes"), Plan.Planes);
        WearRow->SetNumberField(TEXT("cells"), Plan.Cells);
        WearRow->SetNumberField(TEXT("required"), Plan.Required);
        WearRow->SetNumberField(TEXT("laid"), Plan.Laid);
        WearRow->SetNumberField(TEXT("backtracks"), Plan.Backtracks);
        Result->SetObjectField(TEXT("wear"), WearRow);
    }
    Result->SetArrayField(TEXT("layers"), LayerRows);
    TArray<FString> Names;
    for (const ADecalActor* Decal : Laid) Names.Add(Decal->GetActorLabel());
    if (!bDry) Result->SetArrayField(TEXT("affectedActors"), McpHandlerUtils::ToJsonStringArray(Names));
    Result->SetNumberField(TEXT("placed"), Laid.Num());
    // The proof: audit_decals on what was laid (a dry run lays nothing to judge).
    const TSharedPtr<FJsonObject> Proof = bDry ? nullptr : AuditDecals(World, Laid, Payload);
    if (Proof) Result->SetObjectField(TEXT("proof"), Proof);
    const FString Verdict = Proof ? Proof->GetStringField(TEXT("verdict")) : FString(TEXT("not_run"));
    Result->SetStringField(TEXT("verdict"), Verdict);
    Result->SetNumberField(TEXT("seconds"), FMath::RoundToDouble((FPlatformTime::Seconds() - Start) * 100.0) / 100.0);
    if (!bDry && Laid.Num() == 0)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, TEXT("No weathering laid: no agent reached the actors (see agents: sheltered or missed)."), Result, TEXT("NOTHING_PLACED"));
        return true;
    }
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s %d weathering decal(s) on %d actor(s); proof %s."), bDry ? TEXT("Would lay") : TEXT("Laid"),
                                                                          bDry ? Spotted : Laid.Num(), Targets.Num(), *Verdict), Result);
    return true;
}
} // namespace McpWeathering
