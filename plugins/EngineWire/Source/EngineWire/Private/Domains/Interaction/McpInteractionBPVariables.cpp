#include "Domains/Interaction/McpInteractionPrivate.h"
#include "Foundation/BridgeHelpers/Blueprints/McpScsLookup.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Responses/McpMutationEvidence.h"


namespace McpInteractionHandlers
{
namespace
{
FEdGraphPinType PinTypeFor(EInteractionVarType Type)
{
    FEdGraphPinType PinType;
    switch (Type)
    {
    case EInteractionVarType::Bool: PinType.PinCategory = UEdGraphSchema_K2::PC_Boolean; break;
    case EInteractionVarType::Float:
        PinType.PinCategory = UEdGraphSchema_K2::PC_Real;
        PinType.PinSubCategory = UEdGraphSchema_K2::PC_Float;
        break;
    case EInteractionVarType::Name: PinType.PinCategory = UEdGraphSchema_K2::PC_Name; break;
    case EInteractionVarType::SoftObject: PinType.PinCategory = UEdGraphSchema_K2::PC_SoftObject; break;
    }
    return PinType;
}
}

int32 ApplyInteractionVars(UBlueprint* Blueprint, std::initializer_list<FInteractionVar> Vars)
{
    for (const FInteractionVar& Var : Vars)
    {
        const FName VarName(Var.Name);
        if (!Blueprint->NewVariables.ContainsByPredicate(
                [&VarName](const FBPVariableDescription& Existing) { return Existing.VarName == VarName; }))
        {
            FBlueprintEditorUtils::AddMemberVariable(Blueprint, VarName, PinTypeFor(Var.Type));
        }
    }
    McpSafeCompileBlueprint(Blueprint);
    UObject* CDO = Blueprint->GeneratedClass ? Blueprint->GeneratedClass->GetDefaultObject() : nullptr;
    // The configure_* actions write an existing Blueprint's defaults here, after the compile: Modify() before the writes
    // marks the package dirty. The class defaults are not transactional (no undo entry) and the change journal skips
    // default objects.
    FMcpOwnTransaction Step(FText::FromString(TEXT("Set Interaction Defaults")));
    if (CDO)
    {
        CDO->Modify();
    }
    int32 NotApplied = 0;
    for (const FInteractionVar& Var : Vars)
    {
        if (!Var.Value.IsValid())
        {
            continue;
        }
        FProperty* Prop = CDO ? CDO->GetClass()->FindPropertyByName(Var.Name) : nullptr;
        FString ApplyError;
        if (!Prop || !ApplyJsonValueToProperty(CDO, Prop, Var.Value, ApplyError))
        {
            ++NotApplied;
        }
    }
    return NotApplied;
}

void ConfigureInteractionShape(UObject* Template, float Size)
{
    UShapeComponent* Shape = Cast<UShapeComponent>(Template);
    if (!Shape || Size <= 0.0f)
    {
        return;
    }
    // configure_interaction_trace reshapes an existing template: Modify() first, inside the caller's open step, so the
    // edit can be undone (the change journal skips templates).
    Shape->Modify();
    if (USphereComponent* Sphere = Cast<USphereComponent>(Shape))
    {
        Sphere->SetSphereRadius(Size);
    }
    else if (UBoxComponent* Box = Cast<UBoxComponent>(Shape))
    {
        Box->SetBoxExtent(FVector(Size));
    }
    else if (UCapsuleComponent* Capsule = Cast<UCapsuleComponent>(Shape))
    {
        Capsule->SetCapsuleSize(Size, Size * 2.0f);
    }
    Shape->SetCollisionProfileName(TEXT("OverlapAll"));
    Shape->SetGenerateOverlapEvents(true);
}

UBlueprint* CreateInteractableBlueprint(
    UEngineWireSubsystem* Subsystem, const FString& RequestId,
    TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& Payload,
    const TCHAR* DefaultFolder, const TCHAR* Noun, std::initializer_list<FInteractionNode> Nodes)
{
    const FString Name = GetJsonStringField(Payload, TEXT("name"));
    if (Name.IsEmpty())
    {
        Subsystem->SendAutomationError(Socket, RequestId, TEXT("Missing required parameter: name"), TEXT("MISSING_PARAMETER"));
        return nullptr;
    }
    FString PackageName;
    FString PathError;
    if (!ValidateAssetCreationPath(GetJsonStringField(Payload, TEXT("folder"), DefaultFolder), Name, PackageName, PathError))
    {
        Subsystem->SendAutomationError(Socket, RequestId, PathError, TEXT("INVALID_PATH"));
        return nullptr;
    }
    // A package that is not loaded is recreated empty by CreatePackage, so the save below would overwrite the asset.
    if (McpAssetExists(PackageName))
    {
        Subsystem->SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("A %s asset already exists at %s. Choose a different name or folder."), Noun, *PackageName),
            TEXT("ASSET_ALREADY_EXISTS"));
        return nullptr;
    }
    UPackage* Package = McpCreatePackageOrNull(PackageName);
    if (!Package)
    {
        Subsystem->SendAutomationError(Socket, RequestId, TEXT("Failed to create package"), TEXT("PACKAGE_CREATE_FAILED"));
        return nullptr;
    }
    UBlueprint* Blueprint = McpNewBlueprint(Package, *FPackageName::GetShortName(PackageName), AActor::StaticClass());
    if (!Blueprint)
    {
        Subsystem->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Failed to create %s blueprint"), Noun), TEXT("BLUEPRINT_CREATE_FAILED"));
        return nullptr;
    }

    // AddChildNode, not AddNode + SetParent: AddNode registers a root and SetParent only records a parent
    // name, which left orphan roots and FixupRootNodeParentReferences warnings at compile time.
    USimpleConstructionScript* SCS = Blueprint->SimpleConstructionScript;
    TMap<FString, USCS_Node*> Created;
    USCS_Node* Root = nullptr;
    for (const FInteractionNode& Spec : Nodes)
    {
        USCS_Node** Parent = Spec.Parent ? Created.Find(Spec.Parent) : nullptr;
        USCS_Node* Node = McpAddScsNode(SCS, Spec.Class, Spec.Name, Root ? (Parent ? *Parent : Root) : nullptr);
        ConfigureInteractionShape(Node->ComponentTemplate, Spec.TriggerSize);
        Root = Root ? Root : Node;
        Created.Add(Spec.Name, Node);
    }
    return Blueprint;
}

