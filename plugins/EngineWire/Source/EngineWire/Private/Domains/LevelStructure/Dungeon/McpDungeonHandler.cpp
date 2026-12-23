// Copyright (c) 2025 EngineWire Contributors
//
// generate_dungeon's handler (McpDungeon.h): the request read on the game thread, the layout or the conflict solved on
// a worker within budgetMs, and the build, its proof and the reply back on the game thread.

#include "Domains/LevelStructure/Dungeon/McpDungeon.h"

#include "Async/Async.h"
#include "Core/Requests/McpLateReply.h"
#include "Domains/AI/LockKey/McpLevelLocks.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Materials/MaterialInterface.h"

namespace McpDungeon
{
namespace
{
const TCHAR* const Label = TEXT("manage_level_structure generate_dungeon"); // the call in the change journal

TSharedPtr<FJsonValue> CellJson(const FIntPoint& Cell)
{
    return MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(Cell.X), MakeShared<FJsonValueNumber>(Cell.Y)});
}

TArray<TSharedPtr<FJsonValue>> Cells(const TArray<FIntPoint>& List)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const FIntPoint& Cell : List) Out.Add(CellJson(Cell));
    return Out;
}

TArray<TSharedPtr<FJsonValue>> Strings(const TArray<FString>& List)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const FString& Item : List) Out.Add(MakeShared<FJsonValueString>(Item));
    return Out;
}

// The range a field must keep, else why not.
bool Within(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, int32 Default, int32 Low, int32 High, int32& Out, FString& Error)
{
    Out = GetJsonIntField(Payload, Field, Default);
    if (Out < Low || Out > High)
    {
        Error = FString::Printf(TEXT("%s must be %d to %d (got %d)."), Field, Low, High, Out);
        return false;
    }
    return true;
}

// verify_lock_and_key's ask on the built dungeon: the same playability, now on the level's collision and the pawn's
// movement.
TSharedPtr<FJsonObject> ProofAsk(const TSharedPtr<FJsonObject>& Payload, const FString& Start, const FString& Goal,
                                 const TArray<FString>& Keys, const TArray<FString>& Doors)
{
    TSharedPtr<FJsonObject> Ask = MakeShared<FJsonObject>();
    Ask->SetStringField(TEXT("startActor"), Start);
    Ask->SetArrayField(TEXT("goals"), Strings({Goal}));
    TArray<TSharedPtr<FJsonValue>> Locks, Pickups;
    for (int32 Index = 0; Index < Doors.Num() && Index < Keys.Num(); ++Index)
    {
        TSharedPtr<FJsonObject> Lock = MakeShared<FJsonObject>();
        Lock->SetStringField(TEXT("actor"), Doors[Index]);
        Lock->SetStringField(TEXT("key"), FString::Printf(TEXT("key%d"), Index + 1));
        Locks.Add(MakeShared<FJsonValueObject>(Lock));
        TSharedPtr<FJsonObject> Key = MakeShared<FJsonObject>();
        Key->SetStringField(TEXT("actor"), Keys[Index]);
        Key->SetStringField(TEXT("key"), FString::Printf(TEXT("key%d"), Index + 1));
        Pickups.Add(MakeShared<FJsonValueObject>(Key));
    }
    Ask->SetArrayField(TEXT("locks"), Locks);
    Ask->SetArrayField(TEXT("keys"), Pickups);
    FString PawnClass;
    if (Payload->TryGetStringField(TEXT("pawnClass"), PawnClass)) Ask->SetStringField(TEXT("pawnClass"), PawnClass);
    return Ask;
}

// Whether actors in World already carry Tag.
bool Taken(UWorld* World, const FName& Tag)
{
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (It->Tags.Contains(Tag))
        {
            return true;
        }
    }
    return false;
}

FString TakenMessage(const FString& Name, const FName& Tag)
{
    return FString::Printf(TEXT("A dungeon named '%s' is already in the level: give another name, or delete the actors tagged %s first."), *Name,
                           *Tag.ToString());
}

// What the request keeps of the editor while the solver runs: the level and the assets it builds with, held weakly.
struct FKept
{
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<UClass> KeyClass;
    TWeakObjectPtr<UClass> DoorClass;
    TWeakObjectPtr<UMaterialInterface> Material;
};

