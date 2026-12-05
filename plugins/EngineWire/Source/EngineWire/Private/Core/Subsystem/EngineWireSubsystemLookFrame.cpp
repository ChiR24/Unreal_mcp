// Copyright (c) 2025 EngineWire Contributors
//
// A call that draws a look is answered in an engine frame whose start captured the sky light it is lit by
// (Domains/Inspect/Look/McpLookFrameSky.cpp). The queue is drained a frame later than it would be: requests keep their
// order, and the frames after keep draining as before.
#include "EngineWireSubsystem.h"

#include "Domains/Debug/Contracts/McpContracts.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Misc/App.h"
#include "Misc/ScopeLock.h"

bool UEngineWireSubsystem::WaitForLookFrame()
{
    if (!FApp::CanEverRender() || McpLook::FrameSkyCaptured())
    {
        return false;
    }
    bool bLook = false;
    {
        FScopeLock Lock(&PendingAutomationRequestsMutex);
        for (const FPendingAutomationRequest& Pending : PendingAutomationRequests)
        {
            if (McpLook::DrawsLook(Pending.Action, Pending.Payload) || McpContracts::CarriesLook(Pending.RequestId))
            {
                bLook = true;
                break;
            }
        }
    }
    if (bLook)
    {
        McpLook::RequestFrameSky();
    }
    return bLook;
}
