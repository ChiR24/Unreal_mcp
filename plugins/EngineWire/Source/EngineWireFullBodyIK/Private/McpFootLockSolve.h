// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "McpRigSolvers.h"

namespace McpFullBodyIK
{
#if MCP_HAS_FBIK
/** The IK Rig's class, which the foot lock's rig is. */
UClass* FootLockRigClass();
/** The foot lock's Full Body IK solve (McpRigSolvers.h): false with Out.Error and Out.Code when it is handed no poses
 *  or the IK Rig does not initialize. */
bool SolveFootLock(const McpRig::FFootLockRequest& In, McpRig::FFootLockResult& Out);
#endif
} // namespace McpFullBodyIK
