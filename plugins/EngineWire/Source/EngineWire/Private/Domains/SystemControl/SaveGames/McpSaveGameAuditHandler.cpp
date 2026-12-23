// Copyright (c) 2025 EngineWire Contributors
//
// system_control audit_save_games (McpSaveGameAudit.h): the reply. Parameters: path (Blueprint SaveGame classes under it,
// default /Game), checks (classes, files; both by default). Native SaveGame classes of the engine's own modules are
// left out: only the project's and its plugins' are judged.

#include "Domains/SystemControl/SaveGames/McpSaveGameAudit.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Log/McpLogReaders.h"
#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "Engine/Blueprint.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/SaveGame.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Serialization/MemoryReader.h"
#include "UObject/UObjectIterator.h"

namespace McpSaveGameAudit
{
namespace
{
constexpr int32 MaxBlueprints = 500;

bool FromEngine(const UClass& Class)
{
    const FString Package = Class.GetOutermost()->GetName();
    if (!FPackageName::IsScriptPackage(Package))
    {
        return false;
    }
    const FString File = FModuleManager::Get().GetModuleFilename(FName(*FPackageName::GetShortName(Package)));
    return !File.IsEmpty() && FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(File), FPaths::ConvertRelativePathToFull(FPaths::EngineDir()));
}

void LoadBlueprintSaves(const FString& Root)
{
    FARFilter Filter;
    Filter.PackagePaths.Add(FName(*Root));
    Filter.bRecursivePaths = true;
    MCP_AR_FILTER_ADD_CLASS(Filter, UBlueprint::StaticClass());
    TArray<FAssetData> Assets;
    McpHandlerUtils::GetHeldAssets(FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get(), Filter, Assets);
    int32 Loaded = 0;
    for (const FAssetData& Asset : Assets)
    {
        const FString Parent = Asset.GetTagValueRef<FString>(FBlueprintTags::NativeParentClassPath);
        const UClass* Native = Parent.IsEmpty() ? nullptr : FindObject<UClass>(nullptr, *FPackageName::ExportTextPathToObjectPath(Parent));
        if (Native && Native->IsChildOf(USaveGame::StaticClass()) && Loaded++ < MaxBlueprints)
        {
            Asset.GetAsset();
        }
    }
}

TSharedPtr<FJsonObject> Row(const FFinding& Finding)
{
    TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
    Json->SetStringField(TEXT("check"), Finding.Check);
    Json->SetStringField(TEXT("kind"), Finding.Kind);
    Json->SetBoolField(TEXT("defect"), Finding.bDefect);
    Json->SetStringField(TEXT("subject"), Finding.Subject);
    Json->SetStringField(TEXT("detail"), Finding.Detail);
    return Json;
}

} // namespace

// One .sav as facts: whether its header reads, the class it names, and its saved paths that resolve to nothing.
void ReadFile(const FString& File, FRead& Read, TArray<TSharedPtr<FJsonValue>>& OutFiles)
{
    using McpDatalog::FValue;
    const int32 Save = Read.Slots.Add(FPaths::GetBaseFilename(File));
    Read.SlotClass.AddDefaulted();
    Read.SlotEngine.AddDefaulted();
    Read.Broken.AddDefaulted();
    TArray<uint8> Bytes;
    TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
    Json->SetStringField(TEXT("slot"), Read.Slots[Save]);
    OutFiles.Add(MakeShared<FJsonValueObject>(Json));
    FHeader Header;
    FMemoryReader Reader(Bytes, true);
    const auto Fact = [&](bool bReadable, bool bTagged, bool bNewer, bool bClass)
    {
        Read.Facts.Add(TEXT("save"), {FValue::Number(Save), FValue::Bool(bReadable), FValue::Bool(bTagged), FValue::Bool(bNewer), FValue::Bool(bClass)});
    };
    if (!FFileHelper::LoadFileToArray(Bytes, *File) || !ReadHeader(Reader, Header))
    {
        return Fact(false, false, false, false);
    }
    Json->SetStringField(TEXT("class"), Header.ClassName);
    Json->SetStringField(TEXT("engine"), Header.EngineVersion.ToString());
    Read.SlotClass[Save] = Header.ClassName;
    Read.SlotEngine[Save] = Header.EngineVersion.ToString();
    const bool bNewer = Header.EngineVersion.GetMajor() > 0 && FEngineVersion::GetNewest(Header.EngineVersion, FEngineVersion::Current(), nullptr) == EVersionComparison::First;
    // A class the header names that is gone is this slot's finding, so neither lookup logs the engine's warning.
    const bool bNamed = !Header.ClassName.IsEmpty() && Header.ClassName != TEXT("None");
    UClass* Class = bNamed ? McpFindTypeQuiet(Header.ClassName) : nullptr;
    Class = Class || !bNamed ? Class : LoadObject<UClass>(nullptr, *Header.ClassName, nullptr, LOAD_Quiet | LOAD_NoWarn);
    const bool bClass = Class && Class->IsChildOf(USaveGame::StaticClass());
    Fact(true, Header.bTagged, bNewer, bClass);
    if (!bClass)
    {
        return;
    }
    USaveGame* Loaded = NewObject<USaveGame>(GetTransientPackage(), Class);
    FScanArchive Scan(Reader);
    Loaded->Serialize(Scan);
    Json->SetNumberField(TEXT("brokenReferences"), Scan.Broken.Num());
    Read.Broken[Save] = Scan.Broken;
    for (int32 K = 0; K < Scan.Broken.Num(); ++K)
    {
        Read.Facts.Add(TEXT("broken"), {FValue::Number(Save), FValue::Number(K)});
    }
}

