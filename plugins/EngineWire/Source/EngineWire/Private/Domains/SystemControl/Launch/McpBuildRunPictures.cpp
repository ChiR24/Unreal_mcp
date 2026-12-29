// Copyright (c) 2025 EngineWire Contributors

#include "Domains/SystemControl/Launch/McpBuildRunPictures.h"

#include "Dom/JsonObject.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/SystemControl/McpSystemPackageJobs.h"
#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

namespace McpBuildRun
{
namespace
{
// The frames of the run it is looked at in, each half as many again as the one before: nobody knows beforehand how many
// frames a game draws in its seconds, and so the last picture lies in the last third of the run at any frame rate.
constexpr int32 FirstFrame = 30;
constexpr int32 QualityFrame = 10; // the capture counts its first frame before the game is asked for commands
constexpr int32 FramesWatched = 200000; // the longest run, 120 s, at 1,600 frames a second

// A point of a picture shows something where a channel is above 10 of 255. Below this share of such points it is black.
constexpr float ShownAbove = 10.5f / 255.f;
constexpr double BlackShare = 0.01;

FString NameOf(const FString& JobId)
{
	return PicturePrefix + JobId.Left(8) + TEXT("_");
}

// On Windows the game is ended outright, perhaps while it writes a picture. A whole PNG ends with its IEND chunk.
bool IsWhole(const FString& File)
{
	const TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*File, FILEREAD_Silent));
	if (!Reader || Reader->TotalSize() < 8) { return false; }
	uint8 End[8] = {};
	Reader->Seek(Reader->TotalSize() - 8);
	Reader->Serialize(End, 8);
	return FMemory::Memcmp(End, "IEND\xAE\x42\x60\x82", 8) == 0;
}

// The share of a picture's points that show anything; below 0 for one that is not there or cannot be read.
double ShareShown(const FString& File)
{
	TArray<FLinearColor> Pixels;
	FIntPoint Size;
	bool bFloat = false;
	FString Code, Error;
	if (File.IsEmpty() || !McpLook::ReadImage(File, Pixels, Size, bFloat, Code, Error) || Pixels.Num() == 0) { return -1.0; }
	int32 Shown = 0;
	for (const FLinearColor& Pixel : Pixels) { Shown += FMath::Max3(Pixel.R, Pixel.G, Pixel.B) > ShownAbove ? 1 : 0; }
	return double(Shown) / Pixels.Num();
}

// The world as the run ended held against its look. That look, and where the two differ, go on the sheet as well.
void AppendLook(const McpPackageJobs::FJob& Job, const TSharedPtr<FJsonObject>& Result, TArray<FString>& Files, TArray<FString>& Labels)
{
	const FString Last = Job.Moments.Num() > 0 ? Job.Moments.Last().World : FString();
	McpLook::FView View;
	TArray<FLinearColor> Kept, Seen;
	TSharedPtr<FJsonObject> Meta;
	FIntPoint Size = FIntPoint::ZeroValue;
	bool bFloat = false;
	double Ppd = 0.0;
	McpFlip::FResult Flip;
	FString Code, Area, KeptFile, Error = TEXT("it left no picture of the world alone");
	bool bHeld = !Last.IsEmpty() && McpLook::Load(Job.Look, View, Kept, Meta, Code, Error) && McpLook::ReadImage(Last, Seen, Size, bFloat, Code, Error);
	if (bHeld && Size != View.Size)
	{
		bHeld = false;
		Error = FString::Printf(TEXT("the game drew %d x %d and the look is %d x %d"), Size.X, Size.Y, View.Size.X, View.Size.Y);
	}
	bHeld = bHeld && McpLook::ReadPixelsPerDegree(nullptr, Size, View.Fov, Ppd, Error)
		&& McpLook::Compare(Kept, Seen, Size, McpLook::ESource::Ldr, Ppd, McpFlip::ETone::Aces, Flip, Error);
	const bool bChanged = bHeld && McpLook::LookChanged(Flip, Job.LookThreshold, -1.0, &Area);
	const TSharedPtr<FJsonObject> Block = MakeShared<FJsonObject>();
	Block->SetStringField(TEXT("name"), Job.Look);
	Block->SetStringField(TEXT("verdict"), !bHeld ? TEXT("unknown") : bChanged ? TEXT("changed") : TEXT("same"));
	Result->SetObjectField(TEXT("look"), Block);
	if (!bHeld)
	{
		McpHandlerUtils::AppendWarning(Result, FString::Printf(TEXT("The run could not be held against look '%s': %s."), *Job.Look, *Error));
		return;
	}
	Block->SetNumberField(TEXT("mean"), McpRoundTo(Flip.Stats.Mean, 10000.0));
	Block->SetNumberField(TEXT("threshold"), Job.LookThreshold);
	Block->SetStringField(TEXT("widestArea"), Area);
	const FString Stem = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/LookDiffs") / FPaths::GetBaseFilename(Last));
	if (McpLook::WriteCapture(Stem + TEXT("_look"), Kept, Size, McpLook::ESource::Ldr, KeptFile, Error))
	{
		Files.Add(KeptFile);
		Labels.Add(TEXT("look ") + Job.Look);
	}
	if (McpLook::WriteErrorMap(Stem + TEXT("_flip.png"), Flip, Error))
	{
		Files.Add(Stem + TEXT("_flip.png"));
		Labels.Add(TEXT("where they differ"));
	}
	if (bChanged)
	{
		// The run shows what the player sees where the game starts, which a look from another camera never matches.
		const FString From = View.Camera.Equals(TEXT("player"), ESearchCase::IgnoreCase) ? FString()
			: FString::Printf(TEXT(" The run shows the player's view, but this look was kept from %s: keep one with camera \"player\" where the level starts."),
				View.Camera.IsEmpty() ? TEXT("a place in the level") : *FString::Printf(TEXT("camera '%s'"), *View.Camera));
		McpHandlerUtils::AppendWarning(Result, FString::Printf(TEXT("The game does not look like look '%s' as its run ended: mean FLIP error %.3f (threshold %.3f)%s%s.%s%s"),
			*Job.Look, Flip.Stats.Mean, Job.LookThreshold, Area.IsEmpty() ? TEXT("") : TEXT(", "), *Area, *From,
			Job.Quality.Num() > 0 ? TEXT("") : TEXT(" The look does not say at what quality it was drawn: keep it again, and the game is drawn at the same.")));
	}
}
}

