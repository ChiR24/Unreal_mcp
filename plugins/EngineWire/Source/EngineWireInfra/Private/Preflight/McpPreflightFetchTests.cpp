// Copyright (c) 2025 EngineWire Contributors
//
// The fetch of a preflight's head revisions (McpPreflightFetchWorker.h), off the game thread.
//   Worker: a batch of heads started from the game thread returns at once and is read on its worker, in order, each
//   head once (two files no server has: each unread, with why), and the batch then says it is finished.
//   Deadline: a batch whose deadline has passed reads nothing and finishes.
//   Quit: the editor's quit lets go of a worker only while it is inside a provider's fetch. A batch reading its own
//   files is waited for to its end; one whose fetch hangs (a server that stopped answering) is let go of once the wait
//   is up, and when that fetch comes back at last its worker does nothing more: no head read, never finished (it
//   sleeps until the process ends, as it would during a real quit).

#include "Preflight/McpPreflight.h"
#include "Preflight/McpPreflightFetchWorker.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "ISourceControlRevision.h"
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

// A provider's revision whose fetch does not come back until bRelease is set: a server that stopped answering.
class FStalledRevision final : public ISourceControlRevision
{
public:
	virtual bool Get(FString&, EConcurrency::Type) const override
	{
		bEntered = true;
		while (!bRelease.load())
		{
			FPlatformProcess::Sleep(0.01f);
		}
		return false;
	}
	virtual bool GetAnnotated(TArray<FAnnotationLine>&) const override { return false; }
	virtual bool GetAnnotated(FString&) const override { return false; }
	virtual const FString& GetFilename() const override { return Text; }
	virtual int32 GetRevisionNumber() const override { return 1; }
	virtual const FString& GetRevision() const override { return Text; }
	virtual const FString& GetDescription() const override { return Text; }
	virtual const FString& GetUserName() const override { return Text; }
	virtual const FString& GetClientSpec() const override { return Text; }
	virtual const FString& GetAction() const override { return Text; }
	virtual TSharedPtr<ISourceControlRevision, ESPMode::ThreadSafe> GetBranchSource() const override { return nullptr; }
	virtual const FDateTime& GetDate() const override { return Date; }
	virtual int32 GetCheckInIdentifier() const override { return 1; }
	virtual int32 GetFileSize() const override { return 0; }

	mutable std::atomic<bool> bEntered{false};
	std::atomic<bool> bRelease{false};
	FString Text = TEXT("1");
	FDateTime Date;
};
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
		const TSharedRef<FStalledRevision, ESPMode::ThreadSafe> Stalled = MakeShared<FStalledRevision, ESPMode::ThreadSafe>();
		TArray<FHeadJob> Hanging;
		Hanging.Add({1, Files[0], FString(TEXT("/Game/Stalled")), Stalled, EConcurrency::Asynchronous});
		const TSharedRef<FHeadBatch> Hung = StartHeadBatch(MoveTemp(Hanging), FPlatformTime::Seconds() + 60.0, Folder);
		const double Until = FPlatformTime::Seconds() + 30.0;
		while (!Stalled->bEntered.load() && FPlatformTime::Seconds() < Until)
		{
			FPlatformProcess::Sleep(0.01f);
		}
		const double Before = FPlatformTime::Seconds();
		EndHeadBatches({Hung}, 0.2);
		const double Took = FPlatformTime::Seconds() - Before;
		TestTrue(FString::Printf(TEXT("quit: a hung fetch is let go of once the wait is up (%.2f s)"), Took), Stalled->bEntered.load() && Took < 5.0 && !Hung->bFinished.load());
		Stalled->bRelease = true;
		FPlatformProcess::Sleep(0.5f);
		TestTrue(TEXT("quit: the fetch back at last, its worker does nothing more"), Hung->Take().IsEmpty() && !Hung->bFinished.load());
	}
	for (const FString& File : Files)
	{
		IFileManager::Get().Delete(*File, false, true, true);
	}
	return true;
}
#endif
