// Copyright (c) 2025 EngineWire Contributors
//
// Shelved branches and the level's graph on disk (McpSwarmShelf.h): a folder per branch under
// Saved/EngineWire/Branches/<agent>/<branch>, holding branch.json and one file per node under nodes/ (an actor's named
// by its GUID, as One File Per Actor names them), so a branch outlives the editor and two agents' branches touch apart
// files. A node's file holds its operations, its values before the branch, its parent before, and its copy text when
// the branch spawned it.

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
	if (!Json.IsValid() || !Json->TryGetObjectField(Field, Of))
	{
		return Out;
	}
	for (const auto& Pair : (*Of)->Values)
	{
		Out.Add(McpJsonKey(Pair.Key), Pair.Value->AsString());
	}
	return Out;
}

bool Write(const FString& Dir, const FShelf& Shelf)
{
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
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
		if (const FString* Copy = Shelf.Copies.Find(Node.Key)) Json->SetStringField(TEXT("copyText"), *Copy);
		bOk &= WriteJson(Dir / TEXT("nodes") / FileOf(Node.Key) + TEXT(".json"), Json);
	}
	TSharedPtr<FJsonObject> Meta = MakeShared<FJsonObject>();
	Meta->SetStringField(TEXT("agent"), Shelf.Agent);
	Meta->SetStringField(TEXT("name"), Shelf.Name);
	Meta->SetStringField(TEXT("shelvedAt"), FString::Printf(TEXT("%llu"), Shelf.ShelvedAt));
	Meta->SetObjectField(TEXT("aliases"), MapJson(Shelf.Aliases));
	return WriteJson(Dir / TEXT("branch.json"), Meta) && bOk;
}

bool Read(const FString& Dir, FShelf& Out)
{
	const TSharedPtr<FJsonObject> Meta = ReadJson(Dir / TEXT("branch.json"));
	if (!Meta.IsValid())
	{
		return false;
	}
	Meta->TryGetStringField(TEXT("agent"), Out.Agent);
	Meta->TryGetStringField(TEXT("name"), Out.Name);
	FString At;
	Meta->TryGetStringField(TEXT("shelvedAt"), At);
	Out.ShelvedAt = FCString::Strtoui64(*At, nullptr, 10);
	Out.Aliases = JsonMap(Meta, TEXT("aliases"));
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *(Dir / TEXT("nodes") / TEXT("*.json")), true, false);
	uint64 Latest = Out.ShelvedAt;
	for (const FString& File : Files)
	{
		const TSharedPtr<FJsonObject> Json = ReadJson(Dir / TEXT("nodes") / File);
		FString Node, Text;
		if (!Json.IsValid() || !Json->TryGetStringField(TEXT("node"), Node))
		{
			continue;
		}
		const TArray<TSharedPtr<FJsonValue>>* Ops = nullptr;
		for (int32 At2 = 0; Json->TryGetArrayField(TEXT("ops"), Ops) && At2 < Ops->Num(); ++At2)
		{
			McpSceneCrdt::FOp Op;
			if (McpSceneCrdt::FromJson((*Ops)[At2]->AsObject(), Op))
			{
				Out.Graph.Apply(Op);
				Latest = FMath::Max(Latest, Op.Stamp.Counter);
			}
		}
		Out.Base.Add(Node, JsonMap(Json, TEXT("base")));
		if (Json->TryGetStringField(TEXT("parentBefore"), Text)) Out.ParentBefore.Add(Node, Text);
		if (Json->TryGetStringField(TEXT("copyText"), Text)) Out.Copies.Add(Node, Text);
	}
	Witness(Latest); // stamps read back move the shared clock past them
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

bool SaveShelf(const FShelf& Shelf)
{
	return Write(DirOf(Shelf.Agent, Shelf.Name), Shelf);
}

bool LoadShelf(const FString& Agent, const FString& Name, FShelf& Out)
{
	Out = FShelf();
	Out.Graph = McpSceneCrdt::FReplica(Agent + TEXT("/") + Name);
	return Read(DirOf(Agent, Name), Out) && Out.Agent == Agent && Out.Name == Name;
}

TArray<FString> ShelvesOnDisk(const FString& Agent)
{
	TArray<FString> Dirs, Names;
	IFileManager::Get().FindFiles(Dirs, *(Root() / Folder(Agent) / TEXT("*")), false, true);
	for (const FString& Dir : Dirs)
	{
		const TSharedPtr<FJsonObject> Meta = ReadJson(Root() / Folder(Agent) / Dir / TEXT("branch.json"));
		FString Name;
		if (Meta.IsValid() && Meta->TryGetStringField(TEXT("name"), Name)) Names.Add(Name);
	}
	return Names;
}

void DropShelf(const FString& Agent, const FString& Name)
{
	IFileManager::Get().DeleteDirectory(*DirOf(Agent, Name), false, true);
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
	Read(Root() / TEXT("_level") / Folder(Key), Level);
	Level.Agent = TEXT("level");
	Level.Name = Key;
	return Level;
}

void SaveLevelGraph()
{
	Write(Root() / TEXT("_level") / Folder(LevelKey()), LevelGraph());
}
} // namespace McpSwarm