bool ReadLook(const TSharedPtr<FJsonObject>& Payload, McpPackageJobs::FJob& Job, FString& OutCode, FString& OutError)
{
	Job.Look = GetJsonStringField(Payload, TEXT("look")).TrimStartAndEnd();
	Job.LookThreshold = FMath::Clamp(GetJsonNumberField(Payload, TEXT("lookThreshold"), McpLook::DefaultThreshold), 0.0, 1.0);
	if (Job.Look.IsEmpty()) { return true; }
	McpLook::FView View;
	TArray<FLinearColor> Pixels;
	TSharedPtr<FJsonObject> Meta;
	if (!McpLook::Load(Job.Look, View, Pixels, Meta, OutCode, OutError)) { return false; }
	if (View.Source != McpLook::ESource::Ldr)
	{
		OutCode = TEXT("INVALID_ARGUMENT");
		OutError = FString::Printf(TEXT("look '%s' keeps the scene's light (source hdr), and a game's picture is what the player sees: keep one with source ldr"), *Job.Look);
		return false;
	}
	// Drawn as the look was: at its scalability levels (named by this editor, never by the file), which a packaged game takes
	// from its own settings, and at its full size.
	const TSharedPtr<FJsonObject> Levels = McpHandlerUtils::GetObjectFieldOrNull(Meta, TEXT("quality"));
	for (const TPair<FString, int32>& Each : McpLook::QualityLevels())
	{
		double Level = 0.0;
		if (Levels.IsValid() && Levels->TryGetNumberField(Each.Key, Level)) { Job.Quality.Add(FString::Printf(TEXT("%s %d"), *Each.Key, FMath::Clamp(int32(Level), 0, 4))); }
	}
	if (Job.Quality.Num() > 0) { Job.Quality.Add(TEXT("r.ScreenPercentage 100")); }
	Job.PictureSize = View.Size;
	Job.Map = Job.Map.IsEmpty() ? GetJsonStringField(Meta, TEXT("level")) : Job.Map;
	return true;
}

FString PictureSwitches(const FString& JobId, const TArray<FString>& Quality)
{
	// A capture of the engine's CSV profiler is what runs a command at a given frame of a packaged game; with its
	// categories off it costs nothing. The world alone and the screen are two pictures, so of two frames: a HUD over a
	// black world is no lit game, and a menu over an empty level is no black one.
	const FString Name = NameOf(JobId);
	TArray<FString> Commands;
	for (const FString& Each : Quality) { Commands.Add(FString::Printf(TEXT("%d:%s"), QualityFrame, *Each)); }
	for (int32 Frame = FirstFrame; Frame < FramesWatched; Frame += Frame / 2)
	{
		Commands.Add(FString::Printf(TEXT("%d:Shot filename=%s%06dw -nosuffix"), Frame, *Name, Frame));
		Commands.Add(FString::Printf(TEXT("%d:Shot showui filename=%s%06ds -nosuffix"), Frame + 1, *Name, Frame));
	}
	return FString::Printf(TEXT(" -csvCaptureFrames=%d -csvAllCategoriesDisabled -csvExecCmds=\"%s\""), FramesWatched, *FString::Join(Commands, TEXT(",")));
}

