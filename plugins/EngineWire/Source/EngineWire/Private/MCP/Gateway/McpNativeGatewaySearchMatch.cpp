// McpNativeGatewaySearchMatch.cpp — see header for the cross-surface contract.

#include "MCP/Gateway/McpNativeGatewaySearchMatch.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewaySearch.h"
#include "MCP/Gateway/Search/McpSearchCamelCase.h"
#include "MCP/Gateway/Search/McpSearchIntent.h"
#include "MCP/Gateway/Search/McpSearchWordCache.h"

namespace
{
// Ordered highest-signal first; `matchReasons` lists the rules that fired in
// this order regardless of which pass fired them.
enum EMatchRule { RuleIdExact = 0, RuleId, RuleFamily, RuleDomain, RuleTopic, RuleSummary, RuleParent, RuleCount };
struct FMatchRule { const TCHAR* Reason; int32 Weight; };
const FMatchRule MatchRules[RuleCount] = {
	{ TEXT("id-exact"), 100 },
	{ TEXT("id"), 50 },
	{ TEXT("family"), 20 },
	{ TEXT("domain"), 15 },
	{ TEXT("topic"), 12 },
	{ TEXT("summary"), 8 },
	{ TEXT("parent"), 5 },
};

// Closed-class English function words dropped from the QUERY: a grammatical
// category, never catalog vocabulary.
const TCHAR* const FunctionWords[] = {
	TEXT("a"), TEXT("an"), TEXT("the"), TEXT("this"), TEXT("that"), TEXT("these"), TEXT("those"), TEXT("of"), TEXT("in"), TEXT("on"), TEXT("at"),
	TEXT("to"), TEXT("for"), TEXT("from"), TEXT("by"), TEXT("with"), TEXT("into"), TEXT("onto"), TEXT("and"), TEXT("or"), TEXT("but"), TEXT("it"),
	TEXT("its"), TEXT("is"), TEXT("are"), TEXT("be"), TEXT("as"), TEXT("all"), TEXT("every"), TEXT("any"), TEXT("some"), TEXT("my"), TEXT("our"),
	TEXT("their"), TEXT("his"), TEXT("her"), TEXT("own"), TEXT("you"), TEXT("me"), TEXT("we"), TEXT("i"), TEXT("please"), TEXT("then"), TEXT("so"),
	TEXT("what"), TEXT("which"), TEXT("how"), TEXT("where"), TEXT("who"), TEXT("when"), TEXT("why"), TEXT("do"), TEXT("does"), TEXT("did"),
	TEXT("can"), TEXT("could"), TEXT("should"), TEXT("would"), TEXT("will"), TEXT("want"), TEXT("need"), TEXT("if"), TEXT("whether"), TEXT("s"), TEXT("t"),
};

bool IsAsciiAlnum(TCHAR Ch)
{
	return (Ch >= TEXT('a') && Ch <= TEXT('z')) || (Ch >= TEXT('0') && Ch <= TEXT('9'));
}

bool IsFunctionWord(const FString& Word)
{
	for (const TCHAR* Candidate : FunctionWords)
	{
		if (Word.Equals(Candidate, ESearchCase::CaseSensitive)) return true;
	}
	return false;
}

bool EndsWith(const FString& Word, const TCHAR* Suffix)
{
	return Word.EndsWith(Suffix, ESearchCase::CaseSensitive);
}

// Regular plurals and the two regular verb inflections, first matching rule
// wins (`foldInflection`). Deliberately not a stemmer: every rule is a suffix
// rewrite, so the eval ranker's copy reproduces it exactly. A function word stays whole, or
// "this" and "does" fold to "thi" and "doe" and slip past the function-word filter.
FString FoldInflection(const FString& Word)
{
	if (IsFunctionWord(Word)) return Word;
	const int32 Len = Word.Len();
	if (Len > 4 && EndsWith(Word, TEXT("ies"))) return Word.Left(Len - 3) + FString(TEXT("y"));
	if (Len > 4 && (EndsWith(Word, TEXT("ses")) || EndsWith(Word, TEXT("xes")) || EndsWith(Word, TEXT("ches")) || EndsWith(Word, TEXT("shes"))))
	{
		return Word.Left(Len - 2);
	}
	if (Len > 3 && EndsWith(Word, TEXT("s")) && !EndsWith(Word, TEXT("ss"))) return Word.Left(Len - 1);
	if (Len > 5 && EndsWith(Word, TEXT("ing"))) return Word.Left(Len - 3);
	if (Len > 4 && EndsWith(Word, TEXT("ed"))) return Word.Left(Len - 2);
	return Word;
}

// Verbs a caller uses for "delete", folded on query AND record words alike, so
// "remove node" finds delete_node while remove_* actions still match "remove".
FString FoldSynonym(const FString& Word)
{
	return Word == TEXT("remove") || Word == TEXT("destroy") || Word == TEXT("erase") ? FString(TEXT("delete")) : Word;
}

/** " a b c ": words padded so a run matches whole words only. */
FString SpacedRun(const TArray<FString>& Words)
{
	return FString(TEXT(" ")) + FString::Join(Words, TEXT(" ")) + TEXT(" ");
}

bool ContainsWord(const FString& Text, const FString& Word)
{
	for (const FString& Candidate : McpSearchWordsOf(Text).Words)
	{
		if (Candidate.Equals(Word, ESearchCase::CaseSensitive)) return true;
	}
	return false;
}

/** The folded action key of an id or alias: "blueprint.list_blueprint_variables" -> "list_blueprint_variable". */
FString ActionKey(const FString& Id)
{
	return FString::Join(McpSearchWordsOf(McpLastDottedSegment(Id)).Words, TEXT("_"));
}

bool ActionEquals(const FMcpCapabilityRecord& Record, const FString& Key)
{
	if (Key.IsEmpty()) return false;
	if (ActionKey(Record.Id).Equals(Key, ESearchCase::CaseSensitive)) return true;
	for (const FString& Alias : Record.Aliases)
	{
		if (ActionKey(Alias).Equals(Key, ESearchCase::CaseSensitive)) return true;
	}
	return false;
}

// The phrase as whole words: "link pins" is in 'link pins of a node', not in 'unlink pins' nor in 'link pinsets'.
bool ContainsPhrase(const FString& LowerText, const FString& Phrase)
{
	const TCHAR* const Start = *LowerText;
	for (const TCHAR* Hit = FCString::Strstr(Start, *Phrase); Hit != nullptr; Hit = FCString::Strstr(Hit + 1, *Phrase))
	{
		if ((Hit == Start || !IsAsciiAlnum(Hit[-1])) && !IsAsciiAlnum(Hit[Phrase.Len()])) return true;
	}
	return false;
}

bool AnyTopicContainsPhrase(const TArray<FString>& Topics, const FString& Query)
{
	for (const FString& Topic : Topics)
	{
		if (ContainsPhrase(Topic.ToLower(), Query)) return true;
	}
	return false;
}

bool AnyTopicHolds(const TArray<FString>& Topics, const FString& Word, const TArray<FMcpJoinedSpan>& Spans)
{
	for (const FString& Topic : Topics)
	{
		if (McpSearchFieldHolds(Topic, Word, Spans, false)) return true;
	}
	return false;
}
}

