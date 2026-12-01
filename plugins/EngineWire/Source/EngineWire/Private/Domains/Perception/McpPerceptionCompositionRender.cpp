// Copyright (c) 2025 EngineWire Contributors
//
// analyze_view's composition (McpPerceptionCompositionRender.h): each aspect's measures with what rule set composition
// judged of them (where the subject sits, the depth layers, how its outline reads, each aspect's score), the notes in
// the order the checks always gave them, and the score.

#include "Domains/Perception/McpPerceptionCompositionRender.h"

#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "Foundation/Datalog/McpRuleSets.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

namespace McpPerceptionComposition
{
namespace
{
double RoundHundredths(double Value)
{
    return FMath::RoundToDouble(100.0 * Value) / 100.0;
}

FString Note(const FString& Kind, const FProportion& Shape, double MergedShare)
{
    if (Kind == TEXT("missing")) return TEXT("the subject draws no cell of the frame: turn the camera to it or move what hides it");
    if (Kind == TEXT("no_standout")) return TEXT("no actor stands out: the focus is the most salient part of the frame");
    if (Kind == TEXT("edge")) return TEXT("the subject's centre sits against the frame's edge, which cuts it: bring it in");
    if (Kind == TEXT("off_point"))
    {
        return FString::Printf(TEXT("the subject sits at (%.2f, %.2f), on neither a thirds point nor the centre: (%.2f, %.2f) is the nearest power point"),
                               Shape.Centre.X, Shape.Centre.Y, Shape.Nearest.X, Shape.Nearest.Y);
    }
    if (Kind == TEXT("small")) return TEXT("the subject fills under 1% of the frame: move the camera closer or narrow the field of view");
    if (Kind == TEXT("large")) return TEXT("the subject fills over 60% of the frame, leaving no room around it");
    if (Kind.StartsWith(TEXT("lean_")))
    {
        return FString::Printf(TEXT("the visual weight leans to the %s: balance it with something on the other side"), *Kind.RightChop(5));
    }
    if (Kind == TEXT("depth_front")) return TEXT("nothing stands in front of the subject: a foreground element would give the shot depth");
    if (Kind == TEXT("depth_back")) return TEXT("nothing shows behind the subject: open the view to a background");
    if (Kind == TEXT("merges"))
    {
        return FString::Printf(TEXT("%.0f%% of the subject's outline is the colour of what is behind it, so it merges into it: light it apart or change what is behind"),
                               100.0 * MergedShare);
    }
    return TEXT("the hues sit outside any harmonious template: pull the palette toward fewer hue families");
}

FString FirstSymbol(const McpDatalog::FEngine& Rules, const TCHAR* Relation)
{
    const TArray<TArray<McpDatalog::FValue>> Rows = McpRuleSets::Sorted(Rules, Relation);
    return Rows.Num() > 0 ? Rows[0][0].Text : FString();
}
} // namespace

TSharedPtr<FJsonObject> Render(const McpDatalog::FEngine& Rules, const AActor* Judged, bool bMissing, const FProportion& Shape, float At, float Median,
                               const TSharedPtr<FJsonObject>& Harmony)
{
    TMap<int32, double> Parts;
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("part")))
    {
        Parts.Add(int32(Row[0].Int), Row[1].AsReal());
    }
    double MergedShare = 0.0;
    int64 MergedSteps = -1;
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("merged")))
    {
        MergedSteps = Row[0].Int;
        MergedShare = double(Row[0].Int) / Row[1].Int;
    }
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    if (Judged)
    {
        Out->SetStringField(TEXT("subject"), McpActorRef(Judged));
    }
    if (!bMissing)
    {
        TSharedPtr<FJsonObject> Proportion = MakeShared<FJsonObject>();
        Proportion->SetNumberField(TEXT("x"), RoundHundredths(Shape.Centre.X));
        Proportion->SetNumberField(TEXT("y"), RoundHundredths(Shape.Centre.Y));
        Proportion->SetStringField(TEXT("placement"), FirstSymbol(Rules, TEXT("placement")));
        Proportion->SetNumberField(TEXT("thirdsDistance"), RoundHundredths(Shape.Thirds));
        Proportion->SetNumberField(TEXT("centreDistance"), RoundHundredths(Shape.Middle));
        Proportion->SetNumberField(TEXT("fill"), RoundHundredths(100.0 * Shape.Fill));
        Proportion->SetNumberField(TEXT("leanX"), RoundHundredths(Shape.LeanX));
        Proportion->SetNumberField(TEXT("leanY"), RoundHundredths(Shape.LeanY));
        Proportion->SetNumberField(TEXT("score"), RoundHundredths(Parts.FindRef(0)));
        Out->SetObjectField(TEXT("proportion"), Proportion);
    }
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("layer_counts")))
    {
        TSharedPtr<FJsonObject> Depth = MakeShared<FJsonObject>();
        if (At > 0.f)
        {
            Depth->SetNumberField(TEXT("subjectCm"), FMath::RoundToDouble(At));
        }
        const double Total = FMath::Max<int64>(1, Row[0].Int + Row[1].Int + Row[2].Int);
        Depth->SetNumberField(TEXT("front"), RoundHundredths(100.0 * Row[0].Int / Total));
        Depth->SetNumberField(TEXT("plane"), RoundHundredths(100.0 * Row[1].Int / Total));
        Depth->SetNumberField(TEXT("back"), RoundHundredths(100.0 * Row[2].Int / Total));
        Depth->SetNumberField(TEXT("layers"), double(Row[3].Int));
        Depth->SetNumberField(TEXT("score"), RoundHundredths(Parts.FindRef(1)));
        Out->SetObjectField(TEXT("depth"), Depth);
    }
    if (Judged && !bMissing)
    {
        TSharedPtr<FJsonObject> Silhouette = MakeShared<FJsonObject>();
        if (Median >= 0.f && MergedSteps >= 0)
        {
            Silhouette->SetNumberField(TEXT("edgeContrast"), RoundHundredths(Median));
            Silhouette->SetNumberField(TEXT("merged"), RoundHundredths(100.0 * MergedShare));
            Silhouette->SetStringField(TEXT("reads"), FirstSymbol(Rules, TEXT("reads")));
            Silhouette->SetNumberField(TEXT("score"), RoundHundredths(Parts.FindRef(2)));
        }
        Out->SetObjectField(TEXT("silhouette"), Silhouette);
    }
    if (Harmony.IsValid())
    {
        Out->SetObjectField(TEXT("harmony"), Harmony);
    }
    const TArray<TArray<McpDatalog::FValue>> Score = McpRuleSets::Sorted(Rules, TEXT("score"));
    Out->SetNumberField(TEXT("score"), Score.Num() > 0 ? FMath::RoundToDouble(Score[0][0].AsReal()) : 0.0);
    TArray<FString> Notes;
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("note")))
    {
        Notes.Add(Note(Row[1].Text, Shape, MergedShare));
    }
    Out->SetArrayField(TEXT("notes"), McpHandlerUtils::ToJsonStringArray(Notes));
    return Out;
}
} // namespace McpPerceptionComposition
