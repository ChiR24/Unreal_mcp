// The grants file (Saved/MCP/remote-access.json, or a test store's own) the store reads once and writes after each
// change to a grant.
#include "MCP/RemoteAccess/OAuth/McpRemoteStorePrivate.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace McpRemoteStoreDetail
{
namespace
{
constexpr int32 MaxGrantsKept = 256;

FString GrantsFilePath(const FState& S)
{
	return S.FilePath.IsEmpty() ? FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("remote-access.json")) : S.FilePath;
}

TArray<TSharedPtr<FJsonValue>> JsonStrings(const TArray<FString>& In)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const FString& Item : In)
	{
		Out.Add(MakeShared<FJsonValueString>(Item));
	}
	return Out;
}

TArray<FString> StringsAt(const FJsonObject& Object, const TCHAR* Name)
{
	TArray<FString> Out;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (Object.TryGetArrayField(Name, Values))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			FString Item;
			if (Value.IsValid() && Value->TryGetString(Item))
			{
				Out.Add(Item);
			}
		}
	}
	return Out;
}

TSharedRef<FJsonObject> GrantJson(const FMcpRemoteGrant& Grant)
{
	const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("id"), Grant.Id);
	Out->SetStringField(TEXT("clientId"), Grant.ClientId);
	Out->SetStringField(TEXT("clientName"), Grant.ClientName);
	Out->SetStringField(TEXT("resource"), Grant.Resource);
	Out->SetArrayField(TEXT("scopes"), JsonStrings(Grant.Choice.Scopes));
	Out->SetArrayField(TEXT("paths"), JsonStrings(Grant.Choice.Paths));
	Out->SetStringField(TEXT("approvedBy"), Grant.ApprovedBy);
	Out->SetNumberField(TEXT("createdAt"), static_cast<double>(Grant.CreatedAt));
	Out->SetNumberField(TEXT("lastUsedAt"), static_cast<double>(Grant.LastUsedAt));
	Out->SetStringField(TEXT("refreshHash"), Grant.RefreshHash);
	Out->SetArrayField(TEXT("spentRefreshHashes"), JsonStrings(Grant.SpentRefreshHashes));
	return Out;
}

bool GrantOf(const FJsonObject& Object, FMcpRemoteGrant& Out)
{
	Out.Id = McpRemoteHttp::Str(Object, TEXT("id"));
	Out.ClientId = McpRemoteHttp::Str(Object, TEXT("clientId"));
	Out.ClientName = McpRemoteHttp::Str(Object, TEXT("clientName"));
	Out.Resource = McpRemoteHttp::Str(Object, TEXT("resource"));
	Out.Choice.Scopes = StringsAt(Object, TEXT("scopes"));
	Out.Choice.Paths = StringsAt(Object, TEXT("paths"));
	Out.ApprovedBy = McpRemoteHttp::Str(Object, TEXT("approvedBy"));
	double CreatedAt = 0.0;
	double LastUsedAt = 0.0;
	Object.TryGetNumberField(TEXT("createdAt"), CreatedAt);
	Object.TryGetNumberField(TEXT("lastUsedAt"), LastUsedAt);
	Out.CreatedAt = static_cast<int64>(CreatedAt);
	Out.LastUsedAt = static_cast<int64>(LastUsedAt);
	Out.RefreshHash = McpRemoteHttp::Str(Object, TEXT("refreshHash"));
	Out.SpentRefreshHashes = StringsAt(Object, TEXT("spentRefreshHashes"));
	return !Out.Id.IsEmpty() && !Out.ClientId.IsEmpty() && !Out.RefreshHash.IsEmpty() && Out.Choice.Scopes.Num() > 0;
}
}

FState& State()
{
	static FState Owner;
#if WITH_DEV_AUTOMATION_TESTS
	if (McpRemoteStore::FTestStore* Test = TestStoreSlot())
	{
		return Test->Get();
	}
#endif
	return Owner;
}

