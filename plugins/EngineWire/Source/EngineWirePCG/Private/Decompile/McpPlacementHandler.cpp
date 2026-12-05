// Copyright (c) 2025 EngineWire Contributors
//
// manage_pcg decompile_placement (McpPlacementDecompile.h): the static mesh actors named (actors, tag or folder)
// decompiled into a program, read as PCG rules, written to a graph on an actor of its own and generated; the proof
// compares each spawned instance with the hand-placed one nearest it, both ways, per mesh. With replace, the
// originals go once the proof passes, in the same undo step as the graph's actor.

#include "Decompile/McpPlacementGraph.h"

#if MCP_HAS_PCG
#include "Containers/Ticker.h"
#include "Engine/StaticMeshActor.h"
#include "ScopedTransaction.h"

namespace McpPlacement
{
namespace
{
TSharedPtr<FJsonObject> PartRow(const FPart& Part)
{
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    const auto Vec = [](const FVector& V) { return TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(V.X), MakeShared<FJsonValueNumber>(V.Y), MakeShared<FJsonValueNumber>(V.Z)}; };
    Row->SetStringField(TEXT("rule"), RuleName(Part.Rule));
    Row->SetStringField(TEXT("mesh"), Part.Mesh.ToString());
    Row->SetNumberField(TEXT("instances"), Part.Instances.Num());
    if (Part.Rule == ERule::Row || Part.Rule == ERule::Grid)
    {
        Row->SetArrayField(TEXT("start"), Vec(Part.A));
        Row->SetArrayField(Part.Rule == ERule::Row ? TEXT("step") : TEXT("rowStep"), Vec(Part.B));
    }
    if (Part.Rule == ERule::Grid)
    {
        Row->SetNumberField(TEXT("rows"), Part.N);
        Row->SetNumberField(TEXT("perRow"), Part.M);
        Row->SetArrayField(TEXT("step"), Vec(Part.C));
    }
    if (Part.Rule == ERule::Ring)
    {
        Row->SetArrayField(TEXT("centre"), Vec(Part.Centre));
        Row->SetNumberField(TEXT("radius"), Part.Radius);
        Row->SetNumberField(TEXT("startDeg"), Part.Start);
        Row->SetNumberField(TEXT("stepDeg"), Part.Step);
    }
    if (Part.Rule != ERule::Points)
    {
        Row->SetStringField(TEXT("turn"), Part.bAbsolute ? TEXT("absolute") : TEXT("along the spline"));
        const FRotator Turn = Part.Turn.Rotator();
        Row->SetArrayField(TEXT("rotation"), Vec(FVector(Turn.Pitch, Turn.Yaw, Turn.Roll)));
        Row->SetArrayField(TEXT("scale"), Vec(Part.Scale));
    }
    if (!Part.Why.IsEmpty()) Row->SetStringField(TEXT("why"), Part.Why);
    return Row;
}
} // namespace

