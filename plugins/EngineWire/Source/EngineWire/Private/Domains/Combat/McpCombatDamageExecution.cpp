#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"

#include "Domains/Combat/McpCombatPrivate.h"

namespace
{
// The skeletal mesh a bone-bound hitbox hangs from: an SCS mesh node, else an inherited native
// mesh (a Character's CharacterMesh0). Both null when the Blueprint has none.
void FindHitboxMeshParent(UBlueprint* Blueprint, USCS_Node*& OutNode, USkeletalMeshComponent*& OutNative)
{
    OutNode = nullptr;
    OutNative = nullptr;
    for (USCS_Node* Node : Blueprint->SimpleConstructionScript->GetAllNodes())
    {
        if (Node && Node->ComponentTemplate && Node->ComponentTemplate->IsA<USkeletalMeshComponent>())
        {
            OutNode = Node;
            return;
        }
    }
    if (AActor* CDO = Blueprint->GeneratedClass ? Cast<AActor>(Blueprint->GeneratedClass->GetDefaultObject()) : nullptr)
    {
        OutNative = CDO->FindComponentByClass<USkeletalMeshComponent>();
    }
}

// Re-parent the hitbox node under the mesh and pin it to Bone.
FString AttachHitboxToBone(UBlueprint* Blueprint, UActorComponent* Hitbox, const FName Bone)
{
    USimpleConstructionScript* SCS = Blueprint->SimpleConstructionScript;
    USCS_Node* HitboxNode = nullptr;
    for (USCS_Node* Node : SCS->GetAllNodes())
    {
        if (Node && Node->ComponentTemplate == Hitbox) { HitboxNode = Node; break; }
    }
    USCS_Node* MeshNode = nullptr;
    USkeletalMeshComponent* NativeMesh = nullptr;
    FindHitboxMeshParent(Blueprint, MeshNode, NativeMesh);
    if (!HitboxNode || (!MeshNode && !NativeMesh))
    {
        return FString();
    }
    // The node's own parent and AttachToName change below; Modify() first saves the node for undo, and the change journal
    // records the Blueprint's package as modified (an SCS node is an ordinary object of that package).
    HitboxNode->Modify();
    SCS->RemoveNode(HitboxNode, false);
    if (MeshNode)
    {
        MeshNode->AddChildNode(HitboxNode);
    }
    else
    {
        SCS->AddNode(HitboxNode);
        HitboxNode->SetParent(NativeMesh);
    }
    HitboxNode->AttachToName = Bone;
    return MeshNode ? MeshNode->GetVariableName().ToString() : NativeMesh->GetName();
}

// The hitboxType sent, else that of the hitbox already there, else Capsule: a call that only changed the multiplier of a box
// hitbox put a capsule beside it.
FString HitboxTypeOf(const TSharedPtr<FJsonObject>& Payload, const UBlueprint& Blueprint)
{
    FString Type = GetJsonStringField(Payload, TEXT("hitboxType"));
    for (const TCHAR* Known : {TEXT("Capsule"), TEXT("Box"), TEXT("Sphere")})
    {
        if (Type.IsEmpty() && Blueprint.SimpleConstructionScript && Blueprint.SimpleConstructionScript->FindSCSNode(FName(*(FString(TEXT("Hitbox")) + Known))))
        {
            Type = Known;
        }
    }
    return Type.IsEmpty() ? FString(TEXT("Capsule")) : Type;
}

// Name's default on the class after this call: Value where bWrite (the call sent it, or the variable is new), else the
// one it had. A call that only resized a hitbox put a tuned multiplier back to 1.
template <typename TProperty, typename TValue>
TValue SettleDefault(UBlueprint* Blueprint, const TCHAR* Name, TValue Value, bool bWrite)
{
    if (bWrite)
    {
        McpCombatHandlers::SetVariableDefaultCombat<TProperty>(Blueprint, Name, Value);
    }
    UClass* Class = Blueprint->GeneratedClass;
    const TProperty* Property = Class ? FindFProperty<TProperty>(Class, Name) : nullptr;
    return Property ? Property->GetPropertyValue_InContainer(Class->GetDefaultObject()) : Value;
}
}

