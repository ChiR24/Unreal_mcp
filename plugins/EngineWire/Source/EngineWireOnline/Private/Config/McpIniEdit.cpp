// Copyright (c) 2025 EngineWire Contributors

#include "Config/McpIniEdit.h"

#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace McpIniEdit
{
namespace
{
// A line's key without its array operator (+Key, -Key, !Key, .Key), or empty for a section, comment or blank line.
FString LineKey(const FString& Line)
{
	FString Trimmed = Line.TrimStart();
	if (Trimmed.IsEmpty() || Trimmed[0] == TEXT(';') || Trimmed[0] == TEXT('#') || Trimmed[0] == TEXT('['))
	{
		return FString();
	}
	if (Trimmed[0] == TEXT('+') || Trimmed[0] == TEXT('-') || Trimmed[0] == TEXT('!') || Trimmed[0] == TEXT('.'))
	{
		Trimmed.RightChopInline(1);
	}
	int32 Equals = INDEX_NONE;
	return Trimmed.FindChar(TEXT('='), Equals) ? Trimmed.Left(Equals).TrimEnd() : FString();
}

bool IsHeader(const FString& Line, const FString& Section)
{
	const FString Trimmed = Line.TrimStartAndEnd();
	return Section.IsEmpty() ? Trimmed.StartsWith(TEXT("[")) : Trimmed == TEXT("[") + Section + TEXT("]");
}
} // namespace

FString DefaultFile(const TCHAR* Name)
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectConfigDir() / FString::Printf(TEXT("Default%s.ini"), Name));
}

bool Write(const FString& File, const FString& Branch, const FString& Section, const FString& Key, const TArray<FString>& Values, bool bArray)
{
	FString Text;
	FFileHelper::LoadFileToString(Text, *File);
	const TCHAR* Break = Text.Contains(TEXT("\r\n")) ? TEXT("\r\n") : TEXT("\n");
	TArray<FString> Lines;
	Text.Replace(TEXT("\r\n"), TEXT("\n")).ParseIntoArray(Lines, TEXT("\n"), false);
	if (!Lines.IsEmpty() && Lines.Last().IsEmpty())
	{
		Lines.Pop();
	}
	int32 Header = Lines.IndexOfByPredicate([&Section](const FString& Line) { return IsHeader(Line, Section); });
	if (Header == INDEX_NONE && Values.IsEmpty())
	{
		GConfig->RemoveKey(*Section, *Key, Branch);
		return true;
	}
	if (Header == INDEX_NONE)
	{
		if (!Lines.IsEmpty() && !Lines.Last().TrimStartAndEnd().IsEmpty())
		{
			Lines.Add(FString());
		}
		Header = Lines.Add(TEXT("[") + Section + TEXT("]"));
	}
	int32 End = Header + 1;
	while (End < Lines.Num() && !IsHeader(Lines[End], FString()))
	{
		if (LineKey(Lines[End]).Equals(Key, ESearchCase::IgnoreCase))
		{
			Lines.RemoveAt(End);
		}
		else
		{
			++End;
		}
	}
	int32 At = End;
	while (At > Header + 1 && Lines[At - 1].TrimStartAndEnd().IsEmpty())
	{
		--At;
	}
	TArray<FString> Added;
	if (Values.Num() == 1 && !bArray)
	{
		Added.Add(Key + TEXT("=") + Values[0]);
	}
	else if (!Values.IsEmpty())
	{
		Added.Add(TEXT("!") + Key + TEXT("=ClearArray"));
		for (const FString& Value : Values)
		{
			Added.Add(TEXT("+") + Key + TEXT("=") + Value);
		}
	}
	Lines.Insert(Added, At);
	if (!FFileHelper::SaveStringToFile(FString::Join(Lines, Break) + Break, *File))
	{
		return false;
	}
	if (Values.IsEmpty())
	{
		GConfig->RemoveKey(*Section, *Key, Branch);
	}
	else if (Values.Num() == 1 && !bArray)
	{
		GConfig->SetString(*Section, *Key, *Values[0], Branch);
	}
	else
	{
		GConfig->SetArray(*Section, *Key, Values, Branch);
	}
	return true;
}

TMap<FString, FString> ParseStruct(const FString& Value)
{
	TMap<FString, FString> Out;
	FString Body = Value.TrimStartAndEnd();
	Body.RemoveFromStart(TEXT("("));
	Body.RemoveFromEnd(TEXT(")"));
	FString Field;
	bool bQuoted = false;
	const auto Take = [&Out](const FString& Pair)
	{
		FString Name, Text;
		if (Pair.Split(TEXT("="), &Name, &Text))
		{
			Text.TrimStartAndEndInline();
			Text.RemoveFromStart(TEXT("\""));
			Text.RemoveFromEnd(TEXT("\""));
			Out.Add(Name.TrimStartAndEnd(), Text);
		}
	};
	for (const TCHAR Char : Body)
	{
		bQuoted = Char == TEXT('"') ? !bQuoted : bQuoted;
		if (Char == TEXT(',') && !bQuoted)
		{
			Take(Field);
			Field.Reset();
			continue;
		}
		Field.AppendChar(Char);
	}
	Take(Field);
	return Out;
}

FString FormatStruct(const TArray<TPair<FString, FString>>& Fields)
{
	TArray<FString> Parts;
	for (const TPair<FString, FString>& Each : Fields)
	{
		Parts.Add(FString::Printf(TEXT("%s=\"%s\""), *Each.Key, *Each.Value));
	}
	return TEXT("(") + FString::Join(Parts, TEXT(",")) + TEXT(")");
}
} // namespace McpIniEdit
