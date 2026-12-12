// Copyright (c) 2025 EngineWire Contributors
//
// manage_networking audit_input (T061): the mapping contexts and input actions under path, read into McpInputAudit. The
// contexts added together come from activeSets, else from the Blueprints that reference a context: the Add Mapping
// Context nodes of one Blueprint, each with its Priority pin, make one set. A context added from C++ is not seen there.

#include "Domains/Input/McpInputActionRouting.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Input/Audit/McpInputAudit.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/Blueprint.h"
#include "Foundation/Data/McpTableFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "HAL/PlatformTime.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputTriggers.h"
#include "K2Node_CallFunction.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace McpInputHandlers
{
namespace
{
constexpr int32 MaxAssets = 2000;

struct FReader
{
    McpInputAudit::FProblem Problem;
    TArray<const UInputMappingContext*> Contexts;
    TArray<const UInputAction*> Actions;
    TArray<FString> RunTimePriority; // contexts whose Priority pin is wired: their priority is known only in play

    int32 ActionOf(const UInputAction* Action)
    {
        const int32 Known = Actions.Find(Action);
        if (Known != INDEX_NONE)
        {
            return Known;
        }
        Problem.Actions.Add(Action->GetName());
        Problem.Consumes.Add(Action->bConsumeInput);
        return Actions.Add(Action);
    }

    void Read(const UInputMappingContext* Context)
    {
        const int32 Index = Contexts.Add(Context);
        Problem.Contexts.Add(Context->GetPathName());
        for (const FEnhancedActionKeyMapping& Mapping : Context->GetMappings())
        {
            if (!Mapping.Action || !Mapping.Key.IsValid())
            {
                continue;
            }
            McpInputAudit::FBinding& Binding = Problem.Bindings.AddDefaulted_GetRef();
            Binding.Context = Index;
            Binding.Action = ActionOf(Mapping.Action);
            Binding.Key = Mapping.Key.GetFName().ToString();
            Binding.bGamepad = Mapping.Key.IsGamepadKey();
            TArray<FString> Triggers;
            for (const UInputTrigger* Trigger : Mapping.Triggers)
            {
                const UInputTriggerChordAction* Chord = Cast<UInputTriggerChordAction>(Trigger);
                if (Chord && Chord->ChordAction)
                {
                    Binding.Chord = ActionOf(Chord->ChordAction);
                }
                else if (Trigger)
                {
                    Triggers.Add(Trigger->GetClass()->GetName());
                }
            }
            Triggers.Sort();
            Binding.Triggers = FString::Join(Triggers, TEXT("+"));
#if MCP_HAS_INPUT_MAPPING_NAME
            const FName Name = Mapping.GetMappingName();
            Binding.MappableName = Name.IsNone() ? FString() : Name.ToString();
#endif
        }
    }

    // One set per Blueprint that adds two or more of the contexts read, at the priorities its nodes give: of the
    // Blueprints the caller may see, so another team's that adds them is neither read nor counted.
    void SetsFromBlueprints(IAssetRegistry& Registry, TArray<FString>& OutSources)
    {
        TSet<FName> Referencers;
        for (const UInputMappingContext* Context : Contexts)
        {
            TArray<FName> Found;
            Registry.GetReferencers(Context->GetOutermost()->GetFName(), Found);
            Referencers.Append(Found);
        }
        for (const FName Package : Referencers)
        {
            if (!McpHandlerUtils::HeldPackage(Package.ToString()))
            {
                continue;
            }
            TArray<FAssetData> Assets;
            Registry.GetAssetsByPackageName(Package, Assets);
            for (const FAssetData& Asset : Assets)
            {
                // Blueprints only (Widget and Anim ones too): a level that references a context is not loaded for this.
                const UBlueprint* Blueprint = FString(MCP_ASSET_DATA_GET_CLASS_PATH(Asset)).EndsWith(TEXT("Blueprint")) ? Cast<UBlueprint>(Asset.GetAsset()) : nullptr;
                TArray<UK2Node_CallFunction*> Calls;
                if (Blueprint)
                {
                    FBlueprintEditorUtils::GetAllNodesOfClass(Blueprint, Calls);
                }
                TArray<McpInputAudit::FContextUse> Set;
                for (const UK2Node_CallFunction* Call : Calls)
                {
                    const UEdGraphPin* Pin = Call->FunctionReference.GetMemberName() == TEXT("AddMappingContext") ? Call->FindPin(TEXT("MappingContext")) : nullptr;
                    const UEdGraphPin* Priority = Pin ? Call->FindPin(TEXT("Priority")) : nullptr;
                    const int32 Context = Pin ? Contexts.Find(Cast<UInputMappingContext>(Pin->DefaultObject)) : INDEX_NONE;
                    if (Context != INDEX_NONE && Priority && Priority->LinkedTo.Num() > 0)
                    {
                        // A wired priority is computed in play: guessing one would report ties and shadows that are not there.
                        RunTimePriority.AddUnique(FString::Printf(TEXT("%s: %s"), *Blueprint->GetPathName(), *Problem.Contexts[Context]));
                    }
                    else if (Context != INDEX_NONE && !Set.ContainsByPredicate([Context](const McpInputAudit::FContextUse& U) { return U.Context == Context; }))
                    {
                        Set.Add({Context, Priority ? FCString::Atoi(*Priority->DefaultValue) : 0});
                    }
                }
                if (Set.Num() > 1)
                {
                    Problem.Sets.Add(Set);
                    OutSources.Add(Blueprint->GetPathName());
                }
            }
        }
    }
};

template <typename T>
void Load(IAssetRegistry& Registry, const FString& Root, TArray<T*>& Out, bool& bOutTruncated)
{
    FARFilter Filter;
    Filter.PackagePaths.Add(FName(*Root));
    Filter.bRecursivePaths = true;
    MCP_AR_FILTER_ADD_CLASS(Filter, T::StaticClass());
    // A restricted caller reads only the assets it may see (the path is /Game when omitted), and the cap and truncated
    // count no other.
    TArray<FAssetData> Assets;
    McpHandlerUtils::GetHeldAssets(Registry, Filter, Assets);
    bOutTruncated |= Assets.Num() > MaxAssets;
    for (int32 Index = 0; Index < Assets.Num() && Index < MaxAssets; ++Index)
    {
        if (T* Asset = Cast<T>(Assets[Index].GetAsset()))
        {
            Out.Add(Asset);
        }
    }
}
} // namespace

bool HandleAuditInput(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                      TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    const double Began = FPlatformTime::Seconds();
    FString Root = McpTableFields::GetText(Payload, TEXT("path"));
    Root = Root.IsEmpty() ? TEXT("/Game") : Root;
    Root.RemoveFromEnd(TEXT("/"));
    if (!Root.StartsWith(TEXT("/")) || Root.Contains(TEXT("..")) || Root.Contains(TEXT("//")))
    {
        Bridge.SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("path '%s' is no content folder (/Game/...)."), *Root), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    TArray<UInputMappingContext*> Contexts;
    TArray<UInputAction*> Actions;
    bool bTruncated = false;
    Load(Registry, Root, Contexts, bTruncated);
    Load(Registry, Root, Actions, bTruncated);
    if (Contexts.Num() == 0)
    {
        Bridge.SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("No Input Mapping Context under %s."), *Root), TEXT("NOT_FOUND"));
        return true;
    }
    FReader Reader;
    for (const UInputMappingContext* Context : Contexts)
    {
        Reader.Read(Context);
    }
    TArray<FString> Sources;
    const TArray<TSharedPtr<FJsonValue>>* Given = nullptr;
    if (Payload->TryGetArrayField(TEXT("activeSets"), Given) && Given)
    {
        for (const TSharedPtr<FJsonValue>& SetValue : *Given)
        {
            TArray<McpInputAudit::FContextUse> Set;
            const TArray<TSharedPtr<FJsonValue>>* Uses = nullptr;
            for (const TSharedPtr<FJsonValue>& Use : SetValue.IsValid() && SetValue->TryGetArray(Uses) && Uses ? *Uses : TArray<TSharedPtr<FJsonValue>>())
            {
                const TSharedPtr<FJsonObject>* Object = nullptr;
                const FString Path = Use.IsValid() && Use->TryGetObject(Object) && Object ? McpTableFields::GetText(*Object, TEXT("context")) : FString();
                const int32 Context = Reader.Contexts.IndexOfByPredicate([&Path](const UInputMappingContext* C)
                {
                    return C->GetPathName().Equals(Path, ESearchCase::IgnoreCase) || C->GetOutermost()->GetName().Equals(Path, ESearchCase::IgnoreCase);
                });
                if (Context == INDEX_NONE)
                {
                    Bridge.SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("activeSets names %s, which is not a mapping context under %s."), *Path, *Root), TEXT("INVALID_ARGUMENT"));
                    return true;
                }
                double Priority = 0.0;
                (*Object)->TryGetNumberField(TEXT("priority"), Priority);
                Set.Add({Context, int32(Priority)});
            }
            Reader.Problem.Sets.Add(Set);
            Sources.Add(TEXT("activeSets"));
        }
    }
    else
    {
        Reader.SetsFromBlueprints(Registry, Sources);
    }

    FString AuditError;
    const TArray<McpInputAudit::FIssue> Issues = McpInputAudit::Audit(Reader.Problem, &AuditError);
    if (!AuditError.IsEmpty())
    {
        Bridge.SendAutomationError(RequestingSocket, RequestId, AuditError, TEXT("INTERNAL_ERROR"));
        return true;
    }
    auto Names = [](const TArray<FString>& All, const TArray<int32>& Indices)
    {
        TArray<FString> Out;
        for (const int32 Index : Indices)
        {
            Out.Add(All[Index]);
        }
        return McpHandlerUtils::ToJsonStringArray(Out);
    };
    TArray<TSharedPtr<FJsonValue>> Rows;
    int32 Defects = 0;
    for (const McpInputAudit::FIssue& Issue : Issues)
    {
        const bool bDefect = McpInputAudit::IsDefect(Issue.Kind);
        Defects += bDefect ? 1 : 0;
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("kind"), Issue.Kind);
        Row->SetBoolField(TEXT("defect"), bDefect);
        Row->SetStringField(TEXT("key"), Issue.Key);
        Row->SetArrayField(TEXT("actions"), Names(Reader.Problem.Actions, Issue.Actions));
        Row->SetArrayField(TEXT("contexts"), Names(Reader.Problem.Contexts, Issue.Contexts));
        Row->SetStringField(TEXT("detail"), Issue.Detail);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    TArray<FString> Unmapped;
    for (const UInputAction* Action : Actions)
    {
        if (!Reader.Actions.Contains(Action))
        {
            Unmapped.Add(Action->GetPathName());
        }
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("verdict"), Defects > 0 ? TEXT("conflicts") : TEXT("clean"));
    Result->SetArrayField(TEXT("issues"), Rows);
    Result->SetNumberField(TEXT("defects"), Defects);
    Result->SetNumberField(TEXT("contexts"), Reader.Contexts.Num());
    Result->SetNumberField(TEXT("mappings"), Reader.Problem.Bindings.Num());
    Result->SetNumberField(TEXT("contextSets"), Reader.Problem.Sets.Num());
    Result->SetArrayField(TEXT("runTimePriority"), McpHandlerUtils::ToJsonStringArray(Reader.RunTimePriority));
    Result->SetArrayField(TEXT("setSources"), McpHandlerUtils::ToJsonStringArray(Sources));
    Result->SetArrayField(TEXT("unmappedActions"), McpHandlerUtils::ToJsonStringArray(Unmapped));
    Result->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
    Result->SetBoolField(TEXT("truncated"), bTruncated);
    const FString Message = FString::Printf(TEXT("%d conflict(s) and %d note(s) over %d mapping context(s) and %d set(s) added together%s%s."),
        Defects, Issues.Num() - Defects, Reader.Contexts.Num(), Reader.Problem.Sets.Num(),
        Reader.Problem.Sets.Num() == 0 ? TEXT(" (no Blueprint adds two of them: pass activeSets to check contexts across each other)") : TEXT(""),
        bTruncated ? *FString::Printf(TEXT("; only the first %d contexts and %d actions under path were read: name a narrower folder"), MaxAssets, MaxAssets) : TEXT(""));
    Bridge.SendAutomationResponse(RequestingSocket, RequestId, true, Message, Result);
    return true;
}
} // namespace McpInputHandlers
