#include "Domains/Log/McpScriptErrors.h"

#include "Components/ActorComponent.h"
#include "Domains/Log/McpLogHistory.h"
#include "Domains/Log/McpLogReaders.h"
#include "Domains/Log/McpScriptErrorCause.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/World.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Reflection/McpPropertyReflection.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetDebugUtilities.h"
#include "Misc/EngineVersionComparison.h"
#include "UObject/Script.h"
#include "UObject/Stack.h"
#include "UObject/UnrealType.h"
#if MCP_HAS_BLUEPRINT_EXCEPTION_INFO_HEADER
#include "Blueprint/BlueprintExceptionInfo.h"  // in UObject/Script.h before 5.4
#endif

namespace
{
constexpr int32 MaxValues = 10;

FString ObjectLabel(const UObject* Object)
{
    if (const AActor* Actor = Cast<AActor>(Object))
    {
        return Actor->GetActorNameOrLabel();
    }
    const AActor* Owner = Object ? Object->GetTypedOuter<AActor>() : nullptr;
    return Owner ? Owner->GetActorNameOrLabel() + TEXT(".") + Object->GetName() : GetNameSafe(Object);
}

// The variables the object's Blueprints declare, as they were when the error first fired. Component handles are left
// out: what a node read wrong is in the state, not in the parts.
TSharedPtr<FJsonObject> BlueprintValues(const UObject* Object)
{
    TSharedPtr<FJsonObject> Values = MakeShared<FJsonObject>();
    for (TFieldIterator<FProperty> It(Object->GetClass()); It && Values->Values.Num() < MaxValues; ++It)
    {
        FProperty* Property = *It;
        const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property);
        const bool bComponent = ObjectProperty && ObjectProperty->PropertyClass &&
            ObjectProperty->PropertyClass->IsChildOf(UActorComponent::StaticClass());
        if (bComponent || !Cast<UBlueprintGeneratedClass>(Property->GetOwnerClass()) ||
            !Property->HasAnyPropertyFlags(CPF_BlueprintVisible))
        {
            continue;
        }
        // Kept small: an error holds its snapshot for the session, and a large array or string was exported whole.
        const void* Data = Property->ContainerPtrToValuePtr<void>(Object);
        const FArrayProperty* Array = CastField<FArrayProperty>(Property);
        const FMapProperty* Map = CastField<FMapProperty>(Property);
        const FSetProperty* Set = CastField<FSetProperty>(Property);
        const int32 Elements = Array ? FScriptArrayHelper(Array, Data).Num() : Map ? FScriptMapHelper(Map, Data).Num() : Set ? FScriptSetHelper(Set, Data).Num() : 0;
        if (Elements > 16)
        {
            Values->SetStringField(Property->GetName(), FString::Printf(TEXT("%d elements"), Elements));
            continue;
        }
        if (TSharedPtr<FJsonValue> Value =
                McpPropertyReflection::ExportPropertyToJsonValueOrText(const_cast<UObject*>(Object), Property))
        {
            FString Text;
            if (Value->TryGetString(Text) && Text.Len() > 200) Value = MakeShared<FJsonValueString>(Text.Left(200) + TEXT("..."));
            Values->SetField(Property->GetName(), Value);
        }
    }
    return Values->Values.Num() > 0 ? Values : nullptr;
}

// Every string a value holds, nested ones included, one per line: what a variable says, not its name.
void McpScriptErrorStrings(const TSharedPtr<FJsonValue>& Value, FString& Out)
{
    if (!Value.IsValid())
    {
        return;
    }
    if (Value->Type == EJson::String)
    {
        Out += Value->AsString() + TEXT("\n");
    }
    else if (Value->Type == EJson::Array)
    {
        for (const TSharedPtr<FJsonValue>& Each : Value->AsArray())
        {
            McpScriptErrorStrings(Each, Out);
        }
    }
    else if (Value->Type == EJson::Object && Value->AsObject().IsValid())
    {
        for (const auto& Field : Value->AsObject()->Values)
        {
            McpScriptErrorStrings(Field.Value, Out);
        }
    }
}
} // namespace

