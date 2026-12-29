// Copyright (c) 2025 EngineWire Contributors
//
// launch_build's pictures without a packaged game: the files one would leave, named as the switches name them, become the
// run's first and last moment. A run that ends black is told as one, also under a HUD; so is a run nobody saw; and a run is
// held against a kept look.

#include "Domains/SystemControl/Launch/McpBuildRunPictures.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/SystemControl/Launch/McpBuildRunGame.h"
#include "Domains/SystemControl/McpSystemPackageJobs.h"
#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace
{
const FIntPoint RunPictureSize(64, 40);
const FColor RunPictureColour(200, 180, 160);

// A picture whose upper Lit of the rows show something and whose others are black.
TArray<FColor> RunPicture(double Lit)
{
	TArray<FColor> Pixels;
	Pixels.Init(FColor::Black, RunPictureSize.X * RunPictureSize.Y);
	for (int32 At = 0; At < FMath::RoundToInt32(RunPictureSize.Y * Lit) * RunPictureSize.X; ++At) { Pixels[At] = RunPictureColour; }
	return Pixels;
}

TSharedPtr<FJsonObject> RunStatus(const McpPackageJobs::FJob& Job)
{
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	McpBuildRun::AppendPictures(Job, Result);
	return Result;
}

FString WarningsOf(const TSharedPtr<FJsonObject>& Result)
{
	return FString::Join(McpHandlerUtils::GetStringArrayField(Result, TEXT("warnings")), TEXT(" | "));
}

// "lit/litWorld@atSeconds" of every moment on the sheet, and "-" for what stands beside them.
FString RowsOf(const TSharedPtr<FJsonObject>& Result)
{
	FString Out;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (Result->TryGetArrayField(TEXT("pictures"), Rows))
	{
		for (const TSharedPtr<FJsonValue>& Each : *Rows)
		{
			const TSharedPtr<FJsonObject> Row = Each->AsObject();
			Out += Row->HasField(TEXT("atSeconds")) ? FString::Printf(TEXT("%g/%g@%g "), GetJsonNumberField(Row, TEXT("lit"), -1.0),
				GetJsonNumberField(Row, TEXT("litWorld"), -1.0), Row->GetNumberField(TEXT("atSeconds"))) : FString(TEXT("- "));
		}
	}
	return Out.TrimEnd();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBuildRunPicturesTest, "EngineWire.SystemControl.BuildRunPictures",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpBuildRunPicturesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IFileManager& Files = IFileManager::Get();
	const FString JobId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
	const FString LookName = TEXT("McpBuildRun_") + JobId.Left(8);
	const FString Saved = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
	McpPackageJobs::FJob Job;
	Job.Configuration = TEXT("Development");
	Job.StartedUtc = FDateTime::FromUnixTimestamp(FDateTime::UtcNow().ToUnixTimestamp() - 60); // some file systems keep whole seconds
	Job.GameSaved = Saved / TEXT("Imports/McpBuildRun_") + JobId.Left(8);
	ON_SCOPE_EXIT
	{
		Files.DeleteDirectory(*Job.GameSaved, false, true);
		for (const TCHAR* Folder : {TEXT("Screenshots"), TEXT("EngineWire/LookDiffs")})
		{
			TArray<FString> Made;
			Files.FindFiles(Made, *(Saved / Folder / TEXT("McpRun_") + JobId.Left(8) + TEXT("*")), true, false);
			for (const FString& Name : Made) { Files.Delete(*(Saved / Folder / Name)); }
		}
		TArray<FString> Removed;
		FString Code, Error;
		McpLook::Delete(LookName, Removed, Code, Error);
	};

	// The switches: read back as the engine reads them, a world and a screen for each moment, close enough together that the
	// last picture lies in the last third of a run of any frame rate.
	FString Commands;
	TArray<FString> Each, Names;
	TestTrue(TEXT("the engine reads the commands whole"), FParse::Value(*McpBuildRun::PictureSwitches(JobId, {TEXT("sg.ShadowQuality 0")}), TEXT("-csvExecCmds="), Commands, false) && Commands.Len() < 4000);
	TestTrue(TEXT("the look's quality is set first"), Commands.StartsWith(TEXT("10:sg.ShadowQuality 0,30:Shot ")));
	Commands.ParseIntoArray(Each, TEXT(","));
	Each.RemoveAt(0); // which is no picture
	int32 Before = 30;
	bool bClose = Each.Num() > 30;
	for (const FString& Command : Each)
	{
		const int32 Frame = FCString::Atoi(*Command);
		bClose &= Frame >= Before && Frame <= Before * 3 / 2 + 1;
		Before = Frame;
		FParse::Value(*Command, TEXT("filename="), Names.AddDefaulted_GetRef());
	}
	TestTrue(*FString::Printf(TEXT("its pictures lie close enough, up to frame %d"), Before), bClose && Before > 120 * 1000);
	if (!TestTrue(TEXT("and are named"), Names.Num() > 8 && !Names.Contains(FString()))) { return false; }

	const auto Put = [&](int32 Name, double Lit, double AtSeconds, bool bCut = false)
	{
		const TArray<FColor> Pixels = RunPicture(Lit);
		TArray64<uint8> Png;
		FImageUtils::PNGCompressImageArray(RunPictureSize.X, RunPictureSize.Y, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
		if (bCut) { Png.SetNum(Png.Num() / 2); }
		const FString File = Job.GameSaved / TEXT("Screenshots/Windows") / Names[Name] + TEXT(".png");
		TestTrue(TEXT("a picture of the game is there"), FFileHelper::SaveArrayToFile(Png, *File) && Files.SetTimeStamp(*File, Job.StartedUtc + FTimespan::FromSeconds(AtSeconds)));
	};
	Put(0, 1.0, 2.0);
	Put(1, 1.0, 2.0);
	Put(2, 1.0, 5.0);
	Put(3, 1.0, 5.0);
	Put(4, 0.0, 50.0); // the world has gone black, a HUD stands over it
	Put(5, 0.1, 50.0);
	Put(6, 1.0, 55.0, true); // the game was ended while it wrote this one
	const FString Profiling = Job.GameSaved / TEXT("Profiling/CSV");
	const FString Older = Profiling / TEXT("Profile(20200101_000000).csv");
	FFileHelper::SaveStringToFile(TEXT("old"), *Older);
	Files.SetTimeStamp(*Older, Job.StartedUtc - FTimespan::FromDays(1.0));
	FFileHelper::SaveStringToFile(TEXT("ours"), *(Profiling / TEXT("Profile(20291229_120000).csv")));

	McpBuildRun::CollectPictures(JobId, Job);
	if (!TestEqual(TEXT("the run's first and last moment are kept"), Job.Moments.Num(), 2)) { return false; }
	TestTrue(TEXT("the last whole picture is the run's last"), FPaths::GetBaseFilename(Job.Moments[1].World) == Names[4] && FPaths::GetBaseFilename(Job.Moments[1].Screen) == Names[5]);
	TArray<FString> Left;
	Files.FindFilesRecursive(Left, *Job.GameSaved, TEXT("*.*"), true, false);
	TestTrue(*FString::Printf(TEXT("the game's folder keeps only what the run did not write: %s"), *FString::Join(Left, TEXT(", "))), Left.Num() == 1 && Left[0].Contains(TEXT("20200101")));

	const TSharedPtr<FJsonObject> Black = RunStatus(Job);
	TestEqual(TEXT("what each moment shows"), RowsOf(Black), FString(TEXT("1/1@2 0.1/0@50")));
	TestTrue(TEXT("a black world is told under a HUD too: ") + WarningsOf(Black), WarningsOf(Black).Contains(TEXT("practically black")) && WarningsOf(Black).Contains(TEXT("0.0 % at 50.0 s (10.0 % with menus and HUD)")));
	TestTrue(TEXT("and the picture comes with it"), Black->HasField(TEXT("imageBase64")));

	const McpBuildRun::FMoment BlackMoment = Job.Moments.Pop();
	TestEqual(TEXT("a run that ends lit has no warning"), WarningsOf(RunStatus(Job)), FString());

	// Held against a kept look: the same picture, and a black one.
	McpLook::FView View;
	View.Size = RunPictureSize;
	View.Camera = TEXT("player");
	TArray<FLinearColor> Kept;
	Kept.Init(FLinearColor(RunPictureColour.R / 255.f, RunPictureColour.G / 255.f, RunPictureColour.B / 255.f), RunPictureSize.X * RunPictureSize.Y);
	UWorld* const World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	FString Path, Code, Error;
	const bool bKept = World && McpLook::Save(LookName, View, Kept, World, 0, false, Path, Code, Error);
	if (TestTrue(TEXT("a look is kept: ") + Error, bKept))
	{
		const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetStringField(TEXT("look"), LookName);
		const bool bRead = McpBuildRun::ReadLook(Payload, Job, Code, Error);
		TestTrue(TEXT("a run takes the look's size and its level: ") + Error, bRead && Job.PictureSize == RunPictureSize && Job.Map == World->GetOutermost()->GetName());
		const int32* const Shadows = McpLook::QualityLevels().Find(TEXT("sg.ShadowQuality"));
		TestTrue(TEXT("and is drawn at its quality, whole"), Shadows && Job.Quality.Contains(FString::Printf(TEXT("sg.ShadowQuality %d"), *Shadows)) && Job.Quality.Last() == TEXT("r.ScreenPercentage 100"));
		const TSharedPtr<FJsonObject> Same = RunStatus(Job);
		TestEqual(TEXT("the same picture is the look"), GetJsonStringField(Same->GetObjectField(TEXT("look")), TEXT("verdict")), FString(TEXT("same")));
		TestEqual(TEXT("the look and the difference stand beside the run"), RowsOf(Same), FString(TEXT("1/1@2 - -")));
		TestEqual(TEXT("without a warning"), WarningsOf(Same), FString());
		Job.Moments.Add(BlackMoment);
		const TSharedPtr<FJsonObject> Changed = RunStatus(Job);
		TestEqual(TEXT("a black one is not"), GetJsonStringField(Changed->GetObjectField(TEXT("look")), TEXT("verdict")), FString(TEXT("changed")));
		TestTrue(TEXT("and says so: ") + WarningsOf(Changed), WarningsOf(Changed).Contains(LookName));
	}

	// Nobody saw it: a Shipping build takes no picture, and says so instead of passing.
	Job.Look.Reset();
	Job.Moments.Reset();
	Job.Configuration = TEXT("Shipping");
	TestTrue(TEXT("a run without a picture is no good run"), WarningsOf(RunStatus(Job)).Contains(TEXT("Shipping")));

	// What went wrong by its log is told, each once, though it stands long before the last lines.
	Job.GameLogPath = Job.GameSaved / TEXT("Run.log");
	FString Log = TEXT("LogInit: Build: 1\r\n");
	for (int32 At = 0; At < 3; ++At) { Log += FString::Printf(TEXT("[2026.12.29-11.16.47:81%d][%3d]LogPluginManager: Error: Unable to load plugin 'Other'. Aborting.\r\n"), At, At); }
	for (int32 At = 0; At < 40; ++At) { Log += TEXT("[2026.12.29-11.16.48:000][  9]LogLoad: fine\r\n"); }
	const TSharedPtr<FJsonObject> Logged = MakeShared<FJsonObject>();
	if (TestTrue(TEXT("a game's log"), FFileHelper::SaveStringToFile(Log, *Job.GameLogPath)))
	{
		McpSystemControlHandlers::AppendLaunchStatus(Job, Logged);
		TestEqual(TEXT("three errors, one of a kind"), FString::Printf(TEXT("%d "), int32(GetJsonNumberField(Logged, TEXT("errorCount")))) + FString::Join(McpHandlerUtils::GetStringArrayField(Logged, TEXT("errors")), TEXT(" | ")),
			FString(TEXT("3 LogPluginManager: Error: Unable to load plugin 'Other'. Aborting.")));
	}

#if PLATFORM_WINDOWS || PLATFORM_LINUX
	// Where the game lies: on the engine's own program, which is told its project; under another name; under the project's, which comes first.
	const FString Project = FApp::GetProjectName(), Bin = McpBuildRun::HostLayout.Bin;
	const auto Found = [&](const FString& Folder, const FString& Program)
	{
		FString Arg;
		FFileHelper::SaveStringToFile(TEXT("x"), *(Job.GameSaved / TEXT("Archive") / McpBuildRun::HostLayout.Folder / Folder / TEXT("Binaries") / Bin / Program + McpBuildRun::HostLayout.Ext));
		const FString Game = McpBuildRun::FindGame(Job.GameSaved / TEXT("Archive"), Arg);
		return FPaths::GetBaseFilename(Game) + (Arg.Contains(Project + TEXT(".uproject")) ? TEXT(" with its project") : TEXT(""));
	};
	TestEqual(TEXT("a project without code runs on the engine's program"), Found(TEXT("Engine"), TEXT("UnrealGame-") + Bin + TEXT("-Shipping")), TEXT("UnrealGame-") + Bin + TEXT("-Shipping with its project"));
	TestEqual(TEXT("one packaged under another name is found"), Found(Project, TEXT("Other")), FString(TEXT("Other")));
	TestEqual(TEXT("the project's own comes first"), Found(Project, Project), Project);
	const FString Engine = TEXT("UnrealGame-") + Bin + TEXT("-Shipping");
	FFileHelper::SaveStringToFile(TEXT("Engine/Binaries/") + Bin + TEXT("/") + Engine + McpBuildRun::HostLayout.Ext + TEXT("\t2026-12-29T09:09:09.482Z\r\n"),
		*(Job.GameSaved / TEXT("Archive") / McpBuildRun::HostLayout.Folder / FString::Printf(TEXT("Manifest_NonUFSFiles_%s.txt"), *Bin)));
	TestEqual(TEXT("but not one an earlier package left there"), Found(TEXT("Engine"), Engine), Engine + TEXT(" with its project"));
#endif

	UEngineWireSubsystem* const Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (TestNotNull(TEXT("subsystem"), Subsystem))
	{
		const auto Refused = [&](const TCHAR* Field, const FString& Value)
		{
			const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
			Payload->SetStringField(Field, Value);
			return McpCaptureResponse(TEXT("build-run"), [&] { McpSystemControlHandlers::HandleLaunchBuild(Subsystem, TEXT("build-run"), Payload, nullptr); }).ErrorCode;
		};
		TestEqual(TEXT("a look nobody kept starts no game"), Refused(TEXT("look"), LookName + TEXT("_never")), FString(TEXT("LOOK_NOT_FOUND")));
		TestEqual(TEXT("a relative archive folder is the project's, and this one holds no game"), Refused(TEXT("archiveDirectory"), TEXT("Saved/Imports/McpNoBuild")), FString(TEXT("BUILD_NOT_FOUND")));
	}
	return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