namespace McpCombatHandlers
{
bool FCombatActionContext::HandleDamageExecution() const
{
    if (SubAction == TEXT("setup_hitbox_component"))
    {
        UBlueprint* Blueprint = LoadBlueprintOrReply();
        if (!Blueprint)
        {
            return true;
        }
        if (!Blueprint->SimpleConstructionScript)
        {
            SendAutomationError(RequestingSocket, RequestId, TEXT("Blueprint not found."), TEXT("NOT_FOUND"));
            return true;
        }

        const FString HitboxType = HitboxTypeOf(Payload, *Blueprint);
        FString BoneName = GetJsonStringField(Payload, TEXT("hitboxBoneName"), TEXT(""));
        if (!BoneName.IsEmpty())
        {
            // Check before creating anything: a bone needs a skeletal mesh to belong to.
            USCS_Node* MeshNode = nullptr;
            USkeletalMeshComponent* NativeMesh = nullptr;
            FindHitboxMeshParent(Blueprint, MeshNode, NativeMesh);
            if (!MeshNode && !NativeMesh)
            {
                SendAutomationError(RequestingSocket, RequestId,
                    FString::Printf(TEXT("hitboxBoneName '%s' needs a SkeletalMeshComponent on the Blueprint; add one or omit hitboxBoneName."), *BoneName),
                    TEXT("NO_SKELETAL_MESH"));
                return true;
            }
        }
        bool bIsDamageZoneHead = GetJsonBoolField(Payload, TEXT("isDamageZoneHead"), false);
        double DamageMultiplier = GetJsonNumberField(Payload, TEXT("damageMultiplier"), 1.0);
        TSharedPtr<FJsonObject> AppliedHitboxSize = MakeShared<FJsonObject>();
        UActorComponent* CreatedHitbox = nullptr;
        // GetObjectField on an omitted hitboxSize handed back an empty object, so its
        // defaults (34/88, 50) overwrote the component's size. Only what was passed changes.
        const TSharedPtr<FJsonObject>* SizePtr = nullptr;
        const TSharedPtr<FJsonObject> Size = Payload->TryGetObjectField(TEXT("hitboxSize"), SizePtr) && SizePtr ? *SizePtr : nullptr;
        // Modify() records only into an open transaction and a request opens none: the component edits are one step,
        // closed before the compile. A refusal below with nothing written leaves it empty, and an empty step is dropped.
        FMcpOwnTransaction Step(FText::FromString(TEXT("Setup Hitbox")));

        if (HitboxType == TEXT("Capsule"))
        {
            UCapsuleComponent* Hitbox = GetOrCreateSCSComponent<UCapsuleComponent>(Blueprint, TEXT("HitboxCapsule"));
            CreatedHitbox = Hitbox;
            if (Hitbox)
            {
                // Modify() before each size write: the template edit otherwise has no undo entry (the journal skips
                // templates).
                if (Size.IsValid() && Size->HasField(TEXT("radius")))
                {
                    Hitbox->Modify();
                    Hitbox->SetCapsuleRadius(static_cast<float>(Size->GetNumberField(TEXT("radius"))));
                }
                if (Size.IsValid() && Size->HasField(TEXT("halfHeight")))
                {
                    Hitbox->Modify();
                    Hitbox->SetCapsuleHalfHeight(static_cast<float>(Size->GetNumberField(TEXT("halfHeight"))));
                }
                AppliedHitboxSize->SetNumberField(TEXT("radius"), Hitbox->GetUnscaledCapsuleRadius());
                AppliedHitboxSize->SetNumberField(TEXT("halfHeight"), Hitbox->GetUnscaledCapsuleHalfHeight());
            }
        }
        else if (HitboxType == TEXT("Box"))
        {
            UBoxComponent* Hitbox = GetOrCreateSCSComponent<UBoxComponent>(Blueprint, TEXT("HitboxBox"));
            CreatedHitbox = Hitbox;
            if (Hitbox)
            {
                if (Size.IsValid() && Size->HasField(TEXT("extent")))
                {
                    Hitbox->Modify();
                    Hitbox->SetBoxExtent(ExtractVectorField(Size, TEXT("extent"), Hitbox->GetUnscaledBoxExtent()));
                }
                AppliedHitboxSize->SetObjectField(TEXT("extent"), McpHandlerUtils::VectorToJson(Hitbox->GetUnscaledBoxExtent()));
            }
        }
        else if (HitboxType == TEXT("Sphere"))
        {
            USphereComponent* Hitbox = GetOrCreateSCSComponent<USphereComponent>(Blueprint, TEXT("HitboxSphere"));
            CreatedHitbox = Hitbox;
            if (Hitbox)
            {
                if (Size.IsValid() && Size->HasField(TEXT("radius")))
                {
                    Hitbox->Modify();
                    Hitbox->SetSphereRadius(static_cast<float>(Size->GetNumberField(TEXT("radius"))));
                }
                AppliedHitboxSize->SetNumberField(TEXT("radius"), Hitbox->GetUnscaledSphereRadius());
            }
        }

        if (!CreatedHitbox)
        {
            SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("Could not create a %s hitbox; hitboxType must be Capsule, Box or Sphere."), *HitboxType), TEXT("INVALID_ARGUMENT"));
            return true;
        }
        const FString BoneParent = BoneName.IsEmpty() ? FString() : AttachHitboxToBone(Blueprint, CreatedHitbox, FName(*BoneName));

