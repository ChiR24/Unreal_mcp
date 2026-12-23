#include "MCP/RemoteAccess/Net/McpRemoteAddress.h"

#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

namespace
{
struct FV4Block
{
	uint32 Prefix;
	int32 Bits;
};

struct FV6Block
{
	uint16 Groups[8];
	int32 Bits;
};

// IPv4 blocks the IPv4 special-purpose registry marks not globally reachable, with multicast and 240.0.0.0/4 (reserved,
// and the limited broadcast address in it).
const FV4Block V4NotReachable[] = {
	{ 0x00000000, 8 },   // "this network"
	{ 0x0A000000, 8 },   // private use
	{ 0x64400000, 10 },  // shared address space
	{ 0x7F000000, 8 },   // loopback
	{ 0xA9FE0000, 16 },  // link local
	{ 0xAC100000, 12 },  // private use
	{ 0xC0000000, 24 },  // IETF protocol assignments
	{ 0xC0000200, 24 },  // documentation (TEST-NET-1)
	{ 0xC0586300, 24 },  // deprecated 6to4 relay anycast
	{ 0xC0A80000, 16 },  // private use
	{ 0xC6120000, 15 },  // benchmarking
	{ 0xC6336400, 24 },  // documentation (TEST-NET-2)
	{ 0xCB007100, 24 },  // documentation (TEST-NET-3)
	{ 0xE0000000, 4 },   // multicast
	{ 0xF0000000, 4 },   // reserved
};

// Globally reachable entries inside a block above: PCP and TURN relay anycast.
const FV4Block V4Reachable[] = { { 0xC0000009, 32 }, { 0xC000000A, 32 } };

// Blocks inside global unicast 2000::/3 that the IPv6 special-purpose registry marks not globally reachable (Teredo,
// benchmarking and the deprecated ORCHID are in the first). Everything outside 2000::/3 (unspecified, loopback,
// discard, local-use NAT64, segment routing, unique local, link local, multicast) is refused before these are read.
const FV6Block V6NotReachable[] = {
	{ { 0x2001, 0x0000 }, 23 },  // IETF protocol assignments
	{ { 0x2001, 0x0db8 }, 32 },  // documentation
	{ { 0x3fff, 0x0000 }, 20 },  // documentation
};

// Globally reachable entries inside 2001::/23: PCP, TURN and DNS-SD SRP anycast, AMT, AS112-v6, ORCHIDv2, drone DETs.
const FV6Block V6Reachable[] = {
	{ { 0x2001, 0x0001, 0, 0, 0, 0, 0, 0x0001 }, 128 },
	{ { 0x2001, 0x0001, 0, 0, 0, 0, 0, 0x0002 }, 128 },
	{ { 0x2001, 0x0001, 0, 0, 0, 0, 0, 0x0003 }, 128 },
	{ { 0x2001, 0x0003 }, 32 },
	{ { 0x2001, 0x0004, 0x0112 }, 48 },
	{ { 0x2001, 0x0020 }, 28 },
	{ { 0x2001, 0x0030 }, 28 },
};

// IPv6 forms that carry an IPv4 address in their last 32 bits: IPv4-mapped and the NAT64 well-known prefix.
const FV6Block V6CarriesV4[] = { { { 0, 0, 0, 0, 0, 0xffff }, 96 }, { { 0x0064, 0xff9b }, 96 } };

// 6to4: the IPv4 address follows the 16-bit prefix.
const FV6Block SixToFour = { { 0x2002 }, 16 };

uint32 ReadV4(const uint8* Bytes)
{
	return (static_cast<uint32>(Bytes[0]) << 24) | (static_cast<uint32>(Bytes[1]) << 16) | (static_cast<uint32>(Bytes[2]) << 8)
		| static_cast<uint32>(Bytes[3]);
}

bool InBlock(uint32 Address, const FV4Block& Block)
{
	const uint32 Mask = Block.Bits == 0 ? 0u : ~0u << (32 - Block.Bits);
	return (Address & Mask) == (Block.Prefix & Mask);
}

bool InBlock(const uint8* Bytes, const FV6Block& Block)
{
	for (int32 Bit = 0; Bit < Block.Bits; Bit += 16)
	{
		const int32 Group = Bit / 16;
		const uint16 Value = static_cast<uint16>((Bytes[2 * Group] << 8) | Bytes[2 * Group + 1]);
		const uint16 Mask = static_cast<uint16>(0xFFFF << (16 - FMath::Min(16, Block.Bits - Bit)));
		if ((Value & Mask) != (Block.Groups[Group] & Mask))
		{
			return false;
		}
	}
	return true;
}

bool IsReachableV4(uint32 Address)
{
	for (const FV4Block& Block : V4Reachable)
	{
		if (InBlock(Address, Block))
		{
			return true;
		}
	}
	for (const FV4Block& Block : V4NotReachable)
	{
		if (InBlock(Address, Block))
		{
			return false;
		}
	}
	return true;
}

bool IsReachableV6(const uint8* Bytes)
{
	for (const FV6Block& Block : V6CarriesV4)
	{
		if (InBlock(Bytes, Block))
		{
			return IsReachableV4(ReadV4(Bytes + 12));
		}
	}
	if (InBlock(Bytes, SixToFour))
	{
		return IsReachableV4(ReadV4(Bytes + 2));
	}
	for (const FV6Block& Block : V6Reachable)
	{
		if (InBlock(Bytes, Block))
		{
			return true;
		}
	}
	for (const FV6Block& Block : V6NotReachable)
	{
		if (InBlock(Bytes, Block))
		{
			return false;
		}
	}
	return (Bytes[0] & 0xE0) == 0x20;
}

// Every address Host resolves to, each checked before any is dialed (and only these are dialed); empty with OutError
// when the name does not resolve or, with bPublicOnly, any answer is not globally reachable.
TArray<TSharedRef<FInternetAddr>> CheckedAddresses(ISocketSubsystem& Sockets, const FString& Host, bool bPublicOnly, FString& OutError)
{
	const FAddressInfoResult Resolved = Sockets.GetAddressInfo(*Host, nullptr, EAddressInfoFlags::Default, NAME_None);
	TArray<TSharedRef<FInternetAddr>> Checked;
	for (const FAddressInfoResultData& Result : Resolved.Results)
	{
		const TArray<uint8> Raw = Result.Address->GetRawIp();
		if (bPublicOnly && !McpRemoteAddress::IsGloballyReachable(Raw))
		{
			OutError = FString::Printf(TEXT("%s resolves to a non-public address"), *Host);
			return {};
		}
		if (!Checked.ContainsByPredicate([&Raw](const TSharedRef<FInternetAddr>& Known) { return Known->GetRawIp() == Raw; }))
		{
			Checked.Add(Result.Address->Clone());
		}
	}
	OutError = Checked.Num() == 0 ? FString::Printf(TEXT("%s does not resolve"), *Host) : FString();
	return Checked;
}

// A TCP connection to Target within Seconds, or null.
FSocket* DialAddress(ISocketSubsystem& Sockets, FInternetAddr& Target, double Seconds)
{
	FSocket* Socket = Sockets.CreateSocket(NAME_Stream, TEXT("McpTlsClient"), Target.GetProtocolType());
	if (!Socket)
	{
		return nullptr;
	}
	Socket->SetNonBlocking(true);
	Socket->SetNoDelay(true);
	Socket->Connect(Target);
	// Windows tells of a refused connection as an error alone, which a wait for writing does not see: it sat out all of
	// Seconds. The state is asked for between short waits.
	const double Until = FPlatformTime::Seconds() + Seconds;
	ESocketConnectionState State = SCS_NotConnected;
	for (double Left = Seconds; State == SCS_NotConnected && Left > 0.0; Left = Until - FPlatformTime::Seconds())
	{
		Socket->Wait(ESocketWaitConditions::WaitForWrite, FTimespan::FromSeconds(FMath::Min(Left, 0.1)));
		State = Socket->GetConnectionState();
	}
	if (State == SCS_Connected)
	{
		return Socket;
	}
	Socket->Close();
	Sockets.DestroySocket(Socket);
	return nullptr;
}
}

