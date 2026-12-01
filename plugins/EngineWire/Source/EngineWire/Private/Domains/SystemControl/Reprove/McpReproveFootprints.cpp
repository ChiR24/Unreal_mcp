// Copyright (c) 2025 EngineWire Contributors
//
// What each audit reads (McpReprove.h), from what its handler reads. An audit that reads something no change record
// carries is run every time and says why; one judged too narrowly would keep a stale verdict, so a footprint errs wide.
// The files an audit reads beside the assets are fingerprinted by size and time.

#include "Domains/SystemControl/Reprove/McpReprove.h"

#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"

namespace McpReprove
{
namespace
{
FFootprint Actors(const TCHAR* Action, bool bLevelAssets = false)
{
	FFootprint Out;
	Out.Action = Action;
	Out.bActors = true;
	Out.bLevelAssets = bLevelAssets;
	return Out;
}

FFootprint Assets(const TCHAR* Action, TArray<FString> Classes, TArray<FString> PathParams)
{
	FFootprint Out;
	Out.Action = Action;
	Out.AssetClasses = MoveTemp(Classes);
	Out.PathParams = MoveTemp(PathParams);
	return Out;
}

FFootprint Subject(const TCHAR* Action, TArray<FString> Params, bool bActors = false)
{
	FFootprint Out;
	Out.Action = Action;
	Out.SubjectParams = MoveTemp(Params);
	Out.bActors = bActors;
	return Out;
}

FFootprint Live(const TCHAR* Action, const TCHAR* Why)
{
	FFootprint Out;
	Out.Action = Action;
	Out.bLive = true;
	Out.LiveWhy = Why;
	return Out;
}

const TArray<FFootprint>& Table()
{
	static const TArray<FFootprint> All = []
	{
		TArray<FFootprint> Out;
		Out.Add(Assets(TEXT("audit_import"), {TEXT("Object")}, {TEXT("paths"), TEXT("folder")}));
		FFootprint Localization = Assets(TEXT("audit_localization"), {}, {});
		Localization.Files = {TEXT("Content/Localization"), TEXT("Config/Localization")};
		Out.Add(Localization);
		// The Datalog facts are the whole asset registry, and with level the open level's actors.
		FFootprint Project = Assets(TEXT("audit_project"), {TEXT("Object")}, {TEXT("paths")});
		Project.bActors = true;
		Out.Add(Project);
		Out.Add(Subject(TEXT("audit_wanted_system"), {TEXT("blueprintPath")}));
		Out.Add(Subject(TEXT("audit_widget"), {TEXT("widgetPath")}));
		Out.Add(Actors(TEXT("audit_archviz_views")));
		Out.Add(Actors(TEXT("audit_building")));
		Out.Add(Actors(TEXT("audit_decals"), true));
		Out.Add(Actors(TEXT("audit_interior")));
		Out.Add(Actors(TEXT("audit_terrain")));
		Out.Add(Actors(TEXT("audit_vegetation")));
		Out.Add(Subject(TEXT("audit_weather_cycle"), {TEXT("sequencePath")}, true));
		Out.Add(Actors(TEXT("audit_placement")));
		Out.Add(Actors(TEXT("audit_materials"), true));
		Out.Add(Live(TEXT("audit_rendering"), TEXT("it reads project settings and console variables as the editor holds them, which no change record carries")));
		Out.Add(Actors(TEXT("audit_style"), true));
		Out.Add(Subject(TEXT("audit_metahuman"), {TEXT("blueprintPath")}, true));
		Out.Add(Assets(TEXT("audit_niagara"), {TEXT("NiagaraSystem"), TEXT("NiagaraEmitter"), TEXT("NiagaraScript")}, {TEXT("path")}));
		Out.Add(Assets(TEXT("audit_gas"), {TEXT("Blueprint")}, {TEXT("path")}));
		Out.Add(Assets(TEXT("audit_economy"), {TEXT("Object")}, {TEXT("path")}));
		Out.Add(Actors(TEXT("audit_world_partition")));
		Out.Add(Assets(TEXT("audit_input"), {TEXT("InputMappingContext"), TEXT("InputAction"), TEXT("Blueprint")}, {TEXT("path")}));
		Out.Add(Subject(TEXT("audit_replication"), {TEXT("blueprintPath")}));
		Out.Add(Subject(TEXT("audit_sequence"), {TEXT("sequencePath")}, true));
		Out.Add(Live(TEXT("audit_budgets"), TEXT("it judges the last frame drawn and the memory in use now")));
		FFootprint Saves = Assets(TEXT("audit_save_games"), {TEXT("Blueprint")}, {TEXT("path")});
		Saves.Files = {TEXT("Saved/SaveGames")};
		Out.Add(Saves);
		return Out;
	}();
	return All;
}
} // namespace

const FFootprint* FindFootprint(const FString& Action)
{
	return Table().FindByPredicate([&](const FFootprint& Each) { return Action == Each.Action; });
}

TArray<FString> KnownAudits()
{
	TArray<FString> Out;
	for (const FFootprint& Each : Table())
	{
		Out.Add(Each.Action);
	}
	return Out;
}

FString FilesPrint(const FFootprint& Footprint)
{
	if (Footprint.Files.IsEmpty())
	{
		return FString();
	}
	TArray<FString> Rows;
	IFileManager& Files = IFileManager::Get();
	for (const FString& Relative : Footprint.Files)
	{
		const FString Root = FPaths::Combine(FPaths::ProjectDir(), Relative);
		const FFileStatData Stat = Files.GetStatData(*Root);
		if (!Stat.bIsValid)
		{
			Rows.Add(Relative + TEXT("|none"));
			continue;
		}
		if (!Stat.bIsDirectory)
		{
			Rows.Add(FString::Printf(TEXT("%s|%lld|%lld"), *Relative, Stat.FileSize, Stat.ModificationTime.GetTicks()));
			continue;
		}
		Files.IterateDirectoryStatRecursively(*Root, [&](const TCHAR* Path, const FFileStatData& Each)
		{
			if (!Each.bIsDirectory)
			{
				Rows.Add(FString::Printf(TEXT("%s|%lld|%lld"), Path, Each.FileSize, Each.ModificationTime.GetTicks()));
			}
			return true;
		});
	}
	Rows.Sort();
	const FString Joined = FString::Join(Rows, TEXT("\n"));
	FTCHARToUTF8 Bytes(*Joined);
	return FSHA1::HashBuffer(Bytes.Get(), Bytes.Length()).ToString();
}
} // namespace McpReprove
