// Copyright (c) 2025 EngineWire Contributors
//
// audit_sequence (McpSeqAudit.h): what the readers found, judged by rule set sequence, and the findings rendered.

#include "Domains/Sequence/Audit/McpSeqAudit.h"

#include "Foundation/Datalog/McpRuleSets.h"

namespace McpSeqAudit
{
namespace
{
FFinding Binding(const FRead& Read, const TArray<McpDatalog::FValue>& Row)
{
    const int32 Phase = int32(Row[1].Int), A = int32(Row[2].Int), B = int32(Row[3].Int), C = int32(Row[4].Int);
    const FString& Kind = Row[5].Text;
    const int32 Q = int32(Row[6].Int);
    const FString Where = Row[7].Int > 1 ? Read.Names[Q] + TEXT(": ") : FString();
    const auto Label = [&Read, Q](int32 What, int32 Index) { return Read.Labels.FindRef(FIntVector(Q, What, Index)); };
    if (Kind == TEXT("spawnable_no_template"))
    {
        return {TEXT("bindings"), Kind, Where + Label(0, A), TEXT("a spawnable with no object template spawns nothing")};
    }
    if (Kind == TEXT("unbound_possessable"))
    {
        return {TEXT("bindings"), Kind, Where + Label(0, A), TEXT("finds nothing in the open level: its tracks animate nothing (rebind it, or open the level it was made in)")};
    }
    if (Kind == TEXT("empty_binding"))
    {
        return {TEXT("bindings"), Kind, Where + Label(0, A), TEXT("has no tracks"), false};
    }
    if (Kind == TEXT("empty_track") || Kind == TEXT("section_outside_range"))
    {
        const int32 Owner = Phase == 0 ? A : -1, Track = Phase == 0 ? B - 2 : A;
        const FString Of = Phase == 0 ? Where + Label(0, A) : Where;
        const FString Name = Of + (Of.IsEmpty() ? TEXT("") : TEXT(" / ")) + Read.Tracks.FindRef(FIntVector4(Q, Owner, Track, -1));
        return Kind == TEXT("empty_track")
            ? FFinding{TEXT("bindings"), Kind, Name, TEXT("has no sections"), false}
            : FFinding{TEXT("bindings"), Kind, Name, FString::Printf(TEXT("a section at frames %s lies wholly outside the playback range %s, so it never plays"),
                                                                     *Read.Tracks.FindRef(FIntVector4(Q, Owner, Track, C - 1)), *Read.Playback[Q]), false};
    }
    if (Kind == TEXT("camera_cut_missing_binding"))
    {
        return {TEXT("bindings"), Kind, Where + Label(1, A), TEXT("names a camera binding the sequence does not have: the shot shows the player's own view")};
    }
    if (Kind == TEXT("camera_cut_not_camera"))
    {
        return {TEXT("bindings"), Kind, Where + Label(1, A), FString::Printf(TEXT("cuts to %s, which has no camera component"), *Label(2, A))};
    }
    if (Kind == TEXT("camera_gap"))
    {
        // The gap's ends as the range difference writes them: the playback range's own, or a cut's.
        const int64 Lo = Row[2].Int == Read.PlaybackBounds[Q].X ? Read.PlaybackRaw[Q].X : Read.CutUpperRaw.FindRef(FMcpInt64Point(Q, Row[2].Int));
        const int64 Hi = Row[3].Int == Read.PlaybackBounds[Q].Y ? Read.PlaybackRaw[Q].Y : Read.CutLowerRaw.FindRef(FMcpInt64Point(Q, Row[3].Int));
        return {TEXT("bindings"), Kind, Where + TEXT("camera cut track"), FString::Printf(TEXT("frames %lld-%lld have no camera cut: the view falls back to the player's camera"), Lo, Hi)};
    }
    if (Kind == TEXT("sub_sequence_missing"))
    {
        return {TEXT("bindings"), Kind, Where + Label(3, A), TEXT("plays no sequence")};
    }
    return {TEXT("bindings"), Kind, Where + Label(3, A), FString::Printf(TEXT("plays %s, which is already playing it: the sequence recurses"), *Read.Names[B])};
}
} // namespace

TArray<FFinding> Judge(const FRead& Read, TArray<TSharedPtr<FJsonValue>>& OutCuts, FString* OutError)
{
    TArray<FFinding> Out;
    McpDatalog::FEngine Rules;
    FString Error;
    if (!McpRuleSets::Run(TEXT("sequence"), Read.Facts, Rules, Error))
    {
        if (OutError)
        {
            *OutError = Error;
        }
        return Out;
    }
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("finding")))
    {
        Out.Add(Binding(Read, Row));
    }
    TArray<TArray<FString>> Kinds;
    Kinds.SetNum(Read.Cuts.Num());
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("continuity")))
    {
        const FRead::FCut& Cut = Read.Cuts[int32(Row[0].Int)];
        const FString& Kind = Row[2].Text;
        Kinds[int32(Row[0].Int)].Add(Kind);
        if (Kind == TEXT("jump_cut"))
        {
            Out.Add({TEXT("continuity"), Kind, Cut.Subject, FString::Printf(TEXT("the cameras are %.1f degrees apart round %s and the shot size changes by %.2fx: under 30 degrees with the same size, the cut reads as a jump"),
                                                                            Cut.Measured.AngleDegrees, *Cut.Main, Cut.Measured.SizeRatio)});
        }
        else if (Kind == TEXT("line_crossed"))
        {
            Out.Add({TEXT("continuity"), Kind, Cut.Subject, FString::Printf(TEXT("the cut crosses the line of action between %s and %s: they swap sides of the frame"), *Cut.Main, *Cut.Second)});
        }
        else
        {
            Out.Add({TEXT("continuity"), Kind, Cut.Subject, FString::Printf(TEXT("%s moves across the frame one way before the cut and the other way after it"), *Cut.Main)});
        }
    }
    for (int32 I = 0; I < Read.Cuts.Num(); ++I)
    {
        const FRead::FCut& Cut = Read.Cuts[I];
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("frame"), Cut.Frame);
        Row->SetStringField(TEXT("from"), Cut.From);
        Row->SetStringField(TEXT("to"), Cut.To);
        Row->SetNumberField(TEXT("angleDegrees"), FMath::RoundToDouble(Cut.Measured.AngleDegrees * 10.0) / 10.0);
        Row->SetNumberField(TEXT("sizeRatio"), FMath::RoundToDouble(Cut.Measured.SizeRatio * 100.0) / 100.0);
        TArray<TSharedPtr<FJsonValue>> Names;
        for (const FString& Kind : Kinds[I])
        {
            Names.Add(MakeShared<FJsonValueString>(Kind));
        }
        Row->SetArrayField(TEXT("findings"), Names);
        OutCuts.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Out;
}
} // namespace McpSeqAudit
