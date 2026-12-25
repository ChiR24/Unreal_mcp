// Copyright (c) 2025 EngineWire Contributors
//
// manage_pcg compile_biome: the biome the call states solved over the level's own ground, its landmarks laid by their
// relations first (McpBiomeLandmarks.h) and its plants grown round them (McpBiome::Solve), written as a PCG graph on an
// actor of its own, generated, and proved by verify_biome on what the generation spawned.

#include "Biome/McpBiomeHandlers.h"

#if MCP_HAS_PCG
#include "Components/BoxComponent.h"
#include "UObject/StrongObjectPtr.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "Decompile/McpPcgGeneration.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Safety/McpSafeOperations.h"
#include "ScopedTransaction.h"

namespace McpBiome
{
TArray<TStrongObjectPtr<UObject>> KeepBiomeMeshes(const FSpec& Spec)
{
    TArray<TStrongObjectPtr<UObject>> Kept;
    for (const TArray<UStaticMesh*>* Meshes : {&Spec.Meshes, &Spec.LandmarkMeshes})
        for (UStaticMesh* Mesh : *Meshes) if (Mesh) Kept.Emplace(Mesh);
    return Kept;
}

namespace
{
TSharedPtr<FJsonObject> BiomeSpeciesReport(const FSpec& Spec, const FResult& Solved)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 Index = 0; Index < Spec.Species.Num(); ++Index)
    {
        const FSpeciesResult& Row = Solved.Species[Index];
        TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
        Entry->SetStringField(TEXT("name"), Spec.Species[Index].Name);
        Entry->SetNumberField(TEXT("wanted"), Row.Wanted);
        Entry->SetNumberField(TEXT("placed"), Row.Placed);
        Entry->SetNumberField(TEXT("suitableHa"), FMath::RoundToDouble(Row.SuitableHa * 1000.0) / 1000.0);
        Entry->SetStringField(TEXT("stop"), StopName(Row.Stop));
        if (Row.Stop == EStop::Room) Entry->SetStringField(TEXT("stoppedBy"), Row.StoppedBy());
        if (Row.Evicted > 0) Entry->SetNumberField(TEXT("evicted"), Row.Evicted);
        if (Row.OffGround > 0) Entry->SetNumberField(TEXT("offGround"), Row.OffGround);
        Rows.Add(MakeShared<FJsonValueObject>(Entry));
    }
    Out->SetArrayField(TEXT("species"), Rows);
    return Out;
}

// The biome's own actor: a box as wide as the bounds (no collision, nothing drawn) gives its PCG component the bounds.
AActor* BiomeActor(UWorld* World, const FString& Name, const FSpec& Spec, const FGround& Ground)
{
    double Low = TNumericLimits<double>::Max(), High = -TNumericLimits<double>::Max();
    for (int32 Index = 0; Index < Ground.Z.Num(); ++Index)
    {
        Low = Ground.Valid[Index] ? FMath::Min(Low, Ground.Z[Index]) : Low;
        High = Ground.Valid[Index] ? FMath::Max(High, Ground.Z[Index]) : High;
    }
    const FVector Center(Spec.Bounds.GetCenter(), 0.5 * (Low + High));
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transactional;
    AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform(Center), Params);
    UBoxComponent* Box = Actor ? NewObject<UBoxComponent>(Actor, TEXT("BiomeBounds"), RF_Transactional) : nullptr;
    if (!Box)
    {
        return nullptr;
    }
    Box->SetBoxExtent(FVector(0.5 * Spec.Bounds.GetSize(), FMath::Max(100.0, 0.5 * (High - Low) + 100.0)));
    Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Box->SetHiddenInGame(true);
    Actor->SetRootComponent(Box);
    Actor->AddInstanceComponent(Box);
    Box->RegisterComponent();
    Actor->SetActorLocation(Center);
    Actor->SetActorLabel(Name);
    Actor->SetFolderPath(TEXT("Biomes"));
    return Actor;
}

struct FPendingBiome
{
    FSpec Spec;
    FRequest Request;
    FResult Solved;
    FLandmarkSolve Laid;
    TSharedPtr<FJsonObject> Layout;
    FString Name;
    FString GraphPath;
    int32 ObstacleSamples = 0;
    double Start = 0.0;
    TWeakObjectPtr<UWorld> World;
    TArray<TStrongObjectPtr<UObject>> KeptMeshes;
    TWeakObjectPtr<AActor> Target;
    TWeakObjectPtr<ULevel> Level;
};

