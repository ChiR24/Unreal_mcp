#include "Core/Security/Names/McpForeignNames.h"

#include "Core/Security/McpReplyJudge.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Safety/McpSafeOperationsAssetClassification.h"

#include "Algo/AllOf.h"
#include "CoreGlobals.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/CriticalSection.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeLock.h"

#include <atomic>

namespace McpForeignNames
{
namespace
{
// More prefix sets than this kept at once and all are read again: one set per kind of held caller is the usual count.
constexpr int32 MaxKeptSets = 64;

// A set read for a prefix key, kept for the frame it was read in while no name it could hold has changed since.
struct FKept
{
	uint64 Frame = 0;
	uint64 Changes = 0;
	TSharedPtr<const FNames> Set;
};

FCriticalSection GForeignLock;
TMap<FString, FKept> GForeign;

// Counts what can change a set within a frame: requests of other callers run in the same tick, so a Team B actor added
// or relabelled there, a level streamed in or out, or an undo, is read again before Team A's reply.
std::atomic<uint64> GNameChanges{0};

void FollowNameChanges()
{
	static bool bFollowing = false;
	if (bFollowing || !GEngine)
	{
		return;
	}
	bFollowing = true;
	FCoreDelegates::OnActorLabelChanged.AddLambda([](AActor*) { ++GNameChanges; });
	FEditorDelegates::PostUndoRedo.AddLambda([]() { ++GNameChanges; });
	FWorldDelegates::LevelAddedToWorld.AddLambda([](ULevel*, UWorld*) { ++GNameChanges; });
	FWorldDelegates::LevelRemovedFromWorld.AddLambda([](ULevel*, UWorld*) { ++GNameChanges; });
	GEngine->OnLevelActorAdded().AddLambda([](AActor*) { ++GNameChanges; });
	GEngine->OnLevelActorDeleted().AddLambda([](AActor*) { ++GNameChanges; });
	GEngine->OnWorldContextDestroyed().AddLambda([](FWorldContext&) { ++GNameChanges; });
}

// A word worth judging: two characters or more and not a number (an actor named "1" is no name a reply says of it).
bool IsWord(const FString& Word)
{
	return Word.Len() >= 2 && !Word.IsNumeric();
}

// Whether Name is a word any reply may say (Camera, Cube, location): one word of letters, no capital after a small one.
bool IsOrdinary(const FString& Name)
{
	for (int32 At = 0; At < Name.Len(); ++At)
	{
		if (!FChar::IsAlpha(Name[At]) || (At > 0 && FChar::IsUpper(Name[At]) && FChar::IsLower(Name[At - 1])))
		{
			return false;
		}
	}
	return true;
}

// Whether the engine gave an actor of the native class ClassName the name: the class, a number after it (PointLight_2,
// PointLight2), or the id a level saved as one file per actor gives (StaticMeshActor_UAID_<hex>_<number>).
bool IsEngineGiven(const FString& Name, const FString& ClassName)
{
	FString Rest = Name;
	if (!Rest.RemoveFromStart(ClassName, ESearchCase::CaseSensitive))
	{
		return false;
	}
	const bool bId = Rest.RemoveFromStart(TEXT("_UAID_"), ESearchCase::CaseSensitive);
	return Algo::AllOf(Rest, [bId](const TCHAR Char) { return Char == TEXT('_') || (bId ? FChar::IsHexDigit(Char) : FChar::IsDigit(Char)); });
}

// The names an actor goes by in replies: its object name and its label, unless the engine gave it to an engine class.
void AddNames(const AActor& Actor, FNames& Into)
{
	TArray<FString> Names = {Actor.GetName()};
#if WITH_EDITOR
	Names.AddUnique(Actor.GetActorLabel().TrimStartAndEnd());
#endif
	if (Actor.GetClass()->HasAnyClassFlags(CLASS_Native))
	{
		Names.RemoveAll([&Actor](const FString& Name) { return IsEngineGiven(Name, Actor.GetClass()->GetName()); });
	}
	for (const FString& Name : Names)
	{
		const int32 FirstEnd = WordEnd(Name, 0, Name.Len());
		if (FirstEnd > 0 && (FirstEnd < Name.Len() || IsWord(Name)))
		{
			TArray<FForeign>& Same = Into.FindOrAdd(Name.Left(FirstEnd));
			const int32 Known = Same.IndexOfByPredicate([&Name](const FForeign& Each) { return Each.Is(Name); });
			Same[Known == INDEX_NONE ? Same.Add({Name, {}, IsOrdinary(Name)}) : Known].Classes.Add(Actor.GetClass()->GetName());
		}
	}
}
} // namespace

bool IsWordChar(const TCHAR Char)
{
	return FChar::IsAlnum(Char) || Char == TEXT('_');
}

int32 WordEnd(const FString& In, int32 From, int32 To)
{
	while (From < To && IsWordChar(In[From]))
	{
		++From;
	}
	return From;
}

const FForeign* Find(const FNames& Names, const FString& Name)
{
	const TArray<FForeign>* Same = Names.Find(Name.Left(WordEnd(Name, 0, Name.Len())));
	return Same ? Same->FindByPredicate([&Name](const FForeign& Each) { return Each.Is(Name); }) : nullptr;
}

TSharedRef<const FNames> WithheldFrom(const FMcpCapabilityPrincipal& Caller)
{
	const FString Key = FString::Join(Caller.AllowedPathPrefixes, TEXT("|"));
	if (IsInGameThread())
	{
		FollowNameChanges();
	}
	const uint64 Changes = GNameChanges;
	{
		FScopeLock Lock(&GForeignLock);
		const FKept* Kept = GForeign.Find(Key);
		if (Kept && (!IsInGameThread() || (Kept->Frame == GFrameCounter && Kept->Changes == Changes)))
		{
			return Kept->Set.ToSharedRef();
		}
	}
	const TSharedRef<FNames> Outside = MakeShared<FNames>();
	if (!IsInGameThread() || !GEngine)
	{
		return Outside;
	}
	// Judged by the caller's paths alone: a request that names another team's level is not told its actors' names.
	const auto IsOutside = [&Caller](const UObject* Object)
	{
		const FString Owner = McpReplyJudge::AnswersTo(Object->GetOutermost()->GetName());
		return !McpSafeOperations::IsEngineContentPackage(Owner) &&
			!Caller.AllowedPathPrefixes.ContainsByPredicate([&Owner](const FString& Prefix)
			{
				// Inside the prefix, or a folder above it.
				return McpCapabilityAuthorization::IsPathWithinPrefix(Owner, Prefix) || McpCapabilityAuthorization::IsPathWithinPrefix(Prefix, Owner);
			});
	};
	FNames Inside;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		// Only a world the caller is given (its map inside its paths): one it is not given reaches no handler of its.
		const UWorld* World = Context.WorldType == EWorldType::Editor || Context.WorldType == EWorldType::PIE ? Context.World() : nullptr;
		for (const ULevel* Level : World && !IsOutside(World) ? World->GetLevels() : TArray<ULevel*>())
		{
			FNames& Into = Level && IsOutside(Level) ? *Outside : Inside;
			for (const AActor* Actor : Level ? Level->Actors : TArray<AActor*>())
			{
				if (Actor)
				{
					AddNames(*Actor, Into);
				}
			}
		}
	}
	for (TPair<FString, TArray<FForeign>>& First : *Outside)
	{
		First.Value.RemoveAll([&Inside](const FForeign& Each) { return Find(Inside, Each.Name) != nullptr; });
	}
	FScopeLock Lock(&GForeignLock);
	if (GForeign.Num() >= MaxKeptSets && !GForeign.Contains(Key))
	{
		GForeign.Reset();
	}
	GForeign.Add(Key, {GFrameCounter, Changes, Outside});
	return Outside;
}
} // namespace McpForeignNames
