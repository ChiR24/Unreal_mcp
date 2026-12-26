// Copyright (c) 2025 EngineWire Contributors
//
// The actions that reach a Play session through the engine, and their refusal for a caller held to paths when the session,
// or the level a Play would copy, is withheld from it (McpPlayGuard.h).

#include "Domains/Play/McpPlayGuard.h"

#include "Algo/Find.h"
#include "Core/Routing/McpConsolidatedActionRouting.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpPlayGuard
{
namespace PlayGuardParts // named: a unity blob merges files, and anonymous helper names collide
{
enum class EReach : uint8
{
    Drives, // acts on the session that runs (ends, switches, re-times, draws or feeds it, or loads a level over it)
    Starts  // begins a session of the editor's level
};

struct FReach
{
    const TCHAR* Tool;
    const TCHAR* Action;
    EReach Reach;
    const TCHAR* StartsWhen; // a bool field that makes an action that drives the running session start one of its own
    const TCHAR* SparedWhen = nullptr; // a bool field that makes the action leave every session alone
};

// Every action that acts on a Play session through the engine rather than through the held play world, by its tool and
// the sub-action its handler routes on (McpConsolidatedActions::GetPayloadSubAction).
const FReach Reaches[] = {
    {TEXT("control_editor"), TEXT("play"), EReach::Starts, nullptr},
    {TEXT("control_editor"), TEXT("run_play_tests"), EReach::Starts, nullptr},
    {TEXT("control_actor"), TEXT("settle_physics"), EReach::Starts, nullptr},
    {TEXT("animation_physics"), TEXT("record_sim_cache"), EReach::Starts, nullptr},
    {TEXT("control_actor"), TEXT("sample_motion"), EReach::Drives, TEXT("startPlay")},
    {TEXT("control_editor"), TEXT("stop"), EReach::Drives, nullptr},
    {TEXT("control_editor"), TEXT("stop_pie"), EReach::Drives, nullptr},
    {TEXT("control_editor"), TEXT("eject"), EReach::Drives, nullptr},
    {TEXT("control_editor"), TEXT("possess"), EReach::Drives, nullptr},
    {TEXT("control_editor"), TEXT("pause"), EReach::Drives, nullptr},
    {TEXT("control_editor"), TEXT("resume"), EReach::Drives, nullptr},
    {TEXT("control_editor"), TEXT("step_frame"), EReach::Drives, nullptr},
    {TEXT("control_editor"), TEXT("single_frame_step"), EReach::Drives, nullptr},
    {TEXT("control_editor"), TEXT("set_game_speed"), EReach::Drives, nullptr},
    {TEXT("control_editor"), TEXT("set_fixed_delta_time"), EReach::Drives, nullptr},
    {TEXT("control_editor"), TEXT("set_camera_fov"), EReach::Drives, nullptr},
    {TEXT("control_editor"), TEXT("set_view_mode"), EReach::Drives, nullptr},
    {TEXT("control_editor"), TEXT("set_show_flags"), EReach::Drives, nullptr},
    {TEXT("control_editor"), TEXT("simulate_input"), EReach::Drives, nullptr},
    {TEXT("control_editor"), TEXT("play_through"), EReach::Drives, nullptr},
    {TEXT("manage_effect"), TEXT("measure_juice"), EReach::Drives, nullptr},
    // A level loaded while Play runs ends the session first (McpSafeLoadMap). manage_level's load with streaming adds
    // the level to the editor's world instead, as add_sublevel does (HandleLoadLevelAction reads the same field), and
    // loads nothing over the session: its handler judges it as add_sublevel's does. open_level drops streaming.
    {TEXT("control_editor"), TEXT("open_level"), EReach::Drives, nullptr},
    {TEXT("manage_level"), TEXT("load"), EReach::Drives, nullptr, TEXT("streaming")},
    {TEXT("manage_level"), TEXT("load_level"), EReach::Drives, nullptr, TEXT("streaming")},
    {TEXT("manage_level"), TEXT("create_level"), EReach::Drives, nullptr},
    {TEXT("manage_level_structure"), TEXT("create_level"), EReach::Drives, nullptr},
};
} // namespace PlayGuardParts

FString Refusal(const FString& Tool, const TSharedPtr<FJsonObject>& Payload)
{
    using namespace PlayGuardParts;
    if (!Payload.IsValid() || !McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
    {
        return FString();
    }
    const FString Action = McpConsolidatedActions::GetPayloadSubAction(Payload);
    const FReach* Found = Algo::FindByPredicate(Reaches, [&Tool, &Action](const FReach& Each)
    {
        return Tool.Equals(Each.Tool, ESearchCase::IgnoreCase) && Action.Equals(Each.Action, ESearchCase::IgnoreCase);
    });
    if (!Found || (Found->SparedWhen && GetJsonBoolField(Payload, Found->SparedWhen)))
    {
        return FString();
    }
    const bool bStarts = Found->Reach == EReach::Starts || (Found->StartsWhen && GetJsonBoolField(Payload, Found->StartsWhen));
    // A running session is judged by its own world: never answered "already playing" or "no session" for one withheld.
    // With none running, a start is judged by the level it would copy.
    const bool bWithheld = McpHandlerUtils::IsPlaySessionRunning() ? !McpHandlerUtils::GetPlayWorld()
                                                                   : bStarts && !McpHandlerUtils::GetEditorWorld();
    return bWithheld ? FString(McpHandlerUtils::WithheldEditorMessage) : FString();
}
} // namespace McpPlayGuard