        const bool bNewZone = !FindFProperty<FProperty>(Blueprint->GeneratedClass, TEXT("bIsHeadshotZone"));
        const bool bNewMultiplier = !FindFProperty<FProperty>(Blueprint->GeneratedClass, TEXT("HitboxDamageMultiplier"));
        AddBlueprintVariableCombat(Blueprint, TEXT("bIsHeadshotZone"), MakeBoolPinType());
        AddBlueprintVariableCombat(Blueprint, TEXT("HitboxDamageMultiplier"), MakeFloatPinType());

        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
        Step.Keep();
        McpSafeCompileBlueprint(Blueprint);

        // The variables exist on the class only after the compile: their defaults are a step of their own.
        FMcpOwnTransaction DefaultsStep(FText::FromString(TEXT("Setup Hitbox Defaults")));
        bIsDamageZoneHead = SettleDefault<FBoolProperty>(Blueprint, TEXT("bIsHeadshotZone"), bIsDamageZoneHead,
                                                         bNewZone || Payload->HasField(TEXT("isDamageZoneHead")));
        DamageMultiplier = SettleDefault<FDoubleProperty>(Blueprint, TEXT("HitboxDamageMultiplier"), DamageMultiplier,
                                                          bNewMultiplier || Payload->HasField(TEXT("damageMultiplier")));
        DefaultsStep.Keep();

        if (!SaveOrReply(Blueprint))
        {
            return true;
        }

        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("blueprintPath"), Blueprint->GetPathName());
        Result->SetStringField(TEXT("hitboxType"), HitboxType);
        Result->SetObjectField(TEXT("hitboxSize"), AppliedHitboxSize);
        if (!BoneParent.IsEmpty())
        {
            Result->SetStringField(TEXT("hitboxBoneName"), BoneName);
            Result->SetStringField(TEXT("attachedToComponent"), BoneParent);
        }
        Result->SetBoolField(TEXT("isDamageZoneHead"), bIsDamageZoneHead);
        Result->SetNumberField(TEXT("damageMultiplier"), DamageMultiplier);

        McpHandlerUtils::AddVerification(Result, Blueprint);
        SendAutomationResponse(RequestingSocket, RequestId, true, TEXT("Hitbox component configured."), Result);
        return true;
    }

    if (SubAction == TEXT("configure_hit_detection"))
    {
        UBlueprint* Blueprint = LoadBlueprintOrReply();
        if (!Blueprint)
        {
            return true;
        }

        const FString HitboxType = HitboxTypeOf(Payload, *Blueprint);
        double DamageMultiplier = GetJsonNumberField(Payload, TEXT("damageMultiplier"), 1.0);
        // Any other name used to make a sphere while the reply echoed the name asked for.
        if (HitboxType != TEXT("Capsule") && HitboxType != TEXT("Box") && HitboxType != TEXT("Sphere"))
        {
            SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("hitboxType '%s' is not Capsule, Box or Sphere; nothing was changed."), *HitboxType), TEXT("INVALID_ARGUMENT"));
            return true;
        }

        if (HitboxType == TEXT("Capsule"))
        {
            GetOrCreateSCSComponent<UCapsuleComponent>(Blueprint, TEXT("HitboxCapsule"));
        }
        else if (HitboxType == TEXT("Box"))
        {
            GetOrCreateSCSComponent<UBoxComponent>(Blueprint, TEXT("HitboxBox"));
        }
        else
        {
            GetOrCreateSCSComponent<USphereComponent>(Blueprint, TEXT("HitboxSphere"));
        }

        const bool bNewMultiplier = !FindFProperty<FProperty>(Blueprint->GeneratedClass, TEXT("HitboxDamageMultiplier"));
        AddBlueprintVariableCombat(Blueprint, TEXT("HitboxDamageMultiplier"), MakeFloatPinType());
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
        McpSafeCompileBlueprint(Blueprint);

        // damageMultiplier was read and then dropped -- the variable was created
        // but never given the requested value, unlike setup_hitbox_component
        // above, which writes the same variable through the CDO. One undo step, closed before the save.
        FMcpOwnTransaction DefaultsStep(FText::FromString(TEXT("Configure Hit Detection")));
        DamageMultiplier = SettleDefault<FDoubleProperty>(Blueprint, TEXT("HitboxDamageMultiplier"), DamageMultiplier,
                                                          bNewMultiplier || Payload->HasField(TEXT("damageMultiplier")));
        DefaultsStep.Keep();

        if (!SaveOrReply(Blueprint))
        {
            return true;
        }

        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("blueprintPath"), Blueprint->GetPathName());
        Result->SetStringField(TEXT("hitboxType"), HitboxType);
        Result->SetNumberField(TEXT("damageMultiplier"), DamageMultiplier);
        McpHandlerUtils::AddVerification(Result, Blueprint);
        SendAutomationResponse(RequestingSocket, RequestId, true, TEXT("Hit detection configured."), Result);
        return true;
    }

    return false;
}
}
