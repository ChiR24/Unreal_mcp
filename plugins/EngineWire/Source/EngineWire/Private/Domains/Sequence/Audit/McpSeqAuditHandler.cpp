// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence audit_sequence (McpSeqAudit.h): the reply. Parameters: path (the Level Sequence), checks (bindings,
// continuity, render; bindings and continuity by default, and render too when framesDir is given), subjects (actor
// names for continuity, the main one first), framesDir and renderFlipThreshold (render).

#include "Domains/Sequence/Audit/McpSeqAudit.h"
#include "Domains/Sequence/Audit/McpSeqAuditReadback.h"

#include "Domains/Sequence/McpSeqEditorSupport.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "HAL/PlatformTime.h"

namespace McpSeqAudit
{
bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket, TFunctionRef<AActor*(const FString&)> FindActor)
{
    const double Began = FPlatformTime::Seconds();
    UMovieScene* Scene = nullptr;
    ULevelSequence* Sequence = McpSequence::LoadOrReply(&Bridge, RequestId, Socket, Payload, TEXT("audit_sequence"), Scene);
    if (!Sequence)
    {
        return true;
    }
    TArray<FString> Checks;
    const TArray<TSharedPtr<FJsonValue>>* Given = nullptr;
    if (Payload->TryGetArrayField(TEXT("checks"), Given) && Given)
    {
        for (const TSharedPtr<FJsonValue>& Value : *Given)
        {
            const FString Check = Value.IsValid() ? Value->AsString() : FString();
            if (Check != TEXT("bindings") && Check != TEXT("continuity") && Check != TEXT("render"))
            {
                Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Unknown check '%s': bindings, continuity or render."), *Check), TEXT("INVALID_ARGUMENT"));
                return true;
            }
            Checks.AddUnique(Check);
        }
    }
    FString FramesDir;
    Payload->TryGetStringField(TEXT("framesDir"), FramesDir);
    if (Checks.Num() == 0)
    {
        Checks = {TEXT("bindings"), TEXT("continuity")};
        if (!FramesDir.IsEmpty())
        {
            Checks.Add(TEXT("render"));
        }
    }
    double Threshold = DefaultRenderFlipThreshold;
    Payload->TryGetNumberField(TEXT("renderFlipThreshold"), Threshold);
    if (!(Threshold >= MinRenderFlipThreshold && Threshold <= 1.0)) // refused whether or not render runs
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("renderFlipThreshold is a mean FLIP error from %g to 1."), MinRenderFlipThreshold),
                                   TEXT("INVALID_ARGUMENT"));
        return true;
    }
    if (Checks.Contains(TEXT("render")))
    {
        FString Error;
        if (FramesDir.IsEmpty() || !ResolveFramesDir(FramesDir, FramesDir, Error))
        {
            Bridge.SendAutomationError(Socket, RequestId, FramesDir.IsEmpty() ? FString(TEXT("The render check reads a render back: give framesDir, the folder it wrote its frames to.")) : Error,
                                       FramesDir.IsEmpty() ? TEXT("INVALID_ARGUMENT") : TEXT("FRAMES_NOT_FOUND"));
            return true;
        }
    }
    TArray<AActor*> Subjects;
    const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
    if (Payload->TryGetArrayField(TEXT("subjects"), Names) && Names)
    {
        for (const TSharedPtr<FJsonValue>& Value : *Names)
        {
            const FString Name = Value.IsValid() ? Value->AsString() : FString();
            AActor* Actor = FindActor(Name);
            if (!Actor)
            {
                Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Subject '%s' is not an actor in the open level."), *Name), TEXT("ACTOR_NOT_FOUND"));
                return true;
            }
            Subjects.Add(Actor);
        }
    }
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    // The render check moves every actor the sequence keys to its pose at each frame it draws again, then puts it back:
    // the bindings name no level the gate saw, so each must be an actor the caller may change.
    if (const TArray<FString> Outside = Checks.Contains(TEXT("render")) ? Readback::PosedOutsideCaller(*Sequence, World) : TArray<FString>(); !Outside.IsEmpty())
    {
        TSharedPtr<FJsonObject> Refused = McpHandlerUtils::CreateResultObject();
        Refused->SetArrayField(TEXT("outside"), McpHandlerUtils::ToJsonStringArray(Outside));
        Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("The render check would move %d actor(s) the sequence keys that are outside "
                                      "your allowed paths (outside[] names them). Nothing was checked."), Outside.Num()), Refused, TEXT("PATH_NOT_PERMITTED"));
        return true;
    }
    FRead Read;
    if (Checks.Contains(TEXT("bindings")))
    {
        ReadBindings(*Sequence, World, Read);
    }
    if (Checks.Contains(TEXT("continuity")))
    {
        ReadContinuity(*Sequence, World, Subjects, Read);
    }
    TArray<TSharedPtr<FJsonValue>> Cuts;
    FString Error;
    TArray<FFinding> Findings = Judge(Read, Cuts, &Error);
    if (!Error.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INTERNAL_ERROR"));
        return true;
    }
    TArray<TSharedPtr<FJsonValue>> Renders;
    if (Checks.Contains(TEXT("render")))
    {
        ReadRender(*Sequence, World, FramesDir, Threshold, Findings, Renders);
    }
    TArray<TSharedPtr<FJsonValue>> Rows;
    int32 Defects = 0;
    for (const FFinding& Finding : Findings)
    {
        Defects += Finding.bDefect ? 1 : 0;
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("check"), Finding.Check);
        Row->SetStringField(TEXT("kind"), Finding.Kind);
        Row->SetBoolField(TEXT("defect"), Finding.bDefect);
        Row->SetStringField(TEXT("subject"), Finding.Subject);
        Row->SetStringField(TEXT("detail"), Finding.Detail);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
    Out->SetStringField(TEXT("verdict"), Defects > 0 ? TEXT("issues") : TEXT("clean"));
    Out->SetStringField(TEXT("sequence"), Sequence->GetPathName());
    Out->SetArrayField(TEXT("findings"), Rows);
    Out->SetNumberField(TEXT("defects"), Defects);
    Out->SetArrayField(TEXT("cuts"), Cuts);
    Out->SetNumberField(TEXT("cutsNotJudged"), Read.CutsInSubSequences);
    if (Checks.Contains(TEXT("render")))
    {
        Out->SetArrayField(TEXT("renders"), Renders);
        Out->SetNumberField(TEXT("renderFlipThreshold"), Threshold);
    }
    Out->SetNumberField(TEXT("bindings"), AsConst(*Scene).GetBindings().Num());
    Out->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
    FString Summary = FString::Printf(TEXT("%d defect(s) and %d note(s) in %s, %d cut(s) judged"), Defects, Findings.Num() - Defects, *Sequence->GetName(), Cuts.Num());
    if (Checks.Contains(TEXT("render")))
    {
        Summary += FString::Printf(TEXT(", %d cut(s) read back from the render"), Renders.Num());
    }
    Bridge.SendAutomationResponse(Socket, RequestId, true, Summary + TEXT("."), Out);
    return true;
}
} // namespace McpSeqAudit
