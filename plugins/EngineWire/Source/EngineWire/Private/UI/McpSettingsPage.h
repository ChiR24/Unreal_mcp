#pragma once

#include "CoreMinimal.h"

// EngineWire's one page in Project Settings (Plugins, EngineWire). It opens with SMcpSettingsHome: whether EngineWire runs, and
// the two ways in. The notes for the AI follow, and every other setting of the plugin lies in the closed category Advanced,
// those of the two settings objects without a page of their own (UEngineWireRemoteAccessSettings,
// UEngineWireWriteContractsSettings) among them.
namespace McpSettingsPage
{
/** Lays the page out, and leaves it to the engine again; the module calls both. */
void Register();
void Unregister();

/** Opens the page: the status bar item and Tools > Connect AI Apps. */
void Open();
}
