// Why a member a node names was not found: the reflected names near it, that it is a property, the other classes that
// declare it, or a memberClass that resolved nothing.
#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"

#include "Components/ActorComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetMathLibrary.h"
#include "Kismet/KismetSystemLibrary.h"

namespace McpBlueprintGraphHandlers
{
FString SuggestMemberFix(UClass* Class, const FString& Wanted)
{
    if (!Class || Wanted.IsEmpty())
    {
        return FString();
    }
    FString Bare = Wanted;
    if (Bare.StartsWith(TEXT("Set")) || Bare.StartsWith(TEXT("Get")))
    {
        Bare = Bare.RightChop(3);
    }
    for (TFieldIterator<FProperty> PropIt(Class); PropIt; ++PropIt)
    {
        const FString PropName = PropIt->GetName();
        if (PropName.Equals(Wanted, ESearchCase::IgnoreCase) ||
            PropName.Equals(Bare, ESearchCase::IgnoreCase) ||
            PropName.Equals(TEXT("b") + Bare, ESearchCase::IgnoreCase))
        {
            return FString::Printf(
                TEXT(" '%s' is a PROPERTY on %s, not a function - create it with "
                     "nodeType VariableGet or VariableSet and memberName '%s'."),
                *PropName, *Class->GetName(), *PropName);
        }
    }
    // Underscores do not count: VInterpToConstant asked for VInterpTo_Constant and was told nothing.
    const FString WantedKey = Wanted.Replace(TEXT("_"), TEXT("")).ToLower();
    const FString BareKey = Bare.Replace(TEXT("_"), TEXT("")).ToLower();
    TArray<FString> Close;
    for (TFieldIterator<UFunction> FuncIt(Class); FuncIt; ++FuncIt)
    {
        const FString Name = FuncIt->GetName();
        const FString Key = Name.Replace(TEXT("_"), TEXT("")).ToLower();
        if (Key.Contains(WantedKey) ||
            (Bare.Len() >= 4 && Key.Contains(BareKey)))
        {
            Close.AddUnique(Name);
        }
    }
    if (Close.Num() == 0)
    {
        return DescribeDeclaringClasses(Class, Wanted);
    }
    Close.Sort();
    if (Close.Num() > 8)
    {
        Close.SetNum(8);
    }
    return FString::Printf(TEXT(" Closest reflected names on %s: %s."),
                           *Class->GetName(), *FString::Join(Close, TEXT(", ")));
}

// "Function not found" hid the usual cause: the memberClass itself resolved nothing.
FString DescribeMissingFunction(UBlueprint* Blueprint, const FString& MemberName,
                                const FString& MemberClass, UClass* ResolvedClass)
{
    if (!MemberClass.IsEmpty() && !ResolvedClass)
    {
        return FString::Printf(TEXT("memberClass '%s' is not a class: pass a native class name (KismetMathLibrary) "
                                    "or a Blueprint asset path (/Game/Folder/BP_Name)."), *MemberClass);
    }
    UClass* HintClass = ResolvedClass ? ResolvedClass : (Blueprint ? Blueprint->GeneratedClass.Get() : nullptr);
    FString Hint = SuggestMemberFix(HintClass, MemberName);
    // Without a memberClass the stock libraries are searched too, so their near names are the likely fix.
    UClass* Libraries[] = {UKismetMathLibrary::StaticClass(), UKismetSystemLibrary::StaticClass(), UGameplayStatics::StaticClass()};
    for (int32 Index = 0; Hint.IsEmpty() && MemberClass.IsEmpty() && Index < UE_ARRAY_COUNT(Libraries); ++Index)
    {
        Hint = SuggestMemberFix(Libraries[Index], MemberName);
    }
    return FString::Printf(TEXT("Function '%s' not found.%s To find a function by what it does: inspect_graph info "
                                "functions, words saying what the node should do."), *MemberName, *Hint);
}

// A Character's MaxWalkSpeed was "not found in the Blueprint, its components or any parent class", though its
// CharacterMovement has it: a component's property is a node of the class that declares it, wired to the component.
FString DescribeMissingVariable(const UBlueprint* Blueprint, const FString& Name, const FString& MemberClass)
{
    const FString Missing = FString::Printf(TEXT("Variable '%s' not found %s."), *Name, MemberClass.IsEmpty()
        ? TEXT("in the Blueprint or any parent class") : *(TEXT("on memberClass ") + MemberClass));
    const UClass* Own = Blueprint && MemberClass.IsEmpty() ? Blueprint->GeneratedClass.Get() : nullptr;
    const UClass* Declarer = nullptr;
    TArray<FString> Holders;
    for (TFieldIterator<FObjectProperty> It(Own); It && Holders.Num() < 5; ++It)
    {
        const UClass* Held = It->PropertyClass;
        const FProperty* Member = Held && Held->IsChildOf(UActorComponent::StaticClass()) && It->HasAnyPropertyFlags(CPF_BlueprintVisible)
            ? Held->FindPropertyByName(FName(*Name)) : nullptr;
        if (Member && Member->HasAnyPropertyFlags(CPF_BlueprintVisible) && (!Declarer || Declarer == Member->GetOwnerClass()))
        {
            Declarer = Member->GetOwnerClass();
            Holders.Add(It->GetName());
        }
    }
    if (Declarer)
    {
        const bool bOne = Holders.Num() == 1;
        return Missing + FString::Printf(TEXT(" Its component%s %s %s it: give this node memberClass '%s', and connect a VariableGet "
                                              "of %s to its self pin."),
            bOne ? TEXT("") : TEXT("s"), *FString::Join(Holders, TEXT(", ")), bOne ? TEXT("has") : TEXT("have"),
            *Declarer->GetName(), bOne ? *Holders[0] : TEXT("the one meant"));
    }
    // A small model asked an ability for CharacterMovement: say how another class's member is read.
    return Missing + TEXT(" A member of another class is read with memberClass naming the class that declares it (a "
                          "Character's CharacterMovement: /Script/Engine.Character; that component's MaxWalkSpeed: "
                          "/Script/Engine.CharacterMovementComponent), its self pin wired to an object of that "
                          "class (from a Cast).");
}

// The name may be exactly right and live on another class: a function library
// (RemoveAllWidgets is on UWidgetLayoutLibrary while every neighbouring widget
// helper is on UWidgetBlueprintLibrary) or a component class. Only libraries were
// searched, so SetScalarParameterValueOnMaterials asked of PrimitiveComponent came
// back a bare "not found" although MeshComponent declares it.
FString DescribeDeclaringClasses(UClass* Class, const FString& Wanted)
{
    const FName WantedName(*Wanted);
    TArray<UClass*> Declarers;
    for (TObjectIterator<UClass> It; It && Declarers.Num() < 4; ++It)
    {
        if (*It == Class || It->HasAnyClassFlags(CLASS_Deprecated) || McpIsCompileDebrisClass(*It))
        {
            continue;
        }
        const UFunction* Found = It->FindFunctionByName(WantedName, EIncludeSuperFlag::ExcludeSuper);
        if (Found && Found->HasAnyFunctionFlags(FUNC_BlueprintCallable))
        {
            Declarers.Add(*It);
        }
    }
    if (Declarers.Num() == 1)
    {
        return FString::Printf(TEXT(" '%s' is not on %s, but %s declares it - retry with memberClass '%s'."),
                               *Wanted, *Class->GetName(), *Declarers[0]->GetName(), *Declarers[0]->GetPathName());
    }
    TArray<FString> Paths;
    for (const UClass* Declarer : Declarers)
    {
        Paths.Add(Declarer->GetPathName());
    }
    return Paths.Num() == 0 ? FString() : FString::Printf(
        TEXT(" '%s' is not on %s, but these declare it: %s - retry with the memberClass of the object the node acts on."),
        *Wanted, *Class->GetName(), *FString::Join(Paths, TEXT(", ")));
}
}
