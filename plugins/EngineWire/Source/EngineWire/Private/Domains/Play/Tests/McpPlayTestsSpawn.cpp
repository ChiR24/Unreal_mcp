// Copyright (c) 2025 EngineWire Contributors
//
// Play tests (McpPlayTests.h): the actors a test spawns into the Play world only, and the User Widgets it puts on the
// player's screen (a menu or HUD judged as the game draws it, whatever game code shows it).

#include "Domains/Play/Tests/McpPlayTests.h"

#include "Blueprint/UserWidget.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"

namespace McpPlayTests
{
namespace
{
constexpr int32 MaxSpawns = 16;

// An actor class, or a User Widget class (a Widget Blueprint's).
UClass* ActorClassOf(const FString& Path)
{
    UObject* Loaded = Path.IsEmpty() ? nullptr : McpLoadAsset(Path);
    UClass* Class = Cast<UBlueprint>(Loaded) ? Cast<UBlueprint>(Loaded)->GeneratedClass.Get() : Cast<UClass>(Loaded);
    if (!Class && !Path.IsEmpty() && !Loaded)
    {
        Class = LoadObject<UClass>(nullptr, *Path);
    }
    const bool bSpawnable = Class && (Class->IsChildOf(AActor::StaticClass()) || Class->IsChildOf(UUserWidget::StaticClass()));
    return bSpawnable && !Class->HasAnyClassFlags(CLASS_Abstract) ? Class : nullptr;
}
} // namespace

bool ReadSpawns(const TArray<TSharedPtr<FJsonValue>>* Rows, TArray<FSpawn>& Out, FString& OutError)
{
    Out.Reset();
    if (!Rows)
    {
        return true;
    }
    if (Rows->Num() > MaxSpawns)
    {
        OutError = FString::Printf(TEXT("spawn lists at most %d actors."), MaxSpawns);
        return false;
    }
    for (int32 Index = 0; Index < Rows->Num(); ++Index)
    {
        const TSharedPtr<FJsonValue>& Value = (*Rows)[Index];
        // A bare string is a class with no transform, as "spawn": ["/Game/BP_Door"] reads.
        const TSharedPtr<FJsonObject> Row = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
        FSpawn Spawn;
        Spawn.Class = Row ? GetJsonStringField(Row, TEXT("class")) : Value.IsValid() && Value->Type == EJson::String ? Value->AsString() : FString();
        if (!ActorClassOf(Spawn.Class))
        {
            OutError = Spawn.Class.IsEmpty()
                ? FString::Printf(TEXT("spawn[%d] names no class: each row is {class, location, rotation}."), Index)
                : FString::Printf(TEXT("spawn[%d] class '%s' does not load as an actor or User Widget class (a Blueprint or Widget Blueprint asset path, or a /Script class)."), Index, *Spawn.Class);
            return false;
        }
        Spawn.Location = ExtractVectorField(Row, TEXT("location"), FVector::ZeroVector);
        Spawn.Rotation = ExtractRotatorField(Row, TEXT("rotation"), FRotator::ZeroRotator);
        Out.Add(MoveTemp(Spawn));
    }
    return true;
}

TArray<TSharedPtr<FJsonValue>> SpawnsToJson(const TArray<FSpawn>& Spawns)
{
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const FSpawn& Spawn : Spawns)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("class"), Spawn.Class);
        Row->SetArrayField(TEXT("location"), McpHandlerUtils::VectorToJsonArray(Spawn.Location));
        Row->SetArrayField(TEXT("rotation"), McpHandlerUtils::RotatorToJsonArray(Spawn.Rotation));
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Rows;
}

FString SpawnInPlay(UWorld* Play, const TArray<FSpawn>& Spawns)
{
    for (const FSpawn& Spawn : Spawns)
    {
        UClass* Class = ActorClassOf(Spawn.Class);
        if (Class && Class->IsChildOf(UUserWidget::StaticClass()))
        {
            APlayerController* Player = Play->GetFirstPlayerController();
            UUserWidget* Widget = Player ? CreateWidget<UUserWidget>(Player, Class) : nullptr;
            if (!Widget)
            {
                return FString::Printf(TEXT("Error: %s could not be put on the screen: %s."), *Spawn.Class,
                                       Player ? TEXT("CreateWidget made none") : TEXT("the game has no player"));
            }
            Widget->AddToViewport();
            continue;
        }
        FActorSpawnParameters Params;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
        if (!Class || !Play->SpawnActor<AActor>(Class, Spawn.Location, Spawn.Rotation, Params))
        {
            return FString::Printf(TEXT("Error: %s could not be spawned into Play."), *Spawn.Class);
        }
    }
    return FString();
}
} // namespace McpPlayTests
