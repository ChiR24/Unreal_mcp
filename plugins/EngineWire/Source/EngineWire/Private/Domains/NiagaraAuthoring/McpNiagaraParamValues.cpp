#include "Domains/NiagaraAuthoring/McpNiagaraContext.h"
#include "Domains/NiagaraAuthoring/Assets/McpNiagaraNewSystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonNumbers.h"

namespace McpNiagaraAuthoringHandlers
{
// One parameter-store value (user or rapid-iteration) in the variable's own type. Position types are skipped: the
// store asserts unless it already tracks position data under that name. Payload holds parameterValue. Owner (the
// store's script or system) is modified only once the value converts, so a refused value leaves it unmarked.
static bool WriteRapidIterationValue(UObject* Owner, FNiagaraParameterStore& Store, const FNiagaraVariable& Var, const TSharedPtr<FJsonObject>& Payload)
{
    const auto Set = [Owner, &Store, &Var](const auto& Value) { Owner->Modify(); return Store.SetParameterValue(Value, Var); };
    const FNiagaraTypeDefinition& Type = Var.GetType();
    double Num = 0;
    bool Bool = false;
    const TSharedPtr<FJsonObject>* Obj = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
    const bool bNum = Payload->TryGetNumberField(TEXT("parameterValue"), Num);
    const bool bBool = Payload->TryGetBoolField(TEXT("parameterValue"), Bool);
    Payload->TryGetObjectField(TEXT("parameterValue"), Obj);
    Payload->TryGetArrayField(TEXT("parameterValue"), Arr);
    if (Type == FNiagaraTypeDefinition::GetFloatDef() && bNum) return Set(static_cast<float>(Num));
    if ((Type == FNiagaraTypeDefinition::GetIntDef() || Type.IsEnum()) && bNum) return Set(static_cast<int32>(Num));
    if (Type == FNiagaraTypeDefinition::GetBoolDef() && (bBool || bNum)) return Set(FNiagaraBool(bBool ? Bool : Num != 0.0));
    // Vector-like values come as an object or as an array of exactly the type's numbers (3 or 4 for a color, alpha 1),
    // which the readers below then take whole. A short array was padded with 0, a long one cut, "a" read as 0 and "1"
    // as 1, and each was reported as set.
    const int32 Count = Type == FNiagaraTypeDefinition::GetVec2Def() ? 2 : Type == FNiagaraTypeDefinition::GetVec4Def() ? 4
        : Type == FNiagaraTypeDefinition::GetColorDef() && Arr && Arr->Num() == 4 ? 4 : 3;
    if (Arr ? !McpIsJsonFloatArray(*Arr, Count) : !Obj) return false;
    if (Type == FNiagaraTypeDefinition::GetColorDef()) return Set(ExtractLinearColorField(Payload, TEXT("parameterValue"), FLinearColor::White));
    FVector V = ExtractVectorField(Payload, TEXT("parameterValue"), FVector::ZeroVector);
    if (!Obj && Arr->Num() == 2) V = FVector((*Arr)[0]->AsNumber(), (*Arr)[1]->AsNumber(), 0.0);
    const double W = Obj ? GetJsonNumberField(*Obj, TEXT("w"), 0.0) : (Arr->Num() > 3 ? (*Arr)[3]->AsNumber() : 0.0);
    if (Type == FNiagaraTypeDefinition::GetVec3Def()) return Set(FVector3f(V));
    if (Type == FNiagaraTypeDefinition::GetVec2Def()) return Set(FVector2f(V.X, V.Y));
    if (Type == FNiagaraTypeDefinition::GetVec4Def()) return Set(FVector4f(V.X, V.Y, V.Z, static_cast<float>(W)));
    return false;
}

// A module input ("InitializeParticle.Lifetime" or the full "Constants.<Emitter>.<Module>.<Input>")
// lives in the rapid-iteration store of every script that runs it, and emitter-stage modules are
// mirrored into the system scripts, so every copy is written - what the Niagara stack editor does.
// Returns the number of copies written; fills Candidates with the names that did not match and
// MatchedType with the type of a match whose value could not be converted. The caller requests the compile.
int32 SetModuleInputValue(UNiagaraSystem* System, const FString& EmitterName, const FString& ParamName, const TSharedPtr<FJsonObject>& Payload, TArray<FString>& Candidates, FString& MatchedType)
{
    const TArray<UNiagaraScript*> Scripts = GatherModuleInputScripts(System);
    const FString Scope = EmitterName.IsEmpty() ? FString() : TEXT("Constants.") + EmitterName + TEXT(".");
    int32 Written = 0;
    for (UNiagaraScript* Script : Scripts)
    {
        for (const FNiagaraVariableWithOffset& Entry : Script ? Script->RapidIterationParameters.ReadParameterVariables() : TArrayView<const FNiagaraVariableWithOffset>())
        {
            const FString Name = Entry.GetName().ToString();
            if (!Scope.IsEmpty() && !Name.StartsWith(Scope)) continue;
            if (Name != ParamName && !Name.EndsWith(TEXT(".") + ParamName))
            {
                Candidates.AddUnique(Name);
                continue;
            }
            MatchedType = Entry.GetType().GetName();
            Written += WriteRapidIterationValue(Script, Script->RapidIterationParameters, FNiagaraVariable(Entry), Payload) ? 1 : 0;
        }
    }
    return Written;
}

struct FParameterWrite
{
    bool bApplied = false;
    int32 InputCopies = 0;
    FString ErrorCode;
    FString Error;
};

// A module input belongs to one emitter, or to the system stage. User parameters need no emitter.
static bool NamesModuleInput(UNiagaraSystem* System, const TArray<FString>& Names)
{
    return Names.ContainsByPredicate([System](const FString& Name) { return !Name.IsEmpty() && !FindUserParameter(System, Name); });
}

// One value written: the user parameter of that name, else the module input in EmitterName's scripts (empty: in
// every script, which the caller allows only when the name matches in one place). It replies and saves nothing, so
// a list writes every entry and saves once. Entry holds parameterValue (the payload itself, or one list entry).
static FParameterWrite WriteParameter(UNiagaraSystem* System, const FString& EmitterName, const FString& ParamName, const TSharedPtr<FJsonObject>& Entry)
{
    static const TCHAR* ValueForms = TEXT("parameterValue must be a number (float, int or bool), an {x,y,z[,w]} or {r,g,b,a} object, or an array of exactly the type's numbers: 2 for a Vector2, 3 for a Vector3, 4 for a Vector4, 3 or 4 for a color (alpha 1). It was left as it was.");
    FParameterWrite Write;
    const FNiagaraVariableWithOffset* UserVar = FindUserParameter(System, ParamName);
    if (UserVar)
    {
        // The user store is the system's own member: modified, as each script SetModuleInputValue writes is, so the
        // value is one undo step and the journal sees the system modified.
        Write.bApplied = WriteRapidIterationValue(System, System->GetExposedParameters(), FNiagaraVariable(*UserVar), Entry);
        if (!Write.bApplied)
        {
            Write.ErrorCode = TEXT("PARAM_TYPE_MISMATCH");
            Write.Error = FString::Printf(TEXT("User parameter '%s' is a %s; %s"), *ParamName, *UserVar->GetType().GetName(), ValueForms);
        }
        return Write;
    }
#if MCP_HAS_NIAGARA_INPUT_OVERRIDES
    // A list of keys goes to the curve behind an input, whose stored number nothing reads meanwhile.
    Write.InputCopies = SetInputCurve(System, EmitterName, ParamName, Entry->TryGetField(TEXT("parameterValue")), Write.Error);
    if (Write.InputCopies > 0 || !Write.Error.IsEmpty())
    {
        Write.bApplied = Write.InputCopies > 0;
        Write.ErrorCode = Write.bApplied ? FString() : FString(TEXT("PARAM_TYPE_MISMATCH"));
        return Write;
    }
#endif
    // Not a user parameter: try the module inputs, which is what tuning a template emitter needs.
    TArray<FString> Candidates;
    FString MatchedType;
    Write.InputCopies = SetModuleInputValue(System, EmitterName, ParamName, Entry, Candidates, MatchedType);
    // Nor a module input: a module's static switch ("InitializeParticle.Ribbon Width Mode"), which gates inputs.
    FString SwitchError;
    if (Write.InputCopies == 0 && MatchedType.IsEmpty())
    {
        Write.InputCopies = SetModuleStaticSwitch(System, EmitterName, ParamName, Entry->TryGetField(TEXT("parameterValue")), SwitchError);
    }
    Write.bApplied = Write.InputCopies > 0;
    if (Write.bApplied)
    {
        return Write;
    }
    Write.ErrorCode = MatchedType.IsEmpty() && SwitchError.IsEmpty() ? TEXT("PARAM_NOT_FOUND") : TEXT("PARAM_TYPE_MISMATCH");
    if (!SwitchError.IsEmpty())
    {
        Write.Error = SwitchError;
        return Write;
    }
    if (!MatchedType.IsEmpty())
    {
        const FString OfEmitter = EmitterName.IsEmpty() ? FString() : FString::Printf(TEXT(" of emitter '%s'"), *EmitterName);
        Write.Error = FString::Printf(TEXT("Module input '%s'%s is a %s; %s"), *ParamName, *OfEmitter, *MatchedType, ValueForms);
        return Write;
    }
    // An error message is capped in transit, so the full list lives in get_niagara_info;
    // name a few here, without the scope prefix every one of them shares.
    const FString Scope = TEXT("Constants.") + EmitterName + TEXT(".");
    for (FString& Candidate : Candidates)
    {
        Candidate.RemoveFromStart(Scope);
    }
    Candidates.SetNum(FMath::Min(Candidates.Num(), 8));
    Write.Error = FString::Printf(TEXT("Parameter '%s' is neither a user parameter nor a module input or static switch%s. get_niagara_info lists every emitter's moduleInputs and staticSwitches with their values; some here: %s"),
        *ParamName, EmitterName.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" of emitter '%s'"), *EmitterName),
        *FString::Join(Candidates, TEXT(", ")));
    return Write;
}

