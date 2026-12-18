// Copyright (c) 2025 EngineWire Contributors
//
// audit_sequence's render check (McpSeqAudit.h): a render of the sequence read back. For each camera cut, three rendered
// frames across the cut are drawn again from every camera the cut track uses, with the sequence's transform tracks posed
// at each frame, and compared by LDR-FLIP (McpSeqAuditRenderJudge.cpp). The cut reads as its median frame: its own camera
// must give the closest frame of them all, and within the threshold.

#include "Domains/Sequence/Audit/McpSeqAudit.h"
#include "Domains/Sequence/Audit/McpSeqAuditReadback.h"

#include "GameFramework/Actor.h"
#include "LevelSequence.h"

namespace McpSeqAudit
{
void ReadRender(ULevelSequence& Sequence, UWorld* World, const FString& FramesDir, double Threshold,
                TArray<FFinding>& OutFindings, TArray<TSharedPtr<FJsonValue>>& OutRows)
{
    using namespace McpSeqAudit::Readback;
    if (!World || !Sequence.GetMovieScene())
    {
        return;
    }
    TArray<AActor*> Cameras;
    const TArray<FCutRange> Cuts = CutsOf(Sequence, *World, Cameras);
    const TMap<int64, FString> Frames = FramesIn(FramesDir);
    for (int32 Index = 0; Index < Cuts.Num(); ++Index)
    {
        const FCutRange& Cut = Cuts[Index];
        const FString Subject = FString::Printf(TEXT("cut %d, frames %lld-%lld (%s)"), Index + 1, Cut.First, Cut.End - 1, *Cut.Label);
        const TArray<int64> Picked = PickFrames(Cut, Frames);
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("cut"), Index + 1);
        Row->SetNumberField(TEXT("firstFrame"), static_cast<double>(Cut.First));
        Row->SetNumberField(TEXT("endFrame"), static_cast<double>(Cut.End));
        Row->SetStringField(TEXT("camera"), Cut.Label);
        OutRows.Add(MakeShared<FJsonValueObject>(Row));
        if (!Cut.Camera)
        {
            OutFindings.Add({TEXT("render"), TEXT("render_unbound_camera"), Subject, TEXT("the cut's camera binding finds no camera in the open level, so its render cannot be read back")});
            Row->SetBoolField(TEXT("matched"), false);
            continue;
        }
        if (Picked.Num() == 0)
        {
            OutFindings.Add({TEXT("render"), TEXT("render_missing"), Subject, FString::Printf(TEXT("no rendered frame of this cut in %s"), *FramesDir)});
            Row->SetBoolField(TEXT("matched"), false);
            continue;
        }
        TArray<FJudged> Judged;
        for (const int64 Frame : Picked)
        {
            Judged.Add(JudgeFrame(Sequence, *World, Cut, Cameras, Frame, Frames[Frame]));
        }
        // The cut reads as its median frame; a frame apart from it is a glitch of that frame, noted.
        TArray<int32> Order;
        for (int32 I = 0; I < Judged.Num(); ++I)
        {
            Order.Add(I);
        }
        Order.Sort([&Judged](int32 L, int32 R) {
            const double A = Judged[L].Own < 0.0 ? TNumericLimits<double>::Max() : Judged[L].Own;
            const double B = Judged[R].Own < 0.0 ? TNumericLimits<double>::Max() : Judged[R].Own;
            return A < B;
        });
        const FJudged& Median = Judged[Order[(Order.Num() - 1) / 2]];
        TArray<TSharedPtr<FJsonValue>> FrameRows;
        for (const FJudged& J : Judged)
        {
            TSharedPtr<FJsonObject> FrameRow = MakeShared<FJsonObject>();
            // Kept small: the cut row carries the median frame's file, captures and every camera's score.
            FrameRow->SetNumberField(TEXT("frame"), static_cast<double>(J.Frame));
            if (J.Own >= 0.0)
            {
                FrameRow->SetNumberField(TEXT("flip"), FMath::RoundToDouble(J.Own * 10000.0) / 10000.0);
            }
            if (!J.BestOtherLabel.IsEmpty())
            {
                FrameRow->SetNumberField(TEXT("nearestOtherFlip"), FMath::RoundToDouble(J.BestOther * 10000.0) / 10000.0);
            }
            FrameRows.Add(MakeShared<FJsonValueObject>(FrameRow));
        }
        Row->SetArrayField(TEXT("frames"), FrameRows);
        Row->SetNumberField(TEXT("frame"), static_cast<double>(Median.Frame));
        Row->SetStringField(TEXT("file"), Median.File);
        Row->SetArrayField(TEXT("cameras"), Median.Scores);
        if (!Median.Expected.IsEmpty())
        {
            Row->SetStringField(TEXT("expected"), Median.Expected);
        }
        const double Own = Median.Own, BestOther = Median.BestOther;
        const FString& BestOtherLabel = Median.BestOtherLabel;
        const FString& Why = Median.Why;
        const int64 Frame = Median.Frame;
        if (Own < 0.0)
        {
            OutFindings.Add({TEXT("render"), Why.Contains(TEXT("letterboxed")) ? TEXT("render_letterboxed") : TEXT("render_not_compared"), Subject, Why});
            Row->SetBoolField(TEXT("matched"), false);
            continue;
        }
        Row->SetNumberField(TEXT("flip"), FMath::RoundToDouble(Own * 10000.0) / 10000.0);
        const bool bClosest = BestOtherLabel.IsEmpty() || Own < BestOther;
        const bool bMatched = bClosest && Own <= Threshold && Why.IsEmpty();
        Row->SetBoolField(TEXT("matched"), bMatched);
        if (!BestOtherLabel.IsEmpty())
        {
            Row->SetStringField(TEXT("nearestOtherCamera"), BestOtherLabel);
            Row->SetNumberField(TEXT("nearestOtherFlip"), FMath::RoundToDouble(BestOther * 10000.0) / 10000.0);
        }
        if (!Why.IsEmpty())
        {
            OutFindings.Add({TEXT("render"), TEXT("render_letterboxed"), Subject, Why});
        }
        else if (!bClosest)
        {
            OutFindings.Add({TEXT("render"), TEXT("render_wrong_camera"), Subject,
                             FString::Printf(TEXT("frame %lld reads as %s (FLIP %.3f), not its own camera %s (FLIP %.3f)"), Frame, *BestOtherLabel, BestOther, *Cut.Label, Own)});
        }
        else if (Own > Threshold)
        {
            OutFindings.Add({TEXT("render"), TEXT("render_differs"), Subject,
                             FString::Printf(TEXT("frame %lld against its camera %s: FLIP %.3f, over %.3f"), Frame, *Cut.Label, Own, Threshold)});
        }
        if (bMatched)
        {
            for (const FJudged& J : Judged)
            {
                if (J.Own > Threshold || (!J.BestOtherLabel.IsEmpty() && J.Own >= J.BestOther))
                {
                    OutFindings.Add({TEXT("render"), TEXT("render_frame_glitch"), Subject,
                                     FString::Printf(TEXT("frame %lld alone reads apart from its camera (FLIP %.3f; the cut's other frames match): a frame the "
                                                          "renderer drew wrong"), J.Frame, J.Own),
                                     false});
                }
            }
        }
    }
}
} // namespace McpSeqAudit