void CollectPictures(const FString& JobId, McpPackageJobs::FJob& Job)
{
	IFileManager& Files = IFileManager::Get();
	TArray<FString> Written;
	// The engine's own program, which a project without code runs on, saves in the Engine folder beside the project's.
	const TArray<FString> Saved = {Job.GameSaved, FPaths::GetPath(FPaths::GetPath(Job.GameSaved)) / TEXT("Engine/Saved")};
	for (const FString& Each : Saved) { Files.FindFilesRecursive(Written, *Each, *(NameOf(JobId) + TEXT("*.png")), true, false, false); }
	Written.Sort(); // the names hold the frame, padded
	FString Frame;
	for (const FString& File : Written)
	{
		const FString Name = FPaths::GetBaseFilename(File);
		if (!IsWhole(File)) { continue; }
		if (Frame != Name.LeftChop(1))
		{
			Frame = Name.LeftChop(1);
			Job.Moments.AddDefaulted();
		}
		FMoment& Moment = Job.Moments.Last();
		(Name.EndsWith(TEXT("s")) ? Moment.Screen : Moment.World) = File;
		Moment.AtSeconds = (Files.GetTimeStamp(*File) - Job.StartedUtc).GetTotalSeconds();
	}
	if (Job.Moments.Num() > 2) { Job.Moments.RemoveAt(1, Job.Moments.Num() - 2); }
	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Screenshots"));
	for (FMoment& Moment : Job.Moments)
	{
		for (FString* File : {&Moment.World, &Moment.Screen})
		{
			const FString To = Folder / FPaths::GetCleanFilename(*File);
			*File = !File->IsEmpty() && Files.Move(*To, **File) ? To : FString();
		}
	}
	Job.Moments.RemoveAll([](const FMoment& Moment) { return Moment.World.IsEmpty() && Moment.Screen.IsEmpty(); });
	for (const FString& Each : Saved)
	{
		const FString Profiling = Each / TEXT("Profiling/CSV");
		TArray<FString> Captures;
		Files.FindFiles(Captures, *(Profiling / TEXT("Profile(*).csv*")), true, false);
		for (const FString& Name : Captures)
		{
			if (Files.GetTimeStamp(*(Profiling / Name)) >= Job.StartedUtc) { Written.Add(Profiling / Name); }
		}
	}
	for (const FString& File : Written) { Files.Delete(*File, false, true, true); }
}

void AppendPictures(const McpPackageJobs::FJob& Job, const TSharedPtr<FJsonObject>& Result)
{
	TArray<FString> Shown, Labels;
	for (const FMoment& Moment : Job.Moments)
	{
		Shown.Add(Moment.Screen.IsEmpty() ? Moment.World : Moment.Screen);
		Labels.Add(FString::Printf(TEXT("%.1f s"), Moment.AtSeconds));
	}
	if (!Job.Look.IsEmpty()) { AppendLook(Job, Result, Shown, Labels); }
	if (Job.Moments.Num() == 0)
	{
		McpHandlerUtils::AppendWarning(Result, FString(TEXT("Nobody saw this run, so it may have been black from end to end: ")) + (Job.Configuration == TEXT("Shipping")
			? FString(TEXT("a Shipping build takes no picture of itself. Package with configuration Development for a run that is looked at."))
			: FString::Printf(TEXT("the game left no picture under %s, as it drew fewer than thirty frames. One that loads for long needs more seconds."), *Job.GameSaved)));
		return;
	}
	FString Message, Code;
	if (!McpSystemControlHandlers::MakePictureSheet(Shown, FString(), Result, Message, Code, Labels))
	{
		McpHandlerUtils::AppendWarning(Result, Message);
		return;
	}
	double World = -1.0, Screen = -1.0;
	TArray<FString> Said;
	for (const TSharedPtr<FJsonValue>& Each : Result->GetArrayField(TEXT("pictures")))
	{
		const TSharedPtr<FJsonObject> Row = Each->AsObject();
		const int32 At = int32(Row->GetNumberField(TEXT("number"))) - 1;
		if (!Job.Moments.IsValidIndex(At)) { continue; } // the look, and where it differs
		const FMoment& Moment = Job.Moments[At];
		World = ShareShown(Moment.World);
		Screen = ShareShown(Moment.Screen);
		Row->SetNumberField(TEXT("atSeconds"), McpRoundTo(Moment.AtSeconds, 10.0));
		if (Screen >= 0.0) { Row->SetNumberField(TEXT("lit"), McpRoundTo(Screen, 1000.0)); }
		if (World >= 0.0)
		{
			FString Path = Moment.World;
			FPaths::MakePathRelativeTo(Path, *(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()) / TEXT("")));
			Row->SetNumberField(TEXT("litWorld"), McpRoundTo(World, 1000.0));
			Row->SetStringField(TEXT("worldPath"), Path);
		}
		Said.Add(FString::Printf(TEXT("%.1f %% at %.1f s"), 100.0 * (World >= 0.0 ? World : Screen), Moment.AtSeconds)
			+ (World >= 0.0 && Screen >= 0.0 ? FString::Printf(TEXT(" (%.1f %% with menus and HUD)"), 100.0 * Screen) : FString()));
	}
	if (Said.Num() > 0 && (World >= 0.0 ? World : Screen) < BlackShare)
	{
		McpHandlerUtils::AppendWarning(Result, FString::Printf(TEXT("The game was practically black as its run ended. What of the picture showed anything: %s. "
			"A menu over an empty level reads the same, so look at the picture."), *FString::Join(Said, TEXT(", "))));
	}
}
}
