#include "Domains/NiagaraAuthoring/McpNiagaraContext.h"

namespace McpNiagaraAuthoringHandlers
{
bool AddDataInterfaceUserParameter(UNiagaraSystem* System, const FString& ParamName, UClass* DataInterfaceClass)
{
    if (!System || ParamName.IsEmpty() || !DataInterfaceClass || !DataInterfaceClass->IsChildOf(UNiagaraDataInterface::StaticClass()) || DataInterfaceClass->HasAnyClassFlags(CLASS_Abstract))
    {
        return false;
    }
    // The store is a member of the system: without Modify the add and the data interface below were in no undo step
    // and the change journal saw no modified asset (save false read modified 0).
    System->Modify();
    FNiagaraUserRedirectionParameterStore& UserStore = System->GetExposedParameters();
    FNiagaraVariable Param{FNiagaraTypeDefinition(DataInterfaceClass), FName(*ParamName)};
    // Initialized: adding the parameter tells every component that runs the system, and a component copies each
    // data interface of the system's store into its own (UE 5.3 dereferences an empty slot and crashes). The default
    // data interface the store makes is replaced below by one named after the parameter.
    UserStore.AddParameter(Param, true);
    if (!UserStore.FindParameterVariable(Param))
    {
        return false;
    }
    UNiagaraDataInterface* DataInterface = NewObject<UNiagaraDataInterface>(System, DataInterfaceClass,
        MakeUniqueObjectName(System, DataInterfaceClass, FName(*ParamName)), RF_Transactional);
    UserStore.SetDataInterface(DataInterface, Param);
    return UserStore.GetDataInterface(Param) == DataInterface;
}

const FNiagaraVariableWithOffset* FindUserParameter(UNiagaraSystem* System, const FString& ParamName)
{
    const FString UserName = ParamName.StartsWith(TEXT("User.")) ? ParamName : TEXT("User.") + ParamName;
    return System->GetExposedParameters().ReadParameterVariables().FindByPredicate(
        [&UserName](const FNiagaraVariableWithOffset& Var) { return Var.GetName().ToString() == UserName; });
}

// A placed effect's own colour or rate read back only as the raw bytes of its component's override store. Each user
// parameter of the system is read from the component that runs it (componentName picks one of several), and the
// ones whose value differs from the system's default are listed as overridden.
bool AddPlacedUserParameters(FActionContext& Context, UNiagaraSystem* System)
{
    const FString ActorName = GetJsonStringField(Context.Payload, TEXT("actorName"));
    if (ActorName.IsEmpty()) return true;
    const FString ComponentName = GetJsonStringField(Context.Payload, TEXT("componentName"));
    AActor* Actor = McpHandlerUtils::FindActorByName(ActorName);
    UNiagaraComponent* Component = nullptr;
    TArray<FString> Names;
    for (UNiagaraComponent* Each : TInlineComponentArray<UNiagaraComponent*>(Actor))
    {
        Names.Add(Each->GetName());
        const bool bNamed = ComponentName.IsEmpty() ? Each->GetAsset() == System : Each->GetName().Equals(ComponentName, ESearchCase::IgnoreCase);
        Component = !Component && bNamed ? Each : Component;
    }
    if (!Component)
    {
        Context.SendError(!Actor ? FString::Printf(TEXT("Actor '%s' not found"), *ActorName)
                                 : FString::Printf(TEXT("Actor '%s' has no Niagara component %s; it has: %s"), *ActorName,
                                                   ComponentName.IsEmpty() ? *(TEXT("running ") + System->GetName()) : *ComponentName,
                                                   Names.IsEmpty() ? TEXT("none") : *FString::Join(Names, TEXT(", "))),
                          Actor ? TEXT("COMPONENT_NOT_FOUND") : TEXT("ACTOR_NOT_FOUND"));
        return false;
    }
    TSharedPtr<FJsonObject> Values = MakeShared<FJsonObject>();
    TArray<TSharedPtr<FJsonValue>> Overridden;
    TArray<FNiagaraVariable> Params;
    System->GetExposedParameters().GetParameters(Params);
    for (const FNiagaraVariable& Param : Params)
    {
        const TSharedPtr<FJsonValue> Value = ReadNiagaraValue(Component->GetOverrideParameters(), Param);
        const TSharedPtr<FJsonValue> Default = ReadNiagaraValue(System->GetExposedParameters(), Param);
        if (!Value.IsValid()) continue;
        Values->SetField(Param.GetName().ToString(), Value);
        if (!Default.IsValid() || McpHandlerUtils::JsonValueToString(Value) != McpHandlerUtils::JsonValueToString(Default))
        {
            Overridden.Add(MakeShared<FJsonValueString>(Param.GetName().ToString()));
        }
    }
    TSharedPtr<FJsonObject> Placed = McpHandlerUtils::CreateResultObject();
    Placed->SetStringField(TEXT("actorName"), Actor->GetActorLabel());
    Placed->SetStringField(TEXT("componentName"), Component->GetName());
    Placed->SetObjectField(TEXT("values"), Values);
    Placed->SetArrayField(TEXT("overridden"), Overridden);
    Context.Result->SetObjectField(TEXT("placed"), Placed);
    return true;
}

static FNiagaraTypeDefinition ResolveNiagaraTypeByName(const FString& ParamType)
{
    if (ParamType.Equals(TEXT("Float"), ESearchCase::IgnoreCase))
    {
        return FNiagaraTypeDefinition::GetFloatDef();
    }
    if (ParamType.Equals(TEXT("Int"), ESearchCase::IgnoreCase) || ParamType.Equals(TEXT("Integer"), ESearchCase::IgnoreCase))
    {
        return FNiagaraTypeDefinition::GetIntDef();
    }
    if (ParamType.Equals(TEXT("Bool"), ESearchCase::IgnoreCase) || ParamType.Equals(TEXT("Boolean"), ESearchCase::IgnoreCase))
    {
        return FNiagaraTypeDefinition::GetBoolDef();
    }
    if (ParamType.Equals(TEXT("Vector"), ESearchCase::IgnoreCase) || ParamType.Equals(TEXT("Vec3"), ESearchCase::IgnoreCase))
    {
        return FNiagaraTypeDefinition::GetVec3Def();
    }
    if (ParamType.Equals(TEXT("LinearColor"), ESearchCase::IgnoreCase) || ParamType.Equals(TEXT("Color"), ESearchCase::IgnoreCase))
    {
        return FNiagaraTypeDefinition::GetColorDef();
    }
    return FNiagaraTypeDefinition();
}

bool ResolveNiagaraTypeOrRefuse(FActionContext& Context, const FString& ParamType, FNiagaraTypeDefinition& OutType)
{
    OutType = ResolveNiagaraTypeByName(ParamType);
    if (!OutType.IsValid())
    {
        Context.SendError(FString::Printf(TEXT("parameterType '%s' is not Float, Int, Bool, Vector or Color."), *ParamType), TEXT("INVALID_ARGUMENT"));
        return false;
    }
    return true;
}

bool UserParameterNameFree(FActionContext& Context, UNiagaraSystem* System, const FString& ParamName)
{
    if (!FindUserParameter(System, ParamName))
    {
        return true;
    }
    Context.SendError(FString::Printf(TEXT("%s already has a user parameter '%s'; pick another parameterName. Nothing was changed."),
        *System->GetName(), *ParamName), TEXT("NAME_TAKEN"));
    return false;
}
}
