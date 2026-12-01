// Copyright (c) 2025 EngineWire Contributors
//
// Widgets in assertions, in the running game: WBP_Lobby.Title.ColorAndOpacity.SpecifiedColor.R reads the Title widget of
// the WBP_Lobby the game shows (a User Widget by its class, with or without _C, or its object name), and WBP_Lobby.Title
// visible holds when that widget is drawn: it and every panel and User Widget above it are visible, and the outermost
// one is on the screen. What a Widget Blueprint holds is what the designer set; this is what the game shows once its
// code ran (a theme overwritten by a style a Blueprint sets, a panel the game collapsed).

#include "Domains/Debug/Contracts/McpContractsVerdict.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/PanelWidget.h"
#include "Components/Widget.h"
#include "UObject/UObjectIterator.h"

namespace McpContracts
{
namespace
{
bool Names(const UUserWidget& Widget, const FString& Name)
{
    FString Class = Widget.GetClass()->GetName();
    Class.RemoveFromEnd(TEXT("_C"));
    return Class.Equals(Name, ESearchCase::IgnoreCase) || Widget.GetName().Equals(Name, ESearchCase::IgnoreCase);
}
} // namespace

UObject* FindPlayWidget(UWorld* Play, const TArray<FString>& Path, int32& OutConsumed, FString& OutWhy)
{
    OutConsumed = 0;
    if (!Play || !Play->IsGameWorld() || Path.Num() == 0)
    {
        return nullptr;
    }
    // The one on the screen when the game made several of the class (a menu made again each time it opens).
    UUserWidget* Found = nullptr;
    int32 Count = 0;
    for (TObjectIterator<UUserWidget> It; It; ++It)
    {
        UUserWidget* Widget = *It;
        if (Widget->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || Widget->GetWorld() != Play || !Names(*Widget, Path[0]))
        {
            continue;
        }
        ++Count;
        Found = !Found || (!Found->IsInViewport() && Widget->IsInViewport()) ? Widget : Found;
    }
    if (!Found)
    {
        return nullptr;
    }
    OutConsumed = 1;
    if (Path.Num() > 1 && Found->WidgetTree)
    {
        if (UWidget* Child = Found->WidgetTree->FindWidget(FName(*Path[1])))
        {
            OutConsumed = 2;
            return Child;
        }
    }
    OutWhy = Count > 1 ? FString::Printf(TEXT("%d widgets of %s are alive; the one on the screen is read"), Count, *Path[0]) : FString();
    return Found;
}

bool WidgetShown(UWidget& Widget, FString& OutWhy)
{
    for (UWidget* At = &Widget; At;)
    {
        if (!At->IsVisible())
        {
            OutWhy = FString::Printf(TEXT("'%s' is %s"), *At->GetName(),
                                     At->GetCachedWidget().IsValid() ? *UEnum::GetValueAsString(At->GetVisibility()) : TEXT("not built (never added to the screen)"));
            return false;
        }
        if (UPanelWidget* Parent = At->GetParent())
        {
            At = Parent;
            continue;
        }
        // The root of a widget tree: its User Widget, itself placed in another tree or on the screen.
        UUserWidget* Owner = At->GetTypedOuter<UUserWidget>();
        if (Owner && Owner != At)
        {
            At = Owner;
            continue;
        }
        UUserWidget* Top = Cast<UUserWidget>(At);
        if (!Top || !Top->IsInViewport())
        {
            OutWhy = FString::Printf(TEXT("'%s' is not on the screen (it was never added to the viewport, or was removed)"), *At->GetName());
            return false;
        }
        OutWhy = FString::Printf(TEXT("'%s' is drawn"), *Widget.GetName());
        return true;
    }
    return false;
}
} // namespace McpContracts
