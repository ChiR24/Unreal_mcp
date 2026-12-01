#include "MCP/Gateway/Search/Dense/McpDenseCache.h"

#include "Core/Compatibility/McpVersionCompatibility.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"

namespace McpDenseCache
{
FString CachePath()
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EngineWire"), TEXT("Search"), TEXT("dense-records.bin"));
}

FString Key(const FString& Text)
{
	// The text's UTF-8 bytes: an ANSI hash would fold every character past Latin-1 to the same '?'.
	const FTCHARToUTF8 Utf8(*Text);
	return FMD5::HashBytes(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
}

// "EWD1", the model hash (32 ASCII), dimensions, count, then per record its text key (32 ASCII) and vector.
void Read(TMap<FString, TArray<float>>& OutByText, const FString& ModelHash, int32 Dims)
{
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *CachePath(), FILEREAD_Silent) || Bytes.Num() < 44) return;
	if (FMemory::Memcmp(Bytes.GetData(), "EWD1", 4) != 0) return;
	const FString Hash = MCP_STRING_FROM_PTR_SIZE(reinterpret_cast<const ANSICHAR*>(Bytes.GetData() + 4), 32);
	int32 D = 0, Count = 0;
	FMemory::Memcpy(&D, Bytes.GetData() + 36, 4);
	FMemory::Memcpy(&Count, Bytes.GetData() + 40, 4);
	const int64 Entry = 32 + static_cast<int64>(D) * 4;
	if (Hash != ModelHash || D != Dims || Count < 0 || 44 + Entry * Count != Bytes.Num()) return;
	for (int32 I = 0; I < Count; ++I)
	{
		const uint8* At = Bytes.GetData() + 44 + Entry * I;
		TArray<float> V;
		V.SetNumUninitialized(D);
		FMemory::Memcpy(V.GetData(), At + 32, D * 4);
		OutByText.Add(MCP_STRING_FROM_PTR_SIZE(reinterpret_cast<const ANSICHAR*>(At), 32), MoveTemp(V));
	}
}

void Write(const TMap<FString, TArray<float>>& ByText, const FString& ModelHash, int32 Dims)
{
	TArray<uint8> Bytes;
	Bytes.Append(reinterpret_cast<const uint8*>("EWD1"), 4);
	const FTCHARToUTF8 Hash(*ModelHash);
	Bytes.Append(reinterpret_cast<const uint8*>(Hash.Get()), 32);
	const int32 Count = ByText.Num();
	Bytes.Append(reinterpret_cast<const uint8*>(&Dims), 4);
	Bytes.Append(reinterpret_cast<const uint8*>(&Count), 4);
	for (const TPair<FString, TArray<float>>& Pair : ByText)
	{
		const FTCHARToUTF8 K(*Pair.Key);
		Bytes.Append(reinterpret_cast<const uint8*>(K.Get()), 32);
		Bytes.Append(reinterpret_cast<const uint8*>(Pair.Value.GetData()), Dims * 4);
	}
	// Written beside the cache and moved over it, so an editor that stops part way leaves the old cache, not half a new one.
	const FString Path = CachePath();
	const FString Partial = Path + TEXT(".partial");
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
	if (!FFileHelper::SaveArrayToFile(Bytes, *Partial) || !IFileManager::Get().Move(*Path, *Partial, true, true))
	{
		IFileManager::Get().Delete(*Partial, false, true, true);
	}
}
} // namespace McpDenseCache
