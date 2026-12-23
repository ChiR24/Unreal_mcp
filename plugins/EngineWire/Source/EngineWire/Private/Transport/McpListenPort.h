// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"

class FInternetAddr;
class FSocket;
class ISocketSubsystem;

// Taking a port for this editor alone (McpListenPort.cpp): every listener of the plugin binds through McpBindAlone.
/** Whether another program listens on Address. */
bool McpPortTaken(ISocketSubsystem& Sockets, const FInternetAddr& Address);
/** The same for an IP address as text and a port; false when Host is no address. */
bool McpPortTaken(const FString& Host, int32 Port);
/** Binds Socket to Address; false, the port left to whoever has it, when another program listens there. */
bool McpBindAlone(ISocketSubsystem& Sockets, FSocket& Socket, const FInternetAddr& Address);