// The rest of compile_biome on the game thread once the plants are solved: the graph written and generated, then proved.
void BuildBiome(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket,
                const FPendingBiome& P)
{
    FString Error, Code;
    // The level may have changed while the plants were solved: the biome actor is looked up and judged again.
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    AActor* Actor = World == P.World.Get() ? FindActorByNameInWorldForMcp(World, P.Name, true) : nullptr;
    UPCGComponent* Component = Actor ? Actor->FindComponentByClass<UPCGComponent>() : nullptr;
    if (!World || World != P.World.Get() || (Actor && (!Component || Component->IsGenerating() || !Actor->GetRootComponent() || Actor->GetRootComponent()->GetFName() != TEXT("BiomeBounds"))))
    {
        Bridge->SendAutomationError(Socket, RequestId, World != P.World.Get() ? FString(TEXT("The editor's level changed while the biome was solved: compile again."))
            : FString::Printf(TEXT("'%s' is in the level and is no biome compile_biome made: pick another actorName."), *P.Name), World != P.World.Get() ? TEXT("WORLD_CHANGED") : TEXT("ACTOR_NAME_TAKEN"));
        return;
    }
    const UPCGGraph* Had = Component ? Component->GetGraph() : nullptr;
    const bool bOwnGraph = Had && Had->GetOutermost()->GetName() == (P.GraphPath.Contains(TEXT(".")) ? FPackageName::ObjectPathToPackageName(P.GraphPath) : P.GraphPath);
    TSharedPtr<FJsonObject> Result = BiomeSpeciesReport(P.Spec, P.Solved);
    if (P.Spec.Landmarks.Num() > 0)
    {
        Result->SetObjectField(TEXT("layout"), P.Layout->GetObjectField(TEXT("layout")));
    }
    Result->SetNumberField(TEXT("instances"), P.Solved.Instances.Num());
    TSharedPtr<FJsonObject> GroundOut = MakeShared<FJsonObject>();
    GroundOut->SetNumberField(TEXT("samples"), P.Request.Ground.Valid.Num());
    GroundOut->SetNumberField(TEXT("groundSamples"), P.Request.Ground.Valid.Num() - P.Request.Ground.Valid.FilterByPredicate([](uint8 V) { return V == 0; }).Num());
    GroundOut->SetNumberField(TEXT("obstacleSamples"), P.ObstacleSamples);
    GroundOut->SetNumberField(TEXT("cellCm"), P.Request.Ground.Cell);
    Result->SetObjectField(TEXT("ground"), GroundOut);
    const bool bDryRun = GetJsonBoolField(Payload, TEXT("dryRun"), false);
    if (bDryRun || P.Solved.Instances.Num() + P.Laid.Poses.Num() == 0)
    {
        Result->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - P.Start) * 1000.0));
        Bridge->SendAutomationResponse(Socket, RequestId, bDryRun, bDryRun ? FString::Printf(TEXT("Solved %d instance(s); dryRun built nothing."), P.Solved.Instances.Num())
            : FString(TEXT("Nothing could be placed: no ground in the bounds meets any species' rules (species[].stop says why for each).")), Result, bDryRun ? FString() : FString(TEXT("NOTHING_PLACED")));
        return;
    }
    bool bCreated = false, bSaved = false;
    UPCGGraph* Graph = McpPCGHandlers::CreateOrReusePCGGraph(P.GraphPath, bOwnGraph, false, bCreated, bSaved, Error, Code);
    if (!Graph)
    {
        Bridge->SendAutomationError(Socket, RequestId, Code == TEXT("ASSET_ALREADY_EXISTS") ? Error + TEXT(" compile_biome reuses only the graph of the biome it rebuilds: pick another graphPath.") : Error, Code);
        return;
    }
    UTransactor* Trans = GEditor ? GEditor->Trans : nullptr;
    const bool bOutermost = Trans && !GEditor->IsTransactionActive();
    const FText Title = FText::FromString(FString::Printf(TEXT("Compile biome %s"), *P.Name));
    bool bWritten = false;
    {
        const FScopedTransaction Transaction(Title);
        Actor = Actor ? Actor : BiomeActor(World, P.Name, P.Spec, P.Request.Ground);
        Component = Component ? Component : (Actor ? McpPCGHandlers::CreatePCGComponent(Actor, TEXT("BiomePCG")) : nullptr);
        bWritten = Component && WriteGraph(Graph, P.Spec, P.Solved, P.Laid.Poses, Error);
        if (bWritten)
        {
            Component->Modify();
            Component->SetGraphLocal(Graph);
        }
    }
    if (!bWritten)
    {
        // The step is undone while it is still the editor's last one, so the level and the graph are as they were.
        const int32 Last = bOutermost ? Trans->GetQueueLength() - 1 : INDEX_NONE;
        const FTransaction* Top = Last >= 0 ? Trans->GetTransaction(Last) : nullptr;
        const bool bUndone = Top && Trans->GetUndoCount() == 0 && Top->GetTitle().EqualTo(Title) && GEditor->UndoTransaction(false);
        if (bCreated)
        {
            McpSafeOperations::McpDeleteAssetAndFile(Graph->GetPathName());
        }
        Bridge->SendAutomationError(Socket, RequestId, (Error.IsEmpty() ? FString(TEXT("The biome actor or its PCG component could not be made.")) : Error) +
            (bUndone ? TEXT(" Nothing was left changed.") : TEXT(" What was written stands (another edit shares its undo step): undo in the editor.")), TEXT("CREATE_FAILED"));
        return;
    }
    if (!McpPCGHandlers::SaveGraphIfRequested(Graph, GetJsonBoolField(Payload, TEXT("save"), true), bSaved, Error))
    {
        Bridge->SendAutomationError(Socket, RequestId, Error + TEXT(" The biome stands in the level unsaved (undo takes it back)."), TEXT("SAVE_FAILED"));
        return;
    }
    Result->SetStringField(TEXT("graphPath"), Graph->GetPathName());
    Result->SetBoolField(TEXT("graphSaved"), bSaved);
    Result->SetStringField(TEXT("actorName"), Actor->GetActorLabel());
    const auto Generation = MakeShared<McpPCGHandlers::FGeneration>(*Component, true);
    // The generation runs over the next frames; the proof is read once it ends, or after 20 s with the verdict not_run.
    TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(Bridge);
    const TWeakObjectPtr<UWorld> TargetWorld(World);
    const TSharedRef<FSpec> Kept = MakeShared<FSpec>(P.Spec);
    const double GiveUp = FPlatformTime::Seconds() + 20.0, Start = P.Start;
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakBridge, Generation, TargetWorld, Kept, Result, RequestId, Socket, Start, GiveUp](float) -> bool {
        UPCGComponent* Live = Generation->Component.Get();
        const bool bDone = Generation->Complete(TargetWorld.Get()) && FPlatformTime::Seconds() <= GiveUp;
        if (!bDone && Generation->Current(TargetWorld.Get()) && Live->IsGenerating() && WeakBridge.IsValid() && FPlatformTime::Seconds() < GiveUp) return true;
        UEngineWireSubsystem* Self = WeakBridge.Get();
        if (!Self) return false;
        Self->RunLatentReply(RequestId, TEXT("manage_pcg compile_biome"), [=]() {
        if (!bDone || !Generation->Complete(McpHandlerUtils::GetEditorWorld()) || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Generation->Owner.Get())) {
            Self->SendAutomationError(Socket, RequestId, TEXT("Biome generation incomplete or superseded."), TEXT("GENERATION_INCOMPLETE")); return;
        }
        FString Verdict = TEXT("not_run"), Summary = TEXT("the PCG generation did not finish within 20 s; run verify_biome once it has");
        Result->SetObjectField(TEXT("proof"), Verify(Live->GetWorld(), *Kept, Live->GetOwner(), Verdict, Summary));
        Result->SetBoolField(TEXT("generated"), bDone);
        Result->SetStringField(TEXT("verdict"), Verdict);
        Result->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Start) * 1000.0));
        const FString Message = FString::Printf(TEXT("Compiled %.0f instance(s) into %s; proof: %s, %s."), Result->GetNumberField(TEXT("instances")),
                                                *Result->GetStringField(TEXT("graphPath")), *Verdict, *Summary);
        Self->SendAutomationResponse(Socket, RequestId, true, Message, Result);
        });
        return false;
    }), 0.0f);
}
} // namespace

