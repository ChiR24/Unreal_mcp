// Copyright (c) 2025 EngineWire Contributors
//
// analyze_view's composition (McpPerception.h): the four things a cinematographer checks in a frame, each measured on the
// cell grid. Proportion: where the subject's centre sits against the thirds' four power points and the centre, how much
// of the frame it fills, and how the saliency (the visual weight) balances left to right and top to bottom (Arnheim's
// balance about the centre). Depth: the share of the frame in front of, at and behind the subject in the scene depth, a
// frame with all three reading deep and one with a single plane flat. Silhouette: the OKLab difference across the
// subject's outline, cell against neighbour, so a figure the colour of what stands behind it is caught merging into it.
// Harmony: the hue template fit Palette already measures. Each scored 0 to 1; the score is their mean, as a percentage.
// The cells are measured here; rule set composition (Resources/Rules/composition.dl) judges them, in three passes.

#include "Domains/Perception/McpPerception.h"
#include "Domains/Perception/McpPerceptionCompositionRender.h"

#include "Foundation/Datalog/McpRuleSets.h"
#include "GameFramework/Actor.h"

namespace McpPerception
{
namespace
{
constexpr double NearPoint = 0.08;   // of the frame's diagonal: on a power point or the centre
constexpr double EdgeBand = 0.05;    // of the frame: a centre this near the border is cut by it
constexpr float SkyDepth = 1.0e6f;   // cm: the scene depth of the sky and of nothing drawn
constexpr float WeakEdge = 0.05f;    // OKLab difference under which an outline merges with what is behind it
constexpr float ClearEdge = 0.15f;   // and over which it reads clearly
constexpr double LayerShare = 0.05;  // a depth layer holding less of the frame than this is not one

McpDatalog::FValue CompositionNumber(int64 V)
{
    return McpDatalog::FValue::Number(V);
}

McpDatalog::FValue CompositionFloat(double V)
{
    return McpDatalog::FValue::Float(V);
}

McpPerceptionComposition::FProportion MeasureProportion(const FFrame& Frame, const TArray<double>& Saliency, const TArray<int32>& Cells, TArray<McpDatalog::FFact>& Out)
{
    McpPerceptionComposition::FProportion P;
    const double Aspect = double(Frame.Width) / Frame.Height;
    const double Diagonal = FMath::Sqrt(Aspect * Aspect + 1.0);
    for (const int32 Index : Cells)
    {
        P.Centre += FVector2D(((Index % Frame.Width) + 0.5) / Frame.Width, ((Index / Frame.Width) + 0.5) / Frame.Height);
    }
    P.Centre /= FMath::Max(1, Cells.Num());
    const FVector2D Centre = P.Centre;
    const auto Distance = [Aspect, Diagonal, &Centre](double X, double Y) { return FVector2D((Centre.X - X) * Aspect, Centre.Y - Y).Size() / Diagonal; };
    P.Thirds = TNumericLimits<double>::Max();
    for (const double X : {1.0 / 3.0, 2.0 / 3.0})
    {
        for (const double Y : {1.0 / 3.0, 2.0 / 3.0})
        {
            P.Nearest = Distance(X, Y) < P.Thirds ? FVector2D(X, Y) : P.Nearest;
            P.Thirds = FMath::Min(P.Thirds, Distance(X, Y));
        }
    }
    P.Middle = Distance(0.5, 0.5);
    P.Fill = double(Cells.Num()) / Saliency.Num();
    double Left = 0.0, Right = 0.0, Top = 0.0, Bottom = 0.0;
    for (int32 Index = 0; Index < Saliency.Num(); ++Index)
    {
        ((Index % Frame.Width) * 2 < Frame.Width ? Left : Right) += Saliency[Index];
        ((Index / Frame.Width) * 2 < Frame.Height ? Top : Bottom) += Saliency[Index];
    }
    P.LeanX = Left + Right > 0.0 ? (Right - Left) / (Left + Right) : 0.0;
    P.LeanY = Top + Bottom > 0.0 ? (Bottom - Top) / (Top + Bottom) : 0.0;
    Out.Add({TEXT("centre"), {CompositionFloat(P.Centre.X), CompositionFloat(P.Centre.Y)}});
    Out.Add({TEXT("thirds"), {CompositionFloat(P.Thirds)}});
    Out.Add({TEXT("middle"), {CompositionFloat(P.Middle)}});
    Out.Add({TEXT("border"), {CompositionFloat(FMath::Min(FMath::Min(P.Centre.X, 1.0 - P.Centre.X), FMath::Min(P.Centre.Y, 1.0 - P.Centre.Y)))}});
    Out.Add({TEXT("fill"), {CompositionFloat(P.Fill)}});
    Out.Add({TEXT("lean"), {CompositionFloat(P.LeanX), CompositionFloat(P.LeanY)}});
    return P;
}

// The cells' scene depths as their ranks at the edges of both bands (the subject's, as float32, and the one with no
// subject) and at the sky's depth, and the subject's median depth: what the depth rules count.
float MeasureDepth(const TArray<float>& DepthCm, const TArray<int32>& Cells, TArray<McpDatalog::FFact>& Out)
{
    TArray<float> Mine;
    for (const int32 Index : Cells)
    {
        Mine.Add(DepthCm[Index]);
    }
    Mine.Sort();
    const float At = Mine.Num() > 0 ? Mine[Mine.Num() / 2] : 0.f;
    const float Edges[] = {0.75f * At, 1.5f * At, 1000.f, 5000.f, SkyDepth};
    int32 Below[UE_ARRAY_COUNT(Edges)] = {}, Upto[UE_ARRAY_COUNT(Edges)] = {};
    for (const float Cm : DepthCm)
    {
        for (int32 E = 0; E < UE_ARRAY_COUNT(Edges); ++E)
        {
            Below[E] += Cm < Edges[E] ? 1 : 0;
            Upto[E] += Cm <= Edges[E] ? 1 : 0;
        }
    }
    Out.Add({TEXT("has_depth"), {}});
    Out.Add({TEXT("cells_deep"), {CompositionNumber(DepthCm.Num())}});
    for (int32 E = 0; E < UE_ARRAY_COUNT(Edges); ++E)
    {
        Out.Add({TEXT("rank"), {CompositionFloat(Edges[E]), CompositionNumber(Below[E]), CompositionNumber(Upto[E])}});
    }
    Out.Add({TEXT("subject_band"), {CompositionFloat(At), CompositionFloat(0.75f * At), CompositionFloat(1.5f * At)}});
    return At;
}

// The OKLab difference across each step out of the subject's outline, grouped, and their median; -1 with none.
float MeasureOutline(const FFrame& Frame, const AActor* Subject, TArray<McpDatalog::FFact>& Out)
{
    TArray<float> Edges;
    for (int32 Y = 0; Y < Frame.Height; ++Y)
    {
        for (int32 X = 0; X < Frame.Width; ++X)
        {
            const int32 Index = Y * Frame.Width + X;
            for (const FIntPoint& Step : {FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1)})
            {
                const int32 NX = X + Step.X, NY = Y + Step.Y;
                const int32 Next = NY * Frame.Width + NX;
                if (Frame.Actor[Index] == Subject && NX >= 0 && NY >= 0 && NX < Frame.Width && NY < Frame.Height && Frame.Actor[Next] != Subject)
                {
                    Edges.Add((Frame.Lab[Index] - Frame.Lab[Next]).Size());
                }
            }
        }
    }
    if (Edges.Num() == 0)
    {
        return -1.f;
    }
    TMap<float, int32> Grouped;
    for (const float Difference : Edges)
    {
        ++Grouped.FindOrAdd(Difference);
    }
    for (const TPair<float, int32>& Step : Grouped)
    {
        Out.Add({TEXT("outline"), {CompositionFloat(Step.Key), CompositionNumber(Step.Value)}});
    }
    Edges.Sort();
    Out.Add({TEXT("outline_median"), {CompositionFloat(Edges[Edges.Num() / 2])}});
    return Edges[Edges.Num() / 2];
}
} // namespace

