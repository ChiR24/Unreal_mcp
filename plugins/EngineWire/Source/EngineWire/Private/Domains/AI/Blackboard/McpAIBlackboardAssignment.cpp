#include "Domains/AI/McpAIContext.h"

#include "Domains/BehaviorTree/McpBTPrivate.h"

#include "AIController.h"
#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BlackboardData.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/UnrealType.h"

namespace McpAIHandlers
{
// Implements the "assign_blackboard" action.
bool HandleAssignBlackboard(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    FString ControllerPath = GetJsonStringField(Payload, TEXT("controllerPath"));
    FString BehaviorTreePath = GetJsonStringField(Payload, TEXT("behaviorTreePath"));
    FString BlackboardPath = GetJsonStringField(Payload, TEXT("blackboardPath"));

    if (ControllerPath.IsEmpty() && !BehaviorTreePath.IsEmpty())
    {
        UBehaviorTree* BT = LoadObject<UBehaviorTree>(nullptr, *BehaviorTreePath);
        if (!BT)
        {
            Self->SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("Behavior tree not found: %s"), *BehaviorTreePath), TEXT("NOT_FOUND"));
            return true;
        }

        UBlackboardData* BB = LoadObject<UBlackboardData>(nullptr, *BlackboardPath);
        if (!BB)
        {
            Self->SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("Blackboard not found: %s"), *BlackboardPath), TEXT("NOT_FOUND"));
            return true;
        }

        // A new tree's root node takes a Blackboard from the project as it is placed (the engine's own default), so the
        // one asked for may already be the tree's: then nothing changes and no undo step is kept.
        bool bAlreadyAssigned = BT->BlackboardAsset == BB;
        // The tree's asset field and its graph's root node both name the Blackboard: one undo step for both.
        TArray<UObject*> Edited = {BT};
#if MCP_HAS_BEHAVIOR_TREE_GRAPH
        UBehaviorTreeGraph* BTGraph = Cast<UBehaviorTreeGraph>(BT->BTGraph);
        UBehaviorTreeGraphNode_Root* RootNode = McpBehaviorTreeHandlers::FindBehaviorTreeGraphRoot(BTGraph);
        if (BTGraph)
        {
            for (UObject* Object : TArray<UObject*>{BTGraph, RootNode})
            {
                if (Object)
                {
                    Object->SetFlags(RF_Transactional);
                    Edited.Add(Object);
                }
            }
        }
        bAlreadyAssigned &= !RootNode || RootNode->BlackboardAsset == BB; // the graph's root names it too
#endif
        if (!bAlreadyAssigned)
        {
            const FMcpAssetEdit Edit(TEXT("Assign Blackboard"), Edited, Result);
            BT->BlackboardAsset = BB;
#if MCP_HAS_BEHAVIOR_TREE_GRAPH
            if (RootNode)
            {
                RootNode->BlackboardAsset = BB;
                BTGraph->UpdateBlackboardChange();
            }
#endif
            BT->MarkPackageDirty();
        }
        bool bSaved = McpSafeAssetSave(BT);

        Result->SetStringField(TEXT("behaviorTreePath"), BehaviorTreePath);
        Result->SetStringField(TEXT("blackboardPath"), BlackboardPath);
        Result->SetBoolField(TEXT("saved"), bSaved);
        Result->SetBoolField(TEXT("alreadyAssigned"), bAlreadyAssigned);
        const TCHAR* Message = bAlreadyAssigned ? TEXT("The Behavior Tree already used this Blackboard; nothing changed")
                                                : TEXT("Blackboard assigned to Behavior Tree");
        Result->SetStringField(TEXT("message"), Message);
        McpHandlerUtils::AddVerification(Result, BT);
        Self->SendAutomationResponse(RequestingSocket, RequestId, true, Message, Result);
        return true;
    }

    // The controller actions' loader: any other Blueprint took the success reply below with nothing assigned.
    FString LoadedControllerPath;
    UBlueprint* ControllerBP = LoadControllerBlueprint(Self, RequestId, Payload, RequestingSocket, LoadedControllerPath);
    if (!ControllerBP)
    {
        return true;
    }

    UBlackboardData* BB = LoadObject<UBlackboardData>(nullptr, *BlackboardPath);
    if (!BB)
    {
        Self->SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("Blackboard not found: %s"), *BlackboardPath), TEXT("NOT_FOUND"));
        return true;
    }

    // Set default Blackboard property on the generated class CDO using reflection
    if (ControllerBP->GeneratedClass)
    {
        if (AAIController* CDO = Cast<AAIController>(ControllerBP->GeneratedClass->GetDefaultObject()))
        {
            // Use reflection to find and set Blackboard-related properties
            bool bPropertySet = false;

            // Try to find a UBlackboardData* property on the CDO
            for (TFieldIterator<FObjectProperty> PropIt(ControllerBP->GeneratedClass); PropIt; ++PropIt)
            {
                FObjectProperty* ObjProp = *PropIt;
                if (ObjProp && ObjProp->PropertyClass && ObjProp->PropertyClass->IsChildOf(UBlackboardData::StaticClass()))
                {
                    // Found a BlackboardData property - set it
                    ObjProp->SetObjectPropertyValue(ObjProp->ContainerPtrToValuePtr<void>(CDO), BB);
                    bPropertySet = true;
                    Result->SetStringField(TEXT("propertyName"), ObjProp->GetName());
                    break;
                }
            }

            // If no existing property found, add a Blueprint variable for the Blackboard reference
            if (!bPropertySet)
            {
                // Add a Blueprint variable to store the BlackboardData reference
                FEdGraphPinType PinType;
                PinType.PinCategory = UEdGraphSchema_K2::PC_Object;
                PinType.PinSubCategoryObject = UBlackboardData::StaticClass();

                const FName VarName = TEXT("DefaultBlackboard");
                // The variable is a property of the class only after a compile, which the setter runs first.
                bPropertySet = FBlueprintEditorUtils::AddMemberVariable(ControllerBP, VarName, PinType) &&
                               SetBPVarDefaultValueAI(ControllerBP, VarName, BB->GetPathName());
                Result->SetStringField(TEXT("propertyName"), VarName.ToString());
            }

            Result->SetBoolField(TEXT("propertyAssigned"), bPropertySet);
            Result->SetStringField(TEXT("message"), bPropertySet
                ? TEXT("Blackboard property assigned on CDO (call UseBlackboard in BeginPlay with this asset)")
                : TEXT("Blackboard reference registered (call UseBlackboard in BeginPlay with this asset)"));
        }
    }

    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(ControllerBP);
    bool bSaved = McpSafeAssetSave(ControllerBP);
    Result->SetBoolField(TEXT("saved"), bSaved);
    Result->SetStringField(TEXT("controllerPath"), ControllerPath);
    Result->SetStringField(TEXT("blackboardPath"), BlackboardPath);
    McpHandlerUtils::AddVerification(Result, ControllerBP);
    Self->SendAutomationResponse(RequestingSocket, RequestId, true, TEXT("Blackboard reference set"), Result);
    return true;
}
}
