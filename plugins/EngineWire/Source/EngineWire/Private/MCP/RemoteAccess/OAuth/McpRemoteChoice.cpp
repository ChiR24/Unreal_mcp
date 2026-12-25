// What an approval may hold: the scope words and the folders the owner typed on the consent page or gave a connect link.
#include "MCP/RemoteAccess/OAuth/McpRemoteStorePrivate.h"

namespace McpRemoteStore
{
TArray<FString> ScopeWords(const FString& Text)
{
	TArray<FString> Words;
	Text.ParseIntoArrayWS(Words);
	TArray<FString> Known;
	for (const FString& Word : Words)
	{
		if (ScopesOf({ Word }).Num() > 0)
		{
			Known.AddUnique(Word);
		}
	}
	return Known;
}

TArray<FString> ScopesOfForm(const TMap<FString, FString>& Form)
{
	TArray<FString> Scopes;
	for (const TCHAR* Scope : { TEXT("read"), TEXT("write"), TEXT("destructive") })
	{
		if (Form.Contains(FString(TEXT("scope_")) + Scope))
		{
			Scopes.Add(Scope);
		}
	}
	return Scopes;
}

bool ParsePaths(const FString& Typed, TArray<FString>& OutPaths, FString& OutProblem)
{
	TArray<FString> Parts;
	Typed.ParseIntoArray(Parts, TEXT(","), true);
	OutPaths.Reset();
	for (FString Part : Parts)
	{
		Part.TrimStartAndEndInline();
		while (Part.Len() > 1 && Part.EndsWith(TEXT("/")))
		{
			Part.LeftChopInline(1);
		}
		bool bValid = Part.Len() > 1 && Part.Len() <= 256 && Part.StartsWith(TEXT("/")) && !Part.Contains(TEXT("//"));
		for (const TCHAR Ch : Part)
		{
			bValid &= (FChar::IsAlnum(Ch) && Ch < 128) || Ch == TEXT('/') || Ch == TEXT('_') || Ch == TEXT('-');
		}
		if (!bValid && !Part.IsEmpty())
		{
			OutProblem = FString::Printf(TEXT("'%s' is not a content folder: give each as /Root/Sub, with letters, digits, _ and -."),
				*Part.Left(64));
			OutPaths.Reset();
			return false;
		}
		if (bValid)
		{
			OutPaths.AddUnique(Part);
		}
	}
	if (OutPaths.Num() > 16)
	{
		OutProblem = TEXT("Give at most 16 folders.");
		OutPaths.Reset();
		return false;
	}
	return true;
}

TArray<FString> CleanPaths(const FString& Typed)
{
	TArray<FString> Paths;
	FString Problem;
	return ParsePaths(Typed, Paths, Problem) ? Paths : TArray<FString>();
}

FString InWords(const FMcpRemoteChoice& Choice)
{
	// The words of the choice on the settings page (UI/SMcpConnectAppsPanel).
	TArray<FString> May;
	if (Choice.Scopes.Contains(TEXT("read"))) May.Add(TEXT("look"));
	if (Choice.Scopes.Contains(TEXT("write"))) May.Add(TEXT("make changes"));
	if (Choice.Scopes.Contains(TEXT("destructive"))) May.Add(TEXT("delete things"));
	return FString::Join(May, TEXT(" and "))
		+ (Choice.Paths.Num() > 0 ? TEXT(", only in ") + FString::Join(Choice.Paths, TEXT(", ")) : FString());
}

TArray<EMcpCapabilityScope> ScopesOf(const TArray<FString>& Words)
{
	TArray<EMcpCapabilityScope> Out;
	for (const FString& Word : Words)
	{
		if (Word == TEXT("read") || Word == TEXT("write") || Word == TEXT("destructive"))
		{
			Out.AddUnique(Word == TEXT("read") ? EMcpCapabilityScope::Read
				: Word == TEXT("write") ? EMcpCapabilityScope::Write : EMcpCapabilityScope::Destructive);
		}
	}
	return Out;
}
}

namespace McpRemoteStoreDetail
{
bool IsApprovable(const FMcpRemoteChoice& Choice)
{
	return Choice.Scopes.Num() > 0 && McpRemoteStore::ScopesOf(Choice.Scopes).Num() == Choice.Scopes.Num()
		&& !Choice.Paths.ContainsByPredicate([](const FString& Path)
		{
			const TArray<FString> Clean = McpRemoteStore::CleanPaths(Path);
			return Clean.Num() != 1 || !Clean[0].Equals(Path, ESearchCase::CaseSensitive);
		});
}
}
