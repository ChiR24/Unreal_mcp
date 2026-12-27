#include "Domains/Play/Through/McpTextWatch.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/PanelWidget.h"
#include "Components/TextBlock.h"
#include "Components/TextRenderComponent.h"
#include "Dom/JsonObject.h"
#include "Domains/ControlEditor/Input/McpEditorWidgetList.h"
#include "Domains/ControlEditor/Input/McpEditorWidgetReach.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/PlayerController.h"
#include "UObject/UObjectIterator.h"

namespace McpTextWatch
{
namespace WatchParts
{
constexpr double Every = 0.2;           // seconds between two looks
constexpr double Slack = 0.25;          // a text comes up and goes between two of them
constexpr double SightCm = 3000.0;      // one in the level farther away than this is not for the player
constexpr double Faded = 0.3;           // less opaque than this it is gone
constexpr int32 Told = 20;

// Without what is no word to a reader: <br> and the styles of a rich text.
FString Plain(const FString& Text)
{
    FString Out;
    bool bMark = false;
    for (const TCHAR Ch : Text)
    {
        bMark |= Ch == TEXT('<');
        if (!bMark)
        {
            Out.AppendChar(FChar::IsWhitespace(Ch) ? TEXT(' ') : Ch);
        }
        else if (Ch == TEXT('>'))
        {
            bMark = false;
            Out.AppendChar(TEXT(' '));
        }
    }
    return Out.TrimStartAndEnd();
}

// Its numbers aside: a clock that counts shows one text all the time.
FString Words(const FString& Text)
{
    FString Out;
    for (const TCHAR Ch : Plain(Text))
    {
        if (!FChar::IsDigit(Ch))
        {
            Out.AppendChar(Ch);
        }
    }
    return Out.TrimStartAndEnd();
}

// One that is typed out letter by letter is the same text all along.
bool GoesOn(const FString& Was, const FString& Is)
{
    const FString A = Words(Was), B = Words(Is);
    return A.IsEmpty() || B.IsEmpty() ? A.IsEmpty() && B.IsEmpty() : A.StartsWith(B) || B.StartsWith(A);
}

double Opacity(const UWidget* Widget)
{
    double Out = 1.0;
    for (const UWidget* At = Widget; At; At = At->GetParent())
    {
        Out *= At->GetRenderOpacity();
    }
    return Out;
}
} // namespace WatchParts

double Needs(const FString& Text)
{
    const FString Plain = WatchParts::Plain(Text);
    int32 Letters = 0;
    for (const TCHAR Ch : Plain)
    {
        Letters += FChar::IsAlpha(Ch) ? 1 : 0;
    }
    return Letters < 3 ? 0.0 : 0.9 + Plain.Len() / 17.0;
}

TArray<FSaid> FWatch::InGame(UWorld& World) const
{
    using namespace WatchParts;
    TArray<FSaid> Out;
    for (const UUserWidget* Owner : LiveUserWidgetsForMcp())
    {
        const bool bThere = Opacity(Owner) >= Faded;
        Owner->WidgetTree->ForEachWidget([&Out, Owner, bThere](UWidget* Child)
        {
            // A button's label stands as long as its menu.
            const UTextBlock* const Text = Cast<UTextBlock>(Child);
            if (Text && bThere && !Text->GetText().IsEmpty() && !Cast<UButton>(Text->GetParent()) && ShownForMcp(Text) && Opacity(Text) >= Faded)
            {
                Out.Add({FObjectKey(Text), Text->GetText().ToString(), OwnerLabelForMcp(Owner) + TEXT(".") + Text->GetName(), true});
            }
        });
    }
    const APlayerController* const Player = World.GetFirstPlayerController();
    FVector Eye = FVector::ZeroVector;
    FRotator Facing = FRotator::ZeroRotator;
    if (Player)
    {
        Player->GetPlayerViewPoint(Eye, Facing);
    }
    for (TObjectIterator<UTextRenderComponent> It; It; ++It)
    {
        const AActor* const Owner = It->GetOwner();
        // One of a destroyed actor is found until it is collected, but no longer registered.
        if (!It->IsRegistered() || It->GetWorld() != &World || !Owner || Owner->IsHidden() || !It->IsVisible() || It->Text.IsEmpty() || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Owner))
        {
            continue;
        }
        const FObjectKey Key(*It);
        const FVector To = It->GetComponentLocation() - Eye;
        // One out of sight goes on being there: walked past, it is not gone. Its name is asked for once.
        Out.Add({Key, It->Text.ToString(), Shown.Contains(Key) ? FString() : McpActorRef(Owner),
                 Player && To.Size() < SightCm && (To.GetSafeNormal() | Facing.Vector()) > 0.5});
    }
    return Out;
}

