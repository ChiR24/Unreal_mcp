// read_output_file with paths: each picture in a tile of its own on one sheet, one that is not there left out and named; and a
// script that returns the sheet has it at its reply's top.

#include "Domains/SystemControl/McpSystemPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/Scripts/McpScript.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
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
#endif  // WITH_DEV_AUTOMATION_TESTS
