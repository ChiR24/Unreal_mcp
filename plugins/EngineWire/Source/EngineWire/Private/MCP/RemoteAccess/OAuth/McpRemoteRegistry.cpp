// The registry of self-registered apps: read once from Saved/MCP/remote-clients.json, and written whole (a temporary
// file moved over it) before any change to it is kept.
#include "MCP/RemoteAccess/OAuth/McpRemoteRegistry.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

namespace
{
constexpr int32 MaxRegisteredClients = 64;
constexpr int32 MaxRegistrationsPerHour = 20;

struct FClientRegistry
{
	FCriticalSection Mutex;
	bool bLoaded = false;
	FMcpRegisteredClients Clients;
	TArray<double> Recent;   // when the last hour's registrations came
};

FClientRegistry& ClientRegistry()
{
	static FClientRegistry Instance;
	return Instance;
}

FString ClientRegistryPath()
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("remote-clients.json"));
}

void LoadRegistryLocked(FClientRegistry& R)
{
	if (R.bLoaded)
	{
		return;
	}
	R.bLoaded = true;
	FString Text;
	const TSharedPtr<FJsonObject> Root = FFileHelper::LoadFileToString(Text, *ClientRegistryPath())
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

// Writes Clients as the registry's file; false when it could not, and then the file is as it was.
bool SaveRegistryLocked(const FMcpRegisteredClients& Clients)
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
	const FString Path = ClientRegistryPath();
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

FString Reclaimable(const FMcpRegisteredClients& Clients, const TArray<FString>& SignedIn)
{
	FString Oldest;
	int64 OldestAt = MAX_int64;
	for (const TPair<FString, FMcpRemoteClient>& Pair : Clients)
	{
		const bool bNeeded = SignedIn.ContainsByPredicate(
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
	// Read before this lock is taken: the grant store keeps its own.
	const TArray<FString> SignedIn = McpRemoteClients::SignedInClients();
	FClientRegistry& R = ClientRegistry();
	FScopeLock Lock(&R.Mutex);
	LoadRegistryLocked(R);
	const double Now = FPlatformTime::Seconds();
	R.Recent.RemoveAll([Now](double At) { return At + 3600.0 < Now; });
	if (R.Recent.Num() >= MaxRegistrationsPerHour)
	{
		return EAdded::TooMany;
	}
	R.Recent.Add(Now);
	FMcpRegisteredClients Candidate = R.Clients;
	while (Candidate.Num() >= MaxRegisteredClients)
	{
		const FString Spare = Reclaimable(Candidate, SignedIn);
		if (Spare.IsEmpty())
		{
			return EAdded::Full;
		}
		Candidate.Remove(Spare);
	}
	Candidate.Add(Client.ClientId, Client);
	if (!SaveRegistryLocked(Candidate))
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
