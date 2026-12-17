#include "Foundation/BridgeHelpers/Security/McpContentReference.h"

#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"

namespace McpContentReference
{
namespace
{
// Where a path written inside a longer value ends.
bool IsTokenBreak(TCHAR Char)
{
	switch (Char)
	{
	case TEXT('\''): case TEXT('"'): case TEXT('`'): case TEXT('<'): case TEXT('>'): case TEXT('('): case TEXT(')'):
	case TEXT('['): case TEXT(']'): case TEXT('{'): case TEXT('}'): case TEXT(','): case TEXT(';'): case TEXT('|'):
	case TEXT('='):
		return true;
	default:
		return FChar::IsWhitespace(Char);
	}
}

// "Object:/Game/X/BP" -> "/Game/X/BP": a type spec's kind (two or more letters, so a drive letter stays) before ':'.
FString CutKindPrefix(const FString& Token)
{
	int32 Colon = INDEX_NONE;
	if (!Token.FindChar(TEXT(':'), Colon) || Colon < 2 || Colon + 1 >= Token.Len() || Token[Colon + 1] != TEXT('/'))
	{
		return Token;
	}
	for (int32 Index = 0; Index < Colon; ++Index)
	{
		if (!FChar::IsAlpha(Token[Index]))
		{
			return Token;
		}
	}
	return Token.Mid(Colon + 1);
}

// The content path a token of a longer value names, or "": a type spec's kind cut (OutSkip counts what was cut), a
// sub-object and a trailing '.' or '/' dropped.
FString RootedIn(const FString& Raw, int32& OutSkip)
{
	FString Token = CutKindPrefix(Raw);
	OutSkip = Raw.Len() - Token.Len();
	// A URL's or a network share's double separator is not a content path, whichever slash it is written with.
	if (Token.Len() < 2 || (Token[0] != TEXT('/') && Token[0] != TEXT('\\')) || Token[1] == TEXT('/') || Token[1] == TEXT('\\'))
	{
		return FString();
	}
	int32 SubObject = INDEX_NONE;
	if (Token.FindChar(TEXT(':'), SubObject))
	{
		Token.LeftInline(SubObject);
	}
	while (Token.Len() > 1 && (Token.EndsWith(TEXT(".")) || Token.EndsWith(TEXT("/"))))
	{
		Token.LeftChopInline(1);
	}
	FString Probe = Token;
	McpNormalizeSlashes(Probe);
	if (Probe.Equals(TEXT("/Script"), ESearchCase::IgnoreCase) || Probe.StartsWith(TEXT("/Script/"), ESearchCase::IgnoreCase))
	{
		return FString();
	}
	return McpIsUnrealRootedCandidate(Token) ? Token : FString();
}

// Each token of Value, as start and length: the runs between breaks.
template <typename FnType>
void ForEachToken(const FString& Value, FnType&& Visit)
{
	int32 Start = 0;
	for (int32 Index = 0; Index <= Value.Len(); ++Index)
	{
		if (Index < Value.Len() && !IsTokenBreak(Value[Index]))
		{
			continue;
		}
		if (Index > Start)
		{
			Visit(Start, Index - Start);
		}
		Start = Index + 1;
	}
}
} // namespace

FString UnwrapExportText(const FString& Value)
{
	const FString Text = Value.TrimStartAndEnd();
	for (const TCHAR Quote : {TEXT('\''), TEXT('"')})
	{
		int32 Open = INDEX_NONE;
		if (Text.Len() < 4 || Text[Text.Len() - 1] != Quote || !Text.FindChar(Quote, Open) || Open < 1 || Open >= Text.Len() - 2)
		{
			continue;
		}
		// The class part is one word or a class path; the quoted part holds no other quote of its kind.
		const FString Class = Text.Left(Open);
		const FString Inner = Text.Mid(Open + 1, Text.Len() - Open - 2);
		if (!Class.Contains(TEXT(" ")) && !Class.Contains(TEXT("\t")) && !Inner.Contains(FString::Chr(Quote)))
		{
			return Inner.TrimStartAndEnd();
		}
	}
	return Text;
}

TArray<FString> EmbeddedRootedPaths(const FString& Value)
{
	TArray<FString> Paths;
	// A set beside the ordered list: a search of the list per path was quadratic in a long script or comment.
	TSet<FString> Seen;
	ForEachToken(Value, [&](int32 Start, int32 Len)
	{
		int32 Skip = 0;
		const FString Path = RootedIn(Value.Mid(Start, Len), Skip);
		bool bSeen = false;
		if (!Path.IsEmpty())
		{
			Seen.Add(Path, &bSeen);
		}
		if (!Path.IsEmpty() && !bSeen)
		{
			Paths.Add(Path);
		}
	});
	return Paths;
}

TArray<FRootedSpan> RootedPathSpans(const FString& Value)
{
	TArray<FRootedSpan> Spans;
	ForEachToken(Value, [&](int32 Start, int32 Len)
	{
		int32 Skip = 0;
		FString Path = RootedIn(Value.Mid(Start, Len), Skip);
		int32 End = Start + Len;
		while (End > Start + Skip + 1 && (Value[End - 1] == TEXT('.') || Value[End - 1] == TEXT('/')))
		{
			--End;
		}
		if (!Path.IsEmpty())
		{
			Spans.Add({Start + Skip, End - Start - Skip, MoveTemp(Path)});
		}
	});
	return Spans;
}

TArray<FString> ListPieces(const FString& Value)
{
	FString Joined = Value;
	for (const TCHAR* Separator : {TEXT(";"), TEXT("|"), TEXT("\r"), TEXT("\n")})
	{
		Joined.ReplaceInline(Separator, TEXT(","));
	}
	TArray<FString> Pieces;
	Joined.ParseIntoArray(Pieces, TEXT(","), true);
	for (FString& Piece : Pieces)
	{
		Piece.TrimStartAndEndInline();
	}
	Pieces.RemoveAll([](const FString& Piece) { return Piece.IsEmpty(); });
	return Pieces;
}

bool IsOnePath(const FString& Value)
{
	for (const TCHAR Char : Value)
	{
		if (FChar::IsWhitespace(Char) || FCString::Strchr(TEXT(",;|'\"<>*?"), Char))
		{
			return false;
		}
	}
	return !Value.IsEmpty();
}

bool IsUnderFixedRoot(const FString& CanonicalPath)
{
	for (const TCHAR* Root : {TEXT("/Game"), TEXT("/Engine"), TEXT("/Temp"), TEXT("/Niagara")})
	{
		if (CanonicalPath.Equals(Root, ESearchCase::IgnoreCase) ||
			(CanonicalPath.StartsWith(Root, ESearchCase::IgnoreCase) && CanonicalPath.Mid(FCString::Strlen(Root), 1) == TEXT("/")))
		{
			return true;
		}
	}
	return false;
}

bool IsPathShaped(const FString& Value)
{
	if (Value.IsEmpty())
	{
		return false;
	}
	for (const TCHAR Char : Value)
	{
		const bool bAllowed = FChar::IsAlnum(Char) || Char == TEXT('_') || Char == TEXT('-') || Char == TEXT('/') ||
			Char == TEXT('\\') || Char == TEXT('.') || Char == TEXT(':') || Char == TEXT('+');
		if (!bAllowed)
		{
			return false;
		}
	}
	return true;
}
} // namespace McpContentReference
