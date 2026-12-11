// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Performance/Budget/McpFrameBudget.h"

#include "Containers/Ticker.h"
#include "Editor.h"
#include "EditorViewportClient.h"
#include "EngineWireSubsystem.h"
#include "Foundation/Budget/McpBudgetManifest.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Misc/App.h"

namespace McpFrameBudget
{
namespace
{
const FText& BudgetOverrideText()
{
    static const FText Text = NSLOCTEXT("EngineWire", "McpFrameBudget", "EngineWire frame budget");
    return Text;
}
} // namespace

// The lower median of the baseline measures: a measure grows when the editor's own work leaves the GPU waiting and never
// shrinks (see LowQuartile), so of an even count the lower middle one is the frame's cost. With the two opening measures
// the upper middle was the larger: one window of editor work (487 ms beside 62 ms on the software renderer) made a view
// that meets a 100 ms budget read as out of reach.
double FRun::BaselineMs() const
{
    TArray<double> Sorted = Bases;
    Sorted.Sort();
    return Sorted.Num() > 0 ? Sorted[(Sorted.Num() - 1) / 2] : 0.0;
}

bool ClientAlive(const FRun& Run)
{
    return GEditor && GEditor->GetAllViewportClients().Contains(Run.Client);
}

void RestoreView(FRun& Run)
{
    for (FKnob& Knob : Run.Knobs)
    {
        if (Knob.bOn)
        {
            SetKnob(Knob, false);
        }
    }
    if (ClientAlive(Run))
    {
        Run.Client->SetGameView(Run.bWasGameView);
        Run.Client->RemoveRealtimeOverride(BudgetOverrideText(), false);
        Run.Client->Invalidate();
    }
    EndEditorRunForMcp(Run.Hold);
}

bool Handle(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const auto Refuse = [&](const TCHAR* Code, const FString& Message) {
        Self->SendAutomationError(Socket, RequestId, Message, Code);
        return true;
    };
    // The budget asked, else the project's frame time (its budget manifest for the platform, else the engine's default).
    double Budget = 0.0;
    FString BudgetSource = TEXT("request");
    McpBudgetManifest::FResolved Budgets;
    if (!Payload->HasField(TEXT("budgetMs")))
    {
        FString Code, Message;
        if (!McpBudgetManifest::ResolveForRequest(Payload, Budgets, Code, Message))
        {
            return Refuse(*Code, Message);
        }
        const McpBudgetManifest::FValue* FrameTime = Budgets.Find(TEXT("frameTimeMs"));
        Budget = FrameTime ? FrameTime->Value : 0.0;
        BudgetSource = FrameTime ? FrameTime->Source : FString();
        if (Budget < 2.0 || Budget > 100.0)
        {
            return Refuse(TEXT("INVALID_ARGUMENT"), FString::Printf(TEXT("The project's frame time budget is %.2f ms, outside the 2 to 100 ms this can "
                                                                         "fit: pass budgetMs."), Budget));
        }
    }
    else if (!Payload->TryGetNumberField(TEXT("budgetMs"), Budget) || Budget < 2.0 || Budget > 100.0)
    {
        return Refuse(TEXT("INVALID_ARGUMENT"), TEXT("budgetMs is the GPU frame time to fit, 2 to 100 milliseconds (16.7 is 60 frames a second)."));
    }
    const TArray<FString> KnobKinds = McpHandlerUtils::GetStringArrayField(Payload, TEXT("knobs"));
    const bool bShadows = KnobKinds.Num() == 0 || KnobKinds.Contains(TEXT("shadows"));
    const bool bDistance = KnobKinds.Num() == 0 || KnobKinds.Contains(TEXT("draw_distance"));
    if (!bShadows && !bDistance)
    {
        return Refuse(TEXT("INVALID_ARGUMENT"), TEXT("knobs takes shadows and draw_distance."));
    }
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        return Refuse(TEXT("PIE_ACTIVE"), TEXT("fit_frame_budget measures the level viewport, which Play covers: stop Play first."));
    }
    // The GPU time of a frame: an editor started with -nullrhi draws none, which no open viewport changes.
    if (!FApp::CanEverRender())
    {
        return Refuse(TEXT("NO_RENDERER"), TEXT("fit_frame_budget times the frames the GPU draws, and this editor does not render (it was started with -nullrhi). Run it in an editor that renders."));
    }
    FEditorViewportClient* Client = GetActiveEditorViewportClientForMcp();
    if (!Client || !Client->Viewport || Client->Viewport->GetSizeXY().X <= 0 || Client->Viewport->GetSizeXY().Y <= 0)
    {
        return Refuse(TEXT("NO_VIEWPORT"), TEXT("No level viewport is open to measure."));
    }
    BringLevelEditorTabToFrontForMcp();
    PlaceViewCameraForMcp(Client, Payload);

    const TSharedRef<FRun> Run = MakeShared<FRun>();
    Run->Self = Self;
    Run->RequestId = RequestId;
    Run->Payload = Payload;
    Run->Socket = Socket;
    Run->Client = Client;
    Run->BudgetMs = Budget;
    Run->BudgetSource = BudgetSource;
    Run->Platform = Budgets.Platform;
    Payload->TryGetBoolField(TEXT("dryRun"), Run->bDryRun);
    FindKnobs(*Run, bShadows, bDistance);
    if (Run->Knobs.Num() == 0)
    {
        TArray<FString> Missing;
        if (bShadows)
        {
            Missing.Add(Run->bNoDynamicShadows ? FString(TEXT("the editor draws no dynamic shadows at its shadow quality (scalability "
                                                              "Low), so no light's shadows cost anything to turn off"))
                                               : FString(TEXT("no movable light casting shadows reaches the view")));
        }
        if (bDistance)
        {
            Missing.Add(TEXT("no small mesh in it lies beyond 20 m"));
        }
        return Refuse(TEXT("NOTHING_TO_TRY"), TEXT("Nothing here to turn down: ") + FString::Join(Missing, TEXT(", and ")) +
                                                  TEXT(". Move the view (location, rotation) to where the frame is slow."));
    }
    // A minimized editor draws nothing and a background one a few frames a second: held on screen, unthrottled, realtime.
    Run->Hold = BeginEditorRunForMcp();
    Run->bWasGameView = Client->IsInGameView();
    Client->SetGameView(true);
    Client->AddRealtimeOverride(true, BudgetOverrideText());
    Client->Invalidate();
    Run->Started = FPlatformTime::Seconds();
    // A cancel only marks the run: its next frame puts every knob back and answers CANCELLED.
    Self->RegisterAutomationRequestCancellation(RequestId, [Weak = TWeakPtr<FRun>(Run)]() {
        if (const TSharedPtr<FRun> Pinned = Weak.Pin())
        {
            Pinned->bCancelled = true;
        }
    });
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Run](float) { return Tick(Run); }));
    return true;
}
} // namespace McpFrameBudget
