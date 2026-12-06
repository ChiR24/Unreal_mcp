// Copyright (c) 2025 EngineWire Contributors
//
// verify_hotfix checks a hotfix ini (text or a file) as the hotfix manager would apply it. make_hotfix writes one from
// the changes asked for: config keys go to the file of the branch their class reads (Default<Name>.ini), console
// variables to DefaultEngine.ini, table and curve edits to [AssetHotfix] in DefaultGame.ini. Each file is checked by
// verify_hotfix's rules and only written, and with apply only applied to this session, when every file is ok.

#include "LiveOps/McpHotfix.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/Class.h"

namespace McpHotfix
{
namespace
{
// A path as given, relative ones taken from the project folder.
FString HfFull(const FString& Path)
{
	return FPaths::IsRelative(Path) ? FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Path) : FPaths::ConvertRelativePathToFull(Path);
}

// Hotfix files are read inside the project only.
bool HfInProject(const FString& Path)
{
	return FPaths::IsUnderDirectory(HfFull(Path), FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
}

// And written inside the project's Saved folder only: a hotfix is an output to upload, and an outputDir of Config (or
// Content, Source) wrote over the project's own DefaultEngine.ini and DefaultGame.ini.
bool HfInSaved(const FString& Path)
{
	return FPaths::IsUnderDirectory(HfFull(Path), FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()));
}

// One file's sections in order, each with its lines.
using FFile = TArray<TPair<FString, TArray<FString>>>;

void HfAdd(TMap<FString, FFile>& Files, const FString& File, const FString& Section, const FString& Line)
{
	FFile& Into = Files.FindOrAdd(File);
	TPair<FString, TArray<FString>>* Found = Into.FindByPredicate([&Section](const TPair<FString, TArray<FString>>& Each) { return Each.Key == Section; });
	if (!Found)
	{
		Found = &Into.Add_GetRef(TPair<FString, TArray<FString>>(Section, TArray<FString>()));
	}
	Found->Value.Add(Line);
}

FString HfText(const FFile& File)
{
	FString Out;
	for (const TPair<FString, TArray<FString>>& Section : File)
	{
		Out += (Out.IsEmpty() ? TEXT("") : TEXT("\n")) + FString::Printf(TEXT("[%s]\n"), *Section.Key) + FString::Join(Section.Value, TEXT("\n")) + TEXT("\n");
	}
	return Out;
}

// A change as a hotfix line: its file, section and line, or an error.
FString HfLine(const TSharedPtr<FJsonObject>& Change, FString& File, FString& Section, FString& Line)
{
	const FString Value = GetJsonStringField(Change, TEXT("value"));
	if (Change->HasField(TEXT("cvar")))
	{
		File = TEXT("DefaultEngine.ini");
		Section = TEXT("ConsoleVariables");
		Line = GetJsonStringField(Change, TEXT("cvar")) + TEXT("=") + Value;
		return FString();
	}
	if (Change->HasField(TEXT("asset")))
	{
		const FString Path = GetJsonStringField(Change, TEXT("asset"));
		const UObject* Asset = StaticLoadObject(UObject::StaticClass(), nullptr, *Path, nullptr, LOAD_Quiet | LOAD_NoWarn);
		File = TEXT("DefaultGame.ini");
		Section = TEXT("AssetHotfix");
		Line = FString::Printf(TEXT("+%s=%s;RowUpdate;%s;%s;%s"), Asset ? *Asset->GetClass()->GetName() : TEXT("DataTable"), *Path,
			*GetJsonStringField(Change, TEXT("row"), TEXT("None")), *GetJsonStringField(Change, TEXT("column")), *Value);
		return FString();
	}
	Section = GetJsonStringField(Change, TEXT("class"));
	const FString Property = GetJsonStringField(Change, TEXT("property"));
	if (Section.IsEmpty() || Property.IsEmpty())
	{
		return TEXT("Each change names a cvar, an asset (with row and column), or a class and property.");
	}
	const UClass* Class = FindObject<UClass>(nullptr, *Section);
	File = FString::Printf(TEXT("Default%s.ini"), Class && Class->HasAnyClassFlags(CLASS_Config) ? *Class->ClassConfigName.ToString() : TEXT("Game"));
	const FString Op = GetJsonStringField(Change, TEXT("op"));
	Line = (Op == TEXT("add") ? TEXT("+") : Op == TEXT("remove") ? TEXT("-") : TEXT("")) + Property + TEXT("=") + Value;
	return FString();
}
} // namespace

bool HandleVerifyHotfix(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FString Content = GetJsonStringField(Payload, TEXT("content"));
	const FString Path = GetJsonStringField(Payload, TEXT("path"));
	if (!Path.IsEmpty() && !HfInProject(Path))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is outside the project."), *Path), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	if (!Path.IsEmpty() && !FFileHelper::LoadFileToString(Content, *HfFull(Path)))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No hotfix file at %s."), *Path), TEXT("FILE_NOT_FOUND"));
		return true;
	}
	const FString File = GetJsonStringField(Payload, TEXT("file"), Path.IsEmpty() ? FString(TEXT("DefaultGame.ini")) : FPaths::GetCleanFilename(Path));
	const TSharedPtr<FJsonObject> Result = Verify(Inspect(File, Parse(Content)));
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Hotfix %s checked (%s: %d settings, %d cvars, %d rows): %s."), *File, *Result->GetStringField(TEXT("branch")),
		static_cast<int32>(Result->GetNumberField(TEXT("settings"))), static_cast<int32>(Result->GetNumberField(TEXT("cvars"))), static_cast<int32>(Result->GetNumberField(TEXT("rows"))),
		*Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}

