// Copyright (c) 2025 EngineWire Contributors
//
// Shelved branches and the level's graph on disk (McpSwarmShelf.h): a folder per branch under
// Saved/EngineWire/Branches/<agent>/<branch>, holding immutable generations of branch.json and one file per node under nodes/ (an actor's named
// by its GUID, as One File Per Actor names them), so a branch outlives the editor and two agents' branches touch apart
// files. A node's file holds its operations, its values before the branch, its parent before, and its copy text when
// the branch spawned or deleted it.

#include "Core/Swarm/McpSwarm.h"
#include "Core/Swarm/McpSwarmShelf.h"

#include "Editor.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpSwarm
{
namespace
{
FString Root()
{
	return FPaths::ProjectSavedDir() / TEXT("EngineWire") / TEXT("Branches");
}

// A caller's identity or a branch's name as a folder: readable, and told apart by its hash.
FString Folder(const FString& Text)
{
	return FPaths::MakeValidFileName(Text.Left(40), TEXT('_')) + TEXT("-") + FMD5::HashAnsiString(*Text).Left(10);
}

FString DirOf(const FString& Agent, const FString& Name)
{
	return Root() / Folder(Agent) / Folder(Name);
}

FString FileOf(const FString& Node)
{
	FGuid Guid;
	return FGuid::Parse(Node.RightChop(Node.Find(TEXT(":")) + 1), Guid) ? Guid.ToString(EGuidFormats::Digits) : FMD5::HashAnsiString(*Node);
}

bool WriteJson(const FString& Path, const TSharedPtr<FJsonObject>& Json)
{
	FString Text;
	FJsonSerializer::Serialize(Json.ToSharedRef(), TJsonWriterFactory<>::Create(&Text));
	return FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

TSharedPtr<FJsonObject> ReadJson(const FString& Path)
{
	FString Text;
	TSharedPtr<FJsonObject> Json;
	return FFileHelper::LoadFileToString(Text, *Path) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) ? Json : nullptr;
}

TSharedPtr<FJsonObject> MapJson(const TMap<FString, FString>& Map)
{
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	for (const TPair<FString, FString>& Each : Map)
	{
		Out->SetStringField(Each.Key, Each.Value);
	}
	return Out;
}

TMap<FString, FString> JsonMap(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field)
{
	TMap<FString, FString> Out;
	const TSharedPtr<FJsonObject>* Of = nullptr;
	if (!Json.IsValid() || !Json->TryGetObjectField(Field, Of)) return Out;
	for (const auto& Pair : (*Of)->Values)
	{
		Out.Add(McpJsonKey(Pair.Key), Pair.Value->AsString());
	}
	return Out;
}

bool WriteGeneration(const FString& Dir, const FShelf& Shelf)
{
    if (!IFileManager::Get().MakeDirectory(*(Dir / TEXT("nodes")), true)) return false;
	TMap<FString, TArray<TSharedPtr<FJsonValue>>> Ops;
	for (const McpSceneCrdt::FOp& Op : Shelf.Graph.Log())
	{
		Ops.FindOrAdd(Op.Node).Add(MakeShared<FJsonValueObject>(McpSceneCrdt::ToJson(Op)));
	}
	bool bOk = true;
	for (const TPair<FString, TArray<TSharedPtr<FJsonValue>>>& Node : Ops)
	{
		TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
		Json->SetStringField(TEXT("node"), Node.Key);
		Json->SetArrayField(TEXT("ops"), Node.Value);
		Json->SetObjectField(TEXT("base"), MapJson(Shelf.Base.FindRef(Node.Key)));
		if (const FString* Parent = Shelf.ParentBefore.Find(Node.Key)) Json->SetStringField(TEXT("parentBefore"), *Parent);
		if (const FString* Old = Shelf.RemovedCopies.Find(Node.Key)) Json->SetStringField(TEXT("removedCopy"), *Old);
		if (const FString* Copy = Shelf.Copies.Find(Node.Key)) Json->SetStringField(TEXT("copyText"), *Copy);
		bOk &= WriteJson(Dir / TEXT("nodes") / FileOf(Node.Key) + TEXT(".json"), Json);
	}
	TSharedPtr<FJsonObject> Meta = MakeShared<FJsonObject>();
	Meta->SetStringField(TEXT("agent"), Shelf.Agent);
    Meta->SetStringField(TEXT("level"), Shelf.Level);
    Meta->SetNumberField(TEXT("nodes"), Ops.Num());
    Meta->SetNumberField(TEXT("operations"), Shelf.Graph.Log().Num());
	Meta->SetStringField(TEXT("name"), Shelf.Name);
	Meta->SetStringField(TEXT("shelvedAt"), FString::Printf(TEXT("%llu"), Shelf.ShelvedAt));
	Meta->SetObjectField(TEXT("aliases"), MapJson(Shelf.Aliases));
	return WriteJson(Dir / TEXT("branch.json"), Meta) && bOk;
}

bool ReadGeneration(const FString& Dir, FShelf& Out, bool bCommitted = false)
{
	const TSharedPtr<FJsonObject> Meta = ReadJson(Dir / TEXT("branch.json"));
	if (!Meta || (bCommitted && (!Meta->HasField(TEXT("nodes")) || !Meta->HasField(TEXT("operations")))))
	{
		return false;
	}
	Meta->TryGetStringField(TEXT("agent"), Out.Agent);
	Meta->TryGetStringField(TEXT("name"), Out.Name);
	Meta->TryGetStringField(TEXT("level"), Out.Level);
	FString At;
	Meta->TryGetStringField(TEXT("shelvedAt"), At);
	Out.ShelvedAt = FCString::Strtoui64(*At, nullptr, 10);
	Out.Aliases = JsonMap(Meta, TEXT("aliases"));
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *(Dir / TEXT("nodes") / TEXT("*.json")), true, false);
	int32 Count = 0;
    if (Meta->HasField(TEXT("nodes")) && (!Meta->TryGetNumberField(TEXT("nodes"), Count) || Count != Files.Num())) return false;
    uint64 Latest = Out.ShelvedAt;
	for (const FString& File : Files)
	{
		const TSharedPtr<FJsonObject> Json = ReadJson(Dir / TEXT("nodes") / File);
		FString Node, Text;
		if (!Json || !Json->TryGetStringField(TEXT("node"), Node) || FileOf(Node) + TEXT(".json") != File) return false;
        const TArray<TSharedPtr<FJsonValue>>* Ops = nullptr;
        if (!Json->TryGetArrayField(TEXT("ops"), Ops) || Ops->IsEmpty()) return false;
        for (const auto& Value : *Ops)
        {
            McpSceneCrdt::FOp Op;
            if (!Value || Value->Type != EJson::Object || !McpSceneCrdt::FromJson(Value->AsObject(), Op) || Op.Node != Node) return false;
            const auto& Fields = Value->AsObject();
            using McpSceneCrdt::EOp;
            if ((Op.Kind == EOp::Set && (!Fields->HasTypedField<EJson::String>(TEXT("key")) || !Fields->HasTypedField<EJson::String>(TEXT("value")))) ||
                (Op.Kind == EOp::Move && !Fields->HasTypedField<EJson::String>(TEXT("parent"))) ||
                (Op.Kind == EOp::Remove && !Fields->HasTypedField<EJson::Array>(TEXT("observed"))) || !Out.Graph.Apply(Op)) return false;
            Latest = FMath::Max(Latest, Op.Stamp.Counter);
        }
		Out.Base.Add(Node, JsonMap(Json, TEXT("base")));
		if (Json->TryGetStringField(TEXT("parentBefore"), Text)) Out.ParentBefore.Add(Node, Text);
		if (Json->TryGetStringField(TEXT("removedCopy"), Text)) Out.RemovedCopies.Add(Node, Text);
		if (Json->TryGetStringField(TEXT("copyText"), Text)) Out.Copies.Add(Node, Text);
	}
	if (Meta->HasField(TEXT("operations")) && (!Meta->TryGetNumberField(TEXT("operations"), Count) || Count != Out.Graph.Log().Num())) return false;
	Witness(Latest); // stamps read back move the shared clock past them
	return true;
}

// Immutable generation plus a commit marker. An interrupted writer cannot invalidate the previous generation.
bool Read(const FString& Dir, FShelf& Out)
{
    TArray<FString> Generations;
    IFileManager::Get().FindFiles(Generations, *(Dir / TEXT("gen-*")), false, true);
    Generations.Sort();
    for (int32 I = Generations.Num() - 1; I >= 0; --I)
    {
        const FString At = Dir / Generations[I];
        FString Marker;
        if (!IFileManager::Get().FileExists(*(At / TEXT("complete")))) continue;
        if (!FFileHelper::LoadFileToString(Marker, *(At / TEXT("complete"))) || Marker != TEXT("ok")) return false;
        FShelf Candidate = Out;
        if (!ReadGeneration(At, Candidate, true)) return false;
        Out = MoveTemp(Candidate);
        return true;
    }
    FShelf Legacy = Out;
    if (!ReadGeneration(Dir, Legacy)) return false;
    Out = MoveTemp(Legacy);
    return true;
}

bool SameContents(const FShelf& Saved, const FShelf& Check)
{
    for (const auto& Row : Saved.Base) if (!Row.Value.OrderIndependentCompareEqual(Check.Base.FindRef(Row.Key))) return false;
    TMap<FString, const McpSceneCrdt::FOp*> ByStamp;
    for (const auto& Op : Check.Graph.Log()) ByStamp.Add(Op.Stamp.Key(), &Op);
    for (const auto& Op : Saved.Graph.Log()) {
        const auto* ReadBack = ByStamp.FindRef(Op.Stamp.Key());
        using McpSceneCrdt::EOp;
        if (!ReadBack || ReadBack->Kind != Op.Kind || ReadBack->Node != Op.Node ||
            (Op.Kind == EOp::Set && (ReadBack->Key != Op.Key || ReadBack->Value != Op.Value)) ||
            (Op.Kind == EOp::Move && ReadBack->Parent != Op.Parent) ||
            (Op.Kind == EOp::Remove && ReadBack->Observed != Op.Observed)) return false;
    }
    return true;
}

bool Write(const FString& Dir, const FShelf& Shelf)
{
    TArray<FString> Committed;
    IFileManager::Get().FindFiles(Committed, *(Dir / TEXT("gen-*")), false, true);
    Committed.RemoveAll([&](const FString& G) { return !IFileManager::Get().FileExists(*(Dir / G / TEXT("complete"))); });
    Committed.Sort();
    const int64 Last = Committed.IsEmpty() ? 0 : FCString::Atoi64(*Committed.Last().Mid(4, 19));
    if (!Shelf.bReadable || Last == MAX_int64) return false;
    const FString At = Dir / FString::Printf(TEXT("gen-%019lld-%s"), FMath::Max(Last + 1, FDateTime::UtcNow().GetTicks()), *FGuid::NewGuid().ToString());
    FShelf Check;
    FString Marker;
    if (!WriteGeneration(At, Shelf) || !ReadGeneration(At, Check) || Check.Agent != Shelf.Agent || Check.Name != Shelf.Name ||
        Check.Level != Shelf.Level || Check.ShelvedAt != Shelf.ShelvedAt || !Check.Copies.OrderIndependentCompareEqual(Shelf.Copies) ||
        !Check.Aliases.OrderIndependentCompareEqual(Shelf.Aliases) || !Check.ParentBefore.OrderIndependentCompareEqual(Shelf.ParentBefore) ||
        !Check.RemovedCopies.OrderIndependentCompareEqual(Shelf.RemovedCopies) || !SameContents(Shelf, Check) ||
         !FFileHelper::SaveStringToFile(TEXT("ok"), *(At / TEXT("complete"))) ||
        !FFileHelper::LoadFileToString(Marker, *(At / TEXT("complete"))) || Marker != TEXT("ok"))
    {
        IFileManager::Get().DeleteDirectory(*At, false, true);
        return false;
    }
    for (int32 I = 0; I + 1 < Committed.Num(); ++I) IFileManager::Get().DeleteDirectory(*(Dir / Committed[I]), false, true);
    return true;
}

FString LevelKey()
{
	UWorld* World = McpHandlerUtils::GetEditorWorldUnheld();
	return World ? World->GetOutermost()->GetName() : FString(TEXT("none"));
}

TMap<FString, FShelf>& Levels()
{
	static TMap<FString, FShelf> Map;
	return Map;
}
} // namespace

