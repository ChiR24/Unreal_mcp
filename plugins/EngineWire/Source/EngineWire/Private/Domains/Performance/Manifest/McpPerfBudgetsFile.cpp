// Copyright (c) 2025 EngineWire Contributors
//
// system_control get_budgets and set_budgets (McpPerfBudgets.h): the project's enginewire.manifest.json as it reads,
// and changed through the same grammar the audits read it with, so a manifest written here always reads back.

#include "Domains/Performance/Manifest/McpPerfBudgets.h"

#include "EngineWireSubsystem.h"
#include "Foundation/Budget/McpBudgetManifest.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

namespace McpPerfBudgets
{
namespace
{
// The file and the budgets that apply for the payload's platform, as get_budgets and set_budgets reply. False with
// OutCode and OutMessage for a platform the manifest does not list.
bool DescribeManifest(const McpBudgetManifest::FLoaded& Loaded, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FJsonObject>& Result,
                      FString& OutMessage, FString& OutCode)
{
    using namespace McpBudgetManifest;
    Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("path"), Loaded.Path);
    Result->SetBoolField(TEXT("exists"), Loaded.bExists);
    Result->SetBoolField(TEXT("valid"), Loaded.bValid);
    if (!Loaded.bValid)
    {
        TArray<TSharedPtr<FJsonValue>> Errors;
        for (const FString& Error : Loaded.Errors)
        {
            Errors.Add(MakeShared<FJsonValueString>(Error));
        }
        Result->SetArrayField(TEXT("errors"), Errors);
        OutMessage = FString::Printf(TEXT("%s does not read as a budget manifest (%d problem(s)): audits refuse until it is fixed."),
                                     *Loaded.Path, Loaded.Errors.Num());
        return true;
    }
    TArray<FString> Names;
    Loaded.Manifest.Platforms.GetKeys(Names);
    Names.Sort([](const FString& L, const FString& R) { return L.Compare(R, ESearchCase::CaseSensitive) < 0; });
    TArray<TSharedPtr<FJsonValue>> Platforms;
    for (const FString& Name : Names)
    {
        Platforms.Add(MakeShared<FJsonValueString>(Name));
    }
    Result->SetArrayField(TEXT("platforms"), Platforms);
    if (!Loaded.Manifest.DefaultPlatform.IsEmpty())
    {
        Result->SetStringField(TEXT("defaultPlatform"), Loaded.Manifest.DefaultPlatform);
    }
    FString Platform;
    Payload->TryGetStringField(TEXT("platform"), Platform);
    FResolved Resolved;
    if (!Resolve(Loaded.Manifest, Platform.TrimStartAndEnd(), EngineDefaults(), Resolved, OutMessage))
    {
        OutCode = TEXT("PLATFORM_NOT_IN_MANIFEST");
        return false;
    }
    if (!Resolved.Platform.IsEmpty())
    {
        Result->SetStringField(TEXT("platform"), Resolved.Platform);
    }
    Result->SetObjectField(TEXT("budgets"), ResolvedToJson(Resolved));
    if (Loaded.bExists)
    {
        Result->SetObjectField(TEXT("manifest"), ToJson(Loaded.Manifest));
    }
    int32 FromFile = 0;
    for (const TPair<FString, FValue>& Value : Resolved.Values)
    {
        FromFile += Value.Value.Source != TEXT("default") ? 1 : 0;
    }
    OutMessage = FString::Printf(TEXT("%d budget(s)%s: %d from the manifest, %d engine default(s)%s."), Resolved.Values.Num(),
                                 Resolved.Platform.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" for %s"), *Resolved.Platform), FromFile,
                                 Resolved.Values.Num() - FromFile, Loaded.bExists ? TEXT("") : TEXT(" (no manifest: every budget is a default)"));
    return true;
}

// The budgets object's changes applied to Target: a value sets a budget, null removes it. False with OutError.
bool ApplyBudgets(const TSharedPtr<FJsonObject>& Changes, McpBudgetManifest::FBudgets& Target, TArray<FString>& OutChanged, FString& OutError)
{
    using namespace McpBudgetManifest;
    TArray<FString> Problems;
    for (const auto& Pair : Changes->Values)
    {
        const FString Key(*Pair.Key);
        const FFieldSpec* Field = FindField(Key);
        if (!Field)
        {
            Problems.Add(FString::Printf(TEXT("%s is not a budget"), *Key));
            continue;
        }
        if (!Pair.Value.IsValid() || Pair.Value->IsNull())
        {
            Target.Remove(Key);
            OutChanged.Add(Key);
            continue;
        }
        double Value = 0.0;
        const FString Problem = CheckValue(*Field, Pair.Value, Value);
        if (!Problem.IsEmpty())
        {
            Problems.Add(FString::Printf(TEXT("%s %s"), *Key, *Problem));
            continue;
        }
        Target.Add(Key, Value);
        OutChanged.Add(Key);
    }
    OutError = FString::Join(Problems, TEXT("; "));
    return Problems.Num() == 0;
}
} // namespace

