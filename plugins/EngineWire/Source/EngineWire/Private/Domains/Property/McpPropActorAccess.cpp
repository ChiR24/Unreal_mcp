#include "Domains/Property/McpPropActorAccess.h"
#include "Domains/Property/McpPropWriteDiff.h"

#include "Core/Compatibility/McpVersionCompatibility.h"

#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonNumbers.h"
#include "Foundation/BridgeHelpers/Actors/McpActorMove.h"
#include "Foundation/BridgeHelpers/Assets/McpMaterialRecompile.h"
#include "Foundation/McpScopedEditorTransaction.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphSchema.h"
#include "K2Node.h"

#include "Materials/Material.h"
#include "Materials/MaterialFunction.h"
#include "NiagaraCommon.h"
#include "NiagaraSystem.h"

namespace McpPropertyActorAccess
{
namespace
{
// The reply every actor shortcut sends: the property, the value that landed, the diff from the one it replaced
// (McpPropertyDiff::AddWriteDiff), and saved:false - a level actor reaches disk only with its level.
bool SendActorWrite(UEngineWireSubsystem& Subsystem, const FString& RequestId,
                    TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& PropertyName, AActor* Actor,
                    const TSharedPtr<FJsonValue>& Value, const TSharedPtr<FJsonValue>& Before, bool bChanged,
                    const TCHAR* Message)
{
    TSharedPtr<FJsonObject> ResultPayload = McpHandlerUtils::CreateResultObject();
    ResultPayload->SetStringField(TEXT("propertyName"), PropertyName);
    ResultPayload->SetBoolField(TEXT("saved"), false);
    const UWorld* World = Actor ? Actor->GetWorld() : nullptr;
    ResultPayload->SetStringField(TEXT("saveSkippedReason"), World && World->IsPlayInEditor()
        ? TEXT("a running-game actor has nothing to save; the change lasts until PIE stops")
        : TEXT("level content is saved with its level"));
    ResultPayload->SetField(TEXT("value"), Value);
    McpPropertyDiff::AddWriteDiff(*ResultPayload, Before, bChanged);
    McpHandlerUtils::AddVerification(ResultPayload, Actor);
    Subsystem.SendAutomationResponse(Socket, RequestId, true, Message, ResultPayload);
    return true;
}
}

bool IsActorTransformProperty(const FString& PropertyName)
{
    return PropertyName.Equals(TEXT("ActorLocation"), ESearchCase::IgnoreCase) ||
        PropertyName.Equals(TEXT("ActorRotation"), ESearchCase::IgnoreCase) ||
        PropertyName.Equals(TEXT("ActorScale"), ESearchCase::IgnoreCase) ||
        PropertyName.Equals(TEXT("ActorScale3D"), ESearchCase::IgnoreCase);
}

bool TryHandleSetActorProperty(
    UEngineWireSubsystem& Subsystem,
    const FString& RequestId,
    const FString& PropertyName,
    const TSharedPtr<FJsonObject>& Payload,
    const TSharedPtr<FJsonValue>& ValueField,
    AActor* Actor,
    bool bIsClassDefaultObject,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    if (bIsClassDefaultObject && IsActorTransformProperty(PropertyName))
    {
        Subsystem.SendAutomationError(RequestingSocket, RequestId,
            TEXT("Cannot modify runtime transform on a Blueprint CDO. Edit defaults on the root component or SCS template instead."),
            TEXT("CDO_TRANSFORM"));
        return true;
    }
    // [100, 200] or "abc" moved the actor to the origin, a number made its scale 1 and a fourth number was dropped, each
    // answered as set.
    if (IsActorTransformProperty(PropertyName) && !McpIsJsonVectorValue(ValueField))
    {
        const bool bRotation = PropertyName.Equals(TEXT("ActorRotation"), ESearchCase::IgnoreCase);
        Subsystem.SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("%s takes %s or exactly three numbers "
            "[%s]; nothing was changed."), *PropertyName, bRotation ? TEXT("{pitch, yaw, roll}") : TEXT("{x, y, z}"),
            bRotation ? TEXT("pitch, yaw, roll") : TEXT("x, y, z")), TEXT("INVALID_VALUE"));
        return true;
    }

    // A move here ran outside any transaction: undo could not take it back, and the reply's placement checks,
    // which watch what a call modifies, never saw the actor move.
    TOptional<FMcpScopedEditorTransaction> Transaction;
    if (IsActorTransformProperty(PropertyName))
    {
        Transaction.Emplace(FText::FromString(TEXT("Set Actor Transform")), EMcpMutationDurability::EditorStateOnly,
                            TArray<UObject*>{Actor});
    }

    if (PropertyName.Equals(TEXT("ActorLocation"), ESearchCase::IgnoreCase))
    {
        const FVector NewLoc = ReadJsonVector(ValueField, FVector::ZeroVector);
        const FVector OldLoc = Actor->GetActorLocation();

        Actor->SetActorLocation(NewLoc);
        McpFinishEditorMove(Actor);

        return SendActorWrite(Subsystem, RequestId, RequestingSocket, PropertyName, Actor,
                              MakeShared<FJsonValueObject>(McpHandlerUtils::VectorToJson(NewLoc)),
                              MakeShared<FJsonValueObject>(McpHandlerUtils::VectorToJson(OldLoc)), !OldLoc.Equals(NewLoc),
                              TEXT("Actor location updated."));
    }

    if (PropertyName.Equals(TEXT("ActorRotation"), ESearchCase::IgnoreCase))
    {
        const FRotator NewRot = ReadJsonRotator(ValueField, FRotator::ZeroRotator);
        const FRotator OldRot = Actor->GetActorRotation();

        Actor->SetActorRotation(NewRot);
        McpFinishEditorMove(Actor);

        return SendActorWrite(Subsystem, RequestId, RequestingSocket, PropertyName, Actor,
                              MakeShared<FJsonValueObject>(McpHandlerUtils::RotatorToJson(NewRot)),
                              MakeShared<FJsonValueObject>(McpHandlerUtils::RotatorToJson(OldRot)), !OldRot.Equals(NewRot),
                              TEXT("Actor rotation updated."));
    }

    if (PropertyName.Equals(TEXT("ActorScale"), ESearchCase::IgnoreCase) ||
        PropertyName.Equals(TEXT("ActorScale3D"), ESearchCase::IgnoreCase))
    {
        const FVector NewScale = ReadJsonVector(ValueField, FVector::OneVector);
        const FVector OldScale = Actor->GetActorScale3D();

        Actor->SetActorScale3D(NewScale);
        McpFinishEditorMove(Actor);

        return SendActorWrite(Subsystem, RequestId, RequestingSocket, PropertyName, Actor,
                              MakeShared<FJsonValueObject>(McpHandlerUtils::VectorToJson(NewScale)),
                              MakeShared<FJsonValueObject>(McpHandlerUtils::VectorToJson(OldScale)), !OldScale.Equals(NewScale),
                              TEXT("Actor scale updated."));
    }

    if (!bIsClassDefaultObject && PropertyName.Equals(TEXT("bHidden"), ESearchCase::IgnoreCase))
    {
        bool bHidden = GetJsonBoolField(Payload, TEXT("value"), false);
        if (ValueField->Type == EJson::Boolean)
        {
            bHidden = ValueField->AsBool();
        }
        else if (ValueField->Type == EJson::Number)
        {
            bHidden = ValueField->AsNumber() != 0;
        }

        // As the transform shortcuts: one undo step, and the change watch sees the actor change.
        const FMcpScopedEditorTransaction HideStep(FText::FromString(TEXT("Set Actor Hidden")), EMcpMutationDurability::EditorStateOnly,
                                                  TArray<UObject*>{Actor});
        const bool bWasHidden = Actor->IsHidden();
        Actor->SetActorHiddenInGame(bHidden);

        return SendActorWrite(Subsystem, RequestId, RequestingSocket, PropertyName, Actor,
                              MakeShared<FJsonValueBoolean>(bHidden),
                              MakeShared<FJsonValueBoolean>(bWasHidden), bWasHidden != bHidden, TEXT("Actor visibility updated."));
    }

    return false;
}