namespace McpRemoteAddress
{
bool IsGloballyReachable(TArrayView<const uint8> Raw)
{
	return Raw.Num() == 4 ? IsReachableV4(ReadV4(Raw.GetData())) : Raw.Num() == 16 && IsReachableV6(Raw.GetData());
}

FSocket* Dial(const FString& Host, int32 Port, bool bPublicOnly, FString& OutError)
{
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	const TArray<TSharedRef<FInternetAddr>> Targets = Sockets ? CheckedAddresses(*Sockets, Host, bPublicOnly, OutError)
		: TArray<TSharedRef<FInternetAddr>>();
	if (Targets.Num() == 0)
	{
		OutError = OutError.IsEmpty() ? FString::Printf(TEXT("%s does not resolve"), *Host) : OutError;
		return nullptr;
	}
	// One deadline for every address; each try takes a fair share of what is left (at most the 5 s one address had), so
	// an address that never answers cannot starve the rest.
	const double ConnectBy = FPlatformTime::Seconds() + 10.0;
	for (int32 Index = 0; Index < Targets.Num() && FPlatformTime::Seconds() < ConnectBy; ++Index)
	{
		Targets[Index]->SetPort(Port);
		const double Share = (ConnectBy - FPlatformTime::Seconds()) / (Targets.Num() - Index);
		if (FSocket* Socket = DialAddress(*Sockets, *Targets[Index], FMath::Min(Share, 5.0)))
		{
			return Socket;
		}
	}
	OutError = FString::Printf(TEXT("could not connect to %s:%d"), *Host, Port);
	return nullptr;
}
}