// The reply to a solved request, on the game thread: the conflict or timeout, or the layout, built and proved.
void Reply(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket, const TSharedPtr<FJsonObject>& Payload,
           const FSpec& Spec, FBuild Where, const FKept& Kept, bool bBuild, const FGenerated& Made)
{
    const auto Refuse = [&](const FString& Message, const TCHAR* Code) { Bridge->SendAutomationError(Socket, RequestId, Message, Code); };
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetNumberField(TEXT("solveMs"), FMath::RoundToDouble(Made.Seconds * 1000.0));
    if (Made.Outcome == EOutcome::Error)
    {
        return Refuse(TEXT("The solver failed: ") + Made.Why, TEXT("SOLVER_FAILED"));
    }
    if (Made.Outcome != EOutcome::Layout)
    {
        const bool bImpossible = Made.Outcome == EOutcome::Impossible;
        Result->SetStringField(TEXT("outcome"), bImpossible ? TEXT("impossible") : TEXT("timeout"));
        if (bImpossible)
        {
            Result->SetArrayField(TEXT("conflict"), Strings(Made.Conflict));
            Result->SetBoolField(TEXT("minimal"), Made.bMinimal);
            if (!Made.Why.IsEmpty()) Result->SetStringField(TEXT("why"), Made.Why);
        }
        const FString Message = bImpossible ? FString::Printf(TEXT("No such dungeon exists: %s cannot all hold%s."), *FString::Join(Made.Conflict, TEXT(", ")),
                                                              Made.Why.IsEmpty() ? TEXT("") : *(TEXT(" (") + Made.Why + TEXT(")")))
                                            : FString::Printf(TEXT("No layout found within %.0f ms, and none proved impossible: give a larger budgetMs "
                                                                   "or loosen the request."), Spec.BudgetSeconds * 1000.0);
        Bridge->SendAutomationResponse(Socket, RequestId, true, Message, Result);
        return;
    }
    const FLayout& Layout = Made.Layout;
    Result->SetStringField(TEXT("outcome"), TEXT("layout"));
    Result->SetArrayField(TEXT("rows"), Strings(Rows(Layout, Spec)));
    Result->SetField(TEXT("start"), CellJson(Layout.Start));
    Result->SetField(TEXT("goal"), CellJson(Layout.Goal));
    Result->SetArrayField(TEXT("keys"), Cells(Layout.Keys));
    Result->SetArrayField(TEXT("doors"), Cells(Layout.Doors));
    Result->SetArrayField(TEXT("treasures"), Cells(Layout.Treasures));
    Result->SetNumberField(TEXT("floorCells"), Layout.Floor.Num());
    Result->SetStringField(TEXT("independentCheck"), TEXT("passed")); // a layout that fails it is refused above
    FString Message = FString::Printf(TEXT("A %dx%d dungeon with %d floor cells, %d key%s and door%s, playable by its rules and by an "
                                           "independent search over the grid."), Spec.Width, Spec.Height, Layout.Floor.Num(), Spec.Keys,
                                      Spec.Keys == 1 ? TEXT("") : TEXT("s"), Spec.Keys == 1 ? TEXT("") : TEXT("s"));
    if (bBuild)
    {
        // The level and the assets as they are now: any of them gone, or the name taken, while the solver ran.
        UWorld* World = Kept.World.Get();
        Where.KeyClass = Kept.KeyClass.Get();
        Where.DoorClass = Kept.DoorClass.Get();
        Where.Material = Kept.Material.Get();
        const FName GroupTag(*(TEXT("mcp.dungeon:") + Where.Name));
        if (!World || World != (McpHandlerUtils::GetEditorWorld()))
        {
            return Refuse(TEXT("The editor level changed while the dungeon was solved."), TEXT("NO_WORLD"));
        }
        if (!Where.Material || Kept.KeyClass.IsStale() || Kept.DoorClass.IsStale())
        {
            return Refuse(TEXT("An asset the dungeon is built with was unloaded while it was solved."), TEXT("ASSET_NOT_FOUND"));
        }
        if (Taken(World, GroupTag))
        {
            return Refuse(TakenMessage(Where.Name, GroupTag), TEXT("NAME_TAKEN"));
        }
        FString Start, Goal;
        TArray<FString> Keys, Doors;
        int32 Spawned = 0;
        TSharedPtr<FJsonObject> Built = Build(World, Layout, Spec, Where, Start, Goal, Keys, Doors, Spawned);
        Built->SetNumberField(TEXT("spawned"), Spawned);
        Result->SetObjectField(TEXT("built"), Built);
        Message += FString::Printf(TEXT(" Built: %d actors in %s, the level left unsaved. In the level: "), Spawned, *Built->GetStringField(TEXT("folder")));
        // The level as built, checked off the game thread; the reply waits for it, and says what is wrong with the build itself.
        McpKeepForLaterReply(RequestId, Result);
        const TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(Bridge);
        McpLevelLocks::VerifyLater({RequestId, Label}, ProofAsk(Payload, Start, Goal, Keys, Doors), [WeakBridge, RequestId, Socket, Result, Message](McpLevelLocks::FVerified& Out) {
            UEngineWireSubsystem* Owner = WeakBridge.Get();
            if (!Owner) return;
            TSharedPtr<FJsonObject> Proved = Out.Result;
            if (!Out.bOk || !Proved)
            {
                Proved = MakeShared<FJsonObject>();
                Proved->SetStringField(TEXT("verdict"), TEXT("not_run"));
                Proved->SetStringField(TEXT("errorCode"), Out.Code);
            }
            Proved->SetStringField(TEXT("message"), Out.Message);
            Result->SetObjectField(TEXT("proof"), Proved);
            Owner->SendAutomationResponse(Socket, RequestId, true, Message + Out.Message, Result);
        });
        return;
    }
    Bridge->SendAutomationResponse(Socket, RequestId, true, Message, Result);
}
} // namespace

