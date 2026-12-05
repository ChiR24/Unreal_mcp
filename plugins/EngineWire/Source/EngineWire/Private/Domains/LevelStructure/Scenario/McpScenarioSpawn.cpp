// Copyright (c) 2025 EngineWire Contributors
//
// generate_scenario's level side (McpScenarioJob.h): each object's assets measured, the solved variants spawned as one
// undo step, and the reply.

#include "Domains/LevelStructure/Scenario/McpScenarioJob.h"

#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Materials/MaterialInterface.h"
#include "ScopedTransaction.h"

namespace McpScenario
{
namespace
{
TSharedPtr<FJsonValue> Point(const FVector& At)
{
    return MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(FMath::RoundToDouble(At.X * 10.0) / 10.0),
                                                                      MakeShared<FJsonValueNumber>(FMath::RoundToDouble(At.Y * 10.0) / 10.0),
                                                                      MakeShared<FJsonValueNumber>(FMath::RoundToDouble(At.Z * 10.0) / 10.0)});
}

const TCHAR* OutcomeName(EOutcome Outcome)
{
    switch (Outcome)
    {
    case EOutcome::Found: return TEXT("found");
    case EOutcome::Impossible: return TEXT("impossible");
    case EOutcome::Unsatisfied: return TEXT("unsatisfied");
    case EOutcome::Timeout: return TEXT("timeout");
    case EOutcome::Error: break;
    }
    return TEXT("error");
}

AActor* Spawn(UWorld* World, const FSpec& Spec, const FPlaced& Place, UObject* Asset, int32 Variant)
{
    const FObject& Object = Spec.Objects[Place.Object];
    UClass* Class = Cast<UClass>(Asset);
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const FRotator Turn(0.0, Place.Yaw, 0.0);
    AActor* Actor = World->SpawnActor(Class ? Class : AStaticMeshActor::StaticClass(), &Place.Location, &Turn, Params);
    if (!Actor)
    {
        return nullptr;
    }
    if (AStaticMeshActor* MeshActor = Class ? nullptr : Cast<AStaticMeshActor>(Actor))
    {
        UStaticMesh* Mesh = Cast<UStaticMesh>(Asset);
        MeshActor->GetStaticMeshComponent()->SetStaticMesh(Mesh);
        // A basic shape draws the editor's basic shape material, as one placed by hand does, unless the object names one.
        const FString MaterialPath = !Object.Material.IsEmpty() ? Object.Material
                                     : Mesh->GetPathName().StartsWith(TEXT("/Engine/BasicShapes/")) ? FString(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"))
                                                                                                     : FString();
        if (UMaterialInterface* Material = MaterialPath.IsEmpty() ? nullptr : LoadObject<UMaterialInterface>(nullptr, *MaterialPath))
        {
            MeshActor->GetStaticMeshComponent()->SetMaterial(0, Material);
        }
    }
    Actor->SetActorScale3D(FVector(Place.Scale));
    Actor->SetActorLabel(FString::Printf(TEXT("%s_%d_%s%d"), *Spec.Name, Variant, *Object.Id, Place.Instance));
    Actor->SetFolderPath(FName(*(TEXT("Scenarios/") + Spec.Name)));
    Actor->Tags.Add(FName(*(TEXT("mcp.scenario:") + Spec.Name)));
    Actor->Tags.Add(FName(*FString::Printf(TEXT("mcp.scenario:%s:%d"), *Spec.Name, Variant)));
    for (const FString& Tag : Object.Tags)
    {
        Actor->Tags.Add(FName(*Tag));
    }
    return Actor;
}

TSharedPtr<FJsonObject> Describe(const FSpec& Spec, const FSolved& Solved, int32 Variant, int32 Seed, const TArray<AActor*>& Spawned)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetNumberField(TEXT("index"), Variant);
    Out->SetNumberField(TEXT("seed"), Seed);
    Out->SetStringField(TEXT("outcome"), OutcomeName(Solved.Outcome));
    Out->SetNumberField(TEXT("solveMs"), FMath::RoundToDouble(Solved.Seconds * 1000.0));
    TArray<TSharedPtr<FJsonValue>> Actors, Conflict;
    for (int32 Index = 0; Index < Solved.Placed.Num(); ++Index)
    {
        const FPlaced& Place = Solved.Placed[Index];
        const FObject& Object = Spec.Objects[Place.Object];
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("id"), Object.Id);
        Row->SetNumberField(TEXT("instance"), Place.Instance);
        Row->SetStringField(Object.Meshes.Num() > 0 ? TEXT("mesh") : TEXT("class"), Object.Meshes.Num() > 0 ? Object.Meshes[Place.Choice] : Object.Classes[Place.Choice]);
        Row->SetField(TEXT("location"), Point(Place.Location));
        Row->SetNumberField(TEXT("yaw"), FMath::RoundToDouble(Place.Yaw * 10.0) / 10.0);
        Row->SetNumberField(TEXT("scale"), FMath::RoundToDouble(Place.Scale * 1000.0) / 1000.0);
        if (Spawned.IsValidIndex(Index) && Spawned[Index])
        {
            Row->SetStringField(TEXT("actor"), Spawned[Index]->GetActorLabel());
        }
        Actors.Add(MakeShared<FJsonValueObject>(Row));
    }
    Out->SetArrayField(TEXT("actors"), Actors);
    if (Solved.Conflict.Num() > 0)
    {
        for (const FString& Rule : Solved.Conflict) Conflict.Add(MakeShared<FJsonValueString>(Rule));
        Out->SetArrayField(TEXT("conflict"), Conflict);
        Out->SetBoolField(TEXT("minimal"), Solved.bMinimal);
    }
    return Out;
}

