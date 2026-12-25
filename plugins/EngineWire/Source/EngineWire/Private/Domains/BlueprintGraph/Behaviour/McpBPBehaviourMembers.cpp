// The recipe's members: variables, event dispatchers, custom events and functions.
// Every name and type is checked against the Blueprint before anything changes;
// then each member becomes a build_graph member step (add_variable,
// add_event_dispatcher, add_function + its body with graphName set).
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"

#include "Domains/Blueprint/Variables/McpBPVariableObjectDefault.h"
#include "EdGraphSchema_K2.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/Blueprint/McpBlueprintUtils.h"
#include "K2Node_Event.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/Kismet2NameValidators.h"

namespace McpBlueprintBehaviour::Detail
{
namespace
{
bool MemberTypesResolve(const TSharedPtr<FJsonObject>& Owner, const TCHAR* Field, const FString& Where, FString& OutError,
                        FString& OutCode)
{
    TArray<TSharedPtr<FJsonObject>> Params;
    OutCode = TEXT("INVALID_RECIPE");
    if (!ObjectsIn(Owner, Field, Params, OutError))
    {
        return false;
    }
    for (int32 Index = 0; Index < Params.Num(); ++Index)
    {
        const FString At = FString::Printf(TEXT("%s.%s[%d]"), *Where, Field, Index);
        const bool bLocal = FCString::Strcmp(Field, TEXT("localVariables")) == 0;
        if (!(bLocal ? CheckKeys(Params[Index], {TEXT("name"), TEXT("type"), TEXT("defaultValue")}, At, OutError)
                     : CheckKeys(Params[Index], {TEXT("name"), TEXT("type")}, At, OutError)))
        {
            return false;
        }
        const McpBlueprintUtils::FTypeResolutionResult Type =
            McpBlueprintUtils::ResolvePinType(GetJsonStringField(Params[Index], TEXT("type")));
        if (GetJsonStringField(Params[Index], TEXT("name")).IsEmpty() || !Type.bSuccess)
        {
            OutCode = TEXT("TYPE_RESOLUTION_FAILED");
            OutError = FString::Printf(TEXT("%s needs a name and a type that resolves: %s"), *At, *Type.OutError);
            return false;
        }
    }
    return true;
}

TSharedPtr<FJsonObject> MemberStep(const TCHAR* Edit, const TSharedPtr<FJsonObject>& Source,
                                   std::initializer_list<const TCHAR*> Fields)
{
    TSharedPtr<FJsonObject> Step = MakeShared<FJsonObject>();
    Step->SetStringField(TEXT("edit"), Edit);
    for (const TCHAR* Field : Fields)
    {
        if (const TSharedPtr<FJsonValue> Value = Source->TryGetField(Field))
        {
            Step->SetField(Field, Value);
        }
    }
    return Step;
}
} // namespace

bool PlanMembers(UBlueprint* Blueprint, const TSharedPtr<FJsonObject>& Recipe, FPlan& Plan, FString& OutError,
                 FString& OutCode)
{
    TArray<TSharedPtr<FJsonObject>> Dispatchers;
    TArray<TSharedPtr<FJsonObject>> Functions;
    OutCode = TEXT("INVALID_RECIPE");
    if (!ObjectsIn(Recipe, TEXT("variables"), Plan.Variables, OutError) ||
        !ObjectsIn(Recipe, TEXT("dispatchers"), Dispatchers, OutError) ||
        !ObjectsIn(Recipe, TEXT("customEvents"), Plan.CustomEvents, OutError) ||
        !ObjectsIn(Recipe, TEXT("functions"), Functions, OutError))
    {
        return false;
    }
    FKismetNameValidator Validator(Blueprint);
    TSet<FName> Names;
    auto Fail = [&OutError, &OutCode](const TCHAR* Code, const FString& Message)
    {
        OutCode = Code;
        OutError = Message;
        return false;
    };
    // Unique inside the recipe, and (when new) free on the Blueprint and its parents.
    auto Claim = [&](const FString& Name, const FString& Where, bool bNew)
    {
        bool bDuplicate = false;
        Names.Add(FName(*Name), &bDuplicate);
        if (Name.IsEmpty() || bDuplicate)
        {
            return Fail(TEXT("INVALID_RECIPE"), FString::Printf(TEXT("%s has no name or repeats '%s'."), *Where, *Name));
        }
        return !bNew || Validator.IsValid(FName(*Name)) == EValidatorResult::Ok ||
               Fail(TEXT("NAME_CONFLICT"), FString::Printf(TEXT("%s: '%s' is already a variable, function, component or "
                                                               "event of this Blueprint or its parent class."), *Where, *Name));
    };
    for (int32 Index = 0; Index < Plan.Variables.Num(); ++Index)
    {
        const TSharedPtr<FJsonObject>& Var = Plan.Variables[Index];
        const FString Where = FString::Printf(TEXT("variables[%d]"), Index);
        const FString Name = GetJsonStringField(Var, TEXT("variableName"));
        const int32 Existing = FBlueprintEditorUtils::FindNewVariableIndex(Blueprint, FName(*Name));
        if (!CheckKeys(Var, {TEXT("variableName"), TEXT("variableType"), TEXT("defaultValue"), TEXT("category"),
                             TEXT("isReplicated"), TEXT("instanceEditable"), TEXT("exposeOnSpawn"),
                             TEXT("exposeToCinematics"), TEXT("keepExisting")},
                       Where, OutError) ||
            !Claim(Name, Where, Existing == INDEX_NONE))
        {
            return false;
        }
        const McpBlueprintUtils::FTypeResolutionResult Type =
            McpBlueprintUtils::ResolvePinType(GetJsonStringField(Var, TEXT("variableType")));
        if (!Type.bSuccess)
        {
            return Fail(TEXT("TYPE_RESOLUTION_FAILED"), FString::Printf(TEXT("%s %s: %s"), *Where, *Name, *Type.OutError));
        }
        const FEdGraphPinType& Have = Existing != INDEX_NONE ? Blueprint->NewVariables[Existing].VarType : Type.PinType;
        if (!McpBlueprintUtils::SamePinTypeLoosely(Have, Type.PinType))
        {
            return Fail(TEXT("VARIABLE_TYPE_CONFLICT"),
                        FString::Printf(TEXT("%s: %s already exists as %s; the recipe declares it %s."), *Where, *Name,
                                        *McpBlueprintUtils::DescribePinType(Blueprint->NewVariables[Existing].VarType),
                                        *McpBlueprintUtils::DescribePinType(Type.PinType)));
        }
        AddOp(Plan, MemberStep(TEXT("add_variable"), Var, {TEXT("variableName"), TEXT("variableType"), TEXT("defaultValue"),
                                                           TEXT("category"), TEXT("isReplicated")}),
              Where + TEXT(" ") + Name);
    }
    for (int32 Index = 0; Index < Dispatchers.Num(); ++Index)
    {
        const FString Where = FString::Printf(TEXT("dispatchers[%d]"), Index);
        const FString Name = GetJsonStringField(Dispatchers[Index], TEXT("name"));
        const bool bExists = McpBlueprintUtils::FindGraphNamed(Blueprint->DelegateSignatureGraphs, Name) != nullptr;
        if (!CheckKeys(Dispatchers[Index], {TEXT("name"), TEXT("parameters")}, Where, OutError) ||
            !Claim(Name, Where, !bExists) || !MemberTypesResolve(Dispatchers[Index], TEXT("parameters"), Where, OutError, OutCode))
        {
            return false;
        }
        // An existing dispatcher is reused as it is, so one declared with other parameters
        // would wire calls against a signature it does not have.
        const FString Mismatch = bExists ? DispatcherSignatureMismatch(Blueprint, Name, Dispatchers[Index]) : FString();
        if (!Mismatch.IsEmpty())
        {
            return Fail(TEXT("VARIABLE_TYPE_CONFLICT"), FString::Printf(TEXT("%s: %s"), *Where, *Mismatch));
        }
        TSharedPtr<FJsonObject> Step = MemberStep(TEXT("add_event_dispatcher"), Dispatchers[Index], {TEXT("parameters")});
        Step->SetStringField(TEXT("dispatcherName"), Name);
        AddOp(Plan, Step, Where + TEXT(" ") + Name);
    }
    for (int32 Index = 0; Index < Plan.CustomEvents.Num(); ++Index)
    {
        const FString Where = FString::Printf(TEXT("customEvents[%d]"), Index);
        const FString Name = GetJsonStringField(Plan.CustomEvents[Index], TEXT("eventName"));
        const UK2Node_Event* Existing = FBlueprintEditorUtils::FindCustomEventNode(Blueprint, FName(*Name));
        if (!CheckKeys(Plan.CustomEvents[Index], {TEXT("id"), TEXT("eventName"), TEXT("shared")}, Where, OutError) ||
            !Claim(Name, Where, Existing == nullptr))
        {
            return false;
        }
        // Users often have their own OnDeath: an event this behaviour does not own is never taken over.
        if (Existing && Existing->NodeComment != HubTag && !IsOwnedBy(*Existing, Plan.Tag))
        {
            return Fail(TEXT("FUNCTION_EXISTS"), FString::Printf(TEXT("%s: custom event %s already exists and belongs to "
                                                                      "this Blueprint's own graph or another behaviour."),
                                                                 *Where, *Name));
        }
        Plan.Rebuilt.Add(FName(*Name));
    }
    for (int32 Index = 0; Index < Functions.Num(); ++Index)
    {
        const TSharedPtr<FJsonObject>& Function = Functions[Index];
        const FString Where = FString::Printf(TEXT("functions[%d]"), Index);
        const FString Name = GetJsonStringField(Function, TEXT("functionName"));
        const UEdGraph* Existing = McpBlueprintUtils::FindGraphNamed(Blueprint->FunctionGraphs, Name);
        // A parent function the Blueprint overrides as a graph (an EQS context's ProvideSingleActor) is the parent's
        // name on purpose: add_function makes the override, with the parent's signature.
        UFunction* Parent = nullptr;
        const bool bOverride = FBlueprintEditorUtils::GetOverrideFunctionClass(Blueprint, FName(*Name), &Parent) && Parent &&
                               UEdGraphSchema_K2::CanKismetOverrideFunction(Parent) && !UEdGraphSchema_K2::FunctionCanBePlacedAsEvent(Parent);
        TArray<TSharedPtr<FJsonObject>> Body;
        if (!CheckKeys(Function, {TEXT("id"), TEXT("functionName"), TEXT("inputs"), TEXT("outputs"), TEXT("pure"),
                                  TEXT("isPublic"), TEXT("localVariables"), TEXT("operations")}, Where, OutError) ||
            !Claim(Name, Where, Existing == nullptr && !bOverride) || !ObjectsIn(Function, TEXT("operations"), Body, OutError) ||
            !MemberTypesResolve(Function, TEXT("inputs"), Where, OutError, OutCode) ||
            !MemberTypesResolve(Function, TEXT("outputs"), Where, OutError, OutCode) ||
            !MemberTypesResolve(Function, TEXT("localVariables"), Where, OutError, OutCode))
        {
            return false;
        }
        if (Existing && !(Plan.bReplace && IsFunctionOwnedBy(Existing, Plan.Tag)))
        {
            return Fail(TEXT("FUNCTION_EXISTS"), FString::Printf(TEXT("%s: function %s already exists and is not this "
                                                                      "behaviour's to replace."), *Where, *Name));
        }
        AddOp(Plan, MemberStep(TEXT("add_function"), Function, {TEXT("id"), TEXT("functionName"), TEXT("inputs"),
                                                                TEXT("outputs"), TEXT("pure"), TEXT("isPublic"), TEXT("localVariables")}),
              Where + TEXT(" ") + Name);
        for (int32 Step = 0; Step < Body.Num(); ++Step)
        {
            TSharedPtr<FJsonObject> Op = MakeShared<FJsonObject>(*Body[Step]);
            Op->SetStringField(TEXT("graphName"), Name);
            AddOp(Plan, Op, FString::Printf(TEXT("%s.operations[%d]"), *Where, Step));
        }
        Plan.Rebuilt.Add(FName(*Name));
    }
    return true;
}

bool CommitVariables(UBlueprint* Blueprint, const FPlan& Plan, const FSnapshot& Before,
                     const TSharedPtr<FJsonObject>& Report, FString& OutError, FString& OutCode)
{
    TArray<TSharedPtr<FJsonValue>> Rows;
    // Flags and defaults land in NewVariables; the compile after this puts them on the class.
    for (const TSharedPtr<FJsonObject>& Var : Plan.Variables)
    {
        const FName Name(*GetJsonStringField(Var, TEXT("variableName")));
        const int32 Index = FBlueprintEditorUtils::FindNewVariableIndex(Blueprint, Name);
        const bool bExisted = Before.Variables.ContainsByPredicate(
            [&Name](const FBPVariableDescription& Old) { return Old.VarName == Name; });
        if (Index == INDEX_NONE)
        {
            OutError = FString::Printf(TEXT("Variable %s is not on the Blueprint after its add_variable step."), *Name.ToString());
            return false;
        }
        FBPVariableDescription& Desc = Blueprint->NewVariables[Index];
        bool bFlag = false;
        if (Var->TryGetBoolField(TEXT("instanceEditable"), bFlag))
        {
            Desc.PropertyFlags = bFlag ? (Desc.PropertyFlags & ~CPF_DisableEditOnInstance) : (Desc.PropertyFlags | CPF_DisableEditOnInstance);
        }
        // Expose on Spawn needs an instance-editable variable (the compiler warns otherwise).
        if (Var->TryGetBoolField(TEXT("exposeOnSpawn"), bFlag) && bFlag)
        {
            Desc.SetMetaData(FBlueprintMetadata::MD_ExposeOnSpawn, TEXT("true"));
            Desc.PropertyFlags &= ~CPF_DisableEditOnInstance;
        }
        else if (Var->HasField(TEXT("exposeOnSpawn")))
        {
            Desc.RemoveMetaData(FBlueprintMetadata::MD_ExposeOnSpawn);
        }
        // Expose to Cinematics, the flag FBlueprintEditorUtils::SetInterpFlag sets.
        if (Var->TryGetBoolField(TEXT("exposeToCinematics"), bFlag))
        {
            Desc.PropertyFlags = bFlag ? (Desc.PropertyFlags | CPF_Interp) : (Desc.PropertyFlags & ~CPF_Interp);
        }
        // add_variable leaves a variable that already exists as it is; the recipe's flags still hold.
        if (Var->TryGetBoolField(TEXT("isReplicated"), bFlag))
        {
            Desc.PropertyFlags = bFlag ? (Desc.PropertyFlags | CPF_Net) : (Desc.PropertyFlags & ~(CPF_Net | CPF_RepNotify));
            Desc.RepNotifyFunc = bFlag ? Desc.RepNotifyFunc : NAME_None;
        }
        FString Category;
        if (Var->TryGetStringField(TEXT("category"), Category))
        {
            Desc.Category = FText::FromString(Category);
        }
        const TSharedPtr<FJsonValue> Default = Var->TryGetField(TEXT("defaultValue"));
        const bool bRedefault = bExisted && !GetJsonBoolField(Var, TEXT("keepExisting")) && Default.IsValid() &&
                                Default->Type != EJson::Null;
        const TCHAR* Code = nullptr;
        if (bRedefault) KeepDefaults(Blueprint, Name, Before);
        if (bRedefault && !McpBlueprintHandlers::McpWriteVariableDefault(Blueprint, Name, Default, OutError, &Code))
        {
            OutCode = Code ? Code : TEXT("DEFAULT_NOT_APPLIED");
            return false;
        }
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), Name.ToString());
        Row->SetStringField(TEXT("status"), !bExisted ? TEXT("added") : (bRedefault ? TEXT("redefaulted") : TEXT("kept")));
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    Report->SetArrayField(TEXT("variables"), Rows);
    return true;
}
} // namespace McpBlueprintBehaviour::Detail
