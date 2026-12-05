// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Foundation/Datalog/McpDatalog.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;
namespace McpBudgetManifest
{
struct FResolved;
}

// system_control get_budgets, set_budgets and audit_budgets: the project's budget manifest (Foundation/Budget) read,
// written, and the loaded level judged against it. audit_budgets' checks measure; rule set budgets (Resources/Rules/
// budgets.dl) gives every verdict.
namespace McpPerfBudgets
{
/** What audit_budgets' checks measured, as facts for rule set budgets, and the rows and offender lists to fill. */
struct FBudgetRead
{
    McpDatalog::FFactSet Facts;
    // Each check's offender candidates in listing order: the row they go in, its field, and each one's JSON.
    struct FList
    {
        TSharedPtr<FJsonObject> Row;
        FString Field;
        TArray<TSharedPtr<FJsonValue>> Items;
        FString NoneCounted; // for a capped row (its measure the largest item counted): why none was
    };
    TMap<FString, FList> Lists;

    /** Row's Field list, kept by the rules (empty until a candidate is added). */
    FList& List(const TSharedPtr<FJsonObject>& Row, const TCHAR* Field);
    /** A candidate for Row's Field list measuring Value against the row's limit (bNanite: counted only where Nanite is
     *  not drawn). */
    void Item(const TSharedPtr<FJsonObject>& Row, const TCHAR* Field, const TSharedPtr<FJsonValue>& Json, double Value, bool bNanite = false);
    /** A fact about Row's check: Relation(check, Value). */
    void Fact(const TSharedPtr<FJsonObject>& Row, const TCHAR* Relation, int64 Value);
};

/** The verdicts of rule set budgets on Rows (each row's status, its offender lists, the triangle cap's count); false
 *  with OutError when the rule set did not load. */
bool JudgeRows(FBudgetRead& Read, const TArray<TSharedPtr<FJsonObject>>& Rows, FString& OutError);

/** get_budgets: the manifest file as it reads now and the budgets that apply for a platform, each with its source. */
bool HandleGet(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
               TSharedPtr<FMcpBridgeWebSocket> Socket);

/** set_budgets: budgets merged into the base budgets or a platform's (a null removes one), checked whole, then written. */
bool HandleSet(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
               TSharedPtr<FMcpBridgeWebSocket> Socket);

/** audit_budgets: each budget asked, measured on the loaded level and judged (McpPerfBudgetAudit). */
bool HandleAudit(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                 TSharedPtr<FMcpBridgeWebSocket> Socket);

/** audit_budgets' result for World: the checks Asked, measured and judged against Budgets, and the reply's message;
 *  null with OutError when the rule set did not load. */
TSharedPtr<FJsonObject> Audit(UWorld* World, const McpBudgetManifest::FResolved& Budgets, const TSet<FString>& Asked, FString& OutMessage,
                              FString& OutError);

/** One audit row: the budget it judges and its limit and source when one applies (status not_budgeted otherwise). */
TSharedPtr<FJsonObject> AuditRow(const TCHAR* Check, const TCHAR* Field, const TCHAR* Unit, const McpBudgetManifest::FResolved& Budgets);

/** A row measured (judged against its limit by the rules), or not measured, with why. */
void Judge(FBudgetRead& Read, const TSharedPtr<FJsonObject>& Row, double Measured);
void NotMeasured(FBudgetRead& Read, const TSharedPtr<FJsonObject>& Row, const FString& Why);

// McpPerfBudgetContent.cpp: what the loaded level holds, each check as a row; a null Out is a check not asked.
void AuditTextures(FBudgetRead& Read, UWorld* World, const McpBudgetManifest::FResolved& Budgets, TSharedPtr<FJsonObject>* OutMemory,
                   TSharedPtr<FJsonObject>* OutSize);
void AuditMeshes(FBudgetRead& Read, UWorld* World, const McpBudgetManifest::FResolved& Budgets, TSharedPtr<FJsonObject>* OutTriangles,
                 TSharedPtr<FJsonObject>* OutNanite);
TSharedPtr<FJsonObject> AuditShadowLights(FBudgetRead& Read, UWorld* World, const McpBudgetManifest::FResolved& Budgets);

// McpPerfBudgetMemory.cpp: memory (meshes, sounds, and all assets with TextureMB of textures), draw calls, and the
// rendering features a platform may not allow.
void AuditMemory(FBudgetRead& Read, UWorld* World, const McpBudgetManifest::FResolved& Budgets, double TextureMB, TSharedPtr<FJsonObject>* OutMesh,
                 TSharedPtr<FJsonObject>* OutAudio, TSharedPtr<FJsonObject>* OutAsset);
TSharedPtr<FJsonObject> AuditDrawCalls(FBudgetRead& Read, UWorld* World, const McpBudgetManifest::FResolved& Budgets);
void AuditRenderFeatures(FBudgetRead& Read, const McpBudgetManifest::FResolved& Budgets, TSharedPtr<FJsonObject>* OutLumen, TSharedPtr<FJsonObject>* OutVsm);
/** The farthest a foliage type in use draws (one never culled is over any limit), and the level's foliage instances. */
void AuditFoliage(FBudgetRead& Read, UWorld* World, const McpBudgetManifest::FResolved& Budgets, TSharedPtr<FJsonObject>& OutCull, TSharedPtr<FJsonObject>& OutInstances);
} // namespace McpPerfBudgets
