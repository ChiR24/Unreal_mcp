#include "Core/Security/McpReplyJudge.h"

#include "Core/Security/McpReplyScope.h"
#include "Foundation/BridgeHelpers/Security/McpContentReference.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Safety/McpSafeOperationsAssetClassification.h"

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

// The names and labels of actors in another team's level streamed into a world a held caller is given. The world's own
// actors are listed by handlers that walk its levels; their paths are judged by McpReplyJudge, their labels here.
namespace McpReplyJudge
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
	TSharedPtr<const FForeignWords> Set;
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

bool IsWordChar(const TCHAR Char)
{
	return FChar::IsAlnum(Char) || Char == TEXT('_');
}

// A word worth judging: two characters or more and not a number (an actor named "1" is no name a reply says of it).
bool IsWord(const FString& Word)
{
	return Word.Len() >= 2 && !Word.IsNumeric();
}

int32 WordEnd(const FString& In, int32 From, int32 To)
{
	while (From < To && IsWordChar(In[From]))
	{
		++From;
	}
	return From;
}

// The names an actor goes by in replies: its object name unless an engine class gave it (PointLight_2), and its label
// unless that is the engine's own for an engine class (PointLight2).
void AddNames(const AActor& Actor, FForeignWords& Into)
{
	const bool bNative = Actor.GetClass()->HasAnyClassFlags(CLASS_Native);
	TArray<FString> Names;
	if (!bNative)
	{
		Names.Add(Actor.GetName());
	}
#if WITH_EDITOR
	if (!bNative || !Actor.GetActorLabel().StartsWith(Actor.GetClass()->GetName()))
	{
		Names.Add(Actor.GetActorLabel().TrimStartAndEnd());
	}
#endif
	for (const FString& Name : Names)
	{
		const int32 FirstEnd = WordEnd(Name, 0, Name.Len());
		if (FirstEnd == Name.Len() && IsWord(Name))
		{
			Into.Words.Add(Name);
		}
		else if (FirstEnd > 0)
		{
			Into.Phrases.FindOrAdd(Name.Left(FirstEnd)).AddUnique(Name);
		}
	}
}
} // namespace

const FForeignWords& FJudge::ForeignWords()
{
	if (Foreign.IsValid())
	{
		return *Foreign;
	}
	const FString Key = FString::Join(Principal.AllowedPathPrefixes, TEXT("|"));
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
			Foreign = Kept->Set;
			return *Foreign;
		}
	}
	const TSharedRef<FForeignWords> Outside = MakeShared<FForeignWords>();
	Foreign = Outside;
	if (!IsInGameThread() || !GEngine)
	{
		return *Foreign;
	}
	// Judged by the caller's paths alone: a request that names another team's level is not told its actors' names.
	const auto IsOutside = [this](const UObject* Object)
	{
		const FString Owner = AnswersTo(Object->GetOutermost()->GetName());
		return !McpSafeOperations::IsEngineContentPackage(Owner) && !IsAbovePrefix(Owner) &&
			!Principal.AllowedPathPrefixes.ContainsByPredicate([&Owner](const FString& Prefix)
			{
				return McpCapabilityAuthorization::IsPathWithinPrefix(Owner, Prefix);
			});
	};
	FForeignWords Inside;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		// Only a world the caller is given (its map inside its paths): one it is not given reaches no handler of its.
		const UWorld* World = Context.WorldType == EWorldType::Editor || Context.WorldType == EWorldType::PIE ? Context.World() : nullptr;
		for (const ULevel* Level : World && !IsOutside(World) ? World->GetLevels() : TArray<ULevel*>())
		{
			FForeignWords& Into = Level && IsOutside(Level) ? *Outside : Inside;
			for (const AActor* Actor : Level ? Level->Actors : TArray<AActor*>())
			{
				if (Actor)
				{
					AddNames(*Actor, Into);
				}
			}
		}
	}
	Outside->Words = Outside->Words.Difference(Inside.Words);
	for (TPair<FString, TArray<FString>>& First : Outside->Phrases)
	{
		const TArray<FString>* Shared = Inside.Phrases.Find(First.Key);
		First.Value.RemoveAll([Shared](const FString& Phrase) { return Shared && Shared->Contains(Phrase); });
	}
	FScopeLock Lock(&GForeignLock);
	if (GForeign.Num() >= MaxKeptSets && !GForeign.Contains(Key))
	{
		GForeign.Reset();
	}
	GForeign.Add(Key, {GFrameCounter, Changes, Foreign});
	return *Foreign;
}