bool HandleMakeHotfix(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const TArray<TSharedPtr<FJsonValue>>* Changes = nullptr;
	if (!Payload->TryGetArrayField(TEXT("changes"), Changes) || Changes->IsEmpty())
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("changes lists at least one change."), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	TMap<FString, FFile> Files;
	for (const TSharedPtr<FJsonValue>& Each : *Changes)
	{
		FString File, Section, Line;
		const FString Error = Each->Type == EJson::Object ? HfLine(Each->AsObject(), File, Section, Line) : TEXT("Each change is an object.");
		if (!Error.IsEmpty())
		{
			Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
			return true;
		}
		HfAdd(Files, File, Section, Line);
	}
	TArray<TSharedPtr<FJsonValue>> Rows;
	TArray<TPair<FString, FString>> Texts;
	bool bOk = true;
	for (const TPair<FString, FFile>& Each : Files)
	{
		const FString Text = HfText(Each.Value);
		const TSharedPtr<FJsonObject> Checked = Verify(Inspect(Each.Key, Parse(Text)));
		Checked->SetStringField(TEXT("content"), Text);
		bOk &= Checked->GetStringField(TEXT("verdict")) == TEXT("ok");
		Rows.Add(MakeShared<FJsonValueObject>(Checked));
		Texts.Add({Each.Key, Text});
	}
	const FString Dir = GetJsonStringField(Payload, TEXT("outputDir"), FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Hotfix")));
	if (!HfInSaved(Dir) || Dir.Contains(TEXT("..")))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("outputDir %s is outside the project's Saved folder (%s), where hotfix files are written."), *Dir,
			*FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir())), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	// Every file is written beside its target first, and moved over it only when all were written, each target kept
	// aside until all were moved: a failed write or move leaves no file changed. The session's config takes the hotfix
	// only after that.
	TArray<TSharedPtr<FJsonValue>> Written;
	int32 Applied = 0;
	TArray<FString> Staged;
	const auto Unstage = [&Staged]() { for (const FString& Each : Staged) IFileManager::Get().Delete(*Each, false, true, true); };
	for (int32 Index = 0; bOk && Index < Texts.Num(); ++Index)
	{
		const FString Target = HfFull(Dir / Texts[Index].Key);
		Staged.Add(Target + TEXT(".mcpnew"));
		if (!FFileHelper::SaveStringToFile(Texts[Index].Value, *Staged.Last()))
		{
			Unstage();
			Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Could not write %s, so no hotfix file was written."), *Target), TEXT("WRITE_FAILED"));
			return true;
		}
	}
	IFileManager& Disk = IFileManager::Get();
	TArray<bool> Kept; // the target existed and its old text was copied to <target>.mcpold
	for (int32 Index = 0; bOk && Index < Texts.Num(); ++Index)
	{
		const FString Target = HfFull(Dir / Texts[Index].Key);
		Kept.Add(Disk.FileExists(*Target) && Disk.Copy(*(Target + TEXT(".mcpold")), *Target) == COPY_OK);
		if ((Disk.FileExists(*Target) && !Kept.Last()) || !Disk.Move(*Target, *Staged[Index], true, true))
		{
			for (int32 Back = Index; Back >= 0; --Back) // the ones moved already get their old text back
			{
				const FString Each = HfFull(Dir / Texts[Back].Key);
				const bool bRestored = Kept[Back] ? Disk.Move(*Each, *(Each + TEXT(".mcpold")), true, true) : (Back == Index || Disk.Delete(*Each, false, true, true));
				Rows[Back]->AsObject()->SetBoolField(TEXT("restored"), bRestored);
			}
			Unstage();
			Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Could not replace %s; the %d file(s) replaced before it were put back."), *Target, Index), TEXT("WRITE_FAILED"));
			return true;
		}
		Rows[Index]->AsObject()->SetStringField(TEXT("path"), Target);
		Written.Add(MakeShared<FJsonValueString>(Target));
	}
	for (int32 Index = 0; Index < Kept.Num(); ++Index)
	{
		Disk.Delete(*(HfFull(Dir / Texts[Index].Key) + TEXT(".mcpold")), false, true, true);
	}
	for (int32 Index = 0; bOk && GetJsonBoolField(Payload, TEXT("apply"), false) && Index < Texts.Num(); ++Index)
	{
		const TArray<FLine> Lines = Parse(Texts[Index].Value);
		Applied += Apply(Inspect(Texts[Index].Key, Lines), Lines);
	}
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("verdict"), bOk ? TEXT("ok") : TEXT("problems"));
	Result->SetArrayField(TEXT("files"), Rows);
	Result->SetArrayField(TEXT("written"), Written);
	Result->SetNumberField(TEXT("applied"), Applied);
	Bridge.SendAutomationResponse(Socket, RequestId, true, bOk ? FString::Printf(TEXT("Hotfix written (%d files, %d changes applied to this session)."), Written.Num(), Applied)
		: TEXT("Hotfix not written: a file has problems (see files)."), Result);
	return true;
}
} // namespace McpHotfix
