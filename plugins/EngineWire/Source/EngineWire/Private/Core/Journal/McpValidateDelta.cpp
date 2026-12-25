#include "Core/Journal/McpValidateDelta.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"

#include "Core/Journal/McpChangeJournal.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Dom/JsonValue.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "Editor.h"
#include "EditorValidatorSubsystem.h"
#include "Engine/Blueprint.h"
#include "Logging/TokenizedMessage.h"
#include "McpBlueprintLint.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"

namespace McpValidateDelta
{
namespace
{
constexpr double ValidateSeconds = 0.3; // each asset runs every validator the project has: most take a millisecond, a large Blueprint many
constexpr int32 MaxListed = 8;

// The first error the compiler left on a node of a Blueprint that does not compile; empty for one that does.
FString CompileErrorOf(const UBlueprint& Blueprint)
{
    if (Blueprint.Status != BS_Error)
    {
        return FString();
    }
    TArray<UEdGraph*> Graphs;
    Blueprint.GetAllGraphs(Graphs);
    for (const UEdGraph* Graph : Graphs)
    {
        for (const UEdGraphNode* Node : Graph->Nodes)
        {
            if (Node && Node->bHasCompilerMessage && Node->ErrorType <= EMessageSeverity::Error)
            {
                return FString::Printf(TEXT("%s (node '%s' in %s)"), *Node->ErrorMsg.TrimStartAndEnd(),
                                       *Node->GetNodeTitle(ENodeTitleType::ListView).ToString(), *Graph->GetName());
            }
        }
    }
    return TEXT("manage_blueprint compile lists its errors");
}

// An edit that leaves a Blueprint not compiling (a variable's new type, an event taken away) answered a plain success
// unless its handler looked, and no validator of the editor looks: the game went on with the class of the last good
// compile. A reply that carries the compile's own diagnostics has said it already.
void AddBrokenBlueprints(const TArray<FString>& Packages, const TSharedPtr<FJsonObject>& Result)
{
    int32 Named = 0;
    for (const FString& Package : Result->HasField(TEXT("errorCount")) ? TArray<FString>() : Packages)
    {
        const UBlueprint* Blueprint = FindObject<UBlueprint>(nullptr, *McpToObjectPath(Package));
        const FString Error = Blueprint ? CompileErrorOf(*Blueprint) : FString();
        if (!Error.IsEmpty() && ++Named <= MaxListed)
        {
            McpHandlerUtils::AppendWarning(Result, FString::Printf(TEXT("'%s' does not compile: %s."), *Package, *Error));
        }
    }
}

// What the call leaves unsaved, told once until it is saved: a mesh built again marks the Blueprints that hold it changed, and
// nothing in the reply said that closing the editor would lose them. Once to each session: one that shares the editor was not
// told of its own change where another had been told before. A reply that says saved false has told its caller.
void AddLeftUnsaved(const TArray<FString>& Packages, const TSharedPtr<FJsonObject>& Result)
{
    static TMap<FString, TSet<FString>> Told; // by unsaved package, who was told
    const auto IsUnsaved = [](const FString& Package)
    {
        const UPackage* Loaded = FindObject<UPackage>(nullptr, *Package);
        return Loaded && Loaded->IsDirty() && !Loaded->ContainsMap() && !Package.StartsWith(TEXT("/Temp/"));
    };
    for (auto It = Told.CreateIterator(); It; ++It)
    {
        if (!IsUnsaved(It.Key()))
        {
            It.RemoveCurrent();
        }
    }
    bool bSaved = true;
    if (Result->TryGetBoolField(TEXT("saved"), bSaved) && !bSaved)
    {
        return;
    }
    // The active caller, not the one on the request's record: the reply funnel has forgotten that record by now, and every
    // session was the same nobody.
    const FMcpCapabilityPrincipal* Caller = McpCapabilityPrincipal::ActiveRequestPrincipal();
    const FString Session = Caller ? Caller->Identity + TEXT("|") + Caller->Client : FString();
    TArray<FString> Left;
    for (const FString& Package : Packages)
    {
        bool bTold = true;
        if (IsUnsaved(Package))
        {
            Told.FindOrAdd(Package).Add(Session, &bTold);
        }
        if (!bTold)
        {
            Left.Add(Package);
        }
    }
    if (Left.Num() > 0)
    {
        const FString More = Left.Num() > MaxListed ? FString::Printf(TEXT(" and %d more"), Left.Num() - MaxListed) : FString();
        Left.SetNum(FMath::Min(Left.Num(), MaxListed));
        McpHandlerUtils::AppendWarning(Result, FString::Printf(TEXT("Left with unsaved changes: %s%s. control_editor save_all with "
            "assetPaths saves only the ones it names."), *FString::Join(Left, TEXT(", ")), *More));
    }
}
} // namespace

void AddWarnings(const FString& RequestId, const TSharedPtr<FJsonObject>& Result)
{
    // A batch step's reply is captured into its batch's, which is checked once.
    if (!Result.IsValid() || FMcpResponseCaptureRegistry::Get().IsCapturing(RequestId))
    {
        return;
    }
    // What earlier turns of the same call changed is judged here too, as it is left: a script was told of an asset that its
    // next step saved.
    TArray<FString> Packages = McpHandlerUtils::GetStringArrayField(Result, TEXT("changedPackages")), Now;
    McpChangeJournal::AssetsChangedBy(RequestId, Now);
    for (const FString& Package : Now)
    {
        Packages.AddUnique(Package);
    }
    AddBrokenBlueprints(Packages, Result);
    AddLeftUnsaved(Packages, Result);
    // The plugin is optional and its module delay-loaded: its subsystem is reached only while that module is loaded.
    UEditorValidatorSubsystem* Validator =
        GEditor && Packages.Num() > 0 && FModuleManager::Get().IsModuleLoaded(TEXT("DataValidation"))
            ? GEditor->GetEditorSubsystem<UEditorValidatorSubsystem>()
            : nullptr;
    if (!Validator)
    {
        return;
    }
    TArray<FString> Found;
    int32 Unvalidated = 0;
    const double Until = FPlatformTime::Seconds() + ValidateSeconds;
    for (const FString& Package : Packages)
    {
        // What a call changed is in memory; a removed asset, or a package whose asset has another name, is skipped.
        UObject* Asset = FindObject<UObject>(nullptr, *McpToObjectPath(Package));
        if (!IsValid(Asset))
        {
            continue;
        }
        if (FPlatformTime::Seconds() > Until)
        {
            ++Unvalidated;
            continue;
        }
        // The Save use case: the checks the editor makes on every save. A manual or script check also runs heavier
        // validators (5.8's material validator compiles shaders), which no reply should wait for.
        TArray<FText> Errors, Warnings;
        const EDataValidationResult Verdict =
            Validator->IsAssetValid(FAssetData(Asset), Errors, Warnings, EDataValidationUsecase::Save);
        for (const FText& Text : Errors)
        {
            Found.AddUnique(FString::Printf(TEXT("'%s': Data Validation error: %s"), *Package, *Text.ToString()));
        }
        for (const FText& Text : Warnings)
        {
            // Lint warnings stay in Validate Assets, saves and validate_assets: here they came back on every edit of a
            // Blueprint and told a graph built one node at a time that its newest node never runs. A lint error (a While
            // Loop that never ends) is still said above.
            if (!Text.ToString().Contains(MCP_LINT_MESSAGE_PREFIX))
            {
                Found.AddUnique(FString::Printf(TEXT("'%s': Data Validation: %s"), *Package, *Text.ToString()));
            }
        }
        if (Verdict == EDataValidationResult::Invalid && Errors.Num() == 0)
        {
            Found.Add(FString::Printf(TEXT("'%s': Data Validation found it invalid without saying why."), *Package));
        }
    }
    for (int32 Index = 0; Index < Found.Num() && Index < MaxListed; ++Index)
    {
        McpHandlerUtils::AppendWarning(Result, Found[Index]);
    }
    if (Found.Num() > MaxListed)
    {
        McpHandlerUtils::AppendWarning(Result, FString::Printf(TEXT("%d more Data Validation finding(s): system_control validate_assets "
            "with dataValidation true lists them all."), Found.Num() - MaxListed));
    }
    if (Unvalidated > 0)
    {
        Result->SetNumberField(TEXT("assetsNotValidated"), Unvalidated); // nothing to act on: as a warning nobody ever followed it
    }
}
} // namespace McpValidateDelta