// What the first variant that kept no placement says about it.
FString Miss(const FJob& Job, const FSolved& Solved, int32 Variant)
{
    const FString Rules = FString::Join(Solved.Conflict, TEXT(", "));
    switch (Solved.Outcome)
    {
    case EOutcome::Impossible:
        return FString::Printf(TEXT(" Variant %d: no placement on the %.1f cm lattice exists, since %s cannot all hold%s."), Variant, Job.Problem.Step, *Rules,
                               Solved.bMinimal ? TEXT("") : TEXT(" (not proved the smallest such set within budgetMs)"));
    case EOutcome::Unsatisfied:
        return FString::Printf(TEXT(" Variant %d: %s cannot all hold for the sizes and turns its seed drew (another seed may fit them, or loosen them)."),
                               Variant, *Rules);
    default:
        return FString::Printf(TEXT(" Variant %d: none found within budgetMs and none proved impossible: give a larger budgetMs or loosen the rules."), Variant);
    }
}
} // namespace

FString Measure(FSpec& Spec, TArray<TArray<UObject*>>& Assets)
{
    Assets.Reset();
    for (FObject& Object : Spec.Objects)
    {
        Object.LocalBoxes.Reset();
        TArray<UObject*>& Mine = Assets.AddDefaulted_GetRef();
        for (const FString& Path : Object.Meshes)
        {
            UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *Path);
            if (!Mesh)
            {
                return FString::Printf(TEXT("Object '%s': '%s' is no static mesh."), *Object.Id, *Path);
            }
            Object.LocalBoxes.Add(Mesh->GetBoundingBox());
            Mine.Add(Mesh);
        }
        for (const FString& Path : Object.Classes)
        {
            UClass* Class = ResolveClassByName(Path);
            if (!Class || !Class->IsChildOf(AActor::StaticClass()))
            {
                return FString::Printf(TEXT("Object '%s': '%s' is no actor class."), *Object.Id, *Path);
            }
            Object.LocalBoxes.Add(FBox(FVector(-Object.Radius), FVector(Object.Radius)));
            Mine.Add(Class);
        }
    }
    return FString();
}

FString Taken(UWorld* World, const FSpec& Spec)
{
    const FName GroupTag(*(TEXT("mcp.scenario:") + Spec.Name));
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (It->Tags.Contains(GroupTag))
        {
            return FString::Printf(TEXT("Scenario '%s' is already in the level: delete the actors tagged %s first, or give another name."), *Spec.Name,
                                   *GroupTag.ToString());
        }
    }
    return FString();
}