bool HandleGenerateDungeon(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                           TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const auto Refuse = [&](const FString& Message, const TCHAR* Code)
    {
        Bridge->SendAutomationError(Socket, RequestId, Message, Code);
        return true;
    };
    FSpec Spec;
    FString Error;
    if (!Within(Payload, TEXT("width"), 12, 5, 40, Spec.Width, Error) || !Within(Payload, TEXT("height"), 12, 5, 40, Spec.Height, Error) ||
        !Within(Payload, TEXT("keys"), 1, 1, 4, Spec.Keys, Error) || !Within(Payload, TEXT("treasures"), 0, 0, 12, Spec.Treasures, Error) ||
        !Within(Payload, TEXT("seed"), 0, 0, MAX_int32, Spec.Seed, Error) ||
        !Within(Payload, TEXT("minFloor"), (Spec.Width - 2) * (Spec.Height - 2) * 2 / 5, 0, 1600, Spec.MinFloor, Error) ||
        !Within(Payload, TEXT("maxFloor"), (Spec.Width - 2) * (Spec.Height - 2) * 4 / 5, 1, 1600, Spec.MaxFloor, Error) ||
        !Within(Payload, TEXT("minDistance"), (Spec.Width + Spec.Height) / 3, 0, 80, Spec.MinDistance, Error))
    {
        return Refuse(Error, TEXT("INVALID_ARGUMENT"));
    }
    Spec.BudgetSeconds = FMath::Clamp(GetJsonIntField(Payload, TEXT("budgetMs"), 10000), 200, 60000) / 1000.0;
    const bool bBuild = GetJsonBoolField(Payload, TEXT("build"), true);
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (bBuild && !World)
    {
        return Refuse(TEXT("No editor level is open."), TEXT("NO_WORLD"));
    }
    FBuild Where;
    Where.Origin = ExtractVectorField(Payload, TEXT("origin"), FVector::ZeroVector);
    Where.CellSize = FMath::Clamp(GetJsonNumberField(Payload, TEXT("cellSize"), 400.0), 150.0, 2000.0);
    Where.WallHeight = FMath::Clamp(GetJsonNumberField(Payload, TEXT("wallHeight"), 300.0), 100.0, 2000.0);
    Where.Name = GetJsonStringField(Payload, TEXT("name"), FString::Printf(TEXT("Dungeon_%d"), Spec.Seed));
    for (const TPair<const TCHAR*, UClass**>& Pick : {TPair<const TCHAR*, UClass**>(TEXT("keyClass"), &Where.KeyClass),
                                                       TPair<const TCHAR*, UClass**>(TEXT("doorClass"), &Where.DoorClass)})
    {
        const FString Path = GetJsonStringField(Payload, Pick.Key);
        *Pick.Value = Path.IsEmpty() ? nullptr : ResolveClassByName(Path);
        if (!Path.IsEmpty() && (!*Pick.Value || !(*Pick.Value)->IsChildOf(AActor::StaticClass())))
        {
            return Refuse(FString::Printf(TEXT("%s '%s' is no actor class."), Pick.Key, *Path), TEXT("CLASS_NOT_FOUND"));
        }
    }
    // The editor's own basic-shape material unless one is given: the engine's grid is the checker of an unfinished asset.
    const FString MaterialPath = GetJsonStringField(Payload, TEXT("material"), TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
    Where.Material = LoadObject<UMaterialInterface>(nullptr, *MaterialPath);
    if (!Where.Material)
    {
        return Refuse(FString::Printf(TEXT("material '%s' is no material or material instance."), *MaterialPath), TEXT("ASSET_NOT_FOUND"));
    }
    const FName GroupTag(*(TEXT("mcp.dungeon:") + Where.Name));
    if (bBuild && Taken(World, GroupTag))
    {
        return Refuse(TakenMessage(Where.Name, GroupTag), TEXT("NAME_TAKEN"));
    }
    // clingo runs off the game thread, so the editor keeps drawing while it searches (within budgetMs, conflict
    // shrinking included); the layout is built and proved back on the game thread.
    // No object crosses to the worker but by a weak pointer: the build takes them from Kept again.
    const FKept Kept{World, Where.KeyClass, Where.DoorClass, Where.Material};
    Where.KeyClass = nullptr;
    Where.DoorClass = nullptr;
    Where.Material = nullptr;
    TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(Bridge);
    Async(EAsyncExecution::Thread, [WeakBridge, RequestId, Socket, Payload, Spec, Where, Kept, bBuild]()
    {
        FGenerated Made = Generate(Spec);
        AsyncTask(ENamedThreads::GameThread, [WeakBridge, RequestId, Socket, Payload, Spec, Where, Kept, bBuild, Made = MoveTemp(Made)]()
        {
            if (UEngineWireSubsystem* Owner = WeakBridge.Get())
            {
                // Built as the request: the caller's paths, save checks, undo and change journal hold for what it writes.
                Owner->RunLatentReply(RequestId, Label, [Owner, RequestId, Socket, Payload, Spec, Where, Kept, bBuild, Made]() {
                    Reply(Owner, RequestId, Socket, Payload, Spec, Where, Kept, bBuild, Made);
                });
            }
        });
    });
    return true;
}
} // namespace McpDungeon