bool HandleGet(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
               TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    TSharedPtr<FJsonObject> Result;
    FString Message, Code;
    if (!DescribeManifest(McpBudgetManifest::LoadProjectManifest(), Payload, Result, Message, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Message, Code);
        return true;
    }
    Bridge.SendAutomationResponse(Socket, RequestId, true, Message, Result, FString());
    return true;
}

bool HandleSet(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
               TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    using namespace McpBudgetManifest;
    const auto Refuse = [&](const FString& Message, const TCHAR* Code) {
        Bridge.SendAutomationError(Socket, RequestId, Message, Code);
        return true;
    };
    bool bReplace = false, bRemovePlatform = false;
    Payload->TryGetBoolField(TEXT("replace"), bReplace);
    Payload->TryGetBoolField(TEXT("removePlatform"), bRemovePlatform);
    FString Platform, DefaultPlatform;
    Payload->TryGetStringField(TEXT("platform"), Platform);
    Platform.TrimStartAndEndInline();
    const bool bSetsDefault = Payload->TryGetStringField(TEXT("defaultPlatform"), DefaultPlatform);
    const TSharedPtr<FJsonObject>* Changes = nullptr;
    const bool bHasBudgets = Payload->TryGetObjectField(TEXT("budgets"), Changes) && Changes;
    if (bRemovePlatform && (Platform.IsEmpty() || bHasBudgets))
    {
        return Refuse(TEXT("removePlatform takes platform, the one to remove, and no budgets."), TEXT("INVALID_ARGUMENT"));
    }
    if (!bHasBudgets && !bRemovePlatform && !bSetsDefault && !bReplace)
    {
        return Refuse(TEXT("Nothing to change: pass budgets, defaultPlatform, removePlatform with platform, or replace."), TEXT("INVALID_ARGUMENT"));
    }
    const FLoaded Loaded = LoadProjectManifest();
    // A file that does not read is the user's to fix: it is rewritten only when asked to start over.
    if (!Loaded.bValid && !bReplace)
    {
        return Refuse(FString::Printf(TEXT("%s does not read as a budget manifest (%s), so it is left as it is: fix it, or pass replace "
                                           "true to write a new one in its place."), *Loaded.Path, *FString::Join(Loaded.Errors, TEXT("; "))),
                      TEXT("BUDGET_MANIFEST_INVALID"));
    }
    FManifest Manifest = bReplace ? FManifest() : Loaded.Manifest;
    TArray<FString> Changed;
    if (bRemovePlatform)
    {
        if (Manifest.Platforms.Remove(Platform) == 0)
        {
            return Refuse(FString::Printf(TEXT("The manifest has no platform %s to remove."), *Platform), TEXT("PLATFORM_NOT_IN_MANIFEST"));
        }
        Changed.Add(TEXT("platforms.") + Platform);
        if (Manifest.DefaultPlatform == Platform && !bSetsDefault)
        {
            Manifest.DefaultPlatform.Reset();
            Changed.Add(TEXT("defaultPlatform"));
        }
    }
    if (bHasBudgets)
    {
        FString Error;
        if (!ApplyBudgets(*Changes, Platform.IsEmpty() ? Manifest.Budgets : Manifest.Platforms.FindOrAdd(Platform), Changed, Error))
        {
            return Refuse(Error + TEXT(". Nothing was written."), TEXT("INVALID_ARGUMENT"));
        }
    }
    if (bSetsDefault)
    {
        Manifest.DefaultPlatform = DefaultPlatform.TrimStartAndEnd();
        Changed.Add(TEXT("defaultPlatform"));
    }
    // The whole manifest read back through the grammar before it is written: platform names, the default platform.
    FManifest Checked;
    TArray<FString> Errors;
    if (!Parse(Serialize(Manifest), Checked, Errors))
    {
        return Refuse(FString::Join(Errors, TEXT("; ")) + TEXT(". Nothing was written."), TEXT("INVALID_ARGUMENT"));
    }
    FString WriteError;
    if (!WriteProjectManifest(Checked, WriteError))
    {
        return Refuse(WriteError, TEXT("WRITE_FAILED"));
    }
    TSharedPtr<FJsonObject> Result;
    FString Message, Code;
    const TSharedPtr<FJsonObject> Echo = MakeShared<FJsonObject>();
    if (!Platform.IsEmpty() && !bRemovePlatform)
    {
        Echo->SetStringField(TEXT("platform"), Platform);
    }
    const FLoaded Written = LoadProjectManifest();
    DescribeManifest(Written, Echo, Result, Message, Code);
    TArray<TSharedPtr<FJsonValue>> ChangedJson;
    for (const FString& Name : Changed)
    {
        ChangedJson.Add(MakeShared<FJsonValueString>(Name));
    }
    Result->SetArrayField(TEXT("changed"), ChangedJson);
    Result->SetBoolField(TEXT("written"), true);
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    const FString Done = Written.bExists ? FString::Printf(TEXT("Wrote %s."), *Written.Path)
                                         : FString::Printf(TEXT("The manifest now sets nothing, so %s is removed."), *Written.Path);
    Bridge.SendAutomationResponse(Socket, RequestId, true, Done + TEXT(" ") + Message, Result, FString());
    return true;
}
} // namespace McpPerfBudgets
