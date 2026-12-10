// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "McpRigSolvers.h"

namespace McpFullBodyIK
{
#if MCP_HAS_FBIK
/** The foot lock's Full Body IK solve (McpRigSolvers.h): false with Out.Error and Out.Code when the IK Rig cannot be
 *  written or does not initialize. */
bool SolveFootLock(const McpRig::FFootLockRequest& In, McpRig::FFootLockResult& Out);
#endif
} // namespace McpFullBodyIK
