// The registry of self-registered apps: read once from Saved/MCP/remote-clients.json, and written whole (a temporary
// file moved over it) before any change to it is kept. An automation test swaps in a registry of its own, on its
// thread only (FMcpRemoteTestClientRegistry).
#include "MCP/RemoteAccess/OAuth/McpRemoteRegistry.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStorePrivate.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

struct McpRemoteClients::FRegistry
{
	FCriticalSection Mutex;
	FString File;            // empty for the editor's own: Saved/MCP/remote-clients.json
	bool bLoaded = false;
	FMcpRegisteredClients Clients;
	TArray<double> Recent;   // when the last minute's registrations came
};

namespace
{
using FClientRegistry = McpRemoteClients::FRegistry;

constexpr int32 MaxRegisteredClients = 64;
// Anyone who can reach the address can register: a limit for everyone that a stranger cannot keep spent with a few
// requests now and then, and that holds the writes of the registry's file and the turnover of its 64 places down.
constexpr int32 MaxRegistrationsPerMinute = 20;

#if WITH_DEV_AUTOMATION_TESTS
thread_local FClientRegistry* TestClientRegistry = nullptr;   // a test's, on the thread it runs on
#endif

// The registry this thread uses: the editor's, unless a test on this thread swapped in its own.
FClientRegistry& ClientRegistry()
{
#if WITH_DEV_AUTOMATION_TESTS
	if (TestClientRegistry)
	{
		return *TestClientRegistry;
	}
#endif
	static FClientRegistry Instance;
	return Instance;
}

FString ClientRegistryPath(const FClientRegistry& R)
{
	return R.File.IsEmpty() ? FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("remote-clients.json")) : R.File;
}

void LoadRegistryLocked(FClientRegistry& R)
{
	if (R.bLoaded)
	{
		return;
	}
	R.bLoaded = true;
	FString Text;
	const TSharedPtr<FJsonObject> Root = FFileHelper::LoadFileToString(Text, *ClientRegistryPath(R))
		? McpRemoteHttp::ParseJsonObject(Text) : nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Clients = nullptr;
	if (!Root.IsValid() || !Root->TryGetArrayField(TEXT("clients"), Clients))
	{
		return;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Clients)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		bool bValid = Value.IsValid() && Value->TryGetObject(Object);
		FMcpRemoteClient Client;
		if (bValid)
		{
			Client.ClientId = McpRemoteHttp::Str(**Object, TEXT("client_id"));
			Client.Name = McpRemoteClients::PrintableName(McpRemoteHttp::Str(**Object, TEXT("client_name")));
			Client.RedirectUris = McpRemoteRegistry::Strings(**Object, TEXT("redirect_uris"), bValid);
			Client.AuthMethod = McpRemoteHttp::Str(**Object, TEXT("token_endpoint_auth_method"));
			Client.SecretHash = McpRemoteHttp::Str(**Object, TEXT("secret_hash"));
			double At = 0.0;
			(*Object)->TryGetNumberField(TEXT("client_id_issued_at"), At);
			Client.RegisteredAt = static_cast<int64>(At);
			Client.bSelfRegistered = true;
		}
		if (bValid && Client.ClientId.StartsWith(TEXT("ewd_")) && Client.RedirectUris.Num() > 0)
		{
			R.Clients.Add(Client.ClientId, MoveTemp(Client));
		}
	}
}

// Writes Clients as R's file; false when it could not, and then the file is as it was.
bool SaveRegistryLocked(const FClientRegistry& R, const FMcpRegisteredClients& Clients)
{
	TArray<TSharedPtr<FJsonValue>> Values;
	for (const TPair<FString, FMcpRemoteClient>& Pair : Clients)
	{
		const TSharedRef<FJsonObject> Object = McpRemoteRegistry::ClientJson(Pair.Value);
		Object->SetStringField(TEXT("secret_hash"), Pair.Value.SecretHash);
		Values.Add(MakeShared<FJsonValueObject>(Object));
	}
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("version"), 1);
	Root->SetArrayField(TEXT("clients"), Values);
	const FString Path = ClientRegistryPath(R);
	const FString Temp = Path + TEXT(".tmp");
	if (!FFileHelper::SaveStringToFile(McpRemoteHttp::JsonText(Root), *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
		|| !IFileManager::Get().Move(*Path, *Temp, true, true))
	{
		IFileManager::Get().Delete(*Temp, false, true, true);
		UE_LOG(LogMcpRemoteAccess, Warning, TEXT("EngineWire remote access: could not write %s"), *Path);
		return false;
	}
	return true;
}
}

