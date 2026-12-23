#include "Core/Security/McpReplyJudge.h"

#include "Core/Security/McpReplyScope.h"
#include "Foundation/BridgeHelpers/Security/McpContentReference.h"

// A reply's text judged for a held caller: the content paths in it, and the names of actors in another team's level
// (Names/McpForeignNames.h).
namespace McpReplyJudge
{
namespace
{
// Whether Field says an actor of Name's: a key that says one (actor, actorName, otherActor, actors), or a name or label
// beside the class of an actor that goes by it. A Blueprint's component Cube (class StaticMeshComponent), a variable
// Location or a setting Static is none.
bool SaysActor(const FField& Field, const McpForeignNames::FForeign& Name)
{
	return Field.Key.StartsWith(TEXT("actor"), ESearchCase::CaseSensitive) || Field.Key.Contains(TEXT("Actor"), ESearchCase::CaseSensitive) ||
		((Field.Key == TEXT("name") || Field.Key == TEXT("label")) && Name.Classes.Contains(Field.Class));
}
} // namespace

const McpForeignNames::FNames& FJudge::ForeignNames()
{
	if (!Foreign.IsValid())
	{
		Foreign = McpForeignNames::WithheldFrom(Principal);
	}
	return *Foreign;
}

bool FJudge::IsForeign(const FString& Word, const FField& Field)
{
	if (Named.Contains(Word))
	{
		return false;
	}
	const McpForeignNames::FForeign* Name = McpForeignNames::Find(ForeignNames(), Word);
	return Name && (!Name->bOrdinary || SaysActor(Field, *Name));
}

void FJudge::Words(const FString& In, int32 From, int32 To, FString& Out, uint8& Reach, int32& Replaced)
{
	const McpForeignNames::FNames& Seen = ForeignNames();
	int32 Copied = From;
	for (int32 Index = From; Index < To;)
	{
		const int32 Start = Index;
		Index = McpForeignNames::WordEnd(In, Index, To);
		if (Index == Start)
		{
			++Index;
			continue;
		}
		// The longest name spelled so from here that ends at a word's end. An ordinary word in running text is a word.
		int32 End = INDEX_NONE;
		if (const TArray<McpForeignNames::FForeign>* Same = Seen.Find(In.Mid(Start, Index - Start)))
		{
			for (const McpForeignNames::FForeign& Each : *Same)
			{
				const int32 After = Start + Each.Name.Len();
				const bool bWhole = After <= To && (After == To || !McpForeignNames::IsWordChar(In[After]) || !McpForeignNames::IsWordChar(Each.Name[Each.Name.Len() - 1]));
				if (bWhole && !Each.bOrdinary && After > End && !Named.Contains(Each.Name) && Each.Is(In.Mid(Start, Each.Name.Len())))
				{
					End = After;
				}
			}
		}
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

FString FJudge::Text(const FString& In, uint8& Reach, int32& Replaced, const FField& Field)
{
	const McpForeignNames::FNames& Seen = ForeignNames();
	const bool bWords = !Seen.IsEmpty();
	if (bWords && IsForeign(In.TrimStartAndEnd(), Field))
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
