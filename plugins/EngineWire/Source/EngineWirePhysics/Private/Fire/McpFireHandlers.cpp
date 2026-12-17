// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics audit_fire_spread and compile_fire_spread (McpFire.h). Both read the call and the level's ground on
// the game thread (McpFireSpec.cpp) into plain data, then prove the arrival bounds over the weather box off it under
// one deadline, budgetMs (McpFireBounds.cpp, McpPhysicsLatent.h), so the editor keeps drawing meanwhile; proof.ms is
// the wall time from the call's start, its ground traces included, until the proof is done. The audit reports them,
// writing nothing. The compile checks everything it will write before the proof (McpFireCompilePlan.cpp), and again
// once the proof is in, then writes (McpFireCompile.cpp): the director Blueprint (McpFireRecipe.cpp), the look's assets,
// then the level's edits as one undo step (McpFireLook.cpp: the editor shows the fire at previewMinutes under the
// box's centre weather), and keeps a Play test: every watched cell burns inside its proven bounds, and those proven
// not to burn early have not burnt half a second in.

#include "Fire/McpFireDirector.h"

#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "McpPhysicsLatent.h"

namespace McpFire
{
namespace
{
using FFireSpecRef = TSharedRef<FSpec, ESPMode::ThreadSafe>;

/** The editor level; null with the refusal sent: EDITOR_NOT_READY, or while Play runs PIE_ACTIVE for the audit (a read,
 *  which the gateway lets through during Play) and EDITOR_STATE_MISMATCH for the compile (bChanges: the code the gateway
 *  refuses a change with during Play, here for Play started while the call waited in the queue). */
UWorld* FireWorld(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, bool bChanges)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("No editor world."), TEXT("EDITOR_NOT_READY"));
        return nullptr;
    }
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        Bridge.SendAutomationError(Socket, RequestId,
                                   bChanges ? TEXT("Play started before the call ran: the fire is compiled into the editor level, only outside Play. Call again once Play has ended.")
                                            : TEXT("Stop Play first: the fire's ground is read from the editor level."),
                                   bChanges ? TEXT("EDITOR_STATE_MISMATCH") : TEXT("PIE_ACTIVE"));
        return nullptr;
    }
    return World;
}

/** The call read and the ground traced; false with the refusal sent. */
bool ReadFire(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, UWorld& World, const TSharedPtr<FJsonObject>& Payload, FSpec& Spec)
{
    // the fire's own actors (its cells) never stand as ground; those the caller may not see the traces pass anyway
    TArray<const AActor*> Ignore;
    for (const AActor* Each : McpHandlerUtils::GetAllLevelActors())
    {
        if (Each && Each->Tags.Contains(FName(Tag)))
        {
            Ignore.Add(Each);
        }
    }
    FString Why, Code;
    if (!ReadSpec(World, Payload, Ignore, Spec, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return false;
    }
    return true;
}

/** The proof (and with bPreview the centre weather's arrivals) on a worker under the spec's budget, then Then on the
 *  game thread as the request's reply; the bounds' Seconds counted from Began, the call's start. */
void ProveThen(UEngineWireSubsystem& Bridge, const FString& RequestId, const TCHAR* Action, const FFireSpecRef& Spec, bool bPreview, double Began,
               TFunction<void(UEngineWireSubsystem&, FProved&)> Then)
{
    const McpPhysicsLatent::FDeadline Deadline(Spec->BudgetMs / 1000.0);
    McpPhysicsLatent::Run<FProved>(
        Bridge, RequestId, Action,
        [Spec, bPreview, Deadline, Began]() {
            FProved Out;
            Out.Bounds = Prove(Spec->Grid, Spec->Box, Spec->Watch, Spec->MaxBoxes, Spec->Tolerance, Spec->MaxSamples, Deadline);
            if (bPreview)
            {
                double Centre[AxisCount];
                for (int32 A = 0; A < AxisCount; ++A)
                {
                    Centre[A] = 0.5 * (Spec->Box.Lo[A] + Spec->Box.Hi[A]);
                }
                TArray<double> Rate;
                PointRates(Spec->Grid, PointWeather(Centre), Rate);
                Arrivals(Spec->Grid, Rate, ERound::Nearest, Out.Preview);
            }
            Out.Bounds.Seconds = FPlatformTime::Seconds() - Began;
            return Out;
        },
        MoveTemp(Then));
}
} // namespace

bool HandleAuditFire(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const double Began = FPlatformTime::Seconds();
    UWorld* World = FireWorld(Bridge, RequestId, Socket, false);
    const FFireSpecRef Spec = MakeShared<FSpec, ESPMode::ThreadSafe>();
    if (!World || !ReadFire(Bridge, RequestId, Socket, *World, Payload, *Spec))
    {
        return true;
    }
    ProveThen(Bridge, RequestId, TEXT("animation_physics audit_fire_spread"), Spec, false, Began, [RequestId, Socket, Spec](UEngineWireSubsystem& Self, FProved& Proved) {
        const TSharedPtr<FJsonObject> Out = Report(*Spec, Proved.Bounds);
        McpHandlerUtils::MarkNoAssetsChanged(Out);
        Self.SendAutomationResponse(Socket, RequestId, true,
                                    FString::Printf(TEXT("Fire spread %s over %d cells and %d weather boxes (nothing written)."), *GetJsonStringField(Out, TEXT("verdict")), Spec->Grid.Num(),
                                                    Proved.Bounds.Boxes),
                                    Out);
    });
    return true;
}

bool HandleCompileFire(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const double Began = FPlatformTime::Seconds();
    UWorld* World = FireWorld(Bridge, RequestId, Socket, true);
    const FFireSpecRef Spec = MakeShared<FSpec, ESPMode::ThreadSafe>();
    if (!World || !ReadFire(Bridge, RequestId, Socket, *World, Payload, *Spec))
    {
        return true;
    }
    FCompilePlan Plan;
    FString Why, Code;
    if (!PlanCompile(*World, Payload, Plan, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    // the reply plans again from the level it finds then: only the level read is carried across the proof
    ProveThen(Bridge, RequestId, TEXT("animation_physics compile_fire_spread"), Spec, true, Began, [RequestId, Socket, Payload, Level = Plan.Level, Spec](UEngineWireSubsystem& Self, FProved& Proved) {
        FinishCompile(Self, RequestId, Socket, Payload, Level, *Spec, Proved);
    });
    return true;
}
} // namespace McpFire