bool ShelfExists(const FString& Agent, const FString& Name) { return IFileManager::Get().DirectoryExists(*DirOf(Agent, Name)); }
bool SaveShelf(const FShelf& Shelf) { return Write(DirOf(Shelf.Agent, Shelf.Name), Shelf); }

bool LoadShelf(const FString& Agent, const FString& Name, FShelf& Out)
{
	Out = FShelf();
	Out.Graph = McpSceneCrdt::FReplica(Agent + TEXT("/") + Name);
	return Read(DirOf(Agent, Name), Out) && Out.Agent == Agent && Out.Name == Name;
}

bool DropShelf(const FString& Agent, const FString& Name)
{
	return !ShelfExists(Agent, Name) || IFileManager::Get().DeleteDirectory(*DirOf(Agent, Name), false, true);
}

FShelf& LevelGraph()
{
	const FString Key = LevelKey();
	if (FShelf* Held = Levels().Find(Key))
	{
		return *Held;
	}
	FShelf& Level = Levels().Add(Key);
	Level.Graph = McpSceneCrdt::FReplica(TEXT("level"));
    const FString Dir = Root() / TEXT("_level") / Folder(Key);
    Level.bReadable = !IFileManager::Get().DirectoryExists(*Dir) || (Read(Dir, Level) && Level.Name == Key && Level.Agent == TEXT("level"));
	Level.Agent = TEXT("level");
	Level.Name = Key;
	return Level;
}

bool SaveLevelGraph()
{
	return Write(Root() / TEXT("_level") / Folder(LevelKey()), LevelGraph());
}
#if WITH_DEV_AUTOMATION_TESTS
FString ShelfDirectoryForTest(const FShelf& Shelf) { return DirOf(Shelf.Agent, Shelf.Name); }
#endif
} // namespace McpSwarm