// parameters: every entry written, then one compile request for the module inputs and one save, and every entry
// reported as the material parameters list reports its own, so twelve values of an emitter cost one call.
static bool SetParameterValueList(FActionContext& Context, UNiagaraSystem* System, const TArray<TSharedPtr<FJsonValue>>& Entries)
{
    TArray<TSharedPtr<FJsonObject>> Objects;
    TArray<FString> Names;
    for (const TSharedPtr<FJsonValue>& Item : Entries)
    {
        const TSharedPtr<FJsonObject>* Object = nullptr;
        Objects.Add(Item.IsValid() && Item->TryGetObject(Object) ? *Object : MakeShared<FJsonObject>());
        Names.Add(GetJsonStringField(Objects.Last(), TEXT("parameterName")));
    }
    // A chosen emitterName is checked once; when it names no emitter, only the entries that need one fail. Without
    // one, each entry is looked up on its own: it needs emitterName only when it matches in more than one place.
    FString EmitterError;
    if (!Context.EmitterName.IsEmpty() && NamesModuleInput(System, Names) && !FindTargetEmitter(Context, System, EmitterError))
    {
        EmitterError = FString::Printf(TEXT("no emitter '%s': one of [%s]"), *Context.EmitterName, *ListEmitterNames(System));
    }
    TArray<TSharedPtr<FJsonValue>> Results;
    TArray<FString> Failed;
    bool bWroteModuleInput = false;
    for (int32 Index = 0; Index < Objects.Num(); ++Index)
    {
        const TSharedPtr<FJsonObject>& Entry = Objects[Index];
        const FString& Name = Names[Index];
        FParameterWrite Write;
        const bool bUser = !Name.IsEmpty() && FindUserParameter(System, Name);
        FString Emitter = bUser ? FString() : Context.EmitterName;
        FString ScopeError = bUser ? FString() : EmitterError;
        if (!bUser && !Name.IsEmpty() && ScopeError.IsEmpty() && Emitter.IsEmpty())
        {
            FindInputEmitter(System, Name, Emitter, ScopeError);
        }
        if (Name.IsEmpty())
        {
            Write.Error = TEXT("Missing 'parameterName'.");
        }
        else if (!ScopeError.IsEmpty())
        {
            Write.Error = ScopeError;
        }
        else
        {
            Write = WriteParameter(System, Emitter, Name, Entry);
        }
        bWroteModuleInput = bWroteModuleInput || Write.InputCopies > 0;
        TSharedPtr<FJsonObject> Row = McpHandlerUtils::CreateResultObject();
        Row->SetStringField(TEXT("parameterName"), Name);
        Row->SetBoolField(TEXT("applied"), Write.bApplied);
        if (Write.bApplied)
        {
            if (Write.InputCopies > 0) Row->SetNumberField(TEXT("moduleInputCopiesWritten"), Write.InputCopies);
            if (!Emitter.IsEmpty()) Row->SetStringField(TEXT("emitterName"), Emitter);
        }
        else
        {
            Row->SetStringField(TEXT("error"), Write.Error);
            Failed.Add(FString::Printf(TEXT("%s: %s"), *Name, *Write.Error));
        }
        Results.Add(MakeShared<FJsonValueObject>(Row));
    }
    if (bWroteModuleInput)
    {
        McpCompileNiagaraSystem(*System);
    }
    const int32 Applied = Results.Num() - Failed.Num();
    if (Applied > 0)
    {
        MarkDirtyAndVerify(Context, System);
    }
    Context.Result->SetArrayField(TEXT("parameters"), Results);
    Context.Result->SetNumberField(TEXT("applied"), Applied);
    if (Failed.Num() > 0)
    {
        Context.Subsystem->SendAutomationResponse(Context.RequestingSocket, Context.RequestId, false,
            FString::Printf(TEXT("Set %d of %d parameters; %s"), Applied, Results.Num(), *FString::Join(Failed, TEXT("; "))),
            Context.Result, TEXT("PARAMETER_BATCH_INCOMPLETE"));
        return true;
    }
    Context.SendSuccess(true, FString::Printf(TEXT("Set %d parameters."), Applied));
    return true;
}

