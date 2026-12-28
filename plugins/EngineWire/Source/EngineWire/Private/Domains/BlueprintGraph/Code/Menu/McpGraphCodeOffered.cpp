// McpGraphCodeOffered.cpp — a node id the menu does not have as it is written: the node it means when only one can be meant, and what
// the menu offers when none or several can; and a bare name, which is a bound one or a variable of the Blueprint.

#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"

#include "BlueprintActionFilter.h"
#include "BlueprintNodeSpawner.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/UnrealType.h"

namespace McpGraphCode
{
namespace Write
{
namespace OfferedParts // named: a unity blob merges files, and anonymous helper names collide
{
// Whose a node is, by its id: an own variable, an own function and an event are each another thing than a library node of
// that title; Class|Name| is another class's member.
FString KindOf(const FString& Id)
{
    for (const TCHAR* Kind : {TEXT("Class|"), TEXT("Variables|"), TEXT("CallFunction|"), TEXT("AddEvent|")})
    {
        if (Id.StartsWith(Kind))
        {
            return FString(Kind);
        }
    }
    return FString();
}

// The class whose function or variable an entry is; null for a library's.
const UClass* MemberOwner(const FMenuEntry& Entry)
{
    FBlueprintActionInfo Info(Entry.Owner, Entry.Spawner);
    const UFunction* const Function = Info.GetAssociatedFunction();
    const FProperty* const Property = Function ? nullptr : Info.GetAssociatedProperty();
    const UClass* const Owner = Function ? (Function->HasAnyFunctionFlags(FUNC_Static) ? nullptr : Function->GetOwnerClass()) : Property ? Property->GetOwnerClass() : nullptr;
    return Owner ? Owner->GetAuthoritativeClass() : nullptr;
}
} // namespace OfferedParts

const UClass* GivenClass(const UEdGraphPin* Pin)
{
    if (!Pin || Pin->PinType.PinCategory != UEdGraphSchema_K2::PC_Object)
    {
        return nullptr;
    }
    const UBlueprint* const Own = Pin->PinType.PinSubCategory == UEdGraphSchema_K2::PSC_Self ? FBlueprintEditorUtils::FindBlueprintForNode(Pin->GetOwningNodeUnchecked()) : nullptr;
    return Own ? (Own->SkeletonGeneratedClass ? Own->SkeletonGeneratedClass.Get() : Own->GeneratedClass.Get()) : Cast<UClass>(Pin->PinType.PinSubCategoryObject.Get());
}

// A native bool goes by its title on the menu, not by its own name (SetEnableCameraLag, not SetbEnableCameraLag); another
// class's member is Class|Character|GetMesh there, the Blueprint's own Variables|Character|GetMesh; and a library title may
// have no bracket where one was guessed (Math|Float|Power(Float)).
TArray<FString> Respelt(const FString& TypeId)
{
    using namespace OfferedParts;
    TArray<FString> Ids;
    int32 Bar = INDEX_NONE;
    if (TypeId.StartsWith(TEXT("|")) || !TypeId.FindLastChar(TEXT('|'), Bar))
    {
        return Ids; // a formula, or no id
    }
    FString Titled = TypeId;
    const FString Verb = TypeId.Mid(Bar + 1, 4);
    if ((Verb.Equals(TEXT("Getb"), ESearchCase::CaseSensitive) || Verb.Equals(TEXT("Setb"), ESearchCase::CaseSensitive)) &&
        TypeId.IsValidIndex(Bar + 5) && FChar::IsUpper(TypeId[Bar + 5]))
    {
        Titled.RemoveAt(Bar + 4);
        Ids.Add(Titled);
    }
    const bool bOwn = Titled.RemoveFromStart(TEXT("Variables|"));
    if (bOwn || Titled.RemoveFromStart(TEXT("Class|")))
    {
        Ids.Add((bOwn ? TEXT("Class|") : TEXT("Variables|")) + Titled);
    }
    // A Blueprint's class goes by the words of its name there: BP_TarnDrive is Class|BPTarnDrive.
    if (TypeId.StartsWith(TEXT("Class|")) && TypeId.Left(Bar).Contains(TEXT("_")))
    {
        Ids.Add(TypeId.Left(Bar).Replace(TEXT("_"), TEXT("")) + TypeId.Mid(Bar));
    }
    int32 Open = INDEX_NONE;
    if (KindOf(TypeId).IsEmpty() && TypeId.FindChar(TEXT('('), Open) && Open > Bar + 1)
    {
        Ids.Add(TypeId.Left(Open));
    }
    return Ids;
}

// A category is guessed far more often than a name (Math|Interpolation|Lerp, which the menu has under Math|Float), or left out
// (|ApplyMove: CallFunction|ApplyMove). A guess stays within its kind; a member asked for as Class|PlayerController|SetViewTargetwithBlend may be filed under a category
// (Game|Player) when it is that class's. With none of that kind it is what the first argument, an object, has by that name: a function of its
// parent (Class|CharacterMovementComponent|StopMovementImmediately: Components|Movement), a variable of its class (Variables|Vehicle|GetMesh: Class|Truck).
// A name alone (AssignGate) is a library's, else the Blueprint's own function or variable.
FString FiledElsewhere(const TArray<FMenuEntry>& Menu, const FString& TypeId, const UEdGraphPin* First)
{
    using namespace OfferedParts;
    for (const FString& Each : Respelt(TypeId))
    {
        if (const FMenuEntry* Told = Menu.FindByPredicate([&Each](const FMenuEntry& Entry) { return Entry.Id == Each; }))
        {
            return Told->Id;
        }
    }
    const FString Kind = KindOf(TypeId);
    const bool bClass = Kind == TEXT("Class|"), bNone = TypeId.StartsWith(TEXT("|")), bAlone = !TypeId.Contains(TEXT("|"));
    TArray<FString> Parts;
    TypeId.ParseIntoArray(Parts, TEXT("|"));
    const auto IsItsOwn = [&Parts](const FMenuEntry& Entry)
    {
        const UFunction* Function = FBlueprintActionInfo(Entry.Owner, Entry.Spawner).GetAssociatedFunction();
        return Function && Parts.Num() == 3 && McpPlainKey(Function->GetOwnerClass()->GetName()) == McpPlainKey(Parts[1]);
    };
    const UClass* const Given = GivenClass(First);
    FString Only[2]; // of the kind it was asked for as, and of the object's
    bool bSeveral[2] = {false, false};
    for (const FMenuEntry& Entry : Menu)
    {
        if (MenuTitleKey(Entry.Id) != MenuTitleKey(TypeId))
        {
            continue;
        }
        const UClass* const Owner = Given && KindOf(Entry.Id) != TEXT("AddEvent|") ? MemberOwner(Entry) : nullptr;
        const bool bFits[2] = {bClass ? KindOf(Entry.Id).IsEmpty() && IsItsOwn(Entry) : bNone ? KindOf(Entry.Id) != TEXT("AddEvent|") : KindOf(Entry.Id) == Kind,
                               (Owner && Given->GetAuthoritativeClass()->IsChildOf(Owner)) || (bAlone && (KindOf(Entry.Id) == TEXT("CallFunction|") || KindOf(Entry.Id) == TEXT("Variables|")))};
        for (int32 At = 0; At < 2; ++At)
        {
            bSeveral[At] |= bFits[At] && !Only[At].IsEmpty() && !Entry.Id.Equals(Only[At], ESearchCase::CaseSensitive);
            Only[At] = bFits[At] ? Entry.Id : Only[At];
        }
    }
    const int32 Told = Only[0].IsEmpty() || bSeveral[0] ? 1 : 0;
    return bSeveral[Told] ? FString() : Only[Told]; // two have that title: neither is taken for the other
}

// What the menu offers in TypeId's place. The only title of its category that is TypeId's with a bracket after it is made
// (Math|Float|Clamp: Math|Float|Clamp(Float)); else null, and OutWhy names what there is.
UEdGraphNode* MakeOffered(UBlueprint* Blueprint, UEdGraph* Graph, const TArray<FMenuEntry>& Menu, const FString& TypeId, FString& OutTaken, FString& OutWhy)
{
    using namespace OfferedParts;
    TArray<FString> Offered = OfferedIds(Blueprint, Graph, Menu, TypeId);
    // The reader prints an engine event as EventBeginPlay; BeginPlay and ReceiveBeginPlay are offered that id.
    FString EventTitle = TypeId;
    if (Offered.Num() == 0 && EventTitle.RemoveFromStart(TEXT("AddEvent|")) && !EventTitle.StartsWith(TEXT("Event")))
    {
        EventTitle.RemoveFromStart(TEXT("Receive"));
        Offered = OfferedIds(Blueprint, Graph, Menu, TEXT("AddEvent|Event") + EventTitle);
    }
    const TArray<FString> Bracketed = KindOf(TypeId).IsEmpty()
        ? Offered.FilterByPredicate([&TypeId](const FString& Each) { return Each.StartsWith(TypeId + TEXT("(")); }) : TArray<FString>();
    if (Bracketed.Num() == 1)
    {
        OutTaken = Bracketed[0];
        return CreateByMenuId(Blueprint, Graph, OutTaken, FVector2D::ZeroVector, OutWhy);
    }
    OutWhy = Offered.Num() > 0 ? FString::Printf(TEXT("the menu of graph %s has no %s; it offers %s."), *Graph->GetName(), *TypeId, *FString::Join(Offered, TEXT(", ")))
                               : FString::Printf(TEXT("the menu of graph %s has no node %s (a type id is Category|Title, spaces removed, as read_graph_as_code prints it)."), *Graph->GetName(), *TypeId);
    // The finder reads what the engine's own menu search does, a function's keywords too: Sqrt is found by square root.
    OutWhy += Offered.Num() > 0 || TypeId.StartsWith(TEXT("AddEvent|")) || TypeId.StartsWith(TEXT("Variables|")) ? FString()
        : FString::Printf(TEXT(" Find a function by what it does: manage_blueprint inspect_graph with info functions and words \"%s\"."), *FName::NameToDisplayString(TypeId.RightChop(TypeId.Find(TEXT("|"), ESearchCase::CaseSensitive, ESearchDir::FromEnd) + 1), false));
    return nullptr;
}
const FProperty* FTranspiler::OwnMember(const FString& Name) const
{
    const UClass* const Class = Blueprint ? Blueprint->SkeletonGeneratedClass.Get() : nullptr;
    return Class ? FindFProperty<FProperty>(Class, FName(*Name)) : nullptr;
}

FString FTranspiler::MeantName(const FString& Name, const FBindings& Bindings) const
{
    if (Bindings.Contains(Name) || OwnMember(Name))
    {
        return Bindings.Contains(Name) ? Name : FString();
    }
    // _as_bp_door is _asbp_door, the output As BP Door of a cast. A name that begins with a blank is one an operator gave its own value.
    const auto Bare = [](const FString& Each) { return Each.Replace(TEXT("_"), TEXT("")); };
    TArray<FString> Alike;
    Bindings.GetKeys(Alike);
    Alike.RemoveAll([&](const FString& Each) { return Each.StartsWith(TEXT(" ")) || !Bare(Each).Equals(Bare(Name), ESearchCase::IgnoreCase); });
    return Alike.Num() == 1 ? Alike[0] : FString();
}

UEdGraphPin* FTranspiler::Bound(const FString& Name, const FBindings& Bindings)
{
    const FString Meant = MeantName(Name, Bindings);
    if (UEdGraphPin* const* Pin = Bindings.Find(Meant))
    {
        if (Meant != Name) TakenAs.AddUnique(Name + TEXT(" is ") + Meant);
        return *Pin;
    }
    // The bare name of a variable, a component's too, in a value is its getter: that can mean nothing else. The menu shows a bool without its b.
    if (const FProperty* Member = OwnMember(Name))
    {
        FollowMenu();
        FString Id = FiledElsewhere(Menu, TEXT("Variables|Get") + Member->GetName());
        Id = Id.IsEmpty() ? FiledElsewhere(Menu, TEXT("Variables|Get") + FName::NameToDisplayString(Member->GetName(), Member->IsA<FBoolProperty>())) : Id;
        UEdGraphNode* const Getter = Create(Id.IsEmpty() ? TEXT("Variables|Get") + Name : Id, true);
        UEdGraphPin* const Read = Getter ? Getter->FindPin(Member->GetFName(), EGPD_Output) : nullptr;
        if (Read) TakenAs.AddUnique(Name + TEXT(" is ") + (Id.IsEmpty() ? TEXT("Variables|Get") + Name : Id)); // with the category, which the node itself lacks
        return Read; // without one, Create has said why
    }
    TArray<FString> Names;
    Bindings.GetKeys(Names);
    Names.RemoveAll([](const FString& Each) { return Each.StartsWith(TEXT(" ")); }); // values an operator named for itself
    Names.Sort();
    Fail(Name.StartsWith(TEXT("/")) ? FString::Printf(TEXT("\"%s\" looks like a class path or asset reference: quote it, \"%s\"."), *Name, *Name)
                   : FString::Printf(TEXT("Undefined variable \"%s\"."), *Name) + (Names.Num() > 0 ? TEXT(" Available: ") + FString::Join(Names, TEXT(", ")) + TEXT(".") : FString()));
    return nullptr;
}
} // namespace Write
} // namespace McpGraphCode
