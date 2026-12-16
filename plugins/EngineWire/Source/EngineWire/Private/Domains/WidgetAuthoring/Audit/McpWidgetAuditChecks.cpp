// Copyright (c) 2025 EngineWire Contributors
//
// Layout and contrast findings of audit_widget (McpWidgetAudit.h): the widgets as drawn exported as facts, rule set
// widget's judgments (off the screen, text cut off by its box, widgets on top of each other, outside the safe area,
// too small to touch, edges that almost line up, text too faint against what is behind it), and their details.

#include "Domains/WidgetAuthoring/Audit/McpWidgetAuditRead.h"

#include "Foundation/Datalog/McpRuleSets.h"

namespace McpWidgetAudit
{
namespace
{
constexpr int32 AuditMaxMisaligned = 20; // near misses are many on a busy screen: the closest pairs are kept

// How far Inner pokes out of Outer on its worst side, in pixels (0 inside); OutSide names that side.
double AuditOutside(const FBox2D& Inner, const FBox2D& Outer, const TCHAR*& OutSide)
{
    const double Sides[4] = {Outer.Min.X - Inner.Min.X, Inner.Max.X - Outer.Max.X, Outer.Min.Y - Inner.Min.Y, Inner.Max.Y - Outer.Max.Y};
    static const TCHAR* const Names[4] = {TEXT("left"), TEXT("right"), TEXT("top"), TEXT("bottom")};
    int32 Worst = 0;
    for (int32 Side = 1; Side < 4; ++Side)
    {
        Worst = Sides[Side] > Sides[Worst] ? Side : Worst;
    }
    OutSide = Names[Worst];
    return FMath::Max(0.0, Sides[Worst]);
}

// Where a widget pokes out of the screen and of the safe area.
struct FOut
{
    double Screen = 0.0;
    double Safe = 0.0;
    const TCHAR* ScreenSide = TEXT("");
    const TCHAR* SafeSide = TEXT("");
};

struct FMiss
{
    int32 A = 0;
    int32 B = 0;
    double By = 0.0;
    int32 Line = 0;
};

int32 KindCode(EKind Kind)
{
    return Kind == EKind::Text ? 1 : Kind == EKind::Image ? 2 : Kind == EKind::Interactive ? 3 : 0;
}

FFinding AuditFinding(const FString& Kind, int32 Severity, const FItem& Item, const FString& Detail, const FItem* Other = nullptr)
{
    FFinding Out;
    Out.Kind = Kind;
    Out.Severity = Severity;
    Out.Widget = Item.Name;
    Out.Rect = Item.Rect;
    Out.Detail = Detail;
    if (Other)
    {
        Out.Other = Other->Name;
        Out.Rect += Other->Rect;
    }
    return Out;
}
} // namespace

bool CheckScreen(const TArray<FItem>& Items, const TArray<FColor>& Pixels, FIntPoint Size, const FOptions& Options, TArray<FFinding>& Out,
                 FString* OutError, const WidgetAuthoringHelpers::FMcpTextLayers* Layers)
{
    using McpDatalog::FValue;
    const FBox2D Screen(FVector2D::ZeroVector, FVector2D(Size));
    const FVector2D Margin = FVector2D(Size) * (1.0 - Options.SafeZone) * 0.5;
    const FBox2D Safe(Margin, FVector2D(Size) - Margin);
    McpDatalog::FFactSet Facts;
    TArray<FOut> Outs;
    Outs.SetNum(Items.Num());
    for (int32 I = 0; I < Items.Num(); ++I)
    {
        const FItem& Item = Items[I];
        Facts.Add(TEXT("item"), {FValue::Number(I), FValue::Number(KindCode(Item.Kind)), FValue::Number(Item.bScrolled ? 1 : 0)});
        if (Item.Rect.bIsValid)
        {
            Facts.Add(TEXT("rect"), {FValue::Number(I), FValue::Float(Item.Rect.Min.X), FValue::Float(Item.Rect.Min.Y), FValue::Float(Item.Rect.Max.X),
                                     FValue::Float(Item.Rect.Max.Y)});
            Outs[I].Screen = AuditOutside(Item.Rect, Screen, Outs[I].ScreenSide);
            Outs[I].Safe = AuditOutside(Item.Rect, Safe, Outs[I].SafeSide);
            Facts.Add(TEXT("outside"), {FValue::Number(I), FValue::Float(Outs[I].Screen), FValue::Float(Outs[I].Safe)});
        }
        Facts.Add(TEXT("local"), {FValue::Number(I), FValue::Float(Item.Local.X), FValue::Float(Item.Local.Y)});
        Facts.Add(TEXT("desired"), {FValue::Number(I), FValue::Float(Item.Desired.X), FValue::Float(Item.Desired.Y)});
        if (Item.bWraps)
        {
            Facts.Add(TEXT("wraps"), {FValue::Number(I)});
        }
        for (const int32 Ancestor : Item.Ancestors)
        {
            Facts.Add(TEXT("ancestor"), {FValue::Number(I), FValue::Number(Ancestor)});
        }
    }
    Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("safe_zone")), FValue::Float(Options.SafeZone)});
    Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("min_target")), FValue::Float(Options.MinTarget)});
    Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("near_miss")), FValue::Float(Options.NearMissPx)});
    TMap<int32, FContrast> Contrast;
    ReadContrast(Items, Pixels, Layers, Size, Facts, Contrast);

    McpDatalog::FEngine Rules;
    FString Error;
    if (!McpRuleSets::Run(TEXT("widget"), Facts, Rules, Error))
    {
        if (OutError)
        {
            *OutError = Error;
        }
        return false;
    }
    // The second pass: the sweep's order (the candidates by left edge) and the closest near misses, sorted as the
    // audit always sorted them so that ties fall the same way.
    TArray<int32> Order;
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("candidate")))
    {
        Order.Add(int32(Row[0].Int));
    }
    Order.Sort([&Items](int32 L, int32 R) { return Items[L].Rect.Min.X < Items[R].Rect.Min.X; });
    TArray<FMiss> Misses;
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("miss")))
    {
        Misses.Add({int32(Row[0].Int), int32(Row[1].Int), Row[3].AsReal(), int32(Row[2].Int)});
    }
    Misses.Sort([](const FMiss& L, const FMiss& R) { return L.By < R.By; });
    Misses.SetNum(FMath::Min(Misses.Num(), AuditMaxMisaligned));
    TArray<McpDatalog::FFact> More;
    for (int32 P = 0; P < Order.Num(); ++P)
    {
        More.Add({TEXT("sweep"), {FValue::Number(P), FValue::Number(Order[P])}});
    }
    for (int32 R = 0; R < Misses.Num(); ++R)
    {
        More.Add({TEXT("kept"), {FValue::Number(R), FValue::Number(Misses[R].A), FValue::Number(Misses[R].B)}});
    }
    Rules.Apply(More, {});

    TMap<TPair<int32, int32>, double> Shares;
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("overlap")))
    {
        Shares.Add({int32(Row[0].Int), int32(Row[1].Int)}, Row[2].AsReal());
    }
    TMap<int32, double> Need;
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("need")))
    {
        Need.Add(int32(Row[0].Int), Row[1].AsReal());
    }
    static const TCHAR* const Lines[6] = {TEXT("left"), TEXT("right"), TEXT("centre"), TEXT("top"), TEXT("bottom"), TEXT("middle")};
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("finding")))
    {
        const int32 Section = int32(Row[0].Int);
        const int32 I = int32(Row[1].Int);
        const int32 J = int32(Row[2].Int);
        const FString& Kind = Row[3].Text;
        const int32 Severity = int32(Row[4].Int);
        if (Section == 1)
        {
            const FItem& A = Items[Order[I]];
            const FItem& B = Items[Order[J]];
            Out.Add(AuditFinding(Kind, Severity, A, FString::Printf(TEXT("covers %.0f%% of %s"), Shares[{I, J}] * 100.0, *B.Name), &B));
            continue;
        }
        if (Section == 2)
        {
            const FMiss& Miss = Misses[I];
            Out.Add(AuditFinding(Kind, Severity, Items[Miss.A], FString::Printf(TEXT("its %s edge is %.0f px off %s's"), Lines[Miss.Line], Miss.By,
                                 *Items[Miss.B].Name), &Items[Miss.B]));
            continue;
        }
        const FItem& Item = Items[I];
        FString Detail;
        if (Kind == TEXT("covered_text"))
        {
            Detail = TEXT("drawn under something opaque: none of its letters show");
        }
        else if (Section == 3)
        {
            const FContrast& Measured = Contrast[I];
            Detail = FString::Printf(TEXT("%.1f:1 (%s on %s%s), under the %.1f:1 %s text needs"), Measured.Ratio, *Hex(Measured.Fore), *Hex(Measured.Back),
                                     Measured.bHalo ? TEXT(", its outline") : TEXT(""), Need[I], Need[I] < 4.5 ? TEXT("large") : TEXT("normal"));
            // A thin or see-through outline is not judged as the backdrop, and the finding said nothing of it: a caller
            // who had given the text one read the same ratio back.
            if (!Measured.bHalo && Item.OutlineSize > 0.f)
            {
                Detail += FString::Printf(TEXT("; its outline (%g wide) does not count as what the letters read against: one 2 or wider and opaque does"), Item.OutlineSize);
            }
        }
        else if (Kind == TEXT("off_screen"))
        {
            Detail = Item.Rect.Intersect(Screen) ? FString::Printf(TEXT("%.0f px past the %s edge of the screen"), Outs[I].Screen, Outs[I].ScreenSide)
                                                 : FString(TEXT("entirely off the screen"));
        }
        else if (Kind == TEXT("clipped_text"))
        {
            Detail = FString::Printf(TEXT("'%s' needs %.0f x %.0f, its box is %.0f x %.0f (Slate units)"), *Item.Text.Left(40), Item.Desired.X, Item.Desired.Y,
                                     Item.Local.X, Item.Local.Y);
        }
        else if (Kind == TEXT("unsafe"))
        {
            Detail = FString::Printf(TEXT("%.0f px into the %s margin outside the title-safe area (safeZone %.2f)"), Outs[I].Safe, Outs[I].SafeSide,
                                     Options.SafeZone);
        }
        else
        {
            Detail = FString::Printf(TEXT("%.0f x %.0f, under %.0f on its short side (Slate units)"), Item.Local.X, Item.Local.Y, Options.MinTarget);
        }
        Out.Add(AuditFinding(Kind, Severity, Item, Detail));
    }
    return true;
}
} // namespace McpWidgetAudit
