// Copyright (c) 2025 EngineWire Contributors
//
// The fetch of a preflight's head revisions (McpPreflightFetchWorker.h), off the game thread.
//   Worker: a batch of heads started from the game thread returns at once and is read on its worker, in order, each
//   head once (two files no server has: each unread, with why), and the batch then says it is finished.
//   Deadline: a batch whose deadline has passed reads nothing and finishes.
//   Quit: the editor's quit lets go of a worker only while it is inside a provider's fetch; a batch reading its own
//   files is waited for to its end. (A worker let go of sleeps until the process ends, so none is made here.)
//   Folder: a download left by such a quit is deleted a day after it began, and one in progress is not, whatever time
//   the file itself has (svn export gives it the time its revision was committed).

#include "Preflight/McpPreflight.h"
#include "Preflight/McpPreflightFetchWorker.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreflightFetchTest, "EngineWire.Infra.PreflightFetch", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPreflight::PreflightFetchTesting
{
// What Batch reads until it finishes (at most Seconds).
TArray<FHeadRead> ReadAll(FHeadBatch& Batch, double Seconds)
{
	TArray<FHeadRead> All;
	const double Until = FPlatformTime::Seconds() + Seconds;
	while (!Batch.bFinished.load() && FPlatformTime::Seconds() < Until)
	{
		FPlatformProcess::Sleep(0.02f);
	}
	All.Append(Batch.Take());
	return All;
}
} // namespace McpPreflight::PreflightFetchTesting

bool FMcpPreflightFetchTest::RunTest(const FString& Parameters)
{
	using namespace McpPreflight;
	using namespace McpPreflight::PreflightFetchTesting;
	const FString Folder = HeadsFolder();
	TArray<FString> Files;
	TArray<FHeadJob> Jobs;
	for (const int32 Index : {7, 3})
	{
		Files.Add(FPaths::CreateTempFilename(*Folder, TEXT("NoServer"), TEXT(".uasset")));
		FFileHelper::SaveStringToFile(TEXT("not a package"), *Files.Last());
		Jobs.Add({Index, Files.Last(), FString::Printf(TEXT("/Game/NoServer%d"), Index), nullptr});
	}
	{
		const TSharedRef<FHeadBatch> Batch = StartHeadBatch(Jobs, FPlatformTime::Seconds() + 60.0, Folder);
		const TArray<FHeadRead> Read = ReadAll(*Batch, 60.0);
		TestTrue(TEXT("worker: the batch finishes"), Batch->bFinished.load());
		TestTrue(TEXT("worker: each head once, in order"), Read.Num() == 2 && Read[0].Index == 7 && Read[1].Index == 3);
		for (const FHeadRead& Head : Read)
		{
			TestFalse(FString::Printf(TEXT("worker: head %d unread"), Head.Index), Head.bRead);
			TestFalse(FString::Printf(TEXT("worker: head %d says why (%s)"), Head.Index, *Head.Why), Head.Why.IsEmpty());
		}
		TestEqual(TEXT("worker: nothing more to take"), Batch->Take().Num(), 0);
	}
	{
		const TSharedRef<FHeadBatch> Late = StartHeadBatch(Jobs, FPlatformTime::Seconds() - 1.0, Folder);
		TestEqual(TEXT("deadline passed: nothing read"), ReadAll(*Late, 30.0).Num(), 0);
		TestTrue(TEXT("deadline passed: finished"), Late->bFinished.load());
	}
	{
		// the quit's handshake: let go of only inside a provider's fetch, and for good once it is
		FHeadBatch Bare;
		TestFalse(TEXT("quit: not let go of between heads"), Bare.LetGo());
		Bare.Fetching(true);
		Bare.Fetching(false);
		TestFalse(TEXT("quit: not let go of after a fetch came back"), Bare.LetGo());
		Bare.Fetching(true);
		TestTrue(TEXT("quit: let go of inside a fetch, and again after"), Bare.LetGo() && Bare.LetGo());
	}
	{
		const TSharedRef<FHeadBatch> Own = StartHeadBatch(Jobs, FPlatformTime::Seconds() + 60.0, Folder);
		EndHeadBatches({Own}, 0.0);
		TestTrue(TEXT("quit: a batch reading files of its own is waited for to its end"), Own->bFinished.load() && !Own->LetGo());
	}
	{
		// a download a quit let go of two days ago, and one another call just made of a revision committed long ago
		const FDateTime Now = FDateTime::UtcNow();
		const FString Left = HeadFile(Folder, TEXT("Left.uasset"), Now - FTimespan::FromDays(2.0)), Fresh = HeadFile(Folder, TEXT("Fresh.umap"));
		TestTrue(TEXT("folder: a download keeps its file's extension"), Fresh.EndsWith(TEXT(".umap")));
		FFileHelper::SaveStringToFile(TEXT("half a package"), *Left);
		FFileHelper::SaveStringToFile(TEXT("a package"), *Fresh);
		IFileManager::Get().SetTimeStamp(*Fresh, Now - FTimespan::FromDays(400.0));
		HeadsFolder();
		TestFalse(TEXT("folder: a download begun two days ago is deleted"), FPaths::FileExists(Left));
		TestTrue(TEXT("folder: one just made is kept, its file dated by its revision"), FPaths::FileExists(Fresh));
		Files.Add(Fresh);
	}
	for (const FString& File : Files)
	{
		IFileManager::Get().Delete(*File, false, true, true);
	}
	return true;
}
#endif