FMcpScriptErrors& FMcpScriptErrors::Get()
{
    static FMcpScriptErrors Instance;
    return Instance;
}

void FMcpScriptErrors::Watch(bool bOn)
{
    if (bOn && !ExceptionHandle.IsValid())
    {
        ExceptionHandle = FBlueprintCoreDelegates::OnScriptException.AddRaw(this, &FMcpScriptErrors::OnScriptException);
        // A new session starts empty; the last one stays readable until then (runtime_report after stop).
        BeginPieHandle = FEditorDelegates::BeginPIE.AddLambda([this](const bool)
        {
            Errors.Reset();
            ByCodeLocation.Reset();
            UnkeptAt.Reset();
        });
    }
    else if (!bOn && ExceptionHandle.IsValid())
    {
        FBlueprintCoreDelegates::OnScriptException.Remove(ExceptionHandle);
        FEditorDelegates::BeginPIE.Remove(BeginPieHandle);
        ExceptionHandle.Reset();
        BeginPieHandle.Reset();
    }
}

// The engine broadcasts script exceptions on the game thread only, where every reader below also runs.
void FMcpScriptErrors::OnScriptException(
    const UObject* ActiveObject, const FFrame& StackFrame, const FBlueprintExceptionInfo& Info)
{
    const EBlueprintExceptionType::Type Type = Info.GetType();
    if (Type == EBlueprintExceptionType::Breakpoint || Type == EBlueprintExceptionType::Tracepoint ||
        Type == EBlueprintExceptionType::WireTracepoint || !StackFrame.Node)
    {
        return;
    }
    const UWorld* World = ActiveObject ? ActiveObject->GetWorld() : nullptr;
    if (!World || (World->WorldType != EWorldType::PIE && World->WorldType != EWorldType::Game))
    {
        return;
    }
    // The offset FKismetDebugUtilities reads the node from: Code has already stepped past the failing opcode.
    const int32 Offset = static_cast<int32>(StackFrame.Code - StackFrame.Node->Script.GetData()) - 1;
    const TPair<FObjectKey, int32> Key(FObjectKey(StackFrame.Node), Offset);
    if (const int32* Index = ByCodeLocation.Find(Key))
    {
        Record(Errors[*Index], ActiveObject, StackFrame, Info);
        return;
    }
    if (Errors.Num() >= MaxErrors)
    {
        // A session describes its first MaxErrors distinct errors and counts the rest (Unkept), each with its Blueprint
        // and the packages of the objects that raised it, so a caller held to paths counts only its own.
        FUnkept& Unkept = UnkeptAt.FindOrAdd(Key);
        Unkept.BlueprintPath = StackFrame.Node->GetOutermost()->GetName();
        Unkept.Packages.Add(McpCapabilityPrincipal::PackageCountedFor(ActiveObject));
        return;
    }
    ByCodeLocation.Add(Key, Errors.Num());
    FError& Error = Errors.AddDefaulted_GetRef();
    Error.Function = StackFrame.Node->GetName();
    Error.BlueprintPath = StackFrame.Node->GetOutermost()->GetName();
    if (const UEdGraphNode* Node =
            FKismetDebugUtilities::FindSourceNodeForCodeLocation(ActiveObject, StackFrame.Node, Offset, true))
    {
        Error.Node = Node->GetNodeTitle(ENodeTitleType::ListView).ToString();
        Error.NodeId = Node->NodeGuid.ToString();
        Error.Graph = GetNameSafe(Node->GetGraph());
        if (const UBlueprint* Blueprint = FBlueprintEditorUtils::FindBlueprintForNode(Node))
        {
            Error.BlueprintPath = Blueprint->GetOutermost()->GetName();
        }
    }
    Record(Error, ActiveObject, StackFrame, Info);
}

// What the hit said is read only when its source has nothing readable yet, since reading the cause walks the Blueprint's
// graphs: once per level, again only after a hit whose names could not be looked up.
void FMcpScriptErrors::Record(FError& Error, const UObject* ActiveObject, const FFrame& StackFrame, const FBlueprintExceptionInfo& Info)
{
    AddHit(Error, McpCapabilityPrincipal::PackageCountedFor(ActiveObject), ObjectLabel(ActiveObject),
        ActiveObject->GetWorld()->GetTimeSeconds(), [ActiveObject, &StackFrame, &Info]()
    {
        FString Message = Info.GetDescription().ToString();
        int32 LineEnd = INDEX_NONE;
        if (Message.FindChar(TEXT('\n'), LineEnd))
        {
            Message.LeftInline(LineEnd);
        }
        Message.TrimStartAndEndInline();
        return MakeSaid(Message, BlueprintValues(ActiveObject), McpScriptErrorCause::Diagnose(ActiveObject, StackFrame, Info));
    });
}

// A hit keeps its object's package, and a named object its own, so a reader held to paths is told of only its own. Its
// time goes to its own source's Recent; past MaxHitsKept in all, the source keeping the most times gives up its oldest
// half (a tie the hit's own), so another level's flood never pushes out a level's few recent hits.
void FMcpScriptErrors::AddHit(FError& Error, const FString& Package, const FString& Label, double GameSeconds, TFunctionRef<FSaid()> Read)
{
    int32 Source = Error.Sources.IndexOfByPredicate([&Package](const FSource& Each) { return Each.Package == Package; });
    const bool bNew = Source == INDEX_NONE;
    if (bNew)
    {
        Source = Error.Sources.Add({Package, 0, GameSeconds, 0});
    }
    FSource& From = Error.Sources[Source];
    if (bNew || IsUnread(From.Said))
    {
        From.Said = Read();
    }
    ++From.Count;
    From.Recent.Add(FMcpLogHistory::Now());
    if (++Error.HitsKept > MaxHitsKept)
    {
        FSource* Busiest = &From;
        for (FSource& Each : Error.Sources)
        {
            Busiest = Each.Recent.Num() > Busiest->Recent.Num() ? &Each : Busiest;
        }
        const int32 Drop = FMath::Max(1, Busiest->Recent.Num() / 2);
        Busiest->Dropped = Busiest->Recent[Drop - 1];
        Busiest->Recent.RemoveAt(0, Drop);
        Error.HitsKept -= Drop;
    }
    if (From.Named < MaxObjectsNamed &&
        !Error.Objects.ContainsByPredicate([&](const FNamedObject& Each) { return Each.Source == Source && Each.Label == Label; }))
    {
        Error.Objects.Add({Label, Source});
        ++From.Named;
    }
}

FMcpScriptErrors::FSaid FMcpScriptErrors::MakeSaid(const FString& Message, const TSharedPtr<FJsonObject>& Values,
                                                   const TSharedPtr<FJsonObject>& Cause)
{
    FSaid Out;
    Out.Message = Message;
    Out.Values = Values;
    Out.Cause = Cause;
    Out.TextNamed = McpLogReaders::NamedEach(Cause.IsValid() ? Message + TEXT("\n") + Cause->GetStringField(TEXT("detail")) : Message);
    if (Values.IsValid())
    {
        for (const auto& Variable : Values->Values)
        {
            FString Strings;
            McpScriptErrorStrings(Variable.Value, Strings);
            Out.ValuesNamed.Add(FString(*Variable.Key), McpLogReaders::NamedEach(Strings));
        }
    }
    return Out;
}

bool FMcpScriptErrors::IsUnread(const FSaid& Text)
{
    const auto Unread = [](const FString& Named) { return Named == McpLogReaders::NamesUnread; };
    bool bUnread = Text.TextNamed.ContainsByPredicate(Unread);
    for (const TPair<FString, TArray<FString>>& Variable : Text.ValuesNamed)
    {
        bUnread |= Variable.Value.ContainsByPredicate(Unread);
    }
    return bUnread;
}