namespace McpRemoteRegistry
{
TArray<FString> Strings(const FJsonObject& Object, const TCHAR* Name, bool& bOutValid)
{
	TArray<FString> Out;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Object.HasField(Name))
	{
		return Out;
	}
	bOutValid &= Object.TryGetArrayField(Name, Values) && Values->Num() <= 16;
	for (int32 Index = 0; bOutValid && Index < Values->Num(); ++Index)
	{
		FString Item;
		bOutValid &= (*Values)[Index].IsValid() && (*Values)[Index]->TryGetString(Item);
		Out.Add(Item);
	}
	return Out;
}

TSharedRef<FJsonObject> ClientJson(const FMcpRemoteClient& Client)
{
	TArray<TSharedPtr<FJsonValue>> Uris;
	for (const FString& Uri : Client.RedirectUris)
	{
		Uris.Add(MakeShared<FJsonValueString>(Uri));
	}
	const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("client_id"), Client.ClientId);
	Out->SetStringField(TEXT("client_name"), Client.Name);
	Out->SetArrayField(TEXT("redirect_uris"), Uris);
	Out->SetStringField(TEXT("token_endpoint_auth_method"), Client.AuthMethod);
	Out->SetNumberField(TEXT("client_id_issued_at"), static_cast<double>(Client.RegisteredAt));
	return Out;
}

FString Reclaimable(const FMcpRegisteredClients& Clients, const TArray<FString>& Needed)
{
	FString Oldest;
	int64 OldestAt = MAX_int64;
	for (const TPair<FString, FMcpRemoteClient>& Pair : Clients)
	{
		const bool bNeeded = Needed.ContainsByPredicate(
			[&Pair](const FString& Id) { return Id.Equals(Pair.Key, ESearchCase::CaseSensitive); });
		if (!bNeeded && (Oldest.IsEmpty() || Pair.Value.RegisteredAt < OldestAt))
		{
			Oldest = Pair.Key;
			OldestAt = Pair.Value.RegisteredAt;
		}
	}
	return Oldest;
}

EAdded Add(const FMcpRemoteClient& Client)
{
	// A registration an app signs in with, or is signing in with now, is never given up: the store's lock is held until
	// this is done, so no app starts a sign-in with one that is about to go (McpRemoteStoreDetail::HasRegistration). The
	// store's lock always comes first, then this registry's.
	FScopeLock SignIns(&McpRemoteStoreDetail::State().Mutex);
	TArray<FString> Needed = McpRemoteClients::SignedInClients();
	Needed.Append(McpRemoteStore::SigningInClients());
	FClientRegistry& R = ClientRegistry();
	FScopeLock Lock(&R.Mutex);
	LoadRegistryLocked(R);
	const double Now = FPlatformTime::Seconds();
	R.Recent.RemoveAll([Now](double At) { return At + 60.0 < Now; });
	// mcp-cap: input (past the minute's registrations the app is refused with a 429 in McpRemoteRegister.cpp)
	if (R.Recent.Num() >= MaxRegistrationsPerMinute)
	{
		return EAdded::TooMany;
	}
	R.Recent.Add(Now);
	FMcpRegisteredClients Candidate = R.Clients;
	while (Candidate.Num() >= MaxRegisteredClients)
	{
		const FString Spare = Reclaimable(Candidate, Needed);
		if (Spare.IsEmpty())
		{
			return EAdded::Full;
		}
		Candidate.Remove(Spare);
	}
	Candidate.Add(Client.ClientId, Client);
	if (!SaveRegistryLocked(R, Candidate))
	{
		return EAdded::NotSaved;
	}
	R.Clients = MoveTemp(Candidate);
	return EAdded::Added;
}
}

namespace McpRemoteClients
{
bool FindRegistered(const FString& ClientId, FMcpRemoteClient& Out)
{
	FClientRegistry& R = ClientRegistry();
	FScopeLock Lock(&R.Mutex);
	LoadRegistryLocked(R);
	const FMcpRemoteClient* Found = R.Clients.Find(ClientId);
	if (Found)
	{
		Out = *Found;
	}
	return Found != nullptr;
}
}

#if WITH_DEV_AUTOMATION_TESTS
FMcpRemoteTestClientRegistry::FMcpRemoteTestClientRegistry(const FString& InFile)
	: File(InFile.IsEmpty() ? FPaths::CreateTempFilename(FPlatformProcess::UserTempDir(), TEXT("EngineWireClients"), TEXT(".json"))
		: InFile)
	, Registry(MakeUnique<McpRemoteClients::FRegistry>())
	, Previous(TestClientRegistry)
{
	Registry->File = File;
	TestClientRegistry = Registry.Get();
}

FMcpRemoteTestClientRegistry::~FMcpRemoteTestClientRegistry()
{
	TestClientRegistry = Previous;
	IFileManager::Get().Delete(*File, false, true, true);
	IFileManager::Get().Delete(*(File + TEXT(".tmp")), false, true, true);
}
#endif
