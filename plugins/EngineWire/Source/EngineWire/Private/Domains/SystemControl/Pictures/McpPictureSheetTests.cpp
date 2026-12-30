// read_output_file with paths: each picture in a tile of its own on one sheet, one that is not there left out and named; and a
// script that returns the sheet has it at its reply's top. A film is such a sheet of the pictures on the screen at the seconds
// asked for, and region shows one part of a picture alone.

#include "Domains/SystemControl/McpSystemPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Domains/Scripts/McpScript.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/Viewport/McpPictureBrightness.h"
#include "HAL/FileManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPictureSheetTest, "EngineWire.SystemControl.PictureSheet",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPictureSheetTest::RunTest(const FString& Parameters) {
  (void)Parameters;
  UEngineWireSubsystem* const Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
  if (!TestNotNull(TEXT("subsystem"), Subsystem)) {
    return false;
  }
  const FString Under = TEXT("Saved/Imports/McpSheet_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
  const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / Under);
  ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Folder, false, true); };
  const FIntPoint Size(64, 36);
  const FColor Colours[] = {FColor(200, 30, 30), FColor(30, 200, 30), FColor(30, 30, 200)};
  TArray<FString> Paths;
  for (const FColor& Colour : Colours) {
    TArray<FColor> Pixels;
    Pixels.Init(Colour, Size.X * Size.Y);
    TArray64<uint8> Png;
    FImageUtils::PNGCompressImageArray(Size.X, Size.Y, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
    const FString Name = FString::Printf(TEXT("p%d.png"), Paths.Num());
    TestTrue(TEXT("a picture is written"), FFileHelper::SaveArrayToFile(Png, *(Folder / Name)));
    Paths.Add(Under / Name);
  }
  const auto Read = [&](const TArray<FString>& Asked) {
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetArrayField(TEXT("paths"), McpHandlerUtils::ToJsonStringArray(Asked));
    return McpCaptureResponse(TEXT("picture-sheet-test"), [&] {
      McpSystemControlHandlers::HandleReadOutputFile(Subsystem, TEXT("picture-sheet-test"), Payload, nullptr);
    });
  };
  const FMcpCapturedResponse Sheet = Read({Paths[0], Paths[1], Under / TEXT("none.png"), Paths[2]});
  TArray<uint8> Bytes;
  if (!TestTrue(TEXT("a sheet comes back: ") + Sheet.Message, Sheet.bSuccess && Sheet.Result.IsValid() && FBase64::Decode(Sheet.Result->GetStringField(TEXT("imageBase64")), Bytes))) {
    return false;
  }
  TestEqual(TEXT("one that is not there is named"), McpHandlerUtils::GetStringArrayField(Sheet.Result, TEXT("warnings")).Num(), 1);
  FString Numbers;
  for (const TSharedPtr<FJsonValue>& Row : Sheet.Result->GetArrayField(TEXT("pictures"))) {
    Numbers += FString::Printf(TEXT("%d "), static_cast<int32>(Row->AsObject()->GetNumberField(TEXT("number"))));
  }
  TestEqual(TEXT("and the others keep their places in paths"), Numbers, FString(TEXT("1 2 4 ")));
  IImageWrapperModule& Images = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
  const TSharedPtr<IImageWrapper> Image = Images.CreateImageWrapper(EImageFormat::PNG);
  TArray<FColor> Pixels;
  const bool bOpen = Image.IsValid() && Image->SetCompressed(Bytes.GetData(), Bytes.Num());
  const FIntPoint Whole = bOpen ? FIntPoint(static_cast<int32>(Image->GetWidth()), static_cast<int32>(Image->GetHeight())) : FIntPoint::ZeroValue;
  if (TestTrue(TEXT("it is a picture, three small ones side by side"), bOpen && McpSystemControlHandlers::DecodePicture(*Image, false, Whole, Pixels) && Whole.X >= 3 * Size.X && Whole.Y == 52 + Size.Y)) {
    for (int32 At = 0; At < 3; ++At) {
      const FColor Middle = Pixels[(52 + Size.Y / 2) * Whole.X + (Whole.X - 3 * Size.X) / 2 + At * Size.X + Size.X / 2];
      TestTrue(FString::Printf(TEXT("tile %d shows its own"), At + 1), Middle.R == Colours[At].R && Middle.G == Colours[At].G && Middle.B == Colours[At].B);
    }
  }
  TestEqual(TEXT("none of them there is refused"), Read({Under / TEXT("none.png")}).ErrorCode, FString(TEXT("FILE_NOT_FOUND")));
  TestEqual(TEXT("and so is one outside the output folders, whatever stands beside it"), Read({Paths[0], TEXT("Config/DefaultEngine.ini")}).ErrorCode, FString(TEXT("PATH_OUTSIDE_OUTPUT_ROOTS")));

  // One small compressed file can name enough full-size tiles to overflow the aggregate budget.
  Pixels.Init(FColor::Blue, 1024 * 1024);
  TArray64<uint8> Large;
  FImageUtils::PNGCompressImageArray(1024, 1024, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Large);
  TestTrue(TEXT("a compressible picture"), FFileHelper::SaveArrayToFile(Large, *(Folder / TEXT("large.png"))));
  TArray<FString> Many;
  Many.Init(Under / TEXT("large.png"), 36);
  FString Why, Code;
  TestFalse(TEXT("the sheet and its tiles are bounded before compression"), McpSystemControlHandlers::MakePictureSheet(
      Many, TEXT("6144x6144"), MakeShared<FJsonObject>(), Why, Code));
  TestEqual(TEXT("the aggregate pixel limit"), Code, FString(TEXT("IMAGE_TOO_LARGE")));

  const TSharedRef<FJsonObject> Reply = MakeShared<FJsonObject>();
  McpScript::PutReturned(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueString>(TEXT("said")), MakeShared<FJsonValueObject>(Sheet.Result)}), *Reply);
  const TArray<TSharedPtr<FJsonValue>>& Returned = Reply->GetArrayField(TEXT("returned"));
  TestTrue(TEXT("what a script returned has its picture at the reply's top"), Reply->HasField(TEXT("imageBase64")) && Reply->HasField(TEXT("mimeType")) && Returned.Num() == 2 &&
           Returned[0]->AsString() == TEXT("said") && !Returned[1]->AsObject()->HasField(TEXT("imageBase64")) && Returned[1]->AsObject()->HasField(TEXT("pictures")));
  TestTrue(TEXT("and the step's own answer keeps it"), Sheet.Result->HasField(TEXT("imageBase64")));
  return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFilmSheetTest, "EngineWire.SystemControl.FilmSheet",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpFilmSheetTest::RunTest(const FString& Parameters) {
  (void)Parameters;
  UEngineWireSubsystem* const Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
  if (!TestNotNull(TEXT("subsystem"), Subsystem)) {
    return false;
  }
  const FString Under = TEXT("Saved/Imports/McpFilm_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
  const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / Under);
  ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Folder, false, true); };
  // Four pictures, black on their left and white on their right, that stand for 1, 2, 3 and 4 seconds.
  const FIntPoint Size(64, 36);
  FString List = TEXT("ffconcat version 1.0\n");
  for (int32 Each = 0; Each < 4; ++Each) {
    TArray<FColor> Pixels;
    for (int32 At = 0; At < Size.X * Size.Y; ++At) {
      Pixels.Add(At % Size.X < Size.X / 2 ? FColor::Black : FColor::White);
    }
    TArray64<uint8> Png;
    FImageUtils::PNGCompressImageArray(Size.X, Size.Y, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
    const FString Name = FString::Printf(TEXT("frame_%06d.png"), Each);
    TestTrue(TEXT("a picture is written"), FFileHelper::SaveArrayToFile(Png, *(Folder / Name)));
    List += FString::Printf(TEXT("file '%s'\nduration %d.0000\n"), *Name, Each + 1);
  }
  const auto Read = [&](const TCHAR* Asked) {
    TSharedPtr<FJsonObject> Payload;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Asked).Replace(TEXT("FILM"), *Under)), Payload);
    return McpCaptureResponse(TEXT("film-sheet-test"), [&] {
      McpSystemControlHandlers::HandleReadOutputFile(Subsystem, TEXT("film-sheet-test"), Payload, nullptr);
    });
  };
  const auto Seconds = [](const FMcpCapturedResponse& Reply) {
    FString Out;
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    if (Reply.Result.IsValid() && Reply.Result->TryGetArrayField(TEXT("pictures"), Rows)) {
      for (const TSharedPtr<FJsonValue>& Row : *Rows) {
        Out += FString::Printf(TEXT("%g "), Row->AsObject()->GetNumberField(TEXT("atSeconds")));
      }
    }
    return Out;
  };
  const FMcpCapturedResponse Early = Read(TEXT(R"({"path": "FILM"})"));
  TestTrue(TEXT("a film without its list is told as one that still records: ") + Early.Message, Early.ErrorCode == TEXT("FILE_NOT_FOUND") && Early.Message.Contains(TEXT("once the recording has ended")));
  FFileHelper::SaveStringToFile(List + TEXT("file 'frame_000003.png'\n"), *(Folder / TEXT("frames.ffconcat")));
  const FMcpCapturedResponse Whole = Read(TEXT(R"({"path": "FILM/"})"));
  TestEqual(TEXT("a film is its pictures, spread over it: ") + Whole.Message, Seconds(Whole), FString(TEXT("0 3 6 6 ")));
  TestTrue(TEXT("and how long it lasts"), Whole.Result.IsValid() && Whole.Result->HasField(TEXT("filmSeconds")) && Whole.Result->GetNumberField(TEXT("filmSeconds")) == 10.0);
  const FMcpCapturedResponse Asked = Read(TEXT(R"({"path": "FILM.mp4", "atSeconds": [5.9, 0.5, 60]})"));
  TestEqual(TEXT("asked by its mp4 for seconds, it shows what stood on the screen then"), Seconds(Asked), FString(TEXT("3 0 6 ")));
  TestEqual(TEXT("and says that one lies past its end"), McpHandlerUtils::GetStringArrayField(Asked.Result, TEXT("warnings")).Num(), 1);
  TestEqual(TEXT("seconds of a picture are refused"), Read(TEXT(R"({"path": "FILM/frame_000000.png", "atSeconds": [1]})")).ErrorCode, FString(TEXT("NOT_A_FILM")));

  // How bright: the whole picture half black and half white, its right half white alone, and a spot of either side.
  const auto Bright = [](const TSharedPtr<FJsonObject>& Of) {
    const TSharedPtr<FJsonObject>* Said = nullptr;
    return Of.IsValid() && Of->TryGetObjectField(TEXT("brightness"), Said) ? FString::Printf(TEXT("%g to %g, dark %g%%, clipped %g%%"), (*Said)->GetNumberField(TEXT("p10")),
        (*Said)->GetNumberField(TEXT("p90")), (*Said)->GetNumberField(TEXT("dark")), (*Said)->GetNumberField(TEXT("clipped"))) : FString(TEXT("not said"));
  };
  TestEqual(TEXT("a picture says how bright it is"), Bright(Read(TEXT(R"({"path": "FILM/frame_000000.png"})")).Result), FString(TEXT("0 to 1, dark 50%, clipped 50%")));
  TArray<FColor> Halves;
  for (int32 At = 0; At < Size.X * Size.Y; ++At) Halves.Add(At % Size.X < Size.X / 2 ? FColor::Black : FColor::White);
  TestTrue(TEXT("and a spot its colour, at the edge too"), FMcpPictureBrightness::Around(Halves, Size, FVector2D(0.25, 0.5)) == FColor::Black &&
           FMcpPictureBrightness::Around(Halves, Size, FVector2D(1.0, 1.0)) == FColor::White);
  const FMcpCapturedResponse Right = Read(TEXT(R"({"path": "FILM/frame_000000.png", "region": [0.5, 0, 0.5, 1]})"));
  const TArray<TSharedPtr<FJsonValue>>* RightRows = nullptr;
  TestEqual(TEXT("and a part of one how bright that part is"), Right.Result.IsValid() && Right.Result->TryGetArrayField(TEXT("pictures"), RightRows) ? Bright((*RightRows)[0]->AsObject()) : FString(),
            FString(TEXT("1 to 1, dark 0%, clipped 100%")));
  TArray<uint8> Bytes;
  const TSharedPtr<IImageWrapper> Image = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper")).CreateImageWrapper(EImageFormat::PNG);
  TArray<FColor> Pixels;
  if (TestTrue(TEXT("a part of a picture is shown: ") + Right.Message, Right.bSuccess && FBase64::Decode(Right.Result->GetStringField(TEXT("imageBase64")), Bytes) && Image.IsValid() && Image->SetCompressed(Bytes.GetData(), Bytes.Num()))) {
    const FIntPoint Sheet(static_cast<int32>(Image->GetWidth()), static_cast<int32>(Image->GetHeight()));
    const bool bRead = McpSystemControlHandlers::DecodePicture(*Image, false, Sheet, Pixels);
    int32 White = 0;
    for (int32 At = 52 * Sheet.X; bRead && At < Pixels.Num(); ++At) {
      White += Pixels[At].R > 250 && Pixels[At].G > 250 && Pixels[At].B > 250;
    }
    TestEqual(TEXT("its white half, and nothing of the black one"), White, Size.X / 2 * Size.Y);
  }
  TestEqual(TEXT("a region outside a picture is refused"), Read(TEXT(R"({"path": "FILM/frame_000000.png", "region": [100, 0, 20, 20]})")).ErrorCode, FString(TEXT("UNSUPPORTED_FILE")));
  return true;
}
#endif  // WITH_DEV_AUTOMATION_TESTS
