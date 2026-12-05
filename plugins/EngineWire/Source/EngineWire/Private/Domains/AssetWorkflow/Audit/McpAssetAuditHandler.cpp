// Copyright (c) 2025 EngineWire Contributors
//
// audit_project's handler (McpAssetAudit.h): the request, the facts, the rules solved, the findings.

#include "Domains/AssetWorkflow/Audit/McpAssetAudit.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "HAL/PlatformTime.h"
#include "Foundation/Datalog/McpDatalog.h"
#include "McpAsp.h"
#include "Misc/PackageName.h"

namespace McpAssetAudit
{
namespace
{
TArray<FString> StringsOf(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field)
{
    TArray<FString> Out;
    const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
    if (Payload->TryGetArrayField(Field, Values))
    {
        for (const TSharedPtr<FJsonValue>& Value : *Values)
        {
            FString Text;
            if (Value.IsValid() && Value->TryGetString(Text) && !Text.IsEmpty()) Out.Add(Text);
        }
    }
    return Out;
}

// A package name from a package or object path (/Game/A.A -> /Game/A), content roots mapped (/Content -> /Game).
FString PackageOf(FString Path)
{
    McpAssetPathCanonical::MapContentRootInline(Path);
    Path.RemoveFromEnd(TEXT("/"));
    return Path.Contains(TEXT(".")) ? FPackageName::ObjectPathToPackageName(Path) : Path;
}
} // namespace

bool HandleAuditProject(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                        TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const auto Refuse = [&](const FString& Message, const TCHAR* Code)
    {
        Bridge->SendAutomationError(Socket, RequestId, Message, Code);
        return true;
    };
    FScope Scope;
    for (const FString& Path : StringsOf(Payload, TEXT("paths"))) Scope.Paths.Add(PackageOf(Path));
    if (Scope.Paths.Num() == 0) Scope.Paths.Add(TEXT("/Game"));
    for (const FString& Path : Scope.Paths)
    {
        if (!Path.StartsWith(TEXT("/")) || Path.Contains(TEXT("..")))
        {
            return Refuse(FString::Printf(TEXT("paths: '%s' is no content path (such as /Game or /Game/Props)."), *Path), TEXT("INVALID_ARGUMENT"));
        }
    }
    for (const FString& Path : StringsOf(Payload, TEXT("changed"))) Scope.Changed.Add(PackageOf(Path));
    Scope.bLevel = GetJsonBoolField(Payload, TEXT("level"), false);
    TArray<FString> Audits = StringsOf(Payload, TEXT("audits"));
    if (!Payload->HasField(TEXT("audits")))
    {
        Audits = {TEXT("broken"), TEXT("cycles"), TEXT("unused")};
        if (Scope.Changed.Num() > 0) Audits.Add(TEXT("blast"));
    }
    Scope.bChunks = Audits.Contains(TEXT("chunks"));
    for (const FString& Audit : Audits)
    {
        if (!AuditNames().Contains(Audit))
        {
            return Refuse(FString::Printf(TEXT("Unknown audit '%s': the audits are %s."), *Audit, *FString::Join(AuditNames(), TEXT(", "))),
                          TEXT("INVALID_ARGUMENT"));
        }
    }
    if (Audits.Contains(TEXT("blast")) && Scope.Changed.Num() == 0)
    {
        return Refuse(TEXT("The blast audit needs changed: the packages whose dependents to find."), TEXT("INVALID_ARGUMENT"));
    }
    const FString Custom = GetJsonStringField(Payload, TEXT("rules"));
    if (Custom.Len() > 65536)
    {
        return Refuse(TEXT("rules is over 65536 characters."), TEXT("INVALID_ARGUMENT"));
    }
    const FString Denied = Guard(Custom);
    if (!Denied.IsEmpty())
    {
        return Refuse(Denied, TEXT("INVALID_ARGUMENT"));
    }
    if (Audits.Num() == 0 && Custom.IsEmpty())
    {
        return Refuse(TEXT("Nothing to audit: give audits, rules, or both."), TEXT("INVALID_ARGUMENT"));
    }
    if (FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().IsLoadingAssets())
    {
        return Refuse(TEXT("The asset registry is still scanning, so the facts would be incomplete: retry once the editor has "
                           "finished loading assets."), TEXT("ASSET_REGISTRY_SCANNING"));
    }
    const int32 Max = FMath::Clamp(GetJsonIntField(Payload, TEXT("maxFindings"), 100), 1, 2000);
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;

    // The incremental Datalog engine unless asked not to; rules it cannot read (choice, constraints, aggregates) go to clingo.
    FString Skipped;
    if (GetJsonBoolField(Payload, TEXT("incremental"), true))
    {
        const FLiveResult Kept = RunLive(Scope, World, Rules(Audits) + TEXT("\n") + Custom, GetJsonBoolField(Payload, TEXT("rebuild"), false));
        if (Kept.Error.IsEmpty())
        {
            TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
            const TSharedPtr<FJsonObject> Found = Findings(Kept.Model, Max);
            Result->SetObjectField(TEXT("findings"), Found);
            Result->SetStringField(TEXT("outcome"), TEXT("ok"));
            Result->SetStringField(TEXT("engine"), TEXT("incremental"));
            Result->SetObjectField(TEXT("incremental"), Kept.Stats);
            TArray<McpAsp::FAtom> Came, Went;
            for (const McpDatalog::FAtomText& Fact : Kept.Came) Came.Add(AtomOf(Fact));
            for (const McpDatalog::FAtomText& Fact : Kept.Went) Went.Add(AtomOf(Fact));
            TSharedPtr<FJsonObject> Since = MakeShared<FJsonObject>();
            Since->SetObjectField(TEXT("came"), Findings(Came, Max));
            Since->SetObjectField(TEXT("went"), Findings(Went, Max));
            Result->SetObjectField(TEXT("sinceLastCall"), Since);
            TSharedPtr<FJsonObject> Counts = MakeShared<FJsonObject>();
            Counts->SetNumberField(TEXT("assets"), Kept.Counts.Assets);
            Counts->SetNumberField(TEXT("hardReferences"), Kept.Counts.Hard);
            Counts->SetNumberField(TEXT("softReferences"), Kept.Counts.Soft);
            Counts->SetNumberField(TEXT("maps"), Kept.Counts.Maps);
            Counts->SetNumberField(TEXT("configNamed"), Kept.Counts.Config);
            Counts->SetNumberField(TEXT("actors"), Kept.Counts.Actors);
            Result->SetObjectField(TEXT("facts"), Counts);
            Bridge->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Audited %d package(s) under %s (%s): %d broken "
                "reference(s), %d cycle(s), %d unused, %d blast set(s), %d cross-chunk reference(s), %d custom finding(s); %d finding(s) came and %d went since the last call."),
                Kept.Counts.Assets, *FString::Join(Scope.Paths, TEXT(", ")), *Kept.Stats->GetStringField(TEXT("mode")),
                (int32)Found->GetNumberField(TEXT("brokenCount")), (int32)Found->GetNumberField(TEXT("cyclesCount")),
                (int32)Found->GetNumberField(TEXT("unusedCount")), (int32)Found->GetNumberField(TEXT("blastCount")),
                (int32)Found->GetNumberField(TEXT("crossChunkCount")), (int32)Found->GetNumberField(TEXT("customCount")), Kept.Came.Num(), Kept.Went.Num()), Result);
            return true;
        }
        Skipped = Kept.Error;
    }
    const double Began = FPlatformTime::Seconds();
    const FFacts Facts = Export(Scope, World);
    const double Exported = FPlatformTime::Seconds();
    McpAsp::FRequest Request;
    Request.Program = Facts.Program + Rules(Audits) + TEXT("\n") + Custom;
    Request.BudgetSeconds = FMath::Clamp(GetJsonIntField(Payload, TEXT("budgetMs"), 10000), 200, 60000) / 1000.0;
    const McpAsp::FResult Solved = McpAsp::Solve(Request);
    if (Solved.Outcome == McpAsp::EOutcome::Error)
    {
        return Refuse((Custom.IsEmpty() ? TEXT("The audit rules failed: ") : TEXT("The rules do not parse or ground: ")) + Solved.Error,
                      Custom.IsEmpty() ? TEXT("SOLVER_FAILED") : TEXT("INVALID_ARGUMENT"));
    }
    if (Solved.Outcome == McpAsp::EOutcome::Timeout)
    {
        return Refuse(FString::Printf(TEXT("The audit ran past budgetMs (%.0f ms) before its answer: give a larger budgetMs, a "
                                           "narrower paths, or lighter rules."), Request.BudgetSeconds * 1000.0), TEXT("TIMEOUT"));
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    const bool bUnsat = Solved.Outcome == McpAsp::EOutcome::Unsat;
    if (!bUnsat && Solved.Models.Num() > 0)
    {
        Result->SetObjectField(TEXT("findings"), Findings(Solved.Models[0], Max));
    }
    Result->SetStringField(TEXT("outcome"), bUnsat ? TEXT("unsatisfiable") : TEXT("ok"));
    Result->SetStringField(TEXT("engine"), TEXT("clingo"));
    if (!Skipped.IsEmpty()) Result->SetStringField(TEXT("incrementalSkipped"), Skipped);
    TSharedPtr<FJsonObject> Counts = MakeShared<FJsonObject>();
    Counts->SetNumberField(TEXT("assets"), Facts.Assets);
    Counts->SetNumberField(TEXT("hardReferences"), Facts.Hard);
    Counts->SetNumberField(TEXT("softReferences"), Facts.Soft);
    Counts->SetNumberField(TEXT("maps"), Facts.Maps);
    Counts->SetNumberField(TEXT("configNamed"), Facts.Config);
    Counts->SetNumberField(TEXT("actors"), Facts.Actors);
    Result->SetObjectField(TEXT("facts"), Counts);
    TArray<TSharedPtr<FJsonValue>> Warnings;
    for (int32 Index = 0; Index < Solved.Warnings.Num() && Index < 20; ++Index) Warnings.Add(MakeShared<FJsonValueString>(Solved.Warnings[Index]));
    if (Warnings.Num() > 0) Result->SetArrayField(TEXT("warnings"), Warnings);
    Result->SetNumberField(TEXT("exportMs"), FMath::RoundToDouble((Exported - Began) * 1000.0));
    Result->SetNumberField(TEXT("solveMs"), FMath::RoundToDouble((Solved.GroundSeconds + Solved.SolveSeconds) * 1000.0));
    const TSharedPtr<FJsonObject>* Found = nullptr;
    FString Message;
    if (bUnsat)
    {
        Message = TEXT("The rules have no answer over these facts: a constraint in them (:- ...) fails, so nothing is reported.");
    }
    else if (Result->TryGetObjectField(TEXT("findings"), Found))
    {
        Message = FString::Printf(TEXT("Audited %d package(s) under %s: %d broken reference(s), %d cycle(s), %d unused, %d blast "
                                       "set(s), %d cross-chunk reference(s), %d custom finding(s)."), Facts.Assets, *FString::Join(Scope.Paths, TEXT(", ")),
                                  (int32)(*Found)->GetNumberField(TEXT("brokenCount")), (int32)(*Found)->GetNumberField(TEXT("cyclesCount")),
                                  (int32)(*Found)->GetNumberField(TEXT("unusedCount")), (int32)(*Found)->GetNumberField(TEXT("blastCount")),
                                  (int32)(*Found)->GetNumberField(TEXT("crossChunkCount")), (int32)(*Found)->GetNumberField(TEXT("customCount")));
    }
    Bridge->SendAutomationResponse(Socket, RequestId, true, Message, Result);
    return true;
}
} // namespace McpAssetAudit
