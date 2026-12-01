// Copyright (c) 2025 EngineWire Contributors
//
// audit_metahuman's reader and reply (McpMetaHumanAudit.h). blueprintPath: the Blueprint's component templates (its
// construction script's, each attached to its parent node's, and the native ones of its parent class); actorName: a
// placed actor's components. Grooms and the DNA asset are read by class and member name, so neither HairStrands nor
// RigLogic is linked.

#include "Domains/MetaHuman/Audit/McpMetaHumanAudit.h"

#include "Animation/AnimInstance.h"
#include "Components/LODSyncComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Engine/AssetUserData.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SkeletalMesh.h"
#if MCP_HAS_SKINNED_ASSET_COMMON_HEADER // FSkeletalMeshLODInfo on 5.1+; SkeletalMesh.h includes it only from 5.5
#include "Engine/SkinnedAssetCommon.h"
#endif
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"

namespace McpMetaHumanAudit
{
namespace
{
UObject* Member(const UObject* Owner, const TCHAR* Name)
{
    const FObjectPropertyBase* Property = Owner ? FindFProperty<FObjectPropertyBase>(Owner->GetClass(), Name) : nullptr;
    return Property ? Property->GetObjectPropertyValue_InContainer(Owner) : nullptr;
}

FString PathOf(const UObject* Object)
{
    return Object ? Object->GetPathName() : FString();
}

FMesh ReadMesh(const FString& Component, const USkeletalMesh& Asset)
{
    FMesh Mesh;
    Mesh.Component = Component;
    Mesh.Mesh = Asset.GetPathName();
    const FReferenceSkeleton& Skeleton = Asset.GetRefSkeleton();
    for (int32 Bone = 0; Bone < Skeleton.GetNum() && !Mesh.bFace; ++Bone)
    {
        Mesh.bFace = Skeleton.GetBoneName(Bone).ToString().StartsWith(TEXT("FACIAL_"));
    }
    if (const TArray<UAssetUserData*>* Data = Asset.GetAssetUserDataArray())
    {
        Mesh.bDna = Data->ContainsByPredicate([](const UAssetUserData* Item) { return Item && Item->GetClass()->GetName() == TEXT("DNAAsset"); });
    }
    Mesh.bPostProcess = Asset.GetPostProcessAnimBlueprint() != nullptr;
    const FSkeletalMeshRenderData* Render = const_cast<USkeletalMesh&>(Asset).GetResourceForRendering();
    const FSkeletalMeshModel* Model = const_cast<USkeletalMesh&>(Asset).GetImportedModel();
    for (int32 Index = 0; Index < Asset.GetLODNum(); ++Index)
    {
        FLod& Lod = Mesh.Lods.AddDefaulted_GetRef();
        const FSkeletalMeshLODInfo* Info = Asset.GetLODInfo(Index);
        Lod.ScreenSize = Info ? Info->ScreenSize.Default : 0.0;
        if (Render && Render->LODRenderData.IsValidIndex(Index))
        {
            Lod.Triangles = Render->LODRenderData[Index].GetTotalFaces();
            Lod.MaxInfluences = int32(Render->LODRenderData[Index].GetVertexBufferMaxBoneInfluences());
        }
        for (const FSkelMeshSection& Section : Model && Model->LODModels.IsValidIndex(Index) ? Model->LODModels[Index].Sections : TArray<FSkelMeshSection>())
        {
            for (const FSoftSkinVertex& Vertex : Section.SoftVertices)
            {
                int32 Sum = 0;
                for (int32 Influence = 0; Influence < MAX_TOTAL_INFLUENCES; ++Influence)
                {
                    Sum += Vertex.InfluenceWeights[Influence];
                }
                Lod.Unweighted += Sum == 0 ? 1 : 0;
            }
        }
    }
    return Mesh;
}

struct FReader
{
    FCharacter Character;

    // A component, and the skeletal mesh component it hangs from (its attach parent, or its construction script parent).
    void Read(const UActorComponent* Component, const USceneComponent* Parent)
    {
        const FString Name = Component->GetName().Replace(TEXT("_GEN_VARIABLE"), TEXT(""));
        Character.bLodSync |= Component->IsA<ULODSyncComponent>();
        if (const USkeletalMeshComponent* Skinned = Cast<USkeletalMeshComponent>(Component))
        {
            if (const USkeletalMesh* Asset = MCP_SKELETAL_MESH_ASSET(Skinned))
            {
                Character.Meshes.Add(ReadMesh(Name, *Asset));
            }
            return;
        }
        if (!Component->GetClass()->GetName().Contains(TEXT("GroomComponent")))
        {
            return;
        }
        const USkeletalMeshComponent* On = Cast<USkeletalMeshComponent>(Parent);
        const UObject* Binding = Member(Component, TEXT("BindingAsset"));
        FGroom& Groom = Character.Grooms.AddDefaulted_GetRef();
        Groom.Component = Name;
        Groom.Groom = PathOf(Member(Component, TEXT("GroomAsset")));
        Groom.bBinding = Binding != nullptr;
        Groom.BindingGroom = PathOf(Member(Binding, TEXT("Groom")));
        Groom.BindingTarget = PathOf(Member(Binding, TEXT("TargetSkeletalMesh")));
        Groom.ParentMesh = On ? PathOf(MCP_SKELETAL_MESH_ASSET(On)) : FString();
    }