bool HandleDecompilePlacement(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const double Began = FPlatformTime::Seconds();
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World)
    {
        Bridge->SendAutomationError(Socket, RequestId, TEXT("No editor world."), TEXT("WORLD_NOT_FOUND"));
        return true;
    }
    const TArray<AStaticMeshActor*> Actors = Selected(World, Payload);
    if (Actors.Num() < 2)
    {
        Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("decompile_placement needs at least 2 static mesh actors named by actors, tag or folder; found %d."), Actors.Num()), TEXT("NOT_ENOUGH_ACTORS"));
        return true;
    }
    FMcpCadOptions Options;
    Options.PositionTolerance = GetJsonNumberField(Payload, TEXT("positionToleranceCm"), 0.5);
    Options.AngleTolerance = GetJsonNumberField(Payload, TEXT("angleToleranceDeg"), 0.1);
    Options.ScaleTolerance = GetJsonNumberField(Payload, TEXT("scaleTolerance"), 1e-3);
    TArray<FMcpCadInstance> Instances;
    TMap<FName, TArray<FTransform>> Placed;
    FBox Bounds(ForceInit);
    for (const AStaticMeshActor* Actor : Actors)
    {
        const FTransform T = Actor->GetActorTransform();
        const FRotator R = T.Rotator();
        const FName Mesh(*Actor->GetStaticMeshComponent()->GetStaticMesh()->GetPathName());
        Instances.Add({Mesh, T.GetLocation(), FVector(R.Pitch, R.Yaw, R.Roll), T.GetScale3D()});
        Placed.FindOrAdd(Mesh).Add(T);
        Bounds += Actor->GetComponentsBoundingBox(true);
    }
    const FMcpCadResult Decompiled = McpCadDecompile(Instances, Options);
    if (!Decompiled.Error.IsEmpty() && Decompiled.Program.Op.IsNone())
    {
        Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The placement did not decompile: %s."), *Decompiled.Error), TEXT("DECOMPILE_FAILED"));
        return true;
    }
    TArray<FPart> Parts = McpPlacement::Parts(Decompiled.Program, Options);
    const FString Name = GetJsonStringField(Payload, TEXT("name"), TEXT("Decompiled"));
    const FString GraphPath = GetJsonStringField(Payload, TEXT("graphPath"), FString::Printf(TEXT("/Game/PCG/%s_Rules"), *Name));
    const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    Result->SetNumberField(TEXT("actors"), Actors.Num());
    Result->SetStringField(TEXT("program"), Decompiled.Program.ToString());
    Result->SetNumberField(TEXT("sizeBefore"), Decompiled.SizeBefore);
    Result->SetNumberField(TEXT("sizeAfter"), Decompiled.SizeAfter);
    const bool bDry = GetJsonBoolField(Payload, TEXT("dryRun"), false);
    AActor* Actor = bDry ? nullptr : FindActorByNameInWorldForMcp(World, Name, true);
    UPCGComponent* Component = Actor ? Actor->FindComponentByClass<UPCGComponent>() : nullptr;
    if (Actor && !Component)
    {
        Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' is in the level and has no PCG component: pick another name."), *Name), TEXT("NAME_TAKEN"));
        return true;
    }
    UPCGGraph* Graph = nullptr;
    if (!bDry)
    {
        bool bCreated = false, bSaved = false;
        FString Error, Code;
        Graph = McpPCGHandlers::CreateOrReusePCGGraph(GraphPath, true, false, bCreated, bSaved, Error, Code);
        const FScopedTransaction Transaction(FText::FromString(FString::Printf(TEXT("Decompile placement %s"), *Name)));
        Actor = Graph ? (Actor ? Actor : RulesActor(World, Name, Bounds)) : nullptr;
        Component = Actor ? (Component ? Component : McpPCGHandlers::CreatePCGComponent(Actor, TEXT("RulesPCG"))) : nullptr;
        if (!Component || !WriteGraph(Graph, Parts, Error))
        {
            Bridge->SendAutomationError(Socket, RequestId, Error.IsEmpty() ? FString(TEXT("The rules' actor or its PCG component could not be made.")) : Error, Code.IsEmpty() ? FString(TEXT("CREATE_FAILED")) : Code);
            return true;
        }
        Component->Modify();
        Component->SetGraphLocal(Graph);
        if (!McpPCGHandlers::SaveGraphIfRequested(Graph, GetJsonBoolField(Payload, TEXT("save"), true), bSaved, Error))
        {
            Bridge->SendAutomationError(Socket, RequestId, Error, TEXT("SAVE_FAILED"));
            return true;
        }
        Result->SetStringField(TEXT("graphPath"), Graph->GetPathName());
        Result->SetStringField(TEXT("actorName"), Actor->GetActorLabel());
    }
    TArray<TSharedPtr<FJsonValue>> Rows;
    TMap<FString, int32> ByRule;
    for (const FPart& Part : Parts)
    {
        Rows.Add(MakeShared<FJsonValueObject>(PartRow(Part)));
        ByRule.FindOrAdd(RuleName(Part.Rule)) += Part.Instances.Num();
    }
    Result->SetArrayField(TEXT("parts"), Rows);
    const TSharedPtr<FJsonObject> Covered = MakeShared<FJsonObject>();
    for (const TCHAR* Rule : {TEXT("row"), TEXT("grid"), TEXT("ring"), TEXT("points")}) Covered->SetNumberField(Rule, ByRule.FindRef(Rule));
    Result->SetObjectField(TEXT("instancesByRule"), Covered);
    if (bDry)
    {
        Result->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
        Bridge->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Decompiled %d actor(s) into %d part(s); dryRun built nothing."), Actors.Num(), Parts.Num()), Result);
        return true;
    }
    Component->GenerateLocal(true);
    // The generation runs over the next frames; the proof is read once it ends, or after 20 s with the verdict not_run.
    TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(Bridge);
    TWeakObjectPtr<UPCGComponent> WeakComponent(Component);
    TArray<TWeakObjectPtr<AStaticMeshActor>> Originals(Actors);
    const bool bReplace = GetJsonBoolField(Payload, TEXT("replace"), false);
    const double GiveUp = FPlatformTime::Seconds() + 20.0;
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([=](float) -> bool {
        UPCGComponent* Live = WeakComponent.Get();
        const bool bDone = Live && !Live->IsGenerating() && Live->bGenerated;
        if (!bDone && Live && WeakBridge.IsValid() && FPlatformTime::Seconds() < GiveUp) return true;
        UEngineWireSubsystem* Self = WeakBridge.Get();
        if (!Self) return false;
        FString Verdict = TEXT("not_run");
        if (bDone)
        {
            const FProof Proof = Prove(*Live->GetOwner(), Placed);
            // Each rule point is within the tolerance of its own instance; the spawned set may add the sampler's float error.
            const bool bPass = Proof.Meshes.Num() == 0 && Proof.Expected == Proof.Spawned && Proof.Position <= 2.0 * Options.PositionTolerance
                && Proof.Angle <= 2.0 * Options.AngleTolerance + 0.01 && Proof.Scale <= 2.0 * Options.ScaleTolerance;
            Verdict = bPass ? TEXT("pass") : TEXT("fail");
            const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
            Out->SetNumberField(TEXT("placed"), Proof.Expected);
            Out->SetNumberField(TEXT("spawned"), Proof.Spawned);
            Out->SetNumberField(TEXT("maxPositionErrorCm"), Proof.Position);
            Out->SetNumberField(TEXT("maxAngleErrorDeg"), Proof.Angle);
            Out->SetNumberField(TEXT("maxScaleError"), Proof.Scale);
            TArray<TSharedPtr<FJsonValue>> Off;
            for (const FString& Mesh : Proof.Meshes) Off.Add(MakeShared<FJsonValueString>(Mesh));
            Out->SetArrayField(TEXT("countsDifferFor"), Off);
            if (!Proof.WorstMesh.IsNone())
            {
                const auto Vec = [](const FVector& V) {
                    return TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(V.X), MakeShared<FJsonValueNumber>(V.Y), MakeShared<FJsonValueNumber>(V.Z)};
                };
                const TSharedPtr<FJsonObject> Worst = MakeShared<FJsonObject>();
                Worst->SetStringField(TEXT("mesh"), Proof.WorstMesh.ToString());
                Worst->SetStringField(TEXT("side"), Proof.bWorstPlaced ? TEXT("placed") : TEXT("spawned"));
                Worst->SetArrayField(TEXT("at"), Vec(Proof.WorstAt));
                Worst->SetArrayField(TEXT("nearestOther"), Vec(Proof.WorstNearest));
                Out->SetObjectField(TEXT("worst"), Worst);
            }
            Result->SetObjectField(TEXT("proof"), Out);
            int32 Removed = 0;
            if (bPass && bReplace)
            {
                const FScopedTransaction Transaction(FText::FromString(TEXT("Replace placement by its rules")));
                for (const TWeakObjectPtr<AStaticMeshActor>& Each : Originals)
                {
                    if (AStaticMeshActor* Original = Each.Get()) Removed += Original->GetWorld()->EditorDestroyActor(Original, true) ? 1 : 0;
                }
            }
            Result->SetNumberField(TEXT("replaced"), Removed);
        }
        Result->SetStringField(TEXT("verdict"), Verdict);
        Result->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
        const FString Message = FString::Printf(TEXT("Decompiled %d actor(s) into %d part(s) in %s; proof: %s."), Originals.Num(), Rows.Num(), *Result->GetStringField(TEXT("graphPath")), *Verdict);
        Self->RunLatentReply(RequestId, TEXT("manage_pcg decompile_placement"), [&]() { Self->SendAutomationResponse(Socket, RequestId, true, Message, Result); });
        return false;
    }), 0.0f);
    return true;
}
} // namespace McpPlacement
#endif
