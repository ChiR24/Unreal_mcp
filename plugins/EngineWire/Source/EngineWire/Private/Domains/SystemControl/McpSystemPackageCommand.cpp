#include "Domains/SystemControl/McpSystemPackageCommand.h"

#include "Algo/AllOf.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UnrealEdMisc.h"

namespace McpPackageCommand
{
// Packaging is the one build step that had no capability at all, so callers had
// to leave the tool and run RunUAT from a shell. This runs the BuildCookRun
// command line the editor's own Package Project menu item runs, as a process it
// owns (McpProcessRun), so a cancel stops it.
// A /Game map path may arrive as a package path or an object path; UAT wants the
// package path only, and refuses a quoted list with spaces in it.
bool CollectMaps(const TSharedPtr<FJsonObject>& Payload, FString& OutMaps, FString& OutError)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Payload->TryGetArrayField(TEXT("maps"), Values) || Values == nullptr) { return true; }
	TArray<FString> Packages;
	for (const TSharedPtr<FJsonValue>& Value : *Values)
	{
		FString Path;
		if (!Value.IsValid() || !Value->TryGetString(Path)) { continue; }
		Path.TrimStartAndEndInline();
		if (Path.IsEmpty()) { continue; }
		int32 Dot = INDEX_NONE;
		if (Path.FindChar(TEXT('.'), Dot)) { Path.LeftInline(Dot); }
		if (!Path.StartsWith(TEXT("/Game/")))
		{
			OutError = FString::Printf(TEXT("maps entry '%s' is not under /Game."), *Path);
			return false;
		}
		if (Path.Contains(TEXT(" ")) || Path.Contains(TEXT("\"")))
		{
			OutError = FString::Printf(TEXT("maps entry '%s' contains a space or quote, which UAT cannot take."), *Path);
			return false;
		}
		Packages.Add(Path);
	}
	OutMaps = FString::Join(Packages, TEXT("+"));
	return true;
}

bool IsPlainName(const FString& Name)
{
	return Name.Len() <= 64 && !Name.IsEmpty() && Algo::AllOf(Name, [](TCHAR Ch) { return FChar::IsAlnum(Ch) || Ch == TEXT('_') || Ch == TEXT('-') || Ch == TEXT('.'); });
}

FString BuildCommandLine(const FString& ProjectPath, const FString& Platform, const FString& Configuration,
                         const FString& ArchiveDir, const FString& Maps, const FString& Target, bool bPak, bool bBuild,
                         bool bCookOnly, const FRelease& Release)
{
	FString Line = FString::Printf(
		TEXT("-ScriptsForProject=\"%s\" BuildCookRun -project=\"%s\" -noP4 -utf8output -nocompileeditor -unattended "
		     "-cook -targetplatform=%s -clientconfig=%s"),
		*ProjectPath, *ProjectPath, *Platform, *Configuration);
	// The editor that cooks, as the editor's own menu names it. Left to itself UAT looks for <Project>Editor.target as soon as
	// a plugin puts code into the game, and a project without code of its own never has one: the package failed at the cook.
	Line += FString::Printf(TEXT(" -unrealexe=\"%s\""), *FUnrealEdMisc::Get().GetExecutableForCommandlets());
	if (bCookOnly) { Line += TEXT(" -skipstage"); }
	else { Line += FString::Printf(TEXT(" -stage -archive -archivedirectory=\"%s\" -package"), *ArchiveDir); }
	if (!Target.IsEmpty()) { Line += FString::Printf(TEXT(" -target=%s"), *Target); }
	if (bBuild) { Line += TEXT(" -build"); }
	if (bPak && !bCookOnly) { Line += TEXT(" -pak"); }
	if (!Maps.IsEmpty()) { Line += FString::Printf(TEXT(" -map=%s"), *Maps); }
	if (!Release.Create.IsEmpty()) { Line += FString::Printf(TEXT(" -createreleaseversion=%s"), *Release.Create); }
	if (!Release.Dlc.IsEmpty()) { Line += FString::Printf(TEXT(" -dlcname=%s -basedonreleaseversion=%s"), *Release.Dlc, *Release.BasedOn); }
	// The cook runs on the derived data cache graph the editor runs on: an editor started with -ddc= (one without
	// ZenServer, where Zen cannot launch) would otherwise hand the cook the default graph, which dies without a cache.
	FString Graph;
	if (FParse::Value(FCommandLine::Get(), TEXT("-ddc="), Graph) && IsPlainName(Graph))
	{
		Line += FString::Printf(TEXT(" -AdditionalCookerOptions=\"-ddc=%s\""), *Graph);
	}
	return Line;
}
}
