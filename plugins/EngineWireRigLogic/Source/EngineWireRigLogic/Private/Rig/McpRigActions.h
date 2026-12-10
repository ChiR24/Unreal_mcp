// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpRig
{
/** animation_physics compile_rig_profile: a MetaHuman DNA's joint behaviour pruned per LOD within tolerances (L_inf
 *  bound, ancestor closure), written as a DNA asset and file, and proved by evaluating both rigs through RigLogic. */
bool HandleCompileRigProfile(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
/** animation_physics verify_rig_performance: LOD pyramid sync, eyelid-eyeball and lip-teeth intersection,
 *  expression saturation and agonist conflicts, and the per-LOD p95 crowd CPU budget. */
bool HandleVerifyRigPerformance(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
/** animation_physics process_face_performance: a MetaHuman Performance (MetaHuman Animator) made from a sound wave and
 *  processed by its audio pipeline (Speech2Face), so its frames can drive verify_rig_performance. */
bool HandleProcessFacePerformance(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpRig
