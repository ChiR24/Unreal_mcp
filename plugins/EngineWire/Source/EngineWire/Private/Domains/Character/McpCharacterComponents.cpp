#include "Domains/Character/McpCharacterHandlers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpScsLookup.h"
#include "Animation/Skeleton.h"

namespace McpCharacterHandlers
{
bool HandleConfigureCapsuleComponent(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket)
{
    const FString BlueprintPath = GetJsonStringField(Payload, TEXT("blueprintPath"));
    UBlueprint* Blueprint = LoadCharacterBlueprint(Self, RequestId, BlueprintPath, Socket);
    if (!Blueprint)
    {
        return true;
    }

    // Setting only the radius used to reset the half-height to 96 (and the
    // other way round); each size now changes only when sent.
    ACharacter* CharCDO = CharacterDefaultsOf(Blueprint);
    UCapsuleComponent* Capsule = CharCDO ? CharCDO->GetCapsuleComponent() : nullptr;
    if (!Capsule)
    {
        Self->SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("%s is not a Character Blueprint with a capsule"), *BlueprintPath), TEXT("NOT_A_CHARACTER"));
        return true;
    }
    // The capsule is a default subobject of the CDO. Modify() marks its package dirty and tells editor listeners; the
    // class defaults are not transactional, so the step records no undo entry, and the change journal skips default
    // objects (the compile and save that follow are what it records).
    FMcpOwnTransaction Step(FText::FromString(TEXT("Configure Capsule")));
    Capsule->Modify();
    if (Payload->HasField(TEXT("capsuleRadius")))
    {
        Capsule->SetCapsuleRadius(static_cast<float>(GetJsonNumberField(Payload, TEXT("capsuleRadius"), 42.0)));
    }
    if (Payload->HasField(TEXT("capsuleHalfHeight")))
    {
        Capsule->SetCapsuleHalfHeight(static_cast<float>(GetJsonNumberField(Payload, TEXT("capsuleHalfHeight"), 96.0)));
    }
    const float CapsuleRadius = Capsule->GetUnscaledCapsuleRadius();
    const float CapsuleHalfHeight = Capsule->GetUnscaledCapsuleHalfHeight();

    FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
    if (!CommitCharacterEdit(Self, RequestId, Blueprint, Socket, Step)) return true;
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("blueprintPath"), BlueprintPath);
    Result->SetNumberField(TEXT("capsuleRadius"), CapsuleRadius);
    Result->SetNumberField(TEXT("capsuleHalfHeight"), CapsuleHalfHeight);
    McpHandlerUtils::AddVerification(Result, Blueprint);
    Self->SendAutomationResponse(Socket, RequestId, true, TEXT("Capsule configured"), Result);
    return true;
}

