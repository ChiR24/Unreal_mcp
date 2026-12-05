#pragma once

#include "CoreMinimal.h"

// The records' vectors kept between editor starts (McpDenseSearch.h): Saved/EngineWire/Search/dense-records.bin, "EWD1",
// the encoder's model hash, the dimensions and count, then per record its text key and vector. A file another encoder
// or another size wrote is read as empty.
namespace McpDenseCache
{
FString CachePath();
/** A record text's key: its MD5. */
FString Key(const FString& Text);
/** The vectors kept for ModelHash at Dims, by text key; nothing when the file is missing or another encoder's. */
void Read(TMap<FString, TArray<float>>& OutByText, const FString& ModelHash, int32 Dims);
void Write(const TMap<FString, TArray<float>>& ByText, const FString& ModelHash, int32 Dims);
} // namespace McpDenseCache
