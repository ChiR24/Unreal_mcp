#pragma once

// The bytes of a project file as its stamp names them: their SHA-1, taken where a stamp was read or written whole, so a
// write in place that keeps the size and sets the write time back still tells the file apart.

#include "CoreMinimal.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "Misc/SecureHash.h"

namespace McpProjectFileOpen
{
// The SHA-1 of the Size bytes Read gives from the start of a file, a piece at a time (Read(Into, At, Want) gives how
// many it read, 0 or less when it cannot): false when they cannot be read whole.
template <typename FRead>
bool HashRead(int64 Size, FRead&& Read, FSHAHash& Out)
{
	FSHA1 Sha;
	TArray<uint8> Piece;
	Piece.SetNumUninitialized(int32(FMath::Clamp<int64>(Size, 1, 1 << 20)));
	for (int64 Done = 0; Done < Size;)
	{
		const int64 Got = Read(Piece.GetData(), Done, int32(FMath::Min<int64>(Piece.Num(), Size - Done)));
		if (Got <= 0) return false;
		Sha.Update(Piece.GetData(), uint32(Got));
		Done += Got;
	}
	Sha.Final();
	Sha.GetHash(Out.Hash);
	return true;
}

// Stamp with the SHA-1 of Bytes, when they are the whole file it stamps (its size theirs).
inline FMcpProjectFileStamp WithContent(FMcpProjectFileStamp Stamp, TArrayView<const uint8> Bytes)
{
	Stamp.bHashed = Stamp.bValid && Stamp.Size == Bytes.Num();
	if (Stamp.bHashed) FSHA1::HashBuffer(Bytes.GetData(), uint32(Bytes.Num()), Stamp.Content.Hash);
	return Stamp;
}
} // namespace McpProjectFileOpen