bool HandleCompileBiome(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const double Start = FPlatformTime::Seconds();
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    FSpec Spec;
    FString Error, Code;
    if (!World || !ReadSpec(World, Payload, Spec, Error, Code))
    {
        Bridge->SendAutomationError(Socket, RequestId, World ? Error : FString(TEXT("No editor world.")), World ? Code : FString(TEXT("WORLD_NOT_FOUND")));
        return true;
    }
    const FString Name = Payload->HasField(TEXT("actorName")) ? GetJsonStringField(Payload, TEXT("actorName")) : FString(TEXT("Biome"));
    const FString GraphPath = Payload->HasField(TEXT("graphPath")) ? GetJsonStringField(Payload, TEXT("graphPath")) : FString::Printf(TEXT("/Game/PCG/%s_Biome"), *Name);
    AActor* Actor = FindActorByNameInWorldForMcp(World, Name, true);
    UPCGComponent* Component = Actor ? Actor->FindComponentByClass<UPCGComponent>() : nullptr;
    // Only a biome compile_biome made is rebuilt (its root is the BiomeBounds box), never another actor's PCG.
    if (Actor && (!Component || !Actor->GetRootComponent() || Actor->GetRootComponent()->GetFName() != TEXT("BiomeBounds")))
    {
        Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is in the level and is no biome compile_biome made: pick another actorName."), *Name), TEXT("ACTOR_NAME_TAKEN"));
        return true;
    }
    int32 ObstacleSamples = 0;
    FRequest Request;
    Request.Ground = ReadGround(World, Spec, Actor, ObstacleSamples);
    Request.Species = Spec.Species;
    Request.Roads = Spec.Roads;
    Request.Sightlines = Spec.Sightlines;
    Request.Seed = Spec.Seed;
    Request.MaxInstances = Spec.MaxInstances;
    // The landmarks first, by their relations; the plants then grow round them.
    FLandmarkSolve Laid;
    const TSharedPtr<FJsonObject> Layout = MakeShared<FJsonObject>();
    if (Spec.Landmarks.Num() > 0 && !LayLandmarks(World, Spec, Request, Laid, Layout))
    {
        Bridge->SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("The landmarks have no layout: %s."), *Laid.Why), Layout,
                                       Laid.bNoSolver ? TEXT("SOLVER_UNAVAILABLE") : TEXT("LANDMARKS_INFEASIBLE"));
        return true;
    }
    // The plants are solved on a worker (up to 12 s), so the editor keeps drawing; the rest goes on on the game thread.
    const TSharedRef<FPendingBiome> Pending = MakeShared<FPendingBiome>();
    *Pending = FPendingBiome{MoveTemp(Spec), MoveTemp(Request), FResult(), MoveTemp(Laid), Layout, Name, GraphPath, ObstacleSamples, Start, World, {}, Actor, World->GetCurrentLevel()};
    Pending->Request.Deadline = FPlatformTime::Seconds() + 12.0;
    Pending->KeptMeshes = KeepBiomeMeshes(Pending->Spec);
    const TWeakObjectPtr<UEngineWireSubsystem> Owner(Bridge);
    Async(EAsyncExecution::ThreadPool, [Pending, Owner, RequestId, Payload, Socket]()
    {
        Pending->Solved = Solve(Pending->Request);
        AsyncTask(ENamedThreads::GameThread, [Pending, Owner, RequestId, Payload, Socket]()
        {
            // The graph written holds the meshes from the build on; until it has run they stay rooted.
            UEngineWireSubsystem* Self = Owner.Get();
            if (!Self) return;
            // Built as the request: the caller's paths, save checks, undo and change journal hold for what it writes. That
            // may be on the editor's next tick, so the build holds what it uses.
            Self->RunLatentReply(RequestId, TEXT("manage_pcg compile_biome"), [Self, RequestId, Payload, Socket, Pending]()
                                 {
                                     UWorld* Current = McpHandlerUtils::GetEditorWorld();
                                     if (!Current || Pending->World.Get() != Current || Pending->Level.Get() != Current->GetCurrentLevel() ||
                                         Pending->Target.IsStale() || Pending->Target.Get() != FindActorByNameInWorldForMcp(Current, Pending->Name, true)) {
                                         Self->SendAutomationError(Socket, RequestId, TEXT("Biome target changed; solve discarded."), TEXT("CONFLICT")); return;
                                     }
                                     KeepOnGround(Current, Pending->Spec, Pending->Name, Pending->Solved);
                                     BuildBiome(Self, RequestId, Payload, Socket, *Pending);
                                 });
        });
    });
    return true;
}
} // namespace McpBiome
#endif
