// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Foundation/Datalog/McpDatalog.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UNiagaraSystem;

// manage_effect audit_niagara (T047, T005): the Niagara systems under path judged for what costs frames when many play
// at once or far away, and what draws wrong. scalability: a system with no effect type (no scalability rules at all),
// or whose settings for this platform never cull by distance or cap its instances; gpu_bounds: GPU emitters, which
// cannot compute dynamic bounds, in a system and emitter without fixed bounds, so they are culled by stale boxes;
// data_channels: Niagara Data Channels that something reads but nothing writes, or writes nobody reads (systems through
// their data channel interfaces, Blueprints through the data channel functions). Read only.
namespace McpNiagaraAudit
{
struct FFinding
{
    FString Check;
    FString Kind;
    FString Subject;
    FString Detail;
    bool bDefect = true;
};

// What the readers found, as facts for rule set niagara (Resources/Rules/niagara.dl), with what the findings name.
struct FRead
{
    McpDatalog::FFactSet Facts;
    FString Root;
    TArray<FString> Systems;
    TMap<TPair<int32, int32>, TPair<FString, FString>> Emitters; // (system, emitter): its name and bounds mode
    TArray<FString> Channels;
    TArray<TArray<FString>> Readers;
    TArray<TArray<FString>> Writers;
    int32 Looked = 0;
};

bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);

// McpNiagaraAudit.cpp: one system's effect type, scalability and emitters.
void ReadSystem(UNiagaraSystem& System, FRead& Read);

// McpNiagaraChannels.cpp: every data channel under Read.Root with its readers and writers.
void ReadChannels(const TArray<UNiagaraSystem*>& Systems, FRead& Read, TArray<TSharedPtr<FJsonValue>>& OutChannels);

// McpNiagaraChannels.cpp: a data_channels finding the rules derived, for channel Index (or the truncation note).
FFinding ChannelFinding(const FRead& Read, const FString& Kind, int32 Index);

// The findings, judged by rule set niagara (engine E5); none, with OutError, when it does not load.
TArray<FFinding> Judge(const FRead& Read, FString* OutError = nullptr);
} // namespace McpNiagaraAudit
