// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence audit_sequence (McpSeqAudit.h): the reply. Parameters: path (the Level Sequence), checks (bindings,
// continuity; both by default), subjects (actor names for continuity, the main one first).

#include "Domains/Sequence/Audit/McpSeqAudit.h"

#include "Domains/Sequence/McpSeqEditorSupport.h"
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
            if (Check != TEXT("bindings") && Check != TEXT("continuity"))
            {
                Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Unknown check '%s': bindings or continuity."), *Check), TEXT("INVALID_ARGUMENT"));
                return true;
            }
            Checks.AddUnique(Check);
        }
    }
    Checks = Checks.Num() > 0 ? Checks : TArray<FString>{TEXT("bindings"), TEXT("continuity")};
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
    const TArray<FFinding> Findings = Judge(Read, Cuts, &Error);
    if (!Error.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INTERNAL_ERROR"));
        return true;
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
    Out->SetNumberField(TEXT("bindings"), AsConst(*Scene).GetBindings().Num());
    Out->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
    Bridge.SendAutomationResponse(Socket, RequestId, true,
        FString::Printf(TEXT("%d defect(s) and %d note(s) in %s, %d cut(s) judged."), Defects, Findings.Num() - Defects, *Sequence->GetName(), Cuts.Num()), Out);
    return true;
}
} // namespace McpSeqAudit
