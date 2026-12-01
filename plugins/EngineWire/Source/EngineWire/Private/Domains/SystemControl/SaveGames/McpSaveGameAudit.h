// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Foundation/Datalog/McpDatalog.h"
#include "Misc/EngineVersion.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// system_control audit_save_games (T007). classes: each SaveGame class (native, and Blueprint ones under path) for
// fields that cannot come back from a slot as UGameplayStatics writes it, every object as its path name: references to
// actors or components (they resolve only to a placed one with the same name in a loaded level, never to a spawned
// one), instanced subobjects (their paths name the save object, which loading makes anew under another name), and as
// notes delegates and the lack of a version field. files: each .sav in Saved/SaveGames read as LoadGameFromMemory reads
// it: its header (class, engine), the class it names gone, and every saved object path and soft path that no longer
// resolves to anything.
namespace McpSaveGameAudit
{
// The engine's save header (FSaveGameHeader in GameplayStatics.cpp), read the same way.
struct FHeader
{
    bool bTagged = false;
    int32 FileVersion = 0;
    FPackageFileVersion PackageVersion;
    FEngineVersion EngineVersion;
    FString ClassName;
};

bool ReadHeader(FArchive& Reader, FHeader& Out);

// FObjectAndNameAsStringProxyArchive as LoadGameFromMemory uses it, noting each saved path that resolves to nothing.
class FScanArchive : public FObjectAndNameAsStringProxyArchive
{
public:
    explicit FScanArchive(FArchive& Inner) : FObjectAndNameAsStringProxyArchive(Inner, true) {}
    using FObjectAndNameAsStringProxyArchive::operator<<;
    virtual FArchive& operator<<(UObject*& Object) override;
    virtual FArchive& operator<<(FSoftObjectPath& Value) override;
    virtual FArchive& operator<<(FSoftObjectPtr& Value) override;
    TArray<FString> Broken;
};

struct FFinding
{
    FString Check;
    FString Kind;
    FString Subject;
    FString Detail;
    bool bDefect = true;
};

// What the audit read, as facts for rule set save_games (Resources/Rules/save_games.dl), with what its findings name.
struct FRead
{
    McpDatalog::FFactSet Facts;
    TArray<FString> Classes;      // each class's path name
    TMap<const FProperty*, int32> Props;
    TArray<const FProperty*> PropOf;
    TMap<const UStruct*, int32> Structs;
    TArray<FString> Slots;        // each save file's slot
    TArray<FString> SlotClass;    // the class it names
    TArray<FString> SlotEngine;   // the engine that saved it
    TArray<TArray<FString>> Broken; // its saved paths that resolve to nothing
};

// McpSaveGameClasses.cpp: one SaveGame class's fields and the types they reach, as facts.
void ReadClass(const UClass& Class, FRead& Read);

// McpSaveGameAuditHandler.cpp: one .sav as facts (whether its header reads, the class it names, its saved paths that
// resolve to nothing), with its row for the reply's files.
void ReadFile(const FString& File, FRead& Read, TArray<TSharedPtr<FJsonValue>>& OutFiles);

// The findings over everything read, judged by rule set save_games (engine E5); none, with OutError, when it does not
// load.
TArray<FFinding> Judge(const FRead& Read, FString* OutError = nullptr);

bool Handle(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpSaveGameAudit
