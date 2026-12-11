// Copyright (c) 2025 EngineWire Contributors
//
// What the change journal says a request touched, as derived variables of its root scope. Two of them are frame and
// durability conditions in the variable language, so the miner treats them like any other: @frame/unnamed# counts the
// rows the request changed that neither it nor its reply names (a JML-style modifies clause, inferred: a capability
// that never touched anything unnamed in every observed run is held to that), and @save/unsaved# counts the packages
// it changed and left unsaved in a call that saved something (a call that saves what it changed keeps every package
// the change spans, or the next start loads a mesh whose skeleton never had the new bones).

#include "Domains/Debug/WriteContracts/McpWriteContractsTypes.h"

#include "Core/Journal/McpChangeJournal.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Actor.h"
#include "UObject/Package.h"

namespace McpWriteContracts
{
namespace
{
// /Game/A/B.B, /Game/A/B and /Game/A/B.B:PersistentLevel.Light are in one package: the package ends at the first dot of
// the last path part (an actor's own dotted name, or a world named apart from its package, /Temp/Untitled_2.Untitled,
// follows it). Names compare without case, as the engine finds them.
FString PackageOf(const FString& Text)
{
    FString Out = Text;
    int32 Colon = INDEX_NONE;
    if (Out.FindChar(TEXT(':'), Colon))
    {
        Out.LeftInline(Colon);
    }
    int32 Slash = INDEX_NONE;
    const int32 Dot = Out.StartsWith(TEXT("/")) && Out.FindLastChar(TEXT('/'), Slash) ? Out.Find(TEXT("."), ESearchCase::CaseSensitive, ESearchDir::FromStart, Slash) : INDEX_NONE;
    if (Dot != INDEX_NONE)
    {
        Out.LeftInline(Dot);
    }
    return Out.ToLower();
}

void Strings(const TSharedPtr<FJsonValue>& Value, TSet<FString>& Out, int32 Depth)
{
    if (!Value.IsValid() || Depth > 10 || Out.Num() > 4096)
    {
        return;
    }
    if (Value->Type == EJson::String)
    {
        const FString Text = Value->AsString();
        Out.Add(Text.ToLower());
        Out.Add(PackageOf(Text));
        // A path inside a sentence names its object too ("X (its references in /Game/A/M_B are now None)").
        // (A plain scan: FString::Find clamps its start to the last character, so a text ending in '/' found it forever.)
        for (int32 Start = 0; Start < Text.Len() && Out.Num() <= 4096; ++Start)
        {
            if (Text[Start] != TEXT('/') ||
                (Start > 0 && !FChar::IsWhitespace(Text[Start - 1]) && !FCString::Strchr(TEXT("([,;:'\"`="), Text[Start - 1])))
            {
                continue;
            }
            int32 End = Start + 1;
            while (End < Text.Len() && !FChar::IsWhitespace(Text[End]) && !FCString::Strchr(TEXT(")],;'\"`"), Text[End]))
            {
                ++End;
            }
            const FString Token = Text.Mid(Start, End - Start);
            Out.Add(Token.ToLower());
            Out.Add(PackageOf(Token));
            Start = End; // the next path starts after this one
        }
    }
    else if (Value->Type == EJson::Array)
    {
        for (const TSharedPtr<FJsonValue>& Item : Value->AsArray())
        {
            Strings(Item, Out, Depth + 1);
        }
    }
    else if (Value->Type == EJson::Object)
    {
        for (const auto& Pair : Value->AsObject()->Values)
        {
            Strings(Pair.Value, Out, Depth + 1);
        }
    }
}

bool Named(const McpChangeJournal::FRequestTouch& Touch, const TSet<FString>& Names)
{
    const FString Package = PackageOf(Touch.Path);
    if (Names.Contains(Touch.Path.ToLower()) || Names.Contains(Package))
    {
        return true;
    }
    // A folder the request or reply names names what is in it (a folder delete changes every asset under it).
    FString Folder = Package;
    int32 Slash = INDEX_NONE;
    while (Folder.FindLastChar(TEXT('/'), Slash) && Slash > 0)
    {
        Folder.LeftInline(Slash);
        if (Names.Contains(Folder) || Names.Contains(Folder + TEXT("/")))
        {
            return true;
        }
    }
    const AActor* Actor = Touch.Actor.Get();
    return Actor && (Names.Contains(Actor->GetActorLabel().ToLower()) || Names.Contains(Actor->GetName().ToLower()));
}

void Count(FScopeRead& Root, const TCHAR* Name, int32 Value)
{
    Root.Vars.Add(Name, MakeShared<FJsonValueNumber>(Value));
}
} // namespace

void AddTouchCounts(const TArray<McpChangeJournal::FRequestTouch>& Touches, const TSharedPtr<FJsonObject>& Payload,
                    const TSharedPtr<FJsonObject>& Reply, FScopeRead& Root)
{
    TSet<FString> Names;
    Strings(MakeShared<FJsonValueObject>(Payload.IsValid() ? Payload : MakeShared<FJsonObject>()), Names, 0);
    if (Reply.IsValid())
    {
        Strings(MakeShared<FJsonValueObject>(Reply), Names, 0);
    }
    for (const FObjectRead& Read : Root.Objects)
    {
        if (const UObject* Object = Read.Object.Get())
        {
            Names.Add(Object->GetPathName().ToLower());
            Names.Add(PackageOf(Object->GetPathName()));
            // A derived count of the call's own effect, not a property: no class default stands in for it.
            if (const UBlueprint* Blueprint = Cast<UBlueprint>(Object)) Root.Vars.Add(Read.Key + TEXT("/@unreached#"), MakeShared<FJsonValueNumber>(UnreachedNodes(*Blueprint)));
        }
    }
    int32 Added = 0, AddedAssets = 0, Modified = 0, Deleted = 0, Saved = 0, Unnamed = 0, Unsaved = 0;
    for (const McpChangeJournal::FRequestTouch& Touch : Touches)
    {
        Added += Touch.bActor && Touch.bAdded;
        AddedAssets += !Touch.bActor && Touch.bAdded;
        Modified += Touch.bModified;
        Deleted += Touch.bDeleted;
        Saved += !Touch.bActor && Touch.bSaved;
        Unnamed += !Named(Touch, Names);
        Unsaved += !Touch.bActor && !Touch.bSaved && !Touch.bDeleted && (Touch.bModified || Touch.bAdded);
    }
    Count(Root, TEXT("@touch/added#"), Added);
    Count(Root, TEXT("@touch/addedAssets#"), AddedAssets);
    Count(Root, TEXT("@touch/modified#"), Modified);
    Count(Root, TEXT("@touch/deleted#"), Deleted);
    Count(Root, TEXT("@touch/saved#"), Saved);
    Count(Root, TEXT("@frame/unnamed#"), Unnamed);
    if (Saved > 0)
    {
        Count(Root, TEXT("@save/unsaved#"), Unsaved);
        // An asset the call names and leaves with unsaved changes while it saves others: the saved ones may point at
        // state only memory holds (a mesh saved against a skeleton whose new bones were never written).
        for (const FObjectRead& Read : Root.Objects)
        {
            const UObject* Object = Read.Object.Get();
            const UPackage* Package = Object ? Object->GetOutermost() : nullptr;
            if (Package && Package != GetTransientPackage() && !Package->HasAnyFlags(RF_Transient) && !Package->ContainsMap() &&
                !Package->GetName().StartsWith(TEXT("/Temp/")))
            {
                Root.Vars.Add(Read.Key + TEXT("/@unsaved"), MakeShared<FJsonValueBoolean>(Package->IsDirty()));
            }
        }
    }
}

// Nodes of a Blueprint's graphs that can never run: an exec input no wire reaches (an impure cast the code used as a
// value, a call left out of the flow). Wires are not reflected properties, so the walk does not see them otherwise.
int32 UnreachedNodes(const UBlueprint& Blueprint)
{
    TArray<UEdGraph*> Graphs;
    Blueprint.GetAllGraphs(Graphs);
    int32 Count = 0;
    for (const UEdGraph* Graph : Graphs)
    {
        if (!Graph) continue;
        for (const auto& Node : Graph->Nodes)
        {
            if (!Node || !Node->IsNodeEnabled()) continue;
            bool bExecIn = false, bReached = false;
            for (const UEdGraphPin* Pin : Node->Pins)
            {
                if (!Pin || Pin->Direction != EGPD_Input || Pin->PinType.PinCategory != TEXT("exec")) continue;
                bExecIn = true;
                bReached |= Pin->LinkedTo.Num() > 0;
            }
            Count += bExecIn && !bReached ? 1 : 0;
        }
    }
    return Count;
}
} // namespace McpWriteContracts
