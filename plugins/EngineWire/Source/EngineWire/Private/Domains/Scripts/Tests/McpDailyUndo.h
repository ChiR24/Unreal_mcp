// McpDailyUndo.h — an edit run alone and taken back once, for the tests that hold a call to one undo step: what it leaves out of
// its step stays behind under the user's Ctrl+Z, and a second step takes back somebody else's work.
#pragma once

#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/PointLightComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "Editor/TransBuffer.h"
#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

struct FMcpDailyEdit
{
    const TCHAR* What;
    const TCHAR* Script;
    bool bAsks = false; // the step asks for consent
};

inline int32 McpDailyUndoSteps()
{
    return GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount();
}

/** Runs each edit alone and takes it back once; State tells all that must be as before. */
inline void McpDailyUndoEach(FMcpDaily& Daily, TConstArrayView<FMcpDailyEdit> Edits, TFunctionRef<FString()> State)
{
    for (const FMcpDailyEdit& Edit : Edits)
    {
        const FString Before = State();
        const int32 Steps = McpDailyUndoSteps();
        FString Capability = Edit.Script;
        Capability.RemoveFromStart(TEXT("("));
        Capability.LeftInline(Capability.Find(TEXT(" ")));
        Daily.Run(Edit.Script, Edit.bAsks ? TArray<FString>{Capability} : TArray<FString>());
        if (Daily.bOff)
        {
            return;
        }
        Daily.Test.TestNotEqual(FString::Printf(TEXT("%s: done"), Edit.What), State(), Before);
        Daily.Test.TestEqual(FString::Printf(TEXT("%s: one step"), Edit.What), McpDailyUndoSteps(), Steps + 1);
        GEditor->UndoTransaction();
        Daily.Test.TestEqual(FString::Printf(TEXT("%s: undone"), Edit.What), State(), Before);
    }
}

/** What a read of the tool answers, as text: Action of Tool on the one thing Field names. */
inline FString McpDailyRead(const TCHAR* Tool, const TCHAR* Action, const TCHAR* Field, const FString& Value)
{
    const TSharedPtr<FJsonObject> Ask = MakeShared<FJsonObject>();
    Ask->SetStringField(TEXT("action"), Action);
    Ask->SetStringField(TEXT("subAction"), Action);
    Ask->SetStringField(Field, Value);
    const FString Id = TEXT("daily-undo-read");
    const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&] { GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, Tool, Ask, nullptr); }, false);
    FString Said = Reply.Message;
    if (Reply.bSuccess && Reply.Result.IsValid())
    {
        FJsonSerializer::Serialize(Reply.Result.ToSharedRef(), TJsonWriterFactory<>::Create(&Said));
    }
    return Said;
}

/** A Blueprint's variables with their defaults, its components and its graphs with what is wired and typed in. */
inline FString McpDailyStateOf(const UBlueprint& Blueprint)
{
    FString Said;
    for (const FBPVariableDescription& Variable : Blueprint.NewVariables)
    {
        const FProperty* Property = Blueprint.GeneratedClass->FindPropertyByName(Variable.VarName);
        FString Value;
        if (Property)
        {
            MCP_PROPERTY_EXPORT_TEXT(Property, Value, Property->ContainerPtrToValuePtr<void>(Blueprint.GeneratedClass->GetDefaultObject()), nullptr, nullptr, PPF_None);
        }
        Said += FString::Printf(TEXT("%s %s = %s; "), *Variable.VarName.ToString(), *Variable.VarType.PinCategory.ToString(), *Value);
    }
    for (const USCS_Node* Node : Blueprint.SimpleConstructionScript->GetAllNodes())
    {
        const UPointLightComponent* Light = Cast<UPointLightComponent>(Node->ComponentTemplate);
        Said += FString::Printf(TEXT("%s%s; "), *Node->GetVariableName().ToString(), Light ? *FString::Printf(TEXT(" %g"), Light->Intensity) : TEXT(""));
    }
    TArray<UEdGraph*> Graphs;
    Blueprint.GetAllGraphs(Graphs);
    for (const UEdGraph* Graph : Graphs)
    {
        Said += FString::Printf(TEXT("%s:"), *Graph->GetName());
        for (const UEdGraphNode* Node : Graph->Nodes)
        {
            Said += TEXT(" ") + Node->GetName();
            for (const UEdGraphPin* Pin : Node->Pins)
            {
                Said += Pin->LinkedTo.Num() > 0 ? FString::Printf(TEXT(".%s-%d"), *Pin->PinName.ToString(), Pin->LinkedTo.Num()) : FString();
                Said += Pin->PinName == TEXT("InString") ? TEXT("'") + Pin->DefaultValue + TEXT("'") : FString();
            }
        }
        Said += TEXT("; ");
    }
    return Said;
}
#endif
