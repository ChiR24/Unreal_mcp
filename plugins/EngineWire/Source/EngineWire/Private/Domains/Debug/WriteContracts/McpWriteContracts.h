// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// Write contracts mined from live runs. A write can answer success while the engine did something else (padding
// ignored, a key ignored in a batch, a cast that fails silently) or keep the change only until the next save or restart.
// Every write is observed the way Daikon observes a procedure (Ernst et al., "The Daikon system for dynamic detection of
// likely invariants", Sci. Comput. Program. 2007): its request, its reply and the reflected state of the objects they
// name, before and after, plus what the change journal says it touched and saved. With traces on (setting
// bRecordWriteTraces, or ENGINEWIRE_WRITE_TRACES=1) each observation goes to Saved/MCP/WriteContracts/Traces; mining
// (system_control mine_write_contracts, McpWriteMine.cpp) keeps the relations that held in every observed run and are
// unlikely to have held by chance. A successful call whose state breaks one of its capability's contracts answers
// CONTRACT_VIOLATED naming the field, what it reads and what every observed run read; options.verify false skips it.
namespace McpWriteContracts
{
/** At the gateway (any thread): the call RequestId runs Capability; only a write or destructive one is observed, and
 *  options.verify false (bVerify) judges nothing. */
void Register(const FString& RequestId, const FString& Capability, bool bWrite, bool bVerify);

/** Before the handler runs (game thread, inside the request's brackets): binds and reads what the request names. */
void Begin(const FString& RequestId, const TSharedPtr<FJsonObject>& Payload);

/** In the reply funnel of a successful call while its request runs: reads the state after, records the observation
 *  when traces are on, and judges the capability's contracts. False when one broke: OutMessage says which, and
 *  InOutResult carries contractViolations (made when the reply had no result). */
bool End(const FString& RequestId, TSharedPtr<FJsonObject>& InOutResult, FString& OutMessage);

/** A failed reply observes nothing. */
void Forget(const FString& RequestId);

/** The reply funnel's step: a successful automation reply (bJudge) is observed and judged, any other forgotten. True
 *  when a contract broke: OutResult is the reply to send as CONTRACT_VIOLATED with OutMessage. The call changed the
 *  editor all the same, so its consent grant stays spent and its undo steps go with the answer. */
bool SettleReply(const FString& RequestId, bool bJudge, const TSharedPtr<FJsonObject>& Result, TSharedPtr<FJsonObject>& OutResult, FString& OutMessage);

/** Whether observations are written (the setting or ENGINEWIRE_WRITE_TRACES). */
bool TracesOn();

/** Drops the loaded contracts so the next call reads them again (after mining). */
void ReloadContracts();
} // namespace McpWriteContracts
