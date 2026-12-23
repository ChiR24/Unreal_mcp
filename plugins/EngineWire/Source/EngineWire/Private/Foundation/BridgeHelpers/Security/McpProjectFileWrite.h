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
// Written in place instead, where a stop can leave part of the new bytes: a file with a second name or another user's
// (McpWriteProjectFile only), and every file on Windows, through one handle no other writer shares. Where the file system
// has no folder lock (flock), what a stop left is named in the log and left as it is. A program that opened the file
// before a call and writes to it through that handle after the call has compared it writes to a file that is on its way
// out: those bytes go with it.

/** Which file is at a path: device and inode (Windows: volume and file index), size, write time, and the SHA-1 of its
 * bytes where they were read. Invalid: no file. */
using FMcpProjectFileStamp = McpFileProtocol::FIdentity;

/** Told the stamp of the file a write is about to put at its name, before anything there changes, so its caller can record
 * which file will be its own. False refuses the write. Not called on Windows, which writes over the file in place. */
using FMcpProjectFileStaged = TFunction<bool(const FMcpProjectFileStamp& New)>;

/** Writes Bytes as the file at AbsolutePath (inside the project), making the folders it needs. The file's access is kept;
 * a first file gets what an ordinary create there gives. A file this user may not write (read-only) is refused, here and
 * by the calls below that change one, and so on Linux and Mac is one in a folder that takes no new entries, though the
 * file itself may be written: its new bytes are made beside it. False with OutError otherwise, nothing written. */
ENGINEWIRE_API bool McpWriteProjectFile(const FString& AbsolutePath, TArrayView<const uint8> Bytes, FString& OutError);

/** McpWriteProjectFile for text, written as UTF-8 without a byte-order mark. */
ENGINEWIRE_API bool McpWriteProjectText(const FString& AbsolutePath, const FString& Text, FString& OutError);

/** Reads the plain file at AbsolutePath whole, with its stamp, read steady (a file that changed as it was read is
 * refused). True with no bytes and an invalid stamp where no file is. */
ENGINEWIRE_API bool McpReadProjectFile(const FString& AbsolutePath, TArray<uint8>& OutBytes, FMcpProjectFileStamp& OutStamp, FString& OutError);

/** Writes Bytes at AbsolutePath only while the file there is Expected (an invalid Expected: only where no file is),
 * compared where no other writer reaches it, so a file another program put or changed there is never written over.
 * OutWritten: the stamp of the file written. False with OutError otherwise: the file there is as it was, unless
 * bOutChanged says that it is not there as it was any more (another program took the name meanwhile, and OutError says
 * where the file is kept; on Windows, a write that failed part way and could not be put back or removed). */
ENGINEWIRE_API bool McpReplaceProjectFile(const FString& AbsolutePath, TArrayView<const uint8> Bytes, const FMcpProjectFileStamp& Expected,
	FMcpProjectFileStamp& OutWritten, FString& OutError, bool* bOutChanged = nullptr, const FMcpProjectFileStaged& Staged = nullptr);

/** Removes the file at AbsolutePath only while it is Made. True where no file is. */
ENGINEWIRE_API bool McpRemoveProjectFile(const FString& AbsolutePath, const FMcpProjectFileStamp& Made, FString& OutError);

/** Whether the two calls above would take the file at AbsolutePath now, nothing changed: it is Expected, this user may
 * write it, and its folder takes the new bytes. Asked for each of several files that are to change together, before the
 * first one does; each call still looks again. False with OutError saying why not. */
ENGINEWIRE_API bool McpMayChangeProjectFile(const FString& AbsolutePath, const FMcpProjectFileStamp& Expected, FString& OutError);

/** Makes a new folder at AbsolutePath (inside the project) that only this user may enter (Windows: the system and the
 * administrators too), for copies of files others may not read. False with OutError when it is there or cannot be made. */
ENGINEWIRE_API bool McpMakeOwnProjectFolder(const FString& AbsolutePath, FString& OutError);

/** Whether the folder at AbsolutePath is this user's and only this user may write in it (Windows: the system and the
 * administrators too), as one McpMakeOwnProjectFolder made is, so what is in it was put there by this user: asked before
 * a file found there is acted on. False with OutError when it is not, or where the file system gives everyone access. */
ENGINEWIRE_API bool McpIsOwnProjectFolder(const FString& AbsolutePath, FString& OutError);

/** Puts right what writes the editor did not finish left (each folder one was under way in). Run at module start. */
void McpRecoverProjectWrites();