bool HandleConfigureMeshComponent(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket)
{
    const FString BlueprintPath = GetJsonStringField(Payload, TEXT("blueprintPath"));
    UBlueprint* Blueprint = LoadCharacterBlueprint(Self, RequestId, BlueprintPath, Socket);
    if (!Blueprint)
    {
        return true;
    }

    const FString SkeletalMeshPath = GetJsonStringField(Payload, TEXT("skeletalMeshPath"));
    const FString AnimBPPath = GetJsonStringField(Payload, TEXT("animBlueprintPath"));
    USkeletalMesh* RequestedMesh = nullptr;
    UAnimBlueprint* RequestedAnimBP = nullptr;
    if (!SkeletalMeshPath.IsEmpty())
    {
        RequestedMesh = LoadObject<USkeletalMesh>(nullptr, *SkeletalMeshPath);
        if (!RequestedMesh)
        {
            Self->SendAutomationError(Socket, RequestId,
                FString::Printf(TEXT("Skeletal mesh not found: %s"), *SkeletalMeshPath), TEXT("ASSET_NOT_FOUND"));
            return true;
        }
    }
    if (!AnimBPPath.IsEmpty())
    {
        RequestedAnimBP = LoadObject<UAnimBlueprint>(nullptr, *AnimBPPath);
        if (!RequestedAnimBP || !RequestedAnimBP->GeneratedClass)
        {
            Self->SendAutomationError(Socket, RequestId,
                FString::Printf(TEXT("Animation Blueprint not found: %s"), *AnimBPPath), TEXT("ASSET_NOT_FOUND"));
            return true;
        }
    }

    bool bSkeletalMeshAssigned = false;
    bool bAnimBlueprintAssigned = false;
    ACharacter* CharCDO = CharacterDefaultsOf(Blueprint);
    // An Animation Blueprint made for another skeleton animates nothing: its clips evaluate to the mesh's rest pose,
    // without a warning. A template Animation Blueprint has no skeleton and fits any mesh.
    const USkeletalMesh* TargetMesh = RequestedMesh;
    if (!TargetMesh && CharCDO && CharCDO->GetMesh()) TargetMesh = MCP_SKELETAL_MESH_ASSET(CharCDO->GetMesh());
    const USkeleton* MeshSkeleton = TargetMesh ? TargetMesh->GetSkeleton() : nullptr;
    const USkeleton* AnimSkeleton = RequestedAnimBP ? RequestedAnimBP->TargetSkeleton.Get() : nullptr;
    const bool bAnimFits = !MeshSkeleton || !AnimSkeleton || MCP_SKELETON_COMPATIBLE(MeshSkeleton, AnimSkeleton);
    if (!bAnimFits)
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s animates skeleton %s, which the mesh's skeleton %s "
            "does not take, so the character would stand in its rest pose; nothing was changed."), *AnimBPPath,
            *GetPathNameSafe(AnimSkeleton), *GetPathNameSafe(MeshSkeleton)), TEXT("SKELETON_MISMATCH"));
        return true;
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    FMcpOwnTransaction Step(FText::FromString(TEXT("Configure Character Mesh")));
    if (CharCDO && CharCDO->GetMesh())
    {
        // Before the writes: Modify() marks the package dirty (a default subobject of the CDO: no undo entry, no
        // journal row).
        CharCDO->GetMesh()->Modify();
        if (RequestedMesh)
        {
            CharCDO->GetMesh()->SetSkeletalMesh(RequestedMesh);
            bSkeletalMeshAssigned = true;
        }
        if (RequestedAnimBP)
        {
            CharCDO->GetMesh()->SetAnimInstanceClass(RequestedAnimBP->GeneratedClass);
            bAnimBlueprintAssigned = true;
        }

        if (Payload->HasField(TEXT("meshOffset")))
        {
            CharCDO->GetMesh()->SetRelativeLocation(ExtractVectorField(Payload, TEXT("meshOffset"), FVector::ZeroVector));
        }
        if (Payload->HasField(TEXT("meshRotation")))
        {
            CharCDO->GetMesh()->SetRelativeRotation(ExtractRotatorField(Payload, TEXT("meshRotation"), FRotator::ZeroRotator));
        }
        if (RequestedMesh)
        {
            StandMeshInCapsule(*CharCDO, Payload, Result);
        }
    }

    FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
    if (!CommitCharacterEdit(Self, RequestId, Blueprint, Socket, Step)) return true;
    Result->SetStringField(TEXT("blueprintPath"), BlueprintPath);
    if (!SkeletalMeshPath.IsEmpty())
    {
        Result->SetStringField(TEXT("skeletalMesh"), SkeletalMeshPath);
        Result->SetBoolField(TEXT("skeletalMeshAssigned"), bSkeletalMeshAssigned);
    }
    if (!AnimBPPath.IsEmpty())
    {
        Result->SetStringField(TEXT("animBlueprint"), AnimBPPath);
        Result->SetBoolField(TEXT("animBlueprintAssigned"), bAnimBlueprintAssigned);
    }
    McpHandlerUtils::AddVerification(Result, Blueprint);
    Self->SendAutomationResponse(Socket, RequestId, true, TEXT("Mesh configured"), Result);
    return true;
}