void McpSearchWords(const FString& Text, TArray<FString>& OutWords)
{
	const FString Lower = Text.ToLower();
	FString Current;
	for (int32 Index = 0; Index < Lower.Len(); ++Index)
	{
		const TCHAR Ch = Lower[Index];
		if (IsAsciiAlnum(Ch))
		{
			Current.AppendChar(Ch);
			continue;
		}
		if (!Current.IsEmpty())
		{
			OutWords.Add(FoldSynonym(FoldInflection(Current)));
			Current = FString();
		}
	}
	if (!Current.IsEmpty()) OutWords.Add(FoldSynonym(FoldInflection(Current)));
}

bool McpSearchIsFunctionWord(const FString& Word)
{
	return IsFunctionWord(Word);
}

void McpSearchContentWords(const TArray<FString>& AllWords, TArray<FString>& OutContent)
{
	// A set beside the ordered list: scanning the list for each word was quadratic in a long query. Words arrive
	// lower-cased (McpSearchWords), so the set's case-blind compare is the exact one.
	TSet<FString> Seen;
	for (const FString& Word : AllWords)
	{
		bool bSeen = IsFunctionWord(Word);
		if (!bSeen) Seen.Add(Word, &bSeen);
		if (!bSeen) OutContent.Add(Word);
	}
}

bool McpSearchScoreRecord(
	const FMcpCapabilityRecord& Record, const FString& Query,
	const TArray<FString>& AllWords, const TArray<FString>& ContentWords, bool bLeadIsAction,
	const TSet<FString>& GenericWords, FMcpSearchMatch& Out)
{
	return McpSearchScoreRecord(Record, Query, AllWords, ContentWords, bLeadIsAction, GenericWords,
		McpSearchJoinedSpans(Query, ContentWords), Out);
}

