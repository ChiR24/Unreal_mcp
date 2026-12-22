#pragma once

#include "CoreMinimal.h"
#include "Foundation/BridgeHelpers/Security/ProjectFile/McpFileProtocol.h"

// EngineWire's writer for a file it saves in the project (a kept look, a screenshot, a thumbnail, a report, a heightmap,
// a rig's .dna), for its domain modules too. A link put on the way after the resolver's check fails the write instead of
// carrying it outside the project. On Linux and Mac a write is one protocol (ProjectFile/McpFileProtocol.h): the new
// bytes go to a folder of their own beside the file, only this user entering it, the file there is moved in beside them
// and checked, the new file gets its access, and is then put at the name where none is. A write the editor did not
// finish (it closed or stopped) is put right on the next write in that folder and when the editor starts: the name then
// holds the file that was there or the new one, never part of one, and no file another program put there is lost.
// Windows writes in place through one handle no other writer shares.

/** Which file is at a path: device and inode (Windows: volume and file index), size, write time, and the SHA-1 of its
 * bytes where they were read. Invalid: no file. */
using FMcpProjectFileStamp = McpFileProtocol::FIdentity;

/** Writes Bytes as the file at AbsolutePath (inside the project), making the folders it needs. The file's access is kept;
 * a first file gets what an ordinary create there gives. False with OutError otherwise, nothing written. */
ENGINEWIRE_API bool McpWriteProjectFile(const FString& AbsolutePath, TArrayView<const uint8> Bytes, FString& OutError);

/** McpWriteProjectFile for text, written as UTF-8 without a byte-order mark. */
ENGINEWIRE_API bool McpWriteProjectText(const FString& AbsolutePath, const FString& Text, FString& OutError);

/** Reads the plain file at AbsolutePath whole, with its stamp, read steady (a file that changed as it was read is
 * refused). True with no bytes and an invalid stamp where no file is. */
ENGINEWIRE_API bool McpReadProjectFile(const FString& AbsolutePath, TArray<uint8>& OutBytes, FMcpProjectFileStamp& OutStamp, FString& OutError);

/** Writes Bytes at AbsolutePath only while the file there is Expected (an invalid Expected: only where no file is),
 * compared where no other writer reaches it, so a file another program put or changed there is never written over.
 * OutWritten: the stamp of the file written. False with OutError otherwise, the file there as it was. */
ENGINEWIRE_API bool McpReplaceProjectFile(const FString& AbsolutePath, TArrayView<const uint8> Bytes, const FMcpProjectFileStamp& Expected,
	FMcpProjectFileStamp& OutWritten, FString& OutError);

/** Removes the file at AbsolutePath only while it is Made. True where no file is. */
ENGINEWIRE_API bool McpRemoveProjectFile(const FString& AbsolutePath, const FMcpProjectFileStamp& Made, FString& OutError);

/** Puts right what writes the editor did not finish left (each folder one was under way in). Run at module start. */
void McpRecoverProjectWrites();