bool HandleConfigureCameraComponent(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, FCharacterSocket Socket)
{
    const FString BlueprintPath = GetJsonStringField(Payload, TEXT("blueprintPath"));
    UBlueprint* Blueprint = LoadCharacterBlueprint(Self, RequestId, BlueprintPath, Socket);
    if (!Blueprint)
    {
        return true;
    }

    // view first_person puts the player behind the eyes; an explicit third_person turns the boom's camera back on. With no
    // view the active camera stays as it is, so a call that tunes the arm never switches views.
    const FString View = GetJsonStringField(Payload, TEXT("view"));
    if (View == TEXT("first_person"))
    {
        return HandleFirstPersonCamera(Self, RequestId, Payload, Socket, Blueprint);
    }
    const bool bThirdPerson = View == TEXT("third_person");
    FMcpOwnTransaction Step(FText::FromString(TEXT("Configure Character Camera")));

    // An existing boom changes only in the fields sent: every call used to
    // write all four with their defaults, so setting the arm length alone
    // turned lag off and reset its speed. A new boom starts from the
    // third-person defaults for whatever the call leaves out.
    const auto ApplyArm = [&Payload](USpringArmComponent* Arm, bool bFresh)
    {
        // An existing boom is Modify()'d first: as an SCS template it gets an undo entry (the journal skips templates);
        // as a default subobject of the CDO it gets none.
        Arm->Modify();
        if (bFresh || Payload->HasField(TEXT("springArmLength")))
            Arm->TargetArmLength = static_cast<float>(GetJsonNumberField(Payload, TEXT("springArmLength"), 300.0));
        if (bFresh || Payload->HasField(TEXT("cameraUsePawnControlRotation")))
            Arm->bUsePawnControlRotation = GetJsonBoolField(Payload, TEXT("cameraUsePawnControlRotation"), true);
        if (bFresh || Payload->HasField(TEXT("springArmLagEnabled")))
            Arm->bEnableCameraLag = GetJsonBoolField(Payload, TEXT("springArmLagEnabled"), false);
        if (bFresh || Payload->HasField(TEXT("springArmLagSpeed")))
            Arm->CameraLagSpeed = static_cast<float>(GetJsonNumberField(Payload, TEXT("springArmLagSpeed"), 10.0));
    };
    USpringArmComponent* ConfiguredArm = nullptr;
    bool bHasSpringArm = false;

    for (USCS_Node* Node : Blueprint->SimpleConstructionScript->GetAllNodes())
    {
        if (!Node || !Node->ComponentTemplate)
        {
            continue;
        }
        if (USpringArmComponent* SpringArm = Cast<USpringArmComponent>(Node->ComponentTemplate))
        {
            bHasSpringArm = true;
            ApplyArm(SpringArm, false);
            ConfiguredArm = SpringArm;
            // One flag used to drive BOTH components, which cannot express any
            // working third-person rig: the boom must follow control rotation
            // while the camera stays arm-relative. Both-true made the camera
            // re-apply control rotation on top of the arm, defeating camera lag
            // and collision pull-in; both-false left the boom deaf to look
            // input. The flag is the RIG's (the boom's); a camera parented to a
            // boom is always arm-relative, as in Epic's own template.
            for (USCS_Node* ChildNode : Node->ChildNodes)
            {
                if (UCameraComponent* Camera = Cast<UCameraComponent>(
                        ChildNode ? ChildNode->ComponentTemplate : nullptr))
                {
                    Camera->Modify();
                    Camera->bUsePawnControlRotation = false;
                    Camera->bAutoActivate = Camera->bAutoActivate || bThirdPerson;
                }
            }
        }
    }

    if (!bHasSpringArm)
    {
        USCS_Node* SpringArmNode = McpAddScsNode(Blueprint->SimpleConstructionScript, USpringArmComponent::StaticClass(), FName(TEXT("CameraBoom")));
        if (SpringArmNode)
        {
            if (USpringArmComponent* SpringArm = Cast<USpringArmComponent>(SpringArmNode->ComponentTemplate))
            {
                ApplyArm(SpringArm, true);
                ConfiguredArm = SpringArm;
            }
            if (USCS_Node* CameraNode = McpAddScsNode(Blueprint->SimpleConstructionScript, UCameraComponent::StaticClass(), FName(TEXT("FollowCamera")), SpringArmNode))
            {
                if (UCameraComponent* Camera = Cast<UCameraComponent>(CameraNode->ComponentTemplate))
                {
                    Camera->bUsePawnControlRotation = false;
                }
            }
        }
    }

    if (!ConfiguredArm)
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("Could not create the camera boom"), TEXT("COMPONENT_CREATION_FAILED"));
        return true;
    }
    if (bThirdPerson)
    {
        // Back from first person: its camera stops activating and the player sees the body again.
        for (USCS_Node* Node : Blueprint->SimpleConstructionScript->GetAllNodes())
        {
            UCameraComponent* Camera = Cast<UCameraComponent>(Node ? Node->ComponentTemplate : nullptr);
            if (Camera && Node->GetVariableName() == FirstPersonCameraName())
            {
                Camera->Modify();
                Camera->bAutoActivate = false;
            }
        }
        ACharacter* Character = CharacterDefaultsOf(Blueprint);
        if (Character && Character->GetMesh())
        {
            Character->GetMesh()->Modify();
            Character->GetMesh()->SetOwnerNoSee(false);
        }
    }
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    if (!CommitCharacterEdit(Self, RequestId, Blueprint, Socket, Step)) return true;
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("blueprintPath"), BlueprintPath);
    // Named as the parameters are, each once: the arm's flag went out three times, once as a constant false for the
    // camera that read as if cameraUsePawnControlRotation had been ignored.
    Result->SetNumberField(TEXT("springArmLength"), ConfiguredArm->TargetArmLength);
    Result->SetBoolField(TEXT("springArmUsePawnControlRotation"), ConfiguredArm->bUsePawnControlRotation);
    Result->SetBoolField(TEXT("springArmLagEnabled"), ConfiguredArm->bEnableCameraLag);
    Result->SetNumberField(TEXT("springArmLagSpeed"), ConfiguredArm->CameraLagSpeed);
    if (bThirdPerson)
    {
        Result->SetStringField(TEXT("view"), TEXT("third_person"));
    }
    McpHandlerUtils::AddVerification(Result, Blueprint);
    Self->SendAutomationResponse(Socket, RequestId, true, TEXT("Camera configured"), Result);
    return true;
}
}