bool McpSearchScoreRecord(
	const FMcpCapabilityRecord& Record, const FString& Query,
	const TArray<FString>& AllWords, const TArray<FString>& ContentWords, bool bLeadIsAction,
	const TSet<FString>& GenericWords, const TArray<FMcpJoinedSpan>& Spans, FMcpSearchMatch& Out)
{
	bool Fired[RuleCount] = {};
	int32 Score = 0;
	// Phrase pass: the whole query as an exact id, or as the exact action
	// spelling of the id or of a declared alias, with or without function words.
	if (Record.Id.ToLower().Equals(Query, ESearchCase::CaseSensitive)
		|| ActionEquals(Record, FString::Join(AllWords, TEXT("_")))
		|| ActionEquals(Record, FString::Join(ContentWords, TEXT("_"))))
	{
		Fired[RuleIdExact] = true;
		Score += MatchRules[RuleIdExact].Weight;
	}
	// Phrase hits in prose only count for multi-word queries ("what is in this
	// folder" is one); a single word is already scored by the word pass and must
	// not count twice.
	if (AllWords.Num() >= 2)
	{
		if (AnyTopicContainsPhrase(Record.Topics, Query))
		{
			Fired[RuleTopic] = true;
			Score += MatchRules[RuleTopic].Weight + McpSearchPhraseTopicBonus;
		}
		if (ContainsPhrase(Record.Summary.ToLower(), Query))
		{
			Fired[RuleSummary] = true;
			Score += MatchRules[RuleSummary].Weight;
		}
	}
	// Word pass: whole-word hits per content word. The id rule scores the words of the ACTION segment, those the
	// domain or family names too, and those of the one alias that adds the most (McpSearchActionWords): words spread
	// over several aliases name no single action. A word any alias holds still counts as named and matched. Namespace
	// words reach a record only through its domain and parent, at their own weights.
	int32 Matched = 0;
	int32 Named = 0;
	bool bLeadNamed = false;
	TArray<FString> HeldWords;
	TArray<FString> ScoredWords;
	McpSearchActionWords(Record, ContentWords, bLeadIsAction, GenericWords, HeldWords, ScoredWords);
	for (const FString& Word : ContentWords)
	{
		bool Hits[RuleCount] = {};
		const bool bActionWord = HeldWords.Contains(Word);
		Hits[RuleId] = ScoredWords.Contains(Word);
		Hits[RuleFamily] = ContainsWord(Record.Family, Word);
		Hits[RuleDomain] = ContainsWord(Record.Domain, Word);
		Hits[RuleTopic] = AnyTopicHolds(Record.Topics, Word, Spans);
		Hits[RuleSummary] = McpSearchFieldHolds(Record.Summary, Word, Spans, true);
		Hits[RuleParent] = ContainsWord(Record.Parent, Word);
		bool bAny = false;
		for (int32 Rule = 0; Rule < RuleCount; ++Rule)
		{
			if (!Hits[Rule]) continue;
			bAny = true;
			Fired[Rule] = true;
			Score += MatchRules[Rule].Weight;
		}
		if (bAny || bActionWord) ++Matched;
		// Named by the action, aliases, family, domain or topics; summary prose also
		// holds filler words ("one", "another") and does not count.
		if (bActionWord || Hits[RuleFamily] || Hits[RuleDomain] || Hits[RuleTopic]) ++Named;
		bLeadNamed = bLeadNamed || (&Word == &ContentWords[0] && (bActionWord || Hits[RuleFamily] || Hits[RuleDomain]));
	}
	Score += Matched * McpSearchWordCoverageBonus;
	// A lead verb that is some record's whole action ("move the crate") is the operation asked for, and so is a delete
	// asked of a record that does not delete: a record naming that verb only in passing ('move a vertex', the alias
	// delete_triangles) covers the request only where one name or topic ties the verb to the object.
	const FString Intended = McpSearchIntendedEffect(Query);
	const bool bTieLead = (bLeadIsAction && !bLeadNamed) ||
		(Intended.Equals(TEXT("destructive"), ESearchCase::CaseSensitive) && !Record.Effect.Equals(Intended, ESearchCase::CaseSensitive));
	if (ContentWords.Num() >= 2 && Named == ContentWords.Num() && (!bTieLead || McpSearchLeadTied(Record, ContentWords)))
	{
		Score += McpSearchFullCoverageBonus;
	}
	const TArray<FString>& OwnAction = McpSearchWordsOf(McpLastDottedSegment(Record.Id)).Words;
	bool bOwnCovered = OwnAction.Num() >= 2;
	for (const FString& Word : OwnAction)
	{
		bOwnCovered = bOwnCovered && ContentWords.Contains(Word);
	}
	// An alias counts only as a contiguous run of the query ("remove tag from
	// actor" names remove_tag), so scattered alias words never qualify.
	const FString QueryRun = SpacedRun(ContentWords);
	bool bAliasRun = false;
	for (const FString& Alias : Record.Aliases)
	{
		const TArray<FString>& AliasWords = McpSearchWordsOf(McpLastDottedSegment(Alias)).Words;
		bAliasRun = bAliasRun || (AliasWords.Num() >= 2 && QueryRun.Contains(SpacedRun(AliasWords), ESearchCase::CaseSensitive));
	}
	if (Matched == ContentWords.Num() && (bOwnCovered || bAliasRun)) Score += McpSearchActionCoveredBonus;
	Out.Reasons.Empty();
	for (int32 Rule = 0; Rule < RuleCount; ++Rule)
	{
		if (Fired[Rule]) Out.Reasons.Add(MatchRules[Rule].Reason);
	}
	// Reorders matches only: a record no rule fired for is still not a result.
	if (Out.Reasons.Num() > 0 && !Intended.IsEmpty() && Record.Effect.Equals(Intended, ESearchCase::CaseSensitive))
	{
		Score += Intended == TEXT("read") ? McpSearchReadIntentBonus : McpSearchDeleteIntentBonus;
	}
	Out.Score = Score;
	return Out.Reasons.Num() > 0;
}