UBlueprint* LoadInteractableBlueprint(
    UEngineWireSubsystem* Subsystem, const FString& RequestId,
    TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& Payload,
    const TCHAR* PathField, const TCHAR* Noun, std::initializer_list<const TCHAR*> RequiredNodes)
{
    const FString Path = GetJsonStringField(Payload, PathField);
    if (Path.IsEmpty())
    {
        // An empty path used to reach LoadBlueprintAsset, which answered "BLUEPRINT_NOT_FOUND: Empty request".
        Subsystem->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Missing required parameter '%s'"), PathField), TEXT("MISSING_PARAMETER"));
        return nullptr;
    }
    FString ResolvedPath;
    FString LoadError;
    UBlueprint* Blueprint = LoadBlueprintAsset(Path, ResolvedPath, LoadError);
    if (!Blueprint)
    {
        Subsystem->SendAutomationError(Socket, RequestId, LoadError, TEXT("BLUEPRINT_NOT_FOUND"));
        return nullptr;
    }
    TArray<FString> Expected;
    bool bAllFound = true;
    for (const TCHAR* Required : RequiredNodes)
    {
        Expected.Add(Required);
        bAllFound = bAllFound && Blueprint->SimpleConstructionScript &&
            Blueprint->SimpleConstructionScript->GetAllNodes().ContainsByPredicate(
                [Required](const USCS_Node* Node) { return Node && Node->GetVariableName().ToString() == Required; });
    }
    if (!bAllFound)
    {
        Subsystem->SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("%s is not a %s blueprint: expected SCS nodes %s. Run create_%s_actor first, or target the %s asset."),
                *ResolvedPath, Noun, *FString::Join(Expected, TEXT(" and ")), Noun, Noun),
            TEXT("INVALID_OBJECT_TYPE"));
        return nullptr;
    }
    return Blueprint;
}

void SendInteractableResult(
    UEngineWireSubsystem* Subsystem, const FString& RequestId,
    TSharedPtr<FMcpBridgeWebSocket> Socket, UBlueprint* Blueprint,
    TSharedPtr<FJsonObject> Result, TArray<FString> Changes, const FString& Message)
{
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    const bool bSaved = McpSafeAssetSave(Blueprint);
    if (bSaved)
    {
        Changes.Add(TEXT("saved"));
    }
    Result->SetBoolField(TEXT("saved"), bSaved);
    McpHandlerUtils::AddVerification(Result, Blueprint);
    AddMutationEvidence(Result, Blueprint, Changes);
    Subsystem->SendAutomationResponse(Socket, RequestId, true, Message, Result);
}
}
