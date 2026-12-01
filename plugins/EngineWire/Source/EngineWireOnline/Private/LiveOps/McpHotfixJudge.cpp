// Copyright (c) 2025 EngineWire Contributors
//
// A hotfix's lines, the branch its file name says, and the findings turned into problems and notes.

#include "LiveOps/McpHotfix.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"

namespace McpHotfix
{
namespace
{
const TPair<const TCHAR*, const TCHAR*> Texts[] = {
	{TEXT("unknown_class"), TEXT("Sections naming no class this game has: nothing reads them.")},
	{TEXT("not_config_class"), TEXT("Sections of a class that is not a config class: it never reads its section, so nothing changes.")},
	{TEXT("wrong_file"), TEXT("Sections of a class that reads another config file: hotfix them in that file (Default<Name>.ini), or they change nothing.")},
	{TEXT("unknown_property"), TEXT("Keys naming no property of the section's class: ignored.")},
	{TEXT("not_config_property"), TEXT("Keys naming a property that is not config (UPROPERTY(Config)): reloading config leaves it as it was.")},
	{TEXT("bad_value"), TEXT("Values the property, column or curve cannot take: the line is refused or leaves the value as it was.")},
	{TEXT("unknown_cvar"), TEXT("Console variables this game does not have: ignored.")},
	{TEXT("cvar_read_only"), TEXT("Read-only console variables: only set at startup, so a hotfix after start does not change them.")},
	{TEXT("cvar_outranked"), TEXT("Console variables held above hotfix priority (code, command line or console): the hotfix is ignored while that holds.")},
	{TEXT("bad_line"), TEXT("[AssetHotfix] lines the hotfix manager cannot read: +DataTable, +CurveTable or +CurveFloat (or CurveVector, CurveLinearColor) = <path>;RowUpdate;<row>;<column>;<value>, or <path>;AddRow|TableUpdate|CurveUpdate;<data>, with no ; inside a part.")},
	{TEXT("asset_not_found"), TEXT("Tables or curves that do not load from the path given: the line is skipped.")},
	{TEXT("row_not_found"), TEXT("Rows the table does not have: RowUpdate changes existing rows only (AddRow adds).")},
	{TEXT("column_not_found"), TEXT("Columns the table's row struct does not have: the line is skipped.")},
	{TEXT("asset_hotfix_not_game"), TEXT("[AssetHotfix] outside the Game file: the hotfix manager reads it from Game.ini only.")},
	{TEXT("plugin_file"), TEXT("The file names no config branch of this engine: the hotfix manager keeps it for a game feature plugin of that name and applies it when the plugin activates.")},
	{TEXT("unchecked_section"), TEXT("Sections that name no class and are not [ConsoleVariables] or [AssetHotfix]: read by whatever asks for them, not checked.")},
	{TEXT("per_object_config"), TEXT("Per-object config sections (<object> <class>): applied to that object, not checked.")},
};
} // namespace

TArray<FLine> Parse(const FString& Content)
{
	TArray<FLine> Out;
	TArray<FString> Raw;
	Content.Replace(TEXT("\r\n"), TEXT("\n")).ParseIntoArray(Raw, TEXT("\n"), false);
	FString Section;
	for (int32 Index = 0; Index < Raw.Num(); ++Index)
	{
		FString Text = Raw[Index].TrimStartAndEnd();
		if (Text.IsEmpty() || Text.StartsWith(TEXT(";")) || Text.StartsWith(TEXT("#")))
		{
			continue;
		}
		if (Text.StartsWith(TEXT("[")) && Text.EndsWith(TEXT("]")))
		{
			Section = Text.Mid(1, Text.Len() - 2).TrimStartAndEnd();
			continue;
		}
		FLine Line;
		Line.Number = Index + 1;
		Line.Section = Section;
		if (Text[0] == TEXT('+') || Text[0] == TEXT('-') || Text[0] == TEXT('!') || Text[0] == TEXT('.'))
		{
			Line.Op = Text.Left(1);
			Text.RightChopInline(1);
		}
		if (!Text.Split(TEXT("="), &Line.Key, &Line.Value))
		{
			Line.Key = Text;
		}
		Line.Key.TrimStartAndEndInline();
		Line.Value.TrimStartAndEndInline();
		Out.Add(Line);
	}
	return Out;
}

FString BranchName(const FString& FileName)
{
	FString Base = FPaths::GetBaseFilename(FileName);
	for (const TCHAR* Prefix : {TEXT("Default"), TEXT("Windows"), TEXT("Linux"), TEXT("Mac"), TEXT("Android"), TEXT("IOS"), TEXT("TVOS"), TEXT("Dedicated"), TEXT("Server")})
	{
		if (Base.StartsWith(Prefix, ESearchCase::CaseSensitive) && Base.Len() > FCString::Strlen(Prefix))
		{
			return Base.RightChop(FCString::Strlen(Prefix));
		}
	}
	return Base;
}

FString BranchFile(const FString& Branch)
{
	const TPair<const TCHAR*, const FString*> Known[] = {{TEXT("Engine"), &GEngineIni}, {TEXT("Game"), &GGameIni}, {TEXT("Input"), &GInputIni},
		{TEXT("DeviceProfiles"), &GDeviceProfilesIni}, {TEXT("GameUserSettings"), &GGameUserSettingsIni}, {TEXT("Scalability"), &GScalabilityIni}, {TEXT("Hardware"), &GHardwareIni}};
	for (const TPair<const TCHAR*, const FString*>& Each : Known)
	{
		if (Branch == Each.Key)
		{
			return *Each.Value;
		}
	}
	return FString();
}

bool IsProblem(const FString& Check)
{
	return Check != TEXT("plugin_file") && Check != TEXT("unchecked_section") && Check != TEXT("per_object_config");
}

TSharedPtr<FJsonObject> Verify(const FInspection& Inspection)
{
	TArray<TSharedPtr<FJsonValue>> Problems, Notes;
	FInspection Shown = Inspection;
	if (!Inspection.bKnownBranch)
	{
		Shown.Findings.Insert({TEXT("plugin_file"), Inspection.File}, 0);
	}
	for (const TPair<const TCHAR*, const TCHAR*>& Each : Texts)
	{
		TArray<FString> At;
		for (const FFinding& Finding : Shown.Findings)
		{
			if (Finding.Check == Each.Key)
			{
				At.Add(Finding.At);
			}
		}
		McpFindings::Finding(IsProblem(Each.Key) ? Problems : Notes, Each.Key, At.Num(), Each.Value, At);
	}
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetStringField(TEXT("file"), Inspection.File);
	Out->SetStringField(TEXT("branch"), Inspection.Branch);
	Out->SetNumberField(TEXT("settings"), Inspection.Settings);
	Out->SetNumberField(TEXT("cvars"), Inspection.Cvars);
	Out->SetNumberField(TEXT("rows"), Inspection.Rows);
	return Out;
}
} // namespace McpHotfix
