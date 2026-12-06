// Copyright (c) 2025 EngineWire Contributors
//
// A UGC pack's findings turned into problems and notes, and the commands that cook it.

#include "Ugc/McpUgc.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "HAL/PlatformMisc.h"
#include "Misc/Paths.h"

namespace McpUgc
{
namespace
{
const TPair<const TCHAR*, const TCHAR*> Texts[] = {
	{TEXT("not_project_plugin"), TEXT("Not a plugin of this project (engine or marketplace): a pack is a plugin in the project's Plugins folder, cooked on its own.")},
	{TEXT("not_content_plugin"), TEXT("The plugin cannot hold content (CanContainContent is off): there is nothing to cook into the pack.")},
	{TEXT("code_module"), TEXT("Code modules: a shipped game loads no new code from a pack, so the pack must be content only (Blueprints are content).")},
	{TEXT("engine_mismatch"), TEXT("The descriptor's EngineVersion is not compatible with this engine: the engine (as it does for any plugin whose major, minor or patch version differs) warns and asks before loading it, and a game with no one to answer does not load it.")},
	{TEXT("dependency_not_in_game"), TEXT("Dependencies the game does not have enabled: the pack cannot load where the game lacks them.")},
	{TEXT("undeclared_dependency"), TEXT("Plugins the pack's content uses that its descriptor does not list: list them (make_ugc_pack does) so the pack loads after them and the cook knows them.")},
	{TEXT("editor_only_content"), TEXT("Content using editor-only code (editor utilities, editor modules): it is not cooked, so the pack's asset fails to load in the game.")},
	{TEXT("broken_reference"), TEXT("References to packages that do not exist: they load as missing in the game.")},
	{TEXT("game_references_pack"), TEXT("Game content with a hard reference into the pack: the game would not load without the pack. Reference pack content softly, or move the referencer into the pack.")},
	{TEXT("redirector"), TEXT("Redirectors in the pack: fix them up before cooking (references through them break when the pack ships alone).")},
	{TEXT("game_feature_data_missing"), TEXT("A game feature pack without its GameFeatureData asset (/<Pack>/<Pack>): the game features subsystem cannot activate it.")},
	{TEXT("empty_pack"), TEXT("No assets under the pack's content root: nothing would ship.")},
	{TEXT("unsaved_assets"), TEXT("Assets with unsaved changes: the cook reads what is on disk.")},
	{TEXT("no_release_base"), TEXT("No release of the game in Releases/: a pack cooks against one (-BasedOnReleaseVersion). Make it with releaseWith (package_project releaseVersion) from the game's shipped build.")},
};
} // namespace

bool IsProblem(const FString& Check)
{
	return Check != TEXT("unsaved_assets") && Check != TEXT("no_release_base");
}

bool ReleaseBefore(const FString& A, const FString& B)
{
	// Version names in order: runs of digits compare as numbers (1.9 before 1.10), the rest as text.
	int32 I = 0, J = 0;
	while (I < A.Len() && J < B.Len())
	{
		if (FChar::IsDigit(A[I]) && FChar::IsDigit(B[J]))
		{
			const int32 StartA = I, StartB = J;
			while (I < A.Len() && FChar::IsDigit(A[I])) { ++I; }
			while (J < B.Len() && FChar::IsDigit(B[J])) { ++J; }
			FString RunA = A.Mid(StartA, I - StartA), RunB = B.Mid(StartB, J - StartB);
			// Every leading zero dropped (only one was), so 007 and 7 are the same number.
			const auto Bare = [](const FString& Run) { int32 Zeros = 0; while (Zeros < Run.Len() && Run[Zeros] == TEXT('0')) { ++Zeros; } return Run.RightChop(Zeros); };
			RunA = Bare(RunA); RunB = Bare(RunB);
			if (RunA.Len() != RunB.Len() || RunA != RunB)
			{
				return RunA.Len() != RunB.Len() ? RunA.Len() < RunB.Len() : RunA < RunB;
			}
			continue;
		}
		if (A[I] != B[J])
		{
			return A[I] < B[J];
		}
		++I;
		++J;
	}
	return A.Len() - I < B.Len() - J;
}

// The package_project arguments of a cook: the pack as DLC on Release, or (bRelease) the game release itself.
TSharedPtr<FJsonObject> PackageWith(const FString& Pack, const FString& Release, bool bRelease)
{
	const TSharedPtr<FJsonObject> Args = MakeShared<FJsonObject>();
	Args->SetStringField(TEXT("action"), TEXT("package_project"));
	Args->SetStringField(TEXT("platform"), FPlatformMisc::GetUBTPlatform());
	Args->SetStringField(TEXT("configuration"), TEXT("Shipping"));
	Args->SetStringField(bRelease ? TEXT("releaseVersion") : TEXT("basedOnReleaseVersion"), Release);
	if (!bRelease)
	{
		Args->SetStringField(TEXT("dlcName"), Pack);
		Args->SetBoolField(TEXT("build"), false);
	}
	return Args;
}

TSharedPtr<FJsonObject> Verify(const FFacts& Facts)
{
	TArray<TSharedPtr<FJsonValue>> Problems, Notes;
	for (const TPair<const TCHAR*, const TCHAR*>& Each : Texts)
	{
		TArray<FString> At;
		for (const FFinding& Finding : Facts.Findings)
		{
			if (Finding.Check == Each.Key)
			{
				At.AddUnique(Finding.At);
			}
		}
		McpFindings::Finding(IsProblem(Each.Key) ? Problems : Notes, Each.Key, At.Num(), Each.Value, At);
	}
	TArray<TSharedPtr<FJsonValue>> Declared, Used;
	for (const FString& Each : Facts.Declared)
	{
		Declared.Add(MakeShared<FJsonValueString>(Each));
	}
	for (const FString& Each : Facts.Used)
	{
		Used.Add(MakeShared<FJsonValueString>(Each));
	}
	const FString Release = Facts.Release.IsEmpty() ? (Facts.VersionName.IsEmpty() ? FString(TEXT("1.0")) : Facts.VersionName) : Facts.Release;
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetStringField(TEXT("pluginName"), Facts.Name);
	Out->SetStringField(TEXT("mountedContentPath"), Facts.Mount);
	Out->SetBoolField(TEXT("gameFeature"), Facts.bGameFeature);
	Out->SetNumberField(TEXT("packages"), Facts.Packages);
	Out->SetArrayField(TEXT("dependencies"), Declared);
	Out->SetArrayField(TEXT("pluginsUsed"), Used);
	Out->SetStringField(TEXT("release"), Release);
	Out->SetObjectField(TEXT("packageWith"), PackageWith(Facts.Name, Release, false));
	if (Facts.Release.IsEmpty())
	{
		Out->SetObjectField(TEXT("releaseWith"), PackageWith(Facts.Name, Release, true));
	}
	return Out;
}
} // namespace McpUgc
