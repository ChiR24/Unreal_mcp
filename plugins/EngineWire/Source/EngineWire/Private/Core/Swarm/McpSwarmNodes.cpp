// Copyright (c) 2025 EngineWire Contributors
//
// The level's objects as nodes of the replicated scene graph (McpSwarmShelf.h): actors by GUID, the actors pasted
// back for them, keys of a component's properties, and attachment.

#include "Core/Swarm/McpSwarmShelf.h"

#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpSwarm
{
namespace
{
const TCHAR* const ActorPrefix = TEXT("actor:");
const TCHAR* const ObjectPrefix = TEXT("object:");

UWorld* EditorWorld()
{
	return McpHandlerUtils::GetEditorWorld();
}

TMap<FString, TWeakObjectPtr<AActor>>& Pasted()
{
	static TMap<FString, TWeakObjectPtr<AActor>> Map;
	return Map;
}

AActor* ByGuid(const FString& Text)
{
	FGuid Guid;
	UWorld* World = EditorWorld();
	if (!World || !FGuid::Parse(Text, Guid))
	{
		return nullptr;
	}
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		if (It->GetActorGuid() == Guid)
		{
			return *It;
		}
	}
	return nullptr;
}
} // namespace

McpSceneCrdt::FOp BaseAdd(const FString& Node)
{
	McpSceneCrdt::FOp Op;
	Op.Kind = McpSceneCrdt::EOp::Add;
	// Stamps are unique per operation: the base add of each node is told apart by the node.
	Op.Stamp.Counter = 0;
	Op.Stamp.Replica = TEXT("level#") + Node;
	Op.Node = Node;
	return Op;
}

FString NodeOf(const UObject& Object, FString& OutSubpath)
{
	OutSubpath.Reset();
	const AActor* Actor = Cast<AActor>(&Object);
	if (!Actor)
	{
		Actor = Object.GetTypedOuter<AActor>();
		if (Actor)
		{
			OutSubpath = Object.GetPathName(Actor);
		}
	}
	// An actor pasted back for a node stands for that node.
	for (const TPair<FString, TWeakObjectPtr<AActor>>& Each : Pasted())
	{
		if (Actor && Each.Value.Get() == Actor)
		{
			return Each.Key;
		}
	}
	if (Actor && Actor->GetActorGuid().IsValid())
	{
		return ActorPrefix + Actor->GetActorGuid().ToString(EGuidFormats::DigitsWithHyphens);
	}
	OutSubpath.Reset();
	return ObjectPrefix + Object.GetPathName();
}

FString KeyOf(const FString& Subpath, FName Property)
{
	return Subpath.IsEmpty() ? Property.ToString() : Subpath + TEXT("|") + Property.ToString();
}

AActor* FindNode(const FString& Node)
{
	if (!Node.StartsWith(ActorPrefix))
	{
		return nullptr;
	}
	if (const TWeakObjectPtr<AActor>* Alias = Pasted().Find(Node); Alias && Alias->IsValid() && Alias->Get()->GetWorld() == EditorWorld())
	{
		return Alias->Get();
	}
	if (AActor* Actor = ByGuid(Node.Mid(FCString::Strlen(ActorPrefix))))
	{
		return Actor;
	}
	// Pasted back before a restart: the level's graph keeps the GUID the paste gave it.
	const FString* Guid = LevelGraph().Aliases.Find(Node);
	AActor* Actor = Guid ? ByGuid(*Guid) : nullptr;
	if (Actor)
	{
		Pasted().Add(Node, Actor);
	}
	return Actor;
}

void Alias(const FString& Node, AActor* Actor)
{
	if (Actor)
	{
		Pasted().Add(Node, Actor);
		LevelGraph().Aliases.Add(Node, Actor->GetActorGuid().ToString(EGuidFormats::DigitsWithHyphens));
	}
}

UObject* Resolve(const FString& Node, const FString& Key, FName& OutProperty)
{
	FString Subpath, Property = Key;
	Key.Split(TEXT("|"), &Subpath, &Property, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	OutProperty = FName(*Property);
	if (Node.StartsWith(ObjectPrefix))
	{
		return FindObject<UObject>(nullptr, *Node.Mid(FCString::Strlen(ObjectPrefix)));
	}
	AActor* Actor = FindNode(Node);
	if (!Actor || Subpath.IsEmpty())
	{
		return Actor;
	}
	return StaticFindObject(UObject::StaticClass(), Actor, *Subpath);
}

FString ParentNodeOf(const AActor& Actor)
{
	const AActor* Parent = Actor.GetAttachParentActor();
	if (!Parent)
	{
		return FString();
	}
	FString Subpath;
	return NodeOf(*Parent, Subpath);
}

void AttachTo(AActor& Actor, const FString& ParentNode)
{
	AActor* Parent = ParentNode.IsEmpty() ? nullptr : FindNode(ParentNode);
	if (Actor.GetAttachParentActor() == Parent)
	{
		return;
	}
	Actor.Modify();
	if (Parent)
	{
		Actor.AttachToActor(Parent, FAttachmentTransformRules::KeepWorldTransform);
	}
	else
	{
		Actor.DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
	}
}
} // namespace McpSwarm
