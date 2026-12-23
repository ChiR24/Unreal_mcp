#include "Foundation/Blueprint/McpBlueprintUtils.h"
// Supplies MCP_BLUEPRINT_ACTION_LOCALS, which declares RequestId /
// RequestingSocket / LocalPayload / Bridge for every handler in this file. Every
// other Blueprint handler that uses the macro includes this; omitting it here
// compiled only by transitive luck and fails outright under an installed engine.
#include "Domains/Blueprint/McpBPActionContext.h"
#include "Domains/Blueprint/Variables/McpBPVariableObjectDefault.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/McpScopedEditorTransaction.h"

#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/Kismet2NameValidators.h"
#include "UObject/UnrealType.h"

namespace McpBlueprintHandlers {
bool HandleBlueprintAddVariable(const FBlueprintActionContext &Context) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  if (ActionMatchesPattern(TEXT("add_variable"))) {
    FString Path = RequireBlueprintPath(Context, TEXT("blueprint_add_variable"));
    if (Path.IsEmpty()) {
      return true;
    }

    FString VarName;
    LocalPayload->TryGetStringField(TEXT("variableName"), VarName);
    if (VarName.TrimStartAndEnd().IsEmpty()) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                             TEXT("variableName required"),
                             TEXT("INVALID_ARGUMENT"));
      return true;
    }

    FString VarType;
    LocalPayload->TryGetStringField(TEXT("variableType"), VarType);
    const TSharedPtr<FJsonValue> DefaultVal =
        LocalPayload->TryGetField(TEXT("defaultValue"));
    FString Category;
    LocalPayload->TryGetStringField(TEXT("category"), Category);
    const bool bReplicated = GetJsonBoolField(LocalPayload, TEXT("isReplicated"));
    // instanceEditable is the editor's name for the flag isPublic sets (the key add_behaviour recipes use for it), so a
    // step written either way means the same; a call that gives both with different values is refused, not guessed.
    const bool bHasPublic = LocalPayload->HasField(TEXT("isPublic"));
    const bool bHasInstanceEditable = LocalPayload->HasField(TEXT("instanceEditable"));
    if (bHasPublic && bHasInstanceEditable &&
        GetJsonBoolField(LocalPayload, TEXT("isPublic")) != GetJsonBoolField(LocalPayload, TEXT("instanceEditable"))) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                             TEXT("isPublic and instanceEditable name the same flag (Instance Editable) and disagree; give one"),
                             TEXT("INVALID_ARGUMENT"));
      return true;
    }
    const bool bPublic = bHasPublic ? GetJsonBoolField(LocalPayload, TEXT("isPublic"))
                                    : GetJsonBoolField(LocalPayload, TEXT("instanceEditable"));

    // Validate variableType BEFORE checking existence to ensure parameter
    // validation occurs even if variable already exists. Route through the
    // shared resolver so struct/enum/container/soft-ref type specs all work
    // and unknown or malformed specs fail with a structured error instead of
    // silently falling back to another type.
    const McpBlueprintUtils::FTypeResolutionResult VarTypeResolved =
        McpBlueprintUtils::ResolvePinType(VarType);
    if (!VarTypeResolved.bSuccess) {
      Bridge.SendAutomationError(
          RequestingSocket, RequestId,
          FString::Printf(TEXT("Type '%s' rejected: %s"), *VarType,
                          *VarTypeResolved.OutError),
          TEXT("TYPE_RESOLUTION_FAILED"));
      return true;
    }
    const FEdGraphPinType PinType = VarTypeResolved.PinType;

    UE_LOG(LogEngineWireSubsystem, Log,
           TEXT("HandleBlueprintAction: blueprint_add_variable start "
                "RequestId=%s Path=%s VarName=%s"),
           *RequestId, *Path, *VarName);


    FString LocalNormalized;
    FString LocalLoadError;
    UBlueprint *Blueprint =
        LoadBlueprintAsset(Path, LocalNormalized, LocalLoadError);
    if (!Blueprint) {
      UE_LOG(LogEngineWireSubsystem, Warning,
             TEXT("HandleBlueprintAction: failed to load "
                  "blueprint_add_variable target %s (%s)"),
             *Path, *LocalLoadError);
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                          LocalLoadError.IsEmpty()
                              ? TEXT("Failed to load blueprint")
                              : LocalLoadError,
                          TEXT("BLUEPRINT_NOT_FOUND"));
      return true;
    }

    const FString RegistryKey =
        !LocalNormalized.IsEmpty() ? LocalNormalized : Path;

    // PinType was already validated before loading the blueprint

    const FBPVariableDescription *ExistingVar = nullptr;
    for (const FBPVariableDescription &Existing : Blueprint->NewVariables) {
      if (Existing.VarName == FName(*VarName)) {
        ExistingVar = &Existing;
        break;
      }
    }

    TSharedPtr<FJsonObject> Response = McpHandlerUtils::CreateResultObject();
    // The asset is named once, by the verification fields (assetPath); variable{} is the variable as the Blueprint
    // holds it, so the request is not echoed beside it.
    Response->SetStringField(TEXT("variableName"), VarName);

    // The same type for a caller: a Blueprint float and double are one real type.
    const auto SameVariableType = [](FEdGraphPinType A, FEdGraphPinType B) {
      for (FEdGraphPinType *Type : {&A, &B}) {
        if (Type->PinCategory == UEdGraphSchema_K2::PC_Real) {
          Type->PinSubCategory = UEdGraphSchema_K2::PC_Double;
        }
      }
      return A == B;
    };
    if (ExistingVar && !SameVariableType(ExistingVar->VarType, PinType)) {
      Bridge.SendAutomationError(
          RequestingSocket, RequestId,
          FString::Printf(TEXT("'%s' already exists as %s, not %s: remove or rename it first (remove_variable, "
                               "rename_variable), or pick another variableName."),
                          *VarName, *McpBlueprintUtils::DescribePinType(ExistingVar->VarType),
                          *McpBlueprintUtils::DescribePinType(PinType)),
          TEXT("VARIABLE_NAME_CONFLICT"));
      return true;
    }
    if (ExistingVar) {
      UE_LOG(
          LogEngineWireSubsystem, Log,
          TEXT("HandleBlueprintAction: variable '%s' already exists in '%s'"),
          *VarName, *RegistryKey);
      // Only this variable's entry: the whole snapshot (every component) made
      // each add_variable reply several KB.
      Response->SetObjectField(
          TEXT("variable"), FEngineWire_BuildVariableJson(Blueprint, *ExistingVar));
      Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                             TEXT("Variable already exists"), Response,
                             FString());
      return true;
    }

    // A name the parent class already uses cannot be a new variable: the
    // compiler renames the new one, and the reply used to say only "Variable
    // add verification failed". Name the inherited property and the way out.
    const FProperty *Inherited = Blueprint->ParentClass
        ? FindFProperty<FProperty>(Blueprint->ParentClass.Get(), FName(*VarName)) : nullptr;
    if (Inherited) {
      const UClass *Owner = Inherited->GetOwnerClass();
      Bridge.SendAutomationError(
          RequestingSocket, RequestId,
          FString::Printf(TEXT("'%s' is already a property of the parent class %s (declared on %s, type %s), "
                               "so it cannot be added as a new variable. Use the inherited property "
                               "(set its default with edit_variable set_default, propertyName '%s'), "
                               "or pick another variableName."),
                          *VarName, *Blueprint->ParentClass->GetName(),
                          Owner ? *Owner->GetName() : *Blueprint->ParentClass->GetName(),
                          *Inherited->GetCPPType(), *Inherited->GetName()),
          TEXT("VARIABLE_NAME_CONFLICT"));
      return true;
    }
    // The editor's Add Variable refuses a name the Blueprint already uses (AddMemberVariable reads the class's
    // variables, where a Widget Blueprint's widgets are). Added to NewVariables directly, a variable named like a
    // widget shared that name with it, and Set nodes for the variable wrote the widget.
    if (FKismetNameValidator(Blueprint).IsValid(FName(*VarName)) != EValidatorResult::Ok) {
      const FProperty *Member = Blueprint->SkeletonGeneratedClass
          ? FindFProperty<FProperty>(Blueprint->SkeletonGeneratedClass, FName(*VarName)) : nullptr;
      const FString Holder = Member ? FString::Printf(TEXT("a member of type %s (a widget, component or variable)"),
                                                      *Member->GetCPPType())
                                    : FString(TEXT("a function, event, graph or component"));
      Bridge.SendAutomationError(
          RequestingSocket, RequestId,
          FString::Printf(TEXT("'%s' is already used in %s by %s, so it cannot be a new variable. Pick another "
                               "variableName."), *VarName, *Blueprint->GetName(), *Holder),
          TEXT("VARIABLE_NAME_CONFLICT"));
      return true;
    }

    FBPVariableDescription NewVar;
    NewVar.VarName = FName(*VarName);
    NewVar.VarGuid = FGuid::NewGuid();
    NewVar.FriendlyName = VarName;
    NewVar.Category = FText::FromString(Category);
    NewVar.VarType = PinType;
    NewVar.PropertyFlags |= CPF_Edit;
    NewVar.PropertyFlags |= CPF_BlueprintVisible;
    NewVar.PropertyFlags &= ~CPF_BlueprintReadOnly;
    if (bReplicated) {
      NewVar.PropertyFlags |= CPF_Net;
    }
    // isPublic is the editor's eye toggle (Instance Editable). It was read and
    // then dropped, so isPublic:false still made every variable public. Only an
    // explicit false turns it off; callers that omit it keep the old default.
    if ((bHasPublic || bHasInstanceEditable) && !bPublic) {
      NewVar.PropertyFlags |= CPF_DisableEditOnInstance;
    }
    // Expose on Spawn makes the variable a pin on SpawnActor and Create Widget nodes for this class. A batch step
    // that asked for it was silently ignored, so the later SpawnActor node had no pin to wire. The editor only
    // exposes an instance-editable variable, so the flag implies that too.
    const bool bExposeOnSpawn = GetJsonBoolField(LocalPayload, TEXT("exposeOnSpawn"));
    if (bExposeOnSpawn) {
      NewVar.PropertyFlags &= ~CPF_DisableEditOnInstance;
      NewVar.SetMetaData(FBlueprintMetadata::MD_ExposeOnSpawn, TEXT("true"));
    }
    // Expose to Cinematics: the flag the editor's checkbox sets (FBlueprintEditorUtils::SetInterpFlag), so Sequencer
    // can key the variable on placed actors. The structural mark below is the one SetInterpFlag makes.
    if (GetJsonBoolField(LocalPayload, TEXT("exposeToCinematics"))) {
      NewVar.PropertyFlags |= CPF_Interp;
    }
    // Every default is checked after the first compile, which only warns on scalar text it cannot parse. A scalar's
    // text goes in with the variable; an object or array ({x,y,z}, a color, a list) has its text once the skeleton
    // class has the variable, and goes in then. Either way that compile builds every placed copy and every Blueprint
    // made from this one with it as it rebuilds them, and nothing is written to them after it: written to each after
    // the compile, a copy in a level outside a held caller's paths had the call refused once the variable was made.
    const bool bHasDefault = DefaultVal.IsValid() && DefaultVal->Type != EJson::Null;
    McpJsonScalarToString(DefaultVal, NewVar.DefaultValue);

    // The variable and its flags are one undo step, as the editor's Add Variable is. It closes before the compile,
    // which reinstances placed actors, and before the save.
    {
      FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Add Variable")),
                                              EMcpMutationDurability::EditorStateOnly, {Blueprint});
      Blueprint->NewVariables.Add(NewVar);
      FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
      FBPVariableDescription *Entry = Blueprint->NewVariables.FindByPredicate(
          [&NewVar](const FBPVariableDescription &Var) { return Var.VarGuid == NewVar.VarGuid; });
      const FString ObjectText = bHasDefault && Entry ? McpNewVariableDefaultText(Blueprint, NewVar.VarName, DefaultVal) : FString();
      if (!ObjectText.IsEmpty()) {
        Entry->DefaultValue = ObjectText;
      }
      Transaction.DescribeInto(Response);
    }
    McpSafeCompileBlueprint(Blueprint);

    // Matched by guid: a name that collides with another member (a component, a
    // function) is renamed by the compiler. All or nothing: a renamed variable,
    // or one whose default does not fit, is removed again before the reply.
    auto FindAdded = [&Blueprint, &NewVar]() {
      return Blueprint->NewVariables.FindByPredicate(
          [&NewVar](const FBPVariableDescription &Var) { return Var.VarGuid == NewVar.VarGuid; });
    };
    const FBPVariableDescription *Compiled = FindAdded();
    const bool bRenamed = !Compiled || Compiled->VarName != NewVar.VarName;
    FString DefaultError;
    const TCHAR *DefaultCode = TEXT("DEFAULT_NOT_APPLIED");
    if (bRenamed || (bHasDefault && !McpApplyVariableDefault(Blueprint, NewVar.VarName, DefaultVal, DefaultError, &DefaultCode))) {
      if (const FBPVariableDescription *Added = FindAdded()) {
        const FName AddedName = Added->VarName;
        FBlueprintEditorUtils::RemoveMemberVariable(Blueprint, AddedName);
        McpSafeCompileBlueprint(Blueprint);
      }
      Bridge.SendAutomationError(
          RequestingSocket, RequestId,
          bRenamed ? FString::Printf(TEXT("'%s' collides with an existing member (a component, function or event), so "
                                          "it was not added. Pick another variableName."), *VarName)
                   : FString::Printf(TEXT("Variable '%s' was not added: %s%s"), *VarName, *DefaultError,
                                     DefaultCode == McpAuthorizationCodes::PathNotPermitted ? TEXT("")
                                         : TEXT(". Give a defaultValue its type accepts, or omit it.")),
          bRenamed ? TEXT("VARIABLE_NAME_CONFLICT") : DefaultCode);
      return true;
    }
    const bool bSaved = SaveLoadedAssetThrottled(Blueprint);
    const FBPVariableDescription *AddedVar = FindAdded();

    UE_LOG(LogEngineWireSubsystem, Log,
           TEXT("HandleBlueprintAction: variable '%s' added to '%s' (saved=%s "
                "verified=true)"),
           *VarName, *RegistryKey, bSaved ? TEXT("true") : TEXT("false"));

    Response->SetBoolField(TEXT("saved"), bSaved);
    Response->SetObjectField(TEXT("variable"),
                             FEngineWire_BuildVariableJson(Blueprint, *AddedVar));
    // Add verification data for the blueprint asset
    McpHandlerUtils::AddVerification(Response, Blueprint);
    Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                           TEXT("Variable added"), Response, FString());
    return true;
  }

  return false;
}
} // namespace McpBlueprintHandlers
