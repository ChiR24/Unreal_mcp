// Copyright (c) 2025 EngineWire Contributors
//
// manage_pcg compile_biome: the biome the call states solved over the level's own ground, its landmarks laid by their
// relations first (McpBiomeLandmarks.h) and its plants grown round them (McpBiome::Solve), written as a PCG graph on an
// actor of its own, generated, and proved by verify_biome on what the generation spawned.

#include "Biome/McpBiomeHandlers.h"

#if MCP_HAS_PCG
#include "Components/BoxComponent.h"
#include "Containers/Ticker.h"
#include "ScopedTransaction.h"

namespace McpBiome
{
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
    if (Actor && !Component)
    {
        Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is in the level and is no biome (it has no PCG component): pick another actorName."), *Name), TEXT("NAME_TAKEN"));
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
    // The landmarks first, by their relations (plan E1); the plants then grow round them.
    FLandmarkSolve Laid;
    const TSharedPtr<FJsonObject> Layout = MakeShared<FJsonObject>();
    if (Spec.Landmarks.Num() > 0 && !LayLandmarks(World, Spec, Request, Laid, Layout))
    {
        Bridge->SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("The landmarks have no layout: %s."), *Laid.Why), Layout,
                                       Laid.bNoSolver ? TEXT("SOLVER_UNAVAILABLE") : TEXT("LANDMARKS_INFEASIBLE"));
        return true;
    }
    Request.Deadline = FPlatformTime::Seconds() + 12.0;
    const FResult Solved = Solve(Request);
    TSharedPtr<FJsonObject> Result = BiomeSpeciesReport(Spec, Solved);
    if (Spec.Landmarks.Num() > 0)
    {
        Result->SetObjectField(TEXT("layout"), Layout->GetObjectField(TEXT("layout")));
    }
    Result->SetNumberField(TEXT("instances"), Solved.Instances.Num());
    TSharedPtr<FJsonObject> GroundOut = MakeShared<FJsonObject>();
    GroundOut->SetNumberField(TEXT("samples"), Request.Ground.Valid.Num());
    GroundOut->SetNumberField(TEXT("groundSamples"), Request.Ground.Valid.Num() - Request.Ground.Valid.FilterByPredicate([](uint8 V) { return V == 0; }).Num());
    GroundOut->SetNumberField(TEXT("obstacleSamples"), ObstacleSamples);
    GroundOut->SetNumberField(TEXT("cellCm"), Request.Ground.Cell);
    Result->SetObjectField(TEXT("ground"), GroundOut);
    const bool bDryRun = GetJsonBoolField(Payload, TEXT("dryRun"), false);
    if (bDryRun || Solved.Instances.Num() + Laid.Poses.Num() == 0)
    {
        Result->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Start) * 1000.0));
        Bridge->SendAutomationResponse(Socket, RequestId, bDryRun, bDryRun ? FString::Printf(TEXT("Solved %d instance(s); dryRun built nothing."), Solved.Instances.Num())
            : FString(TEXT("Nothing could be placed: no ground in the bounds meets any species' rules (species[].stop says why for each).")), Result, bDryRun ? FString() : FString(TEXT("NOTHING_PLACED")));
        return true;
    }
    bool bCreated = false, bSaved = false;
    UPCGGraph* Graph = McpPCGHandlers::CreateOrReusePCGGraph(GraphPath, true, false, bCreated, bSaved, Error, Code);
    if (!Graph)
    {
        Bridge->SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    {
        const FScopedTransaction Transaction(FText::FromString(FString::Printf(TEXT("Compile biome %s"), *Name)));
        Actor = Actor ? Actor : BiomeActor(World, Name, Spec, Request.Ground);
        Component = Component ? Component : (Actor ? McpPCGHandlers::CreatePCGComponent(Actor, TEXT("BiomePCG")) : nullptr);
        if (!Component || !WriteGraph(Graph, Spec, Solved, Laid.Poses, Error))
        {
            Bridge->SendAutomationError(Socket, RequestId, Error.IsEmpty() ? FString(TEXT("The biome actor or its PCG component could not be made.")) : Error, TEXT("CREATE_FAILED"));
            return true;
        }
        Component->Modify();
        Component->SetGraphLocal(Graph);
    }
    if (!McpPCGHandlers::SaveGraphIfRequested(Graph, GetJsonBoolField(Payload, TEXT("save"), true), bSaved, Error))
    {
        Bridge->SendAutomationError(Socket, RequestId, Error, TEXT("SAVE_FAILED"));
        return true;
    }
    Result->SetStringField(TEXT("graphPath"), Graph->GetPathName());
    Result->SetBoolField(TEXT("graphSaved"), bSaved);
    Result->SetStringField(TEXT("actorName"), Actor->GetActorLabel());
    Component->GenerateLocal(true);
    // The generation runs over the next frames; the proof is read once it ends, or after 20 s with the verdict not_run.
    TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(Bridge);
    TWeakObjectPtr<UPCGComponent> WeakComponent(Component);
    const TSharedRef<FSpec> Kept = MakeShared<FSpec>(Spec);
    const double GiveUp = FPlatformTime::Seconds() + 20.0;
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakBridge, WeakComponent, Kept, Result, RequestId, Socket, Start, GiveUp](float) -> bool {
        UPCGComponent* Live = WeakComponent.Get();
        const bool bDone = Live && !Live->IsGenerating() && Live->bGenerated;
        if (!bDone && Live && WeakBridge.IsValid() && FPlatformTime::Seconds() < GiveUp)
        {
            return true;
        }
        UEngineWireSubsystem* Self = WeakBridge.Get();
        if (!Self)
        {
            return false;
        }
        FString Verdict = TEXT("not_run"), Summary = TEXT("the PCG generation did not finish within 20 s; run verify_biome once it has");
        if (bDone)
        {
            Result->SetObjectField(TEXT("proof"), Verify(Live->GetWorld(), *Kept, Live->GetOwner(), Verdict, Summary));
        }
        Result->SetBoolField(TEXT("generated"), bDone);
        Result->SetStringField(TEXT("verdict"), Verdict);
        Result->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Start) * 1000.0));
        const FString Message = FString::Printf(TEXT("Compiled %.0f instance(s) into %s; proof: %s, %s."), Result->GetNumberField(TEXT("instances")),
                                                *Result->GetStringField(TEXT("graphPath")), *Verdict, *Summary);
        Self->RunLatentReply(RequestId, TEXT("manage_pcg compile_biome"), [&]() { Self->SendAutomationResponse(Socket, RequestId, true, Message, Result); });
        return false;
    }), 0.0f);
    return true;
}
} // namespace McpBiome
#endif
