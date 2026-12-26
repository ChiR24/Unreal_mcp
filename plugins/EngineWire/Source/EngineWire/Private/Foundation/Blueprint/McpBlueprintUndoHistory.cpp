#include "Foundation/Blueprint/McpBlueprintUndoStep.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPDiag.h"
#include "Foundation/McpOwnTransaction.h"

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Components/ActorComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

namespace
{
// The object itself or one of its outers is an instance of a class a compile replaced: a REINST_ widget, or a text
// block inside its widget tree, which keeps that widget (and what it points at) alive just the same.
const UObject* StaleSelfOrOuter(const UObject* Object)
{
    for (const UObject* At = Object; At; At = At->GetOuter())
    {
        if (!At->IsA<UClass>() && At->GetClass()->HasAnyClassFlags(CLASS_NewerVersionExists))
        {
            return At;
        }
    }
    return nullptr;
}
}

void McpRecordBlueprintEdit(UBlueprint* Blueprint)
{
    if (!Blueprint)
    {
        return;
    }
    FMcpOwnTransaction::Record(Blueprint);
    TArray<UEdGraph*> Graphs;
    Blueprint->GetAllGraphs(Graphs);
    for (UEdGraph* Graph : Graphs)
    {
        FMcpOwnTransaction::Record(Graph);
        // The Modify() of a node made without the flag records nothing: undo left its settings and links as the call set them.
        for (UEdGraphNode* Node : Graph->Nodes)
        {
            if (Node)
            {
                Node->SetFlags(RF_Transactional);
            }
        }
    }
}

void McpRecordClassDefaults(UBlueprint* Blueprint)
{
    UObject* Defaults = Blueprint && Blueprint->GeneratedClass ? Blueprint->GeneratedClass->GetDefaultObject(false) : nullptr;
    if (!Defaults)
    {
        return;
    }
    FMcpOwnTransaction::Record(Blueprint);
    TArray<UObject*> Objects;
    Defaults->GetDefaultSubobjects(Objects);
    Objects.Add(Defaults);
    for (UObject* Object : Objects)
    {
        FMcpOwnTransaction::Record(Object);
    }
}

void McpRecordComponents(UBlueprint* Blueprint)
{
    USimpleConstructionScript* Scs = Blueprint ? Blueprint->SimpleConstructionScript : nullptr;
    if (!Scs)
    {
        return;
    }
    FMcpOwnTransaction::RecordAsset(Scs);
    for (USCS_Node* Node : Scs->GetAllNodes())
    {
        // With the objects a template owns: a perception component keeps each sense's settings in one of them.
        UActorComponent* Template = Node ? Node->ComponentTemplate : nullptr;
        FMcpOwnTransaction::RecordAsset(Template);
    }
}

FMcpBlueprintHandOver::FMcpBlueprintHandOver(UBlueprint* Blueprint, const FString& Edit, void (*Also)(UBlueprint*))
    : FHandOver(FText::FromString(TEXT("Blueprint: ") + Edit),
                Blueprint ? TFunction<void()>([Subject = TWeakObjectPtr<UBlueprint>(Blueprint), Also]()
                {
                    McpRecordBlueprintEdit(Subject.Get());
                    if (Also)
                    {
                        Also(Subject.Get());
                    }
                }) : TFunction<void()>())
{
}

bool McpUndoHistoryHoldsStale(FString& OutHeld)
{
    if (!GEditor || !GEditor->Trans)
    {
        return false;
    }
    // The engine clears the history itself when play ends if it holds a play-session object; a play world torn down
    // by the game's own OpenLevel before then is the one that leaks.
    if (GEditor->Trans->ContainsPieObjects())
    {
        OutHeld = TEXT("an object of the running play session");
        return true;
    }
    UTransBuffer* Buffer = Cast<UTransBuffer>(GEditor->Trans);
    if (!Buffer)
    {
        return false;
    }
    // Every object the history keeps alive, as the garbage collector sees it.
    TArray<UObject*> Held;
    FReferenceFinder Finder(Held, nullptr, false, false, false, false);
    UTransBuffer::AddReferencedObjects(Buffer, Finder);
    for (const UObject* Object : Held)
    {
        if (const UObject* Stale = Object ? StaleSelfOrOuter(Object) : nullptr)
        {
            OutHeld = FString::Printf(TEXT("%s (an instance of %s, a class a compile replaced)"), *Stale->GetPathName(),
                                      *Stale->GetClass()->GetName());
            return true;
        }
    }
    return false;
}