bool SetParameterValue(FActionContext& Context)
{
    UNiagaraSystem* System = LoadSystemOrError(Context);
    if (!System)
    {
        return true;
    }
    const FString ParamName = GetJsonStringField(Context.Payload, TEXT("parameterName"));
    const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
    if (Context.Payload->TryGetArrayField(TEXT("parameters"), Entries) && Entries->Num() > 0)
    {
        if (!ParamName.IsEmpty())
        {
            Context.SendError(TEXT("Send parameters (a list of {parameterName, parameterValue}), or parameterName with parameterValue, not both."), TEXT("INVALID_ARGUMENT"));
            return true;
        }
        return SetParameterValueList(Context, System, *Entries);
    }
    if (ParamName.IsEmpty())
    {
        Context.SendError(TEXT("Missing 'parameterName' (or a 'parameters' list)."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    // A chosen emitterName must name an emitter; without one, only a name that matches in more than one place needs it.
    if (NamesModuleInput(System, {ParamName})
        && !(Context.EmitterName.IsEmpty() ? ResolveInputEmitter(Context, System, ParamName) : ResolveEmitterHandle(Context, System) != nullptr))
    {
        return true;
    }
    const FParameterWrite Write = WriteParameter(System, Context.EmitterName, ParamName, Context.Payload);
    if (!Write.bApplied)
    {
        Context.SendError(Write.Error, Write.ErrorCode);
        return true;
    }
    if (Write.InputCopies > 0)
    {
        McpCompileNiagaraSystem(*System);
        Context.Result->SetNumberField(TEXT("moduleInputCopiesWritten"), Write.InputCopies);
    }
    MarkDirtyAndVerify(Context, System);
    Context.Result->SetStringField(TEXT("parameterName"), ParamName);
    Context.Result->SetStringField(TEXT("message"), FString::Printf(TEXT("Set parameter '%s' value."), *ParamName));
    Context.SendSuccess(true, TEXT("Parameter value set."));
    return true;
}
}