void EnsureLoadedLocked(FState& S)
{
	if (S.bLoaded)
	{
		return;
	}
	S.bLoaded = true;
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *GrantsFilePath(S)))
	{
		return;
	}
	const TSharedPtr<FJsonObject> Root = McpRemoteHttp::ParseJsonObject(Text);
	const TArray<TSharedPtr<FJsonValue>>* Grants = nullptr;
	if (!Root.IsValid() || !Root->TryGetArrayField(TEXT("grants"), Grants))
	{
		UE_LOG(LogMcpRemoteAccess, Warning, TEXT("EngineWire remote access: %s is not a grants file; connected apps sign in again"),
			*GrantsFilePath(S));
		return;
	}
	const int64 Oldest = UnixNow() - McpRemoteConfig::Get().SignInSeconds;
	for (const TSharedPtr<FJsonValue>& Value : *Grants)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FMcpRemoteGrant Grant;
		if (Value.IsValid() && Value->TryGetObject(Object) && GrantOf(**Object, Grant) && Grant.LastUsedAt >= Oldest)
		{
			S.Grants.Add(Grant.Id, MoveTemp(Grant));
		}
	}
}

void SaveLocked(const FState& S)
{
	TArray<const FMcpRemoteGrant*> Ordered;
	for (const TPair<FString, FMcpRemoteGrant>& Pair : S.Grants)
	{
		Ordered.Add(&Pair.Value);
	}
	Ordered.Sort([](const FMcpRemoteGrant& A, const FMcpRemoteGrant& B) { return A.CreatedAt < B.CreatedAt; });
	TArray<TSharedPtr<FJsonValue>> Grants;
	for (const FMcpRemoteGrant* Grant : Ordered)
	{
		Grants.Add(MakeShared<FJsonValueObject>(GrantJson(*Grant)));
	}
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("version"), 1);
	Root->SetArrayField(TEXT("grants"), Grants);
	const FString Path = GrantsFilePath(S);
	const FString Temp = Path + TEXT(".tmp");
	if (!FFileHelper::SaveStringToFile(McpRemoteHttp::JsonText(Root), *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
		|| !IFileManager::Get().Move(*Path, *Temp, true, true))
	{
		IFileManager::Get().Delete(*Temp, false, true, true);
		UE_LOG(LogMcpRemoteAccess, Warning, TEXT("EngineWire remote access: could not write %s; connected apps sign in again after a restart"),
			*Path);
	}
}

void RevokeGrantLocked(FState& S, FString GrantId)
{
	if (GrantId.IsEmpty() || S.Grants.Remove(GrantId) == 0)
	{
		return;
	}
	for (auto It = S.Access.CreateIterator(); It; ++It)
	{
		if (It.Value().GrantId == GrantId)
		{
			It.RemoveCurrent();
		}
	}
	SaveLocked(S);
}

void TrimGrantsLocked(FState& S)
{
	while (S.Grants.Num() > MaxGrantsKept)
	{
		FString Oldest;
		int64 OldestUse = MAX_int64;
		for (const TPair<FString, FMcpRemoteGrant>& Pair : S.Grants)
		{
			if (Pair.Value.LastUsedAt < OldestUse)
			{
				OldestUse = Pair.Value.LastUsedAt;
				Oldest = Pair.Key;
			}
		}
		RevokeGrantLocked(S, Oldest);
	}
}
}

// The folders and scopes an approval names, as the consent page and a link send them.
namespace McpRemoteStore
{
TArray<FString> CleanPaths(const FString& Typed)
{
	TArray<FString> Parts;
	Typed.ParseIntoArray(Parts, TEXT(","), true);
	TArray<FString> Out;
	for (FString Part : Parts)
	{
		Part.TrimStartAndEndInline();
		while (Part.Len() > 1 && Part.EndsWith(TEXT("/")))
		{
			Part.LeftChopInline(1);
		}
		bool bValid = Part.Len() > 1 && Part.Len() <= 256 && Part.StartsWith(TEXT("/")) && !Part.Contains(TEXT("//"));
		for (const TCHAR Ch : Part)
		{
			bValid &= (FChar::IsAlnum(Ch) && Ch < 128) || Ch == TEXT('/') || Ch == TEXT('_') || Ch == TEXT('-');
		}
		if (bValid && Out.Num() < 16)
		{
			Out.AddUnique(Part);
		}
	}
	return Out;
}

TArray<EMcpCapabilityScope> ScopesOf(const TArray<FString>& Words)
{
	TArray<EMcpCapabilityScope> Out;
	for (const FString& Word : Words)
	{
		if (Word == TEXT("read") || Word == TEXT("write") || Word == TEXT("destructive"))
		{
			Out.AddUnique(Word == TEXT("read") ? EMcpCapabilityScope::Read
				: Word == TEXT("write") ? EMcpCapabilityScope::Write : EMcpCapabilityScope::Destructive);
		}
	}
	return Out;
}
}
