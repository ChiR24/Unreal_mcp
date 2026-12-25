// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "EngineWireWriteContractsSettings.generated.h"

/** Write contracts mined from live runs (system_control mine_write_contracts): recording the observations they are
 *  mined from, and judging each write against them. On EngineWire's one settings page (Private/UI/McpSettingsPage.h). */
UCLASS(config=Game, defaultconfig, meta = (DisplayName = "EngineWire Write Contracts"))
class ENGINEWIRE_API UEngineWireWriteContractsSettings : public UDeveloperSettings
{
    GENERATED_BODY()

public:
    /** Write each write call's observation (its request, its reply, and the reflected state of the objects they name,
     *  with what it touched and saved) to Saved/MCP/WriteContracts/Traces, for system_control mine_write_contracts to
     *  mine contracts from. Off by default: it costs a reflection read of each named object. The editor's
     *  ENGINEWIRE_WRITE_TRACES environment variable (1 or 0) overrides it. */
    UPROPERTY(config, EditAnywhere, Category = "Write Contracts", meta = (DisplayName = "Record Write Traces"))
    bool bRecordWriteTraces = false;

    /** Judge each successful write against the contracts mined for its capability (the plugin's and this project's):
     *  one that broke answers CONTRACT_VIOLATED naming the field. A call's options.verify false skips it. */
    UPROPERTY(config, EditAnywhere, Category = "Write Contracts", meta = (DisplayName = "Check Write Contracts"))
    bool bCheckWriteContracts = true;

    virtual bool SupportsAutoRegistration() const override { return false; }
};
