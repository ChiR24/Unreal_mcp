// Copyright (c) 2025 EngineWire Contributors
// The keys of a curve behind a module's input: what a size or a colour does over a particle's life. A curve is no value in a store but an
// object in the graph, behind the input itself or behind the dynamic input (FloatFromCurve) that feeds it, so a session found no way to it.
#include "Domains/NiagaraAuthoring/McpNiagaraContext.h"
#include "EdGraphSchema_Niagara.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonNumbers.h"
#include "NiagaraDataInterfaceCurveBase.h"

#if MCP_HAS_NIAGARA_INPUT_OVERRIDES
namespace McpNiagaraAuthoringHandlers
{
namespace NiagaraCurves // named: a unity blob merges files, and anonymous helper names collide
{
using FPart = UNiagaraDataInterfaceCurveBase::FCurveData; // a colour's curve has four of them

struct FInput
{
    UNiagaraNodeFunctionCall* Function = nullptr;
    FNiagaraVariable Variable;
    FString Name() const { return BareInputName(Variable.GetName().ToString()); }
    FString Key() const { return Function->GetFunctionName() + TEXT(".") + Name(); }
};

// The curve the input node behind a pin holds, null for one that holds anything else. The member is private, and what reads it is not exported.
UNiagaraDataInterfaceCurveBase* HeldBy(const UEdGraphPin* Source)
{
    const UEdGraphNode* const Node = Source ? Source->GetOwningNode() : nullptr;
    const FObjectProperty* const Holds = Node && Node->IsA<UNiagaraNodeInput>() ? FindFProperty<FObjectProperty>(UNiagaraNodeInput::StaticClass(), TEXT("DataInterface")) : nullptr;
    return Holds ? Cast<UNiagaraDataInterfaceCurveBase>(Holds->GetObjectPropertyValue_InContainer(Node)) : nullptr;
}

// The pin that feeds an input of Function, by its stack name ("ScaleColor.Scale Alpha"); null while the input has a value of its own or
// stands at its script's.
UEdGraphPin* FeederOf(const UNiagaraNodeFunctionCall& Function, const FString& Key)
{
    for (const UEdGraphPin* MapIn : Function.Pins)
    {
        const UEdGraphNode* const Set = MapIn->Direction == EGPD_Input && MapIn->LinkedTo.Num() > 0 ? MapIn->LinkedTo[0]->GetOwningNode() : nullptr;
        if (!Set || Set->GetClass()->GetName() != TEXT("NiagaraNodeParameterMapSet")) continue;
        for (const UEdGraphPin* Pin : Set->Pins)
        {
            if (Pin->Direction == EGPD_Input && Pin->LinkedTo.Num() > 0 && Pin->PinName.ToString().Equals(Key, ESearchCase::IgnoreCase))
            {
                return Pin->LinkedTo[0];
            }
        }
    }
    return nullptr;
}

// Whether an input node of a script is no input but the default of one that is read from the map: FloatFromCurve holds its own curve so.
bool IsDefault(const UNiagaraNodeInput& Node)
{
    return Node.Pins.ContainsByPredicate([](const UEdGraphPin* Pin) { return Pin->LinkedTo.Num() > 0 && Pin->LinkedTo[0]->GetOwningNode()->GetClass()->GetName() == TEXT("NiagaraNodeParameterMapGet"); });
}

// The inputs of Function that take a curve: an input node of its script, or a "Module.<Name>" it reads from the map.
TArray<FInput> InputsOf(UNiagaraNodeFunctionCall& Function)
{
    TArray<FInput> Found;
    const auto Add = [&](const FNiagaraVariable& Each)
    {
        const UClass* const Class = Each.GetType().IsDataInterface() ? Each.GetType().GetClass() : nullptr;
        if (Class && Class->IsChildOf(UNiagaraDataInterfaceCurveBase::StaticClass()) &&
            !Found.ContainsByPredicate([&Each](const FInput& Known) { return Known.Name() == BareInputName(Each.GetName().ToString()); }))
        {
            Found.Add({&Function, Each});
        }
    };
    UNiagaraGraph* const Called = Function.GetCalledGraph();
    for (UEdGraphNode* Node : Called ? Called->Nodes : TArray<TObjectPtr<UEdGraphNode>>())
    {
        if (const UNiagaraNodeInput* const Input = Cast<UNiagaraNodeInput>(Node); Input && !IsDefault(*Input))
        {
            Add(Input->Input);
        }
        for (const UEdGraphPin* Pin : Node->Pins)
        {
            if (Pin->Direction == EGPD_Output && Pin->PinName.ToString().StartsWith(TEXT("Module.")))
            {
                Add(FNiagaraVariable(UEdGraphSchema_Niagara::PinToTypeDefinition(Pin), Pin->PinName));
            }
        }
    }
    return Found;
}

// The curve input behind Function's input Name: itself, or the one of the dynamic input that feeds it. No function when there is none.
FInput Behind(UNiagaraNodeFunctionCall& Function, const FString& Name)
{
    for (const FInput& Own : InputsOf(Function))
    {
        if (Own.Name().Equals(Name, ESearchCase::IgnoreCase))
        {
            return Own;
        }
    }
    const UEdGraphPin* const Source = FeederOf(Function, Function.GetFunctionName() + TEXT(".") + Name);
    UNiagaraNodeFunctionCall* const Feeder = Source ? Cast<UNiagaraNodeFunctionCall>(Source->GetOwningNode()) : nullptr;
    const TArray<FInput> Theirs = Feeder ? InputsOf(*Feeder) : TArray<FInput>();
    return Theirs.Num() == 1 ? Theirs[0] : FInput();
}

TArray<FPart> PartsOf(UNiagaraDataInterfaceCurveBase* Curve)
{
    TArray<FPart> Parts;
    if (Curve)
    {
        Curve->GetCurveData(Parts);
    }
    return Parts;
}

// Rows into the curve of Input, which gets one of its own where it stood at its script's. False with OutError when they do not fit it.
bool Write(const UNiagaraSystem& System, const FInput& Input, const TArray<TSharedPtr<FJsonValue>>& Rows, FString& OutError)
{
    UClass* const Class = const_cast<UClass*>(Input.Variable.GetType().GetClass());
    const int32 Count = PartsOf(Cast<UNiagaraDataInterfaceCurveBase>(Class->GetDefaultObject())).Num();
    TArray<TArray<float>> Keys;
    for (const TSharedPtr<FJsonValue>& Row : Rows)
    {
        const TArray<TSharedPtr<FJsonValue>>* Numbers = nullptr;
        const bool bOpaque = Count == 4 && Row.IsValid() && Row->TryGetArray(Numbers) && Numbers->Num() == 4; // a colour without its alpha
        if (!Row.IsValid() || !Row->TryGetArray(Numbers) || !McpIsJsonFloatArray(*Numbers, bOpaque ? 4 : Count + 1))
        {
            OutError = FString::Printf(TEXT("'%s' is a curve: parameterValue is the list of its keys, each [time, %s], the time from 0 to 1 over the particle's life "
                "where nothing else drives it. It was left as it was."), *Input.Key(), Count == 1 ? TEXT("value") : Count == 4 ? TEXT("r, g, b, a") : Count == 3 ? TEXT("x, y, z") : TEXT("x, y"));
            return false;
        }
        TArray<float>& Key = Keys.AddDefaulted_GetRef();
        for (const TSharedPtr<FJsonValue>& Number : *Numbers)
        {
            Key.Add(static_cast<float>(Number->AsNumber()));
        }
        if (bOpaque) Key.Add(1.0f);
    }
    const UEdGraphPin* const Source = FeederOf(*Input.Function, Input.Key());
    UNiagaraDataInterfaceCurveBase* Curve = HeldBy(Source);
    if (!Curve && Source)
    {
        OutError = FString::Printf(TEXT("'%s' reads %s, not a curve of its own: change it there."), *Input.Key(), *DescribeInputSource(*Source));
        return false;
    }
    if (!Curve)
    {
        UEdGraphPin& Pin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(
            *Input.Function, FNiagaraParameterHandle(FName(*Input.Function->GetFunctionName()), FName(*Input.Name())), Input.Variable.GetType(), FGuid(), FGuid());
        UNiagaraDataInterface* Made = nullptr;
        FNiagaraStackGraphUtilities::SetDataInterfaceValueForFunctionInput(Pin, Class, Input.Key(), Made);
        Curve = Cast<UNiagaraDataInterfaceCurveBase>(Made);
    }
    const TArray<FPart> Parts = PartsOf(Curve);
    if (Parts.Num() != Count || Count == 0)
    {
        OutError = FString::Printf(TEXT("'%s' could not be given a curve of its own."), *Input.Key());
        return false;
    }
    Curve->Modify();
    if (const FObjectProperty* const Asset = FindFProperty<FObjectProperty>(Class, TEXT("CurveAsset")))
    {
        Asset->SetObjectPropertyValue_InContainer(Curve, nullptr); // or its keys would come back over these
    }
    for (int32 Part = 0; Part < Count; ++Part)
    {
        FRichCurve& Rich = *Parts[Part].Curve;
        const ERichCurveInterpMode Mode = Rich.GetConstRefOfKeys().Num() > 0 ? Rich.GetConstRefOfKeys()[0].InterpMode.GetValue() : RCIM_Cubic;
        Rich.Reset();
        for (const TArray<float>& Key : Keys)
        {
            const FKeyHandle Handle = Rich.AddKey(Key[0], Key[Part + 1]);
            Rich.SetKeyInterpMode(Handle, Mode);
            if (Mode == RCIM_Cubic)
            {
                Rich.SetKeyTangentMode(Handle, RCTM_Auto);
            }
        }
    }
    Curve->UpdateLUT(); // what a running effect samples
    // A compile does not go by a curve's keys: it takes its last result, with the old ones. The copy in there takes them as after the
    // editor's own edit; a curve that is new here has none yet.
    if (UNiagaraDataInterface* const Compiled = FNiagaraEditorUtilities::GetResolvedRuntimeInstanceForEditorDataInterfaceInstance(System, *Curve))
    {
        Compiled->Modify();
        Curve->CopyTo(Compiled);
    }
    UNiagaraNode* const Holder = Curve->GetTypedOuter<UNiagaraNodeInput>();
    (Holder ? Holder : Input.Function)->MarkNodeRequiresSynchronization(TEXT("Curve keys set over MCP"), true);
    return true;
}
} // namespace NiagaraCurves

TArray<TSharedPtr<FJsonValue>> InputCurveKeys(UNiagaraNodeFunctionCall& Function, const FString& InputName)
{
    using namespace NiagaraCurves;
    TArray<TSharedPtr<FJsonValue>> Rows;
    const FInput Input = Behind(Function, InputName);
    UNiagaraDataInterfaceCurveBase* Curve = Input.Function ? HeldBy(FeederOf(*Input.Function, Input.Key())) : nullptr;
    UNiagaraGraph* const Called = Input.Function ? Input.Function->GetCalledGraph() : nullptr;
    const bool bOnly = Called && !Curve && InputsOf(*Input.Function).Num() == 1;
    for (UEdGraphNode* Node : Called && !Curve ? Called->Nodes : TArray<TObjectPtr<UEdGraphNode>>()) // the script's own
    {
        const UNiagaraNodeInput* const Own = Cast<UNiagaraNodeInput>(Node);
        const bool bIts = Own && Own->Pins.Num() > 0 && (IsDefault(*Own) ? bOnly : BareInputName(Own->Input.GetName().ToString()) == Input.Name());
        Curve = Curve || !bIts ? Curve : HeldBy(Own->Pins[0]);
    }
    const TArray<FPart> Parts = PartsOf(Curve);
    TArray<float> Times;
    for (const FPart& Part : Parts)
    {
        for (const FRichCurveKey& Key : Part.Curve->GetConstRefOfKeys())
        {
            Times.AddUnique(Key.Time);
        }
    }
    Times.Sort();
    for (const float Time : Times)
    {
        TArray<TSharedPtr<FJsonValue>> Row = {MakeShared<FJsonValueNumber>(McpHandlerUtils::ReadableFloat(Time))};
        for (const FPart& Part : Parts)
        {
            Row.Add(MakeShared<FJsonValueNumber>(McpHandlerUtils::ReadableFloat(Part.Curve->Eval(Time))));
        }
        Rows.Add(MakeShared<FJsonValueArray>(Row));
    }
    return Rows;
}

bool GraphHasInputCurve(UNiagaraGraph* Graph, const FString& FunctionName, const FString& InputName)
{
    return Graph && Graph->Nodes.ContainsByPredicate([&](UEdGraphNode* Node)
    {
        UNiagaraNodeFunctionCall* const Function = Cast<UNiagaraNodeFunctionCall>(Node);
        return Function && Function->GetFunctionName().Equals(FunctionName, ESearchCase::IgnoreCase) && NiagaraCurves::Behind(*Function, InputName).Function;
    });
}

int32 SetInputCurve(UNiagaraSystem* System, const FString& EmitterName, const FString& ParamName, const TSharedPtr<FJsonValue>& Value, FString& OutError)
{
    FString FunctionName, InputName;
    if (!System || !ParamName.Split(TEXT("."), &FunctionName, &InputName) || !Value.IsValid())
    {
        return 0;
    }
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    const bool bKeys = Value->TryGetArray(Rows) && Rows->Num() > 0 && (*Rows)[0].IsValid() && (*Rows)[0]->Type == EJson::Array;
    int32 Written = 0;
    for (UNiagaraGraph* Graph : GatherStackGraphs(System, EmitterName))
    {
        for (UEdGraphNode* Node : TArray<UEdGraphNode*>(Graph->Nodes)) // a copy: a curve of its own is a new node
        {
            UNiagaraNodeFunctionCall* const Function = Cast<UNiagaraNodeFunctionCall>(Node);
            const bool bNamed = Function && Function->GetFunctionName().Equals(FunctionName, ESearchCase::IgnoreCase);
            const NiagaraCurves::FInput Input = bNamed ? NiagaraCurves::Behind(*Function, InputName) : NiagaraCurves::FInput();
            const UEdGraphPin* const Source = bNamed && !bKeys ? NiagaraCurves::FeederOf(*Function, Function->GetFunctionName() + TEXT(".") + InputName) : nullptr;
            FNiagaraVariable Plain;
            if (Source)
            {
                OutError = FString::Printf(TEXT("'%s' reads %s, and no value of its own meanwhile: %s."), *ParamName, *DescribeInputSource(*Source),
                    Input.Function ? TEXT("send the keys of its curve, [[0, value], [1, value]] for one that stays the same (get_niagara_info lists those it has)")
                                   : TEXT("set what it reads instead (get_niagara_info lists a dynamic input's own inputs under its name)"));
            }
            else if (bKeys && bNamed && !Input.Function && FindModuleInput(Function, InputName, Plain))
            {
                OutError = FString::Printf(TEXT("'%s' follows no curve yet, so it has no keys. set_niagara_dynamic_input with inputName '%s' and dynamicInputScriptPath "
                    "/Niagara/DynamicInputs/ValueFromCurve/%s gives it one; send the keys again then."), *ParamName, *ParamName,
                    Plain.GetType() == FNiagaraTypeDefinition::GetColorDef() ? TEXT("ColorFromCurve") : Plain.GetType() == FNiagaraTypeDefinition::GetVec3Def() ? TEXT("VectorFromCurve")
                        : Plain.GetType() == FNiagaraTypeDefinition::GetVec2Def() ? TEXT("Vector2DFromCurve") : TEXT("FloatFromCurve"));
            }
            Written += bKeys && Input.Function && NiagaraCurves::Write(*System, Input, *Rows, OutError) ? 1 : 0;
            if (!OutError.IsEmpty())
            {
                return 0;
            }
        }
    }
    return Written;
}
} // namespace McpNiagaraAuthoringHandlers
#endif
