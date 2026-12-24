#include "Foundation/Diagnostics/McpDiagnosticsSnapshot.h"

#include "Foundation/Diagnostics/McpDiagnosticsSnapshotFileNames.h"
#include "Foundation/Diagnostics/McpDiagnosticsSnapshotSchema.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"

void FMcpDiagnosticsSnapshot::RotateOnStartup()
{
	FScopeLock Lock(&Mutex);
	if (DiagnosticsRoot().IsEmpty() || !EnsureDiagnosticsDirectory())
	{
		return;
	}
	RecoverTempFor(McpDiagnosticsSnapshotFileNames::CurrentFileName(), McpDiagnosticsSnapshotFileNames::CurrentTempName());
	RecoverTempFor(McpDiagnosticsSnapshotFileNames::PreviousFileName(), McpDiagnosticsSnapshotFileNames::PreviousTempName());

	FString Content;
	McpDiagnosticsSchema::FMcpDiagnosticsSnapshotState Loaded;
	const bool bCurrentValid = LoadAndValidateFile(McpDiagnosticsSnapshotFileNames::CurrentFileName(), Content, Loaded);
	if (bCurrentValid && McpDiagnosticsSchema::HasRecordedEvents(Loaded))
	{
		WriteFileAtomic(McpDiagnosticsSnapshotFileNames::PreviousFileName(), McpDiagnosticsSnapshotFileNames::PreviousTempName(), McpDiagnosticsSchema::SerializeState(Loaded));
	}

	FString PreviousContent;
	McpDiagnosticsSchema::FMcpDiagnosticsSnapshotState PreviousFileState;
	bHasPrevious = LoadAndValidateFile(McpDiagnosticsSnapshotFileNames::PreviousFileName(), PreviousContent, PreviousFileState);
	if (bHasPrevious)
	{
		PreviousState = MoveTemp(PreviousFileState);
	}

	InitializeFreshCurrent();
}

void FMcpDiagnosticsSnapshot::RecoverTempFor(const FString& TargetName, const FString& TempName)
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	const FString TempPath = FPaths::Combine(DiagnosticsRoot(), TempName);
	const FString TargetPath = FPaths::Combine(DiagnosticsRoot(), TargetName);
	if (!PlatformFile.FileExists(*TempPath))
	{
		return;
	}
	FString Content;
	McpDiagnosticsSchema::FMcpDiagnosticsSnapshotState Loaded;
	const bool bTempValid = LoadAndValidateFile(TempName, Content, Loaded);
	const bool bTargetValid = PlatformFile.FileExists(*TargetPath)
		&& LoadAndValidateFile(TargetName, Content, Loaded);
	if (bTempValid && !bTargetValid)
	{
		// Over a target that is there but broken too, and where the move fails the record stays in its temp for the next start.
		IFileManager::Get().Move(*TargetPath, *TempPath, /*Replace=*/true);
	}
	else
	{
		PlatformFile.DeleteFile(*TempPath);
	}
}