void Finish(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket, const FJob& Job, const TArray<FSolved>& Solved)
{
    const FSpec& Spec = Job.Problem.Spec;
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    const int32 Error = Solved.IndexOfByPredicate([](const FSolved& One) { return One.Outcome == EOutcome::Error; });
    if (Error != INDEX_NONE)
    {
        Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The solver failed on variant %d: %s"), Error, *Solved[Error].Why), TEXT("SOLVER_FAILED"));
        return;
    }
    if (Job.bSpawn && (!World || World != Job.World.Get()))
    {
        Bridge->SendAutomationError(Socket, RequestId, TEXT("The editor level changed while the scenario was solved: nothing was spawned."), TEXT("NO_WORLD"));
        return;
    }
    // Asked again now: the level is the editor's to change while the variants were solved.
    FSpec Measured = Spec;
    TArray<TArray<UObject*>> Assets;
    const FString Clash = Job.bSpawn ? Taken(World, Spec) : FString();
    const FString Missing = Job.bSpawn && Clash.IsEmpty() ? Measure(Measured, Assets) : FString();
    if (!Clash.IsEmpty() || !Missing.IsEmpty())
    {
        Bridge->SendAutomationError(Socket, RequestId, Clash + Missing, Clash.IsEmpty() ? TEXT("ASSET_NOT_FOUND") : TEXT("NAME_TAKEN"));
        return;
    }
    const FScopedTransaction Transaction(FText::FromString(TEXT("Generate scenario ") + Spec.Name), Job.bSpawn);
    TArray<TSharedPtr<FJsonValue>> Rows;
    int32 Found = 0, Spawned = 0;
    double Seconds = 0.0;
    EOutcome Worst = EOutcome::Found;
    FString FirstMiss;
    for (int32 Variant = 0; Variant < Solved.Num(); ++Variant)
    {
        const FSolved& Drawn = Solved[Variant];
        TArray<AActor*> Actors;
        for (const FPlaced& Place : Job.bSpawn && Drawn.Outcome == EOutcome::Found ? Drawn.Placed : TArray<FPlaced>())
        {
            Actors.Add(Spawn(World, Spec, Place, Assets[Place.Object][Place.Choice], Variant));
            Spawned += Actors.Last() ? 1 : 0;
        }
        Found += Drawn.Outcome == EOutcome::Found ? 1 : 0;
        Seconds += Drawn.Seconds;
        // impossible before unsatisfied before timeout: the reply leads with what holds for any seed.
        Worst = Drawn.Outcome == EOutcome::Found ? Worst : Worst == EOutcome::Found ? Drawn.Outcome : FMath::Min(Worst, Drawn.Outcome);
        FirstMiss = FirstMiss.IsEmpty() && Drawn.Outcome != EOutcome::Found ? Miss(Job, Drawn, Variant) : FirstMiss;
        Rows.Add(MakeShared<FJsonValueObject>(Describe(Spec, Drawn, Variant, Job.Seed + Variant, Actors)));
    }
    const FString Tag = TEXT("mcp.scenario:") + Spec.Name;
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("name"), Spec.Name);
    Result->SetStringField(TEXT("outcome"), Worst != EOutcome::Found ? OutcomeName(Worst) : Job.bSpawn ? TEXT("spawned") : TEXT("sampled"));
    Result->SetArrayField(TEXT("variants"), Rows);
    Result->SetNumberField(TEXT("spawned"), Spawned);
    Result->SetStringField(TEXT("tag"), Tag);
    Result->SetStringField(TEXT("folder"), TEXT("Scenarios/") + Spec.Name);
    Result->SetNumberField(TEXT("latticeCm"), Job.Problem.Step);
    Result->SetNumberField(TEXT("solveMs"), FMath::RoundToDouble(Seconds * 1000.0));
    if (!Job.SaveAs.IsEmpty())
    {
        Result->SetStringField(TEXT("savedAs"), Job.SaveAs);
    }
    const FString Message = FString::Printf(TEXT("Placed %d of %d variant(s) of '%s' from seed %d on a %.1f cm lattice in %.0f ms%s.%s"), Found, Solved.Num(),
                                            *Spec.Name, Job.Seed, Job.Problem.Step, Seconds * 1000.0,
                                            Job.bSpawn ? *FString::Printf(TEXT(", spawning %d actor(s) in Scenarios/%s tagged %s"), Spawned, *Spec.Name, *Tag)
                                                       : TEXT(" (dry run: nothing spawned)"),
                                            *FirstMiss);
    Bridge->SendAutomationResponse(Socket, RequestId, true, Message, Result);
}
} // namespace McpScenario