TSharedPtr<FJsonObject> Composition(const FFrame& Frame, const TArray<double>& Saliency, const TArray<float>& DepthCm,
                                    const AActor* Subject, const TSharedPtr<FJsonObject>& Harmony, FString* OutError)
{
    // The first pass: the actor the eye goes to, from each actor's cells and saliency in the order its cells appear.
    McpDatalog::FFactSet Facts;
    Facts.Add(TEXT("frame"), {CompositionNumber(Saliency.Num())});
    for (const TPair<const TCHAR*, double> Setting : {TPair<const TCHAR*, double>(TEXT("near_point"), NearPoint), {TEXT("edge_band"), EdgeBand},
             {TEXT("sky"), double(SkyDepth)}, {TEXT("weak_edge"), double(WeakEdge)}, {TEXT("clear_edge"), double(ClearEdge)}, {TEXT("layer_share"), LayerShare}})
    {
        Facts.Add(TEXT("setting"), {McpDatalog::FValue::Symbol(Setting.Key), CompositionFloat(Setting.Value)});
    }
    if (Subject)
    {
        Facts.Add(TEXT("named"), {});
    }
    TArray<const AActor*> Actors;
    TMap<const AActor*, TPair<int32, double>> ByActor;
    for (int32 Index = 0; Index < Saliency.Num(); ++Index)
    {
        if (Frame.Actor[Index])
        {
            if (!ByActor.Contains(Frame.Actor[Index]))
            {
                Actors.Add(Frame.Actor[Index]);
            }
            TPair<int32, double>& Entry = ByActor.FindOrAdd(Frame.Actor[Index]);
            ++Entry.Key;
            Entry.Value += Saliency[Index];
        }
    }
    for (int32 K = 0; K < Actors.Num(); ++K)
    {
        const TPair<int32, double>& Entry = ByActor[Actors[K]];
        Facts.Add(TEXT("candidate"), {CompositionNumber(K), CompositionNumber(Entry.Key), CompositionFloat(Entry.Value / Entry.Key)});
    }
    McpDatalog::FEngine Rules;
    FString Error;
    if (!McpRuleSets::Run(TEXT("composition"), Facts, Rules, Error))
    {
        if (OutError)
        {
            *OutError = Error;
        }
        return nullptr;
    }
    const int64 Eye = McpRuleSets::FirstNumber(Rules, TEXT("eye"));
    // The rules name a candidate by its index; one outside the candidates (a rule set edited to name another) is none.
    const AActor* Judged = Subject ? Subject : Actors.IsValidIndex(Eye) ? Actors[Eye] : nullptr;
    TArray<int32> Cells;
    for (int32 Index = 0; Index < Frame.Actor.Num(); ++Index)
    {
        if (Judged && Frame.Actor[Index] == Judged)
        {
            Cells.Add(Index);
        }
    }
    // The second pass: whether a named subject shows, and whether the focus falls back to the most salient twentieth.
    Rules.Apply(TArray<McpDatalog::FFact>{{TEXT("subject_cells"), {CompositionNumber(Cells.Num())}}}, {});
    const bool bMissing = McpRuleSets::Sorted(Rules, TEXT("missing")).Num() > 0;
    if (McpRuleSets::Sorted(Rules, TEXT("fallback")).Num() > 0)
    {
        TArray<int32> Order;
        for (int32 Index = 0; Index < Saliency.Num(); ++Index)
        {
            Order.Add(Index);
        }
        Order.Sort([&Saliency](int32 A, int32 B) { return Saliency[A] > Saliency[B]; });
        Cells.Append(Order.GetData(), FMath::Max(1, Order.Num() / 20));
    }
    // The third pass: the measures of the cells judged.
    TArray<McpDatalog::FFact> Measured;
    McpPerceptionComposition::FProportion Shape;
    if (!bMissing)
    {
        Shape = MeasureProportion(Frame, Saliency, Cells, Measured);
    }
    const bool bDepth = DepthCm.Num() == Saliency.Num();
    const float At = bDepth ? MeasureDepth(DepthCm, Judged && !bMissing ? Cells : TArray<int32>(), Measured) : 0.f;
    const float Median = Judged && !bMissing ? MeasureOutline(Frame, Judged, Measured) : -1.f;
    double OffBy = 0.0;
    const bool bHarmony = Harmony.IsValid() && Harmony->TryGetNumberField(TEXT("offBy"), OffBy);
    if (bHarmony)
    {
        Measured.Add({TEXT("harmony"), {CompositionFloat(OffBy)}});
    }
    Rules.Apply(Measured, {});
    return McpPerceptionComposition::Render(Rules, Judged, bMissing, Shape, bDepth ? At : -1.f, Median, bHarmony ? Harmony : nullptr);
}
} // namespace McpPerception
