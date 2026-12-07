// Copyright (c) 2025 EngineWire Contributors

#include "Config/McpIniEdit.h"

#include "Misc/ConfigCacheIni.h"
#include "HAL/FileManager.h"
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

bool FFileBefore::Take(const FString& File, FString& OutWhy)
{
	if (State == EState::Untaken)
	{
		Path = File;
		State = !IFileManager::Get().FileExists(*File) ? EState::Absent : FFileHelper::LoadFileToArray(Bytes, *File) ? EState::Read : EState::Unreadable;
	}
	if (State == EState::Unreadable)
	{
		OutWhy = FString::Printf(TEXT("%s is there but could not be read (it could not have been put back if a later step failed)"), *Path);
		return false;
	}
	return true;
}

bool FFileBefore::Restore(FString& OutWhy) const
{
	if (State == EState::Read && !FFileHelper::SaveArrayToFile(Bytes, *Path))
	{
		OutWhy = FString::Printf(TEXT("%s could not be written back as it was"), *Path);
		return false;
	}
	if (State == EState::Absent && IFileManager::Get().FileExists(*Path) && !IFileManager::Get().Delete(*Path, false, true, true))
	{
		OutWhy = FString::Printf(TEXT("%s, which was not there before, could not be deleted"), *Path);
		return false;
	}
	return true;
}

bool IsLineSafe(const FString& Text)
{
	for (const TCHAR Char : Text)
	{
		if (Char < 0x20 || Char == 0x7F)
		{
			return false;
		}
	}
	return true;
}

FString DefaultFile(const TCHAR* Name)
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectConfigDir() / FString::Printf(TEXT("Default%s.ini"), Name));
}

bool Write(const FString& File, const FString& Branch, const FString& Section, const FString& Key, const TArray<FString>& Values, bool bArray)
{
	// A value that breaks its line would write any section or key of the caller's choosing: refused, nothing written.
	const bool bSafe = IsLineSafe(Section) && !Section.Contains(TEXT("]")) && IsLineSafe(Key) && !Key.IsEmpty() && !Key.Contains(TEXT("="))
		&& !Values.ContainsByPredicate([](const FString& Value) { return !IsLineSafe(Value); });
	FString Text;
	// A file there that cannot be read is not replaced by the one section written.
	if (!bSafe || (!FFileHelper::LoadFileToString(Text, *File) && IFileManager::Get().FileExists(*File)))
	{
		return false;
	}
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
	// Name=Value pairs split at commas outside quotes; inside quotes \" and \\ stand for " and \, as the engine reads them.
	FString Name, Text;
	bool bQuoted = false, bEscaped = false, bInValue = false;
	const auto Take = [&]()
	{
		if (bInValue)
		{
			Out.Add(Name.TrimStartAndEnd(), Text.TrimStartAndEnd());
		}
		Name.Reset();
		Text.Reset();
		bInValue = false;
	};
	for (const TCHAR Char : Body)
	{
		if (bEscaped)
		{
			Text.AppendChar(Char);
			bEscaped = false;
		}
		else if (bQuoted && Char == TEXT('\\'))
		{
			bEscaped = true;
		}
		else if (Char == TEXT('"'))
		{
			bQuoted = !bQuoted;
		}
		else if (Char == TEXT(',') && !bQuoted)
		{
			Take();
		}
		else if (Char == TEXT('=') && !bInValue)
		{
			bInValue = true;
		}
		else
		{
			(bInValue ? Text : Name).AppendChar(Char);
		}
	}
	Take();
	return Out;
}

FString FormatStruct(const TArray<TPair<FString, FString>>& Fields)
{
	TArray<FString> Parts;
	for (const TPair<FString, FString>& Each : Fields)
	{
		const FString Escaped = Each.Value.Replace(TEXT("\\"), TEXT("\\\\")).Replace(TEXT("\""), TEXT("\\\""));
		Parts.Add(FString::Printf(TEXT("%s=\"%s\""), *Each.Key, *Escaped));
	}
	return TEXT("(") + FString::Join(Parts, TEXT(",")) + TEXT(")");
}
} // namespace McpIniEdit