bool Handle(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    FString Root = GetJsonStringField(Payload, TEXT("path"));
    Root = Root.IsEmpty() ? TEXT("/Game") : Root;
    TArray<FString> Checks;
    const TArray<TSharedPtr<FJsonValue>>* Given = nullptr;
    if (Payload->TryGetArrayField(TEXT("checks"), Given) && Given)
    {
        for (const TSharedPtr<FJsonValue>& Value : *Given)
        {
            const FString Check = Value.IsValid() ? Value->AsString() : FString();
            if (Check != TEXT("classes") && Check != TEXT("files"))
            {
                Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Unknown check '%s': classes or files."), *Check), TEXT("INVALID_ARGUMENT"));
                return true;
            }
            Checks.AddUnique(Check);
        }
    }
    // Saved/SaveGames holds every caller's save slots, under no path: a caller held to paths audits its own SaveGame classes
    // alone, by default, and is refused the files when it asks for them.
    FString Refusal;
    if (Checks.Contains(TEXT("files")) &&
        McpLogReaders::RefuseWholeEditorRecord(TEXT("Saved/SaveGames keeps the save slots of"), Refusal))
    {
        Bridge->SendAutomationError(Socket, RequestId, Refusal, TEXT("PATH_NOT_PERMITTED"));
        return true;
    }
    if (Checks.IsEmpty())
    {
        Checks = McpCapabilityPrincipal::ActiveRequestIsPathRestricted() ? TArray<FString>{TEXT("classes")}
                                                                       : TArray<FString>{TEXT("classes"), TEXT("files")};
    }
    FRead Read;
    if (Checks.Contains(TEXT("classes")))
    {
        // Every SaveGame class loaded is read, whoever loaded it: a path-restricted caller's audit reads, lists and counts
        // only those whose package it may be told of (the project's native classes and its own Blueprints).
        LoadBlueprintSaves(Root);
        for (TObjectIterator<UClass> It; It; ++It)
        {
            const FString Name = It->GetName();
            if (*It == USaveGame::StaticClass() || !It->IsChildOf(USaveGame::StaticClass()) || It->HasAnyClassFlags(CLASS_NewerVersionExists | CLASS_Deprecated) ||
                Name.StartsWith(TEXT("SKEL_")) || Name.StartsWith(TEXT("REINST_")) || FromEngine(**It) || It->GetOutermost() == GetTransientPackage() ||
                !McpHandlerUtils::HeldPackage(It->GetOutermost()->GetName()))
            {
                continue;
            }
            ReadClass(**It, Read);
        }
    }
    TArray<TSharedPtr<FJsonValue>> Files;
    if (Checks.Contains(TEXT("files")))
    {
        const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("SaveGames"));
        TArray<FString> Names;
        IFileManager::Get().FindFiles(Names, *(Dir / TEXT("*.sav")), true, false);
        for (const FString& Name : Names)
        {
            ReadFile(Dir / Name, Read, Files);
        }
    }
    FString Error;
    const TArray<FFinding> Findings = Judge(Read, &Error);
    if (!Error.IsEmpty())
    {
        Bridge->SendAutomationError(Socket, RequestId, Error, TEXT("INTERNAL_ERROR"));
        return true;
    }
    TArray<TSharedPtr<FJsonValue>> Rows;
    int32 Defects = 0;
    for (const FFinding& Finding : Findings)
    {
        Defects += Finding.bDefect ? 1 : 0;
        Rows.Add(MakeShared<FJsonValueObject>(Row(Finding)));
    }
    TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
    Out->SetStringField(TEXT("verdict"), Defects > 0 ? TEXT("issues") : TEXT("clean"));
    Out->SetArrayField(TEXT("findings"), Rows);
    Out->SetNumberField(TEXT("defects"), Defects);
    Out->SetArrayField(TEXT("classes"), McpHandlerUtils::ToJsonStringArray(Read.Classes));
    Out->SetArrayField(TEXT("files"), Files);
    Bridge->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d defect(s) and %d note(s) over %d SaveGame class(es) and %d save file(s)."),
        Defects, Findings.Num() - Defects, Read.Classes.Num(), Files.Num()), Out);
    return true;
}
} // namespace McpSaveGameAudit