    void Node(const USCS_Node* Node, const USceneComponent* Parent, const USimpleConstructionScript& Script)
    {
        const UActorComponent* Template = Node ? Node->ComponentTemplate : nullptr;
        if (!Template)
        {
            return;
        }
        const USceneComponent* InheritedParent = Parent;
        if (!Parent && Node->ParentComponentOrVariableName != NAME_None)
        {
            // Attached to a component of the parent class: find it on the class default object.
            const AActor* Defaults = Script.GetOwnerClass() ? Cast<AActor>(Script.GetOwnerClass()->GetDefaultObject()) : nullptr;
            TInlineComponentArray<USceneComponent*> Natives(Defaults);
            for (USceneComponent* Native : Natives)
            {
                InheritedParent = Native->GetFName() == Node->ParentComponentOrVariableName ? Native : InheritedParent;
            }
        }
        Read(Template, InheritedParent);
        for (const USCS_Node* Child : Node->GetChildNodes())
        {
            this->Node(Child, Cast<USceneComponent>(Template), Script);
        }
    }
};
} // namespace

bool Handle(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const FString Path = GetJsonStringField(Payload, TEXT("blueprintPath"));
    const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
    FReader Reader;
    FString Subject;
    if (!Path.IsEmpty())
    {
        FString Normalized, Error;
        const UBlueprint* Blueprint = LoadBlueprintAsset(Path, Normalized, Error);
        if (!Blueprint || !Blueprint->GeneratedClass)
        {
            Bridge->SendAutomationError(Socket, RequestId, Error.IsEmpty() ? FString::Printf(TEXT("No compiled Blueprint at %s."), *Path) : Error, TEXT("NOT_FOUND"));
            return true;
        }
        Subject = Blueprint->GetPathName();
        TInlineComponentArray<UActorComponent*> Natives(Cast<AActor>(Blueprint->GeneratedClass->GetDefaultObject()));
        for (const UActorComponent* Native : Natives)
        {
            const USceneComponent* Scene = Cast<USceneComponent>(Native);
            Reader.Read(Native, Scene ? Scene->GetAttachParent() : nullptr);
        }
        for (const UBlueprint* Level = Blueprint; Level; Level = Cast<UBlueprint>(Level->ParentClass ? Level->ParentClass->ClassGeneratedBy : nullptr))
        {
            for (const USCS_Node* Root : Level->SimpleConstructionScript ? Level->SimpleConstructionScript->GetRootNodes() : TArray<USCS_Node*>())
            {
                Reader.Node(Root, nullptr, *Level->SimpleConstructionScript);
            }
        }
    }
    else if (AActor* Actor = ActorName.IsEmpty() ? nullptr : McpHandlerUtils::FindActorByName(ActorName))
    {
        Subject = Actor->GetActorLabel();
        TInlineComponentArray<UActorComponent*> Components(Actor);
        for (const UActorComponent* Component : Components)
        {
            const USceneComponent* Scene = Cast<USceneComponent>(Component);
            Reader.Read(Component, Scene ? Scene->GetAttachParent() : nullptr);
        }
    }
    else
    {
        Bridge->SendAutomationError(Socket, RequestId, ActorName.IsEmpty() ? TEXT("blueprintPath or actorName is required.") : *FString::Printf(TEXT("No actor named %s."), *ActorName),
                                    ActorName.IsEmpty() ? TEXT("INVALID_ARGUMENT") : TEXT("ACTOR_NOT_FOUND"));
        return true;
    }
    FString AuditError;
    const TArray<FIssue> Issues = Audit(Reader.Character, &AuditError);
    if (!AuditError.IsEmpty())
    {
        Bridge->SendAutomationError(Socket, RequestId, AuditError, TEXT("INTERNAL_ERROR"));
        return true;
    }
    TArray<TSharedPtr<FJsonValue>> Rows;
    int32 Defects = 0;
    for (const FIssue& Issue : Issues)
    {
        Defects += Issue.bDefect ? 1 : 0;
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("check"), Issue.Check);
        Row->SetStringField(TEXT("kind"), Issue.Kind);
        Row->SetBoolField(TEXT("defect"), Issue.bDefect);
        Row->SetStringField(TEXT("subject"), Issue.Subject);
        Row->SetStringField(TEXT("detail"), Issue.Detail);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    TArray<TSharedPtr<FJsonValue>> Meshes;
    for (const FMesh& Mesh : Reader.Character.Meshes)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("component"), Mesh.Component);
        Row->SetStringField(TEXT("mesh"), Mesh.Mesh);
        Row->SetNumberField(TEXT("lods"), Mesh.Lods.Num());
        Row->SetBoolField(TEXT("face"), Mesh.bFace);
        Row->SetBoolField(TEXT("dna"), Mesh.bDna);
        Meshes.Add(MakeShared<FJsonValueObject>(Row));
    }
    TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
    Out->SetStringField(TEXT("verdict"), Defects > 0 ? TEXT("issues") : TEXT("clean"));
    Out->SetStringField(TEXT("subject"), Subject);
    Out->SetArrayField(TEXT("issues"), Rows);
    Out->SetNumberField(TEXT("defects"), Defects);
    Out->SetArrayField(TEXT("meshes"), Meshes);
    Out->SetNumberField(TEXT("grooms"), Reader.Character.Grooms.Num());
    Out->SetBoolField(TEXT("lodSync"), Reader.Character.bLodSync);
    Bridge->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d defect(s) and %d note(s) over %d skeletal mesh(es) and %d groom(s) of %s."),
        Defects, Issues.Num() - Defects, Reader.Character.Meshes.Num(), Reader.Character.Grooms.Num(), *Subject), Out);
    return true;
}
} // namespace McpMetaHumanAudit
