#include "Domains/NiagaraAuthoring/McpNiagaraContext.h"
#include "Domains/NiagaraGraph/McpNiagaraModuleOrder.h"
#include "Foundation/BridgeHelpers/Reflection/McpEnumName.h"

namespace McpNiagaraAuthoringHandlers
{
UNiagaraNodeFunctionCall* AddModuleToEmitterStack(
    FNiagaraEmitterHandle* Handle,
    const FString& ModuleScriptPath,
    ENiagaraScriptUsage TargetUsage,
    const FString& SuggestedName,
    const FGuid& UsageId)
{
    UNiagaraScriptSource* ScriptSource = GetEmitterScriptSource(Handle);
    if (!ScriptSource || !ScriptSource->NodeGraph)
    {
        return nullptr;
    }
    UNiagaraNodeOutput* TargetOutput = nullptr;
    for (UEdGraphNode* Node : ScriptSource->NodeGraph->Nodes)
    {
        if (UNiagaraNodeOutput* OutputNode = Cast<UNiagaraNodeOutput>(Node))
        {
            if (OutputNode->GetUsage() == TargetUsage && (!UsageId.IsValid() || OutputNode->GetUsageId() == UsageId))
            {
                TargetOutput = OutputNode;
                break;
            }
        }
    }
    if (!TargetOutput)
    {
        return nullptr;
    }
    FSoftObjectPath AssetRef(ModuleScriptPath);
    UNiagaraScript* ModuleScript = Cast<UNiagaraScript>(AssetRef.TryLoad());
    if (!ModuleScript)
    {
        return nullptr;
    }
#if MCP_HAS_NIAGARA_STACK_GRAPH_UTILITIES
    return FNiagaraStackGraphUtilities::AddScriptModuleToStack(
        ModuleScript,
        *TargetOutput,
        McpNiagaraModuleOrder::DependencyInsertIndex(*ModuleScript, *TargetOutput),
        SuggestedName.IsEmpty() ? ModuleScript->GetName() : SuggestedName);
#else
    UE_LOG(LogEngineWireSubsystem, Warning, TEXT("AddModule failed: FNiagaraStackGraphUtilities is not available in UE 5.0. Consider upgrading to UE 5.1+ for full Niagara stack graph support."));
    return nullptr;
#endif
}

UNiagaraScriptSource* GetEmitterScriptSource(FNiagaraEmitterHandle* Handle)
{
    MCP_NIAGARA_EMITTER_DATA_TYPE* EmitterData = Handle ? MCP_GET_EMITTER_DATA(*Handle) : nullptr;
    return EmitterData ? Cast<UNiagaraScriptSource>(EmitterData->GraphSource) : nullptr;
}

bool LoadEmitterTarget(FActionContext& Context, FEmitterTarget& Target)
{
    if (!LoadSystemAndEmitter(Context, Target.System, Target.Handle))
    {
        return false;
    }
#if MCP_HAS_NIAGARA_VERSIONED_EMITTER
    Target.VersionedEmitter = Target.Handle->GetInstance();
    Target.Emitter = Target.VersionedEmitter.Emitter;
#else
    Target.Emitter = Target.Handle->GetInstance();
#endif
    Target.EmitterData = MCP_GET_EMITTER_DATA(*Target.Handle);
    if (!Target.Emitter || !Target.EmitterData)
    {
        Context.SendError(FString::Printf(TEXT("Emitter '%s' has no emitter data to edit (a lightweight emitter has none). Nothing was changed."),
            *Context.EmitterName), TEXT("UNSUPPORTED_EMITTER"));
        return false;
    }
    return true;
}

bool EnsureScriptOutputGraph(UNiagaraScriptSource* ScriptSource, ENiagaraScriptUsage ScriptUsage, FGuid ScriptUsageId)
{
    if (!ScriptSource || !ScriptSource->NodeGraph)
    {
        return false;
    }
    UNiagaraGraph* Graph = ScriptSource->NodeGraph;
    Graph->Modify();
    UNiagaraNodeOutput* OutputNode = nullptr;
    for (UEdGraphNode* Node : Graph->Nodes)
    {
        if (UNiagaraNodeOutput* Candidate = Cast<UNiagaraNodeOutput>(Node))
        {
            if (Candidate->GetUsage() == ScriptUsage && Candidate->GetUsageId() == ScriptUsageId)
            {
                OutputNode = Candidate;
                break;
            }
        }
    }
    if (!OutputNode)
    {
        FGraphNodeCreator<UNiagaraNodeOutput> OutputNodeCreator(*Graph);
        OutputNode = OutputNodeCreator.CreateNode();
        OutputNode->SetUsage(ScriptUsage);
        OutputNode->SetUsageId(ScriptUsageId);
        OutputNode->Outputs.Add(FNiagaraVariable(FNiagaraTypeDefinition::GetParameterMapDef(), TEXT("Out")));
        OutputNodeCreator.Finalize();
    }
    FGraphNodeCreator<UNiagaraNodeInput> InputNodeCreator(*Graph);
    UNiagaraNodeInput* InputNode = InputNodeCreator.CreateNode();
    InputNode->Input = FNiagaraVariable(FNiagaraTypeDefinition::GetParameterMapDef(), TEXT("InputMap"));
    InputNode->Usage = ENiagaraInputNodeUsage::Parameter;
    InputNodeCreator.Finalize();
    TArray<UEdGraphPin*> OutputInputPins;
    OutputNode->GetInputPins(OutputInputPins);
    TArray<UEdGraphPin*> InputOutputPins;
    InputNode->GetOutputPins(InputOutputPins);
    if (OutputInputPins.Num() == 0 || InputOutputPins.Num() == 0 || !OutputInputPins[0] || !InputOutputPins[0])
    {
        return false;
    }
    UEdGraphPin* OutputInputPin = OutputInputPins[0];
    UEdGraphPin* InputOutputPin = InputOutputPins[0];
    OutputInputPin->BreakAllPinLinks(true);
    OutputInputPin->MakeLinkTo(InputOutputPin);
    OutputInputPin->GetOwningNode()->PinConnectionListChanged(OutputInputPin);
    InputOutputPin->GetOwningNode()->PinConnectionListChanged(InputOutputPin);
    Graph->NotifyGraphChanged();
    return true;
}

// The pin default the Niagara stack writes for Value: an enum entry by name (a word through the shared enum reader, a
// number by the entry's value), a bool as true/false, an int as its digits. Empty when Value fits none; Allowed then
// names what fits.
static FString StaticSwitchDefault(const UEdGraphPin& Pin, const TSharedPtr<FJsonValue>& Value, FString& Allowed)
{
    FString Text;
    double Number = 0.0;
    const bool bText = Value.IsValid() && Value->Type == EJson::String && Value->TryGetString(Text);
    const bool bNumber = Value.IsValid() && Value->Type == EJson::Number && Value->TryGetNumber(Number);
    if (const UEnum* Enum = Cast<UEnum>(Pin.PinType.PinSubCategoryObject.Get()))
    {
        FString Match;
        const int32 Count = Enum->ContainsExistingMax() ? Enum->NumEnums() - 1 : Enum->NumEnums();
        for (int32 Index = 0; Index < Count; ++Index)
        {
            const int64 EntryValue = Enum->GetValueByIndex(Index);
            Allowed += (Allowed.IsEmpty() ? TEXT("") : TEXT(", ")) + Enum->GetDisplayNameTextByIndex(Index).ToString();
            if (bNumber && EntryValue == static_cast<int64>(Number))
            {
                Match = Enum->GetNameStringByValue(EntryValue);
            }
        }
        int64 Parsed = 0;
        return bText ? (McpParseEnumToken(Enum, Text, Parsed) ? Enum->GetNameStringByValue(Parsed) : FString()) : Match;
    }
    if (PinStructName(Pin) == FName(TEXT("NiagaraBool")))
    {
        Allowed = TEXT("true, false");
        bool bValue = bNumber && Number != 0.0;
        const bool bParsed = bNumber || (Value.IsValid() && Value->Type == EJson::Boolean && Value->TryGetBool(bValue)) || (bText && LexTryParseString(bValue, *Text));
        return bParsed ? LexToString(bValue) : FString();
    }
    Allowed = TEXT("a whole number");
    const bool bDigits = bText && Text.IsNumeric();
    return bNumber || bDigits ? LexToString(bNumber ? static_cast<int32>(Number) : FCString::Atoi(*Text)) : FString();
}

// Gathers the call nodes that can carry the switch: the named emitter's graph, or with no emitter the system
// stack's graph and every emitter's.
static TArray<UNiagaraGraph*> GatherStackGraphs(UNiagaraSystem* System, const FString& EmitterName)
{
    TArray<UNiagaraGraph*> Graphs;
    UNiagaraScript* SystemScript = EmitterName.IsEmpty() ? System->GetSystemSpawnScript() : nullptr;
    if (UNiagaraScriptSource* Source = SystemScript ? Cast<UNiagaraScriptSource>(SystemScript->GetLatestSource()) : nullptr)
    {
        Graphs.AddUnique(Source->NodeGraph);
    }
    for (FNiagaraEmitterHandle& Handle : MCP_MUTABLE_EMITTER_HANDLES(System))
    {
        UNiagaraScriptSource* Source = GetEmitterScriptSource(&Handle);
        if (Source && (EmitterName.IsEmpty() || Handle.GetName().ToString() == EmitterName))
        {
            Graphs.AddUnique(Source->NodeGraph);
        }
    }
    Graphs.Remove(nullptr);
    return Graphs;
}

int32 SetModuleStaticSwitch(UNiagaraSystem* System, const FString& EmitterName, const FString& ParamName, const TSharedPtr<FJsonValue>& Value, FString& OutError)
{
    FString ModuleName;
    FString SwitchName;
    if (!System || !ParamName.Split(TEXT("."), &ModuleName, &SwitchName))
    {
        return 0;
    }
    int32 Written = 0;
    for (UNiagaraGraph* Graph : GatherStackGraphs(System, EmitterName))
    {
        for (UEdGraphNode* GraphNode : Graph->Nodes)
        {
            UNiagaraNodeFunctionCall* Node = Cast<UNiagaraNodeFunctionCall>(GraphNode);
            if (!Node || !Node->FunctionScript || !Node->GetFunctionName().Equals(ModuleName, ESearchCase::IgnoreCase))
            {
                continue;
            }
            for (UEdGraphPin* Pin : Node->Pins)
            {
                if (!IsStaticSwitchPin(Pin) || !Pin->PinName.ToString().Equals(SwitchName, ESearchCase::IgnoreCase))
                {
                    continue;
                }
                FString Allowed;
                const FString Default = StaticSwitchDefault(*Pin, Value, Allowed);
                if (Default.IsEmpty())
                {
                    OutError = FString::Printf(TEXT("Static switch '%s' takes %s."), *ParamName, *Allowed);
                    return 0;
                }
                // What the stack does for a static switch: write the pin, then resynchronise the node so the
                // graph's change id moves and the next compile rebuilds the script.
                Pin->Modify();
                Pin->DefaultValue = Default;
                Node->MarkNodeRequiresSynchronization(TEXT("Static switch set over MCP"), true);
                ++Written;
            }
        }
    }
    return Written;
}
}
