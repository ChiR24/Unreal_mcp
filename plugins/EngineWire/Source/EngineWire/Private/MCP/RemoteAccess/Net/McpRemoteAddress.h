#pragma once

#include "CoreMinimal.h"

class FSocket;

// Which resolved addresses a URL anyone may name may reach (IANA's IPv4 and IPv6 special-purpose address registries),
// and the connection to a host through only addresses checked.
namespace McpRemoteAddress
{
	/** Whether Raw (4 bytes IPv4 or 16 bytes IPv6, network order) is globally reachable unicast: not loopback, private,
	 *  shared, link-local, documentation, benchmarking, reserved, multicast or any other block the registries mark not
	 *  globally reachable. IPv4 carried in IPv6 (::ffff:0:0/96, 64:ff9b::/96, 2002::/16) is judged as that IPv4. */
	bool IsGloballyReachable(TArrayView<const uint8> Raw);

	/** Resolves Host and connects to it on Port: every address it resolves to is checked first (with bPublicOnly each
	 *  must be globally reachable, or none is dialed), then each is tried in turn within one deadline. A connected
	 *  non-blocking socket (the caller destroys it), or null with OutError. */
	FSocket* Dial(const FString& Host, int32 Port, bool bPublicOnly, FString& OutError);
}