void FWatch::Look(UWorld& World)
{
    const bool bAnother = Last.Get() != &World;
    const double Now = World.GetRealTimeSeconds(); // slow motion and a paused game leave a player's own time alone
    Lived += bAnother ? 0.0 : Now - WorldClock;
    WorldClock = Now;
    if (bAnother)
    {
        Last = &World;
        Forget();
    }
    else if (Lived < NextLook)
    {
        return;
    }
    NextLook = Lived + WatchParts::Every;
    See(Lived, InGame(World));
}

void FWatch::See(double Clock, const TArray<FSaid>& Now)
{
    TMap<FObjectKey, FShown> Still;
    for (const FSaid& Each : Now)
    {
        const FShown* const Was = Shown.Find(Each.Source);
        const bool bGoesOn = Was && WatchParts::GoesOn(Was->Text, Each.Text);
        if (Was && !bGoesOn)
        {
            Judge(*Was, Clock);
        }
        FShown Is;
        if (bGoesOn)
        {
            Is = *Was;
        }
        else
        {
            Is.By = Each.By.IsEmpty() && Was ? Was->By : Each.By;
            Is.Since = Clock;
            Is.bCameUp = bBegan && Each.bInSight;
            CameUp += Is.bCameUp ? 1 : 0;
        }
        Is.Text = Each.Text.Len() >= Is.Text.Len() ? Each.Text : Is.Text;
        Still.Add(Each.Source, MoveTemp(Is));
    }
    for (const TPair<FObjectKey, FShown>& Each : Shown)
    {
        if (!Still.Contains(Each.Key))
        {
            Judge(Each.Value, Clock);
        }
    }
    Shown = MoveTemp(Still);
    bBegan = true;
}

void FWatch::Judge(const FShown& Was, double Clock)
{
    const double Need = Needs(Was.Text), Stood = Clock - Was.Since;
    if (!Was.bCameUp || Need <= 0.0)
    {
        return;
    }
    FGone& Is = Gone.FindOrAdd(WatchParts::Words(Was.Text));
    if (Is.Times++ == 0)
    {
        Is.Text = Was.Text;
        Is.By = Was.By;
        Is.At = Was.Since;
        Is.Seconds = Stood;
    }
    Is.Seconds = FMath::Min(Is.Seconds, Stood);
    Is.Total += Stood;
    Is.bRead |= Stood + WatchParts::Slack >= Need;
}

TArray<FGone> FWatch::TooShort() const
{
    TArray<FGone> Out;
    for (const TPair<FString, FGone>& Each : Gone)
    {
        // One that comes up again and again, at each coin say, is read bit by bit.
        if (!Each.Value.bRead && Each.Value.Total < 2.0 * Needs(Each.Value.Text))
        {
            Out.Add(Each.Value);
        }
    }
    Out.Sort([](const FGone& A, const FGone& B) { return Needs(A.Text) - A.Seconds > Needs(B.Text) - B.Seconds; });
    return Out;
}

FString FWatch::Tell(FJsonObject& Data) const
{
    const TArray<FGone> Short = TooShort();
    Data.SetNumberField(TEXT("textsCameUp"), CameUp);
    if (Short.Num() == 0)
    {
        return FString();
    }
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const FGone& Each : Short)
    {
        // mcp-cap: reported (the sentence made below counts them all)
        if (Rows.Num() == WatchParts::Told)
        {
            break;
        }
        const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("text"), Each.Text);
        Row->SetStringField(TEXT("by"), Each.By);
        Row->SetNumberField(TEXT("atSeconds"), McpRoundTo(Each.At, 10.0));
        Row->SetNumberField(TEXT("seconds"), McpRoundTo(Each.Seconds, 10.0));
        Row->SetNumberField(TEXT("needs"), McpRoundTo(Needs(Each.Text), 10.0));
        Row->SetNumberField(TEXT("times"), Each.Times);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    Data.SetArrayField(TEXT("textsTooShort"), Rows);
    return FString::Printf(TEXT("%d text(s) came up and were gone before a player could have read them (textsTooShort). The worst, \"%s\", stood %.1f s and needs %.1f: 0.9 s to notice it and one for every 17 letters."),
                           Short.Num(), *Short[0].Text.Left(80), Short[0].Seconds, Needs(Short[0].Text));
}
} // namespace McpTextWatch