bool FJudge::IsForeign(const FString& Word)
{
	if (Named.Contains(Word))
	{
		return false;
	}
	const FForeignWords& Words = ForeignWords();
	const int32 FirstEnd = WordEnd(Word, 0, Word.Len());
	const TArray<FString>* Phrases = FirstEnd < Word.Len() ? Words.Phrases.Find(Word.Left(FirstEnd)) : nullptr;
	return Phrases ? Phrases->Contains(Word) : IsWord(Word) && Words.Words.Contains(Word);
}

void FJudge::Words(const FString& In, int32 From, int32 To, FString& Out, uint8& Reach, int32& Replaced)
{
	const FForeignWords& Seen = ForeignWords();
	int32 Copied = From;
	for (int32 Index = From; Index < To;)
	{
		const int32 Start = Index;
		Index = WordEnd(In, Index, To);
		if (Index == Start)
		{
			++Index;
			continue;
		}
		// A label of several words, matched whole (case ignored) where it ends at a word's end.
		int32 End = INDEX_NONE;
		if (const TArray<FString>* Phrases = Seen.Phrases.Find(In.Mid(Start, Index - Start)))
		{
			for (const FString& Phrase : *Phrases)
			{
				const int32 After = Start + Phrase.Len();
				const bool bWhole = After <= To && (After == To || !IsWordChar(In[After]) || !IsWordChar(Phrase[Phrase.Len() - 1]));
				if (bWhole && After > End && In.Mid(Start, Phrase.Len()).Equals(Phrase, ESearchCase::IgnoreCase) && !Named.Contains(Phrase))
				{
					End = After;
				}
			}
		}
		End = End == INDEX_NONE && IsForeign(In.Mid(Start, Index - Start)) ? Index : End;
		if (End != INDEX_NONE)
		{
			Out += In.Mid(Copied, Start - Copied);
			Out += McpReplyScope::Placeholder;
			Copied = Index = End;
			Reach |= ReachOutside;
			++Replaced;
		}
	}
	Out += In.Mid(Copied, To - Copied);
}

FString FJudge::Text(const FString& In, uint8& Reach, int32& Replaced)
{
	const FForeignWords& Seen = ForeignWords();
	const bool bWords = !Seen.Words.IsEmpty() || !Seen.Phrases.IsEmpty();
	if (bWords && IsForeign(In.TrimStartAndEnd()))
	{
		Reach |= ReachOutside;
		++Replaced;
		return McpReplyScope::Placeholder; // one label, spaces and all
	}
	FString Out;
	int32 Copied = 0;
	const int32 Before = Replaced;
	for (const McpContentReference::FRootedSpan& Span : McpContentReference::RootedPathSpans(In))
	{
		const uint8 Each = Judge(Span.Path);
		Reach |= Each;
		if (bWords)
		{
			Words(In, Copied, Span.Start, Out, Reach, Replaced);
		}
		else
		{
			Out += In.Mid(Copied, Span.Start - Copied);
		}
		Out += (Each & ReachOutside) ? FString(McpReplyScope::Placeholder) : In.Mid(Span.Start, Span.Len);
		Replaced += (Each & ReachOutside) ? 1 : 0;
		Copied = Span.Start + Span.Len;
	}
	if (bWords)
	{
		Words(In, Copied, In.Len(), Out, Reach, Replaced);
	}
	return Replaced == Before ? In : (bWords ? Out : Out + In.Mid(Copied));
}
} // namespace McpReplyJudge