void RefreshNodeAfterEdit(UObject* Edited)
{
    if (UK2Node* K2Node = Cast<UK2Node>(Edited))
    {
        // Read only as the node is made anew: an input action node's cached title from its action, a Property Access node's
        // type and thread safety from its Path. With the Path alone written its output had no type, and the next compile
        // closed the editor on it. Not every node: a formula makes its whole graph and its inputs anew.
        const FString Class = K2Node->GetClass()->GetName();
        if (Class == TEXT("K2Node_EnhancedInputAction") || Class == TEXT("K2Node_PropertyAccess"))
        {
            K2Node->ReconstructNode();
            if (UEdGraph* Graph = K2Node->GetGraph())
            {
                if (const UEdGraphSchema* Schema = Graph->GetSchema())
                {
                    Schema->ForceVisualizationCacheClear();
                }
                Graph->NotifyGraphChanged();
            }
        }
    }
}

bool RefreshMaterialHostAfterEdit(UObject* Edited)
{
    // An expression's own PostEditChange never reaches its material, and the parameter lists instances read
    // come from the material's cached expression data, which only the material's PostEditChange rebuilds (and
    // recompiles): a renamed parameter stayed invisible to every instance until some other call did this.
    UObject* Host = Edited ? Edited->GetTypedOuter<UMaterial>() : nullptr;
    if (!Host && Edited)
    {
        Host = Edited->GetTypedOuter<UMaterialFunction>();
    }
    if (!Host)
    {
        return false;
    }
    Host->PreEditChange(nullptr);
    McpRecompileMaterialHost(Host);
    return true;
}

bool RefreshNiagaraHostAfterEdit(UObject* Edited)
{
    // A placed effect keeps the render data it was started with, so a renderer property written on its system (a mesh
    // renderer's mesh or pivot) changed nothing on screen until the effect was assigned again. Re-initialize every
    // component running the system, as the Niagara editor does on a change.
    UNiagaraSystem* System = Edited ? Edited->GetTypedOuter<UNiagaraSystem>() : nullptr;
    if (!System)
    {
        return false;
    }
    FNiagaraSystemUpdateContext ReInit(System, true);
    return true;
}
}
