// manage_ai get_live_ai_state: what an AI is doing in Play right now, in one read: the Behavior Tree node it runs, the
// tasks active, and every blackboard key's value; and for any AI, tree or not (one moved by MoveTo calls from timers or
// events), where its path following is taking it and how it moves. The calls are exported and the same in every 5.x.

#include "Domains/AI/McpAIContext.h"

#include "AIController.h"
#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BehaviorTreeComponent.h"
#include "BehaviorTree/BlackboardComponent.h"
#include "BehaviorTree/BTNode.h"
#include "Editor.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "NavigationData.h"
#include "Navigation/PathFollowingComponent.h"

namespace
{
const TCHAR* LiveMoveStatusName(EPathFollowingStatus::Type Status)
{
    switch (Status)
    {
    case EPathFollowingStatus::Waiting: return TEXT("waiting");
    case EPathFollowingStatus::Paused: return TEXT("paused");
    case EPathFollowingStatus::Moving: return TEXT("moving");
    default: return TEXT("idle");
    }
}

// Where the controller's path following takes the pawn (status, destination, path left) and how the pawn moves (speed,
// movement mode); OutSay the short form for the reply's message.
TSharedPtr<FJsonObject> LiveMovement(const AAIController& Controller, FString& OutSay)
{
    const TSharedPtr<FJsonObject> Move = MakeShared<FJsonObject>();
    const APawn* Pawn = Controller.GetPawn();
    const UPathFollowingComponent* Follow = Controller.GetPathFollowingComponent();
    const EPathFollowingStatus::Type Status = Follow ? Follow->GetStatus() : EPathFollowingStatus::Idle;
    Move->SetStringField(TEXT("status"), LiveMoveStatusName(Status));
    OutSay = FString::Printf(TEXT("its path following is %s"), LiveMoveStatusName(Status));
    if (Follow && Pawn && Status != EPathFollowingStatus::Idle)
    {
        const FVector Goal = Follow->GetPathDestination();
        const FNavPathSharedPtr Path = Follow->GetPath();
        const double Left = Path.IsValid() && Path->IsValid() ? double(Path->GetLengthFromPosition(Pawn->GetActorLocation(), Follow->GetNextPathIndex())) : FVector::Dist(Pawn->GetActorLocation(), Goal);
        Move->SetArrayField(TEXT("destination"), {MakeShared<FJsonValueNumber>(FMath::RoundToDouble(Goal.X)), MakeShared<FJsonValueNumber>(FMath::RoundToDouble(Goal.Y)),
                                                  MakeShared<FJsonValueNumber>(FMath::RoundToDouble(Goal.Z))});
        Move->SetNumberField(TEXT("pathLeft"), FMath::RoundToDouble(Left));
        Move->SetNumberField(TEXT("pathPoints"), Path.IsValid() ? Path->GetPathPoints().Num() : 0);
        OutSay = FString::Printf(TEXT("it is %s to (%.0f, %.0f, %.0f), %.0f cm of path left"), LiveMoveStatusName(Status), Goal.X, Goal.Y, Goal.Z, Left);
    }
    if (Pawn)
    {
        Move->SetNumberField(TEXT("speed"), FMath::RoundToDouble(Pawn->GetVelocity().Size()));
        const ACharacter* Character = Cast<ACharacter>(Pawn);
        if (const UCharacterMovementComponent* Moves = Character ? Character->GetCharacterMovement() : nullptr)
        {
            Move->SetStringField(TEXT("movementMode"), Moves->GetMovementName());
        }
    }
    return Move;
}
} // namespace

namespace McpAIHandlers
{
bool HandleGetLiveAIState(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                          TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    if (!McpHandlerUtils::IsPlaySessionRunning())
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("No Play session is running: an AI's live state exists only in Play (control_editor play)."), TEXT("PIE_NOT_RUNNING"));
        return true;
    }
    const FString Name = GetJsonStringField(Payload, TEXT("actorName"));
    AActor* Actor = Name.IsEmpty() ? nullptr : McpHandlerUtils::FindActorByName(Name);
    AAIController* Controller = Cast<AAIController>(Actor);
    if (const APawn* Pawn = Cast<APawn>(Actor))
    {
        Controller = Cast<AAIController>(Pawn->GetController());
    }
    if (!Controller)
    {
        Self->SendAutomationError(Socket, RequestId, Actor
            ? FString::Printf(TEXT("%s is neither an AI controller nor a pawn one possesses."), *Actor->GetActorLabel())
            : FString::Printf(TEXT("No actor named '%s' in the Play world (control_actor list names them)."), *Name),
            Actor ? TEXT("NOT_AI_CONTROLLED") : TEXT("ACTOR_NOT_FOUND"));
        return true;
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("controller"), Controller->GetName());
    Result->SetStringField(TEXT("pawn"), Controller->GetPawn() ? Controller->GetPawn()->GetActorLabel() : FString());
    const UBehaviorTreeComponent* Tree = Cast<UBehaviorTreeComponent>(Controller->GetBrainComponent());
    Result->SetBoolField(TEXT("treeRunning"), Tree && Tree->IsRunning());
    if (Tree)
    {
        const UBehaviorTree* Asset = Tree->GetCurrentTree();
        const UBTNode* Active = Tree->GetActiveNode();
        Result->SetStringField(TEXT("behaviorTree"), Asset ? Asset->GetPathName() : FString());
        Result->SetStringField(TEXT("activeNode"), Active ? Active->GetNodeName() : FString());
        Result->SetStringField(TEXT("activeNodeClass"), Active ? Active->GetClass()->GetName() : FString());
        Result->SetStringField(TEXT("activeTasks"), Tree->DescribeActiveTasks());
    }
    const UBlackboardComponent* Board = Controller->GetBlackboardComponent();
    if (Board && Board->GetBlackboardAsset())
    {
        TSharedPtr<FJsonObject> Keys = MakeShared<FJsonObject>();
        for (int32 Index = 0; Index < Board->GetNumKeys(); ++Index)
        {
            const FBlackboard::FKey Key = static_cast<FBlackboard::FKey>(Index);
            Keys->SetStringField(Board->GetKeyName(Key).ToString(), Board->DescribeKeyValue(Key, EBlackboardDescription::OnlyValue));
        }
        Result->SetStringField(TEXT("blackboard"), Board->GetBlackboardAsset()->GetPathName());
        Result->SetObjectField(TEXT("keys"), Keys);
    }
    FString Say;
    Result->SetObjectField(TEXT("movement"), LiveMovement(*Controller, Say));
    Self->SendAutomationResponse(Socket, RequestId, true, Tree && Tree->IsRunning()
        ? FString::Printf(TEXT("%s runs %s; %s"), *Controller->GetName(), Tree->GetActiveNode() ? *Tree->GetActiveNode()->GetNodeName() : TEXT("no node"), *Say)
        : FString::Printf(TEXT("%s runs no Behavior Tree; %s"), *Controller->GetName(), *Say), Result);
    return true;
}
} // namespace McpAIHandlers
