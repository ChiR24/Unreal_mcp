// Copyright (c) 2025 EngineWire Contributors
//
// read_output_file with paths: several pictures on one numbered sheet. A script takes its pictures as files, a dozen in one
// play of the game, and a caller with no shell of its own could look at them one call at a time only. A film is shown as such a
// sheet too, and region shows one part of each picture alone.

#include "Domains/SystemControl/McpSystemPrivate.h"

#include "Dom/JsonObject.h"
#include "Domains/Perception/McpPerceptionSheet.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/Viewport/McpPictureBrightness.h"
#include "Foundation/Viewport/McpScreenshotResample.h"
#include "HAL/FileManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "ImageUtils.h"
#include "Misc/Base64.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"

namespace McpSystemControlHandlers {
namespace {

constexpr int32 MaxSheetPictures = 36;
constexpr int32 MaxSheetPictureSide = 4096;
constexpr int64 MaxSheetPictureFile = 64LL * 1024 * 1024;
constexpr int64 MaxSheetInput = 128LL * 1024 * 1024;  // compressed pictures kept by the wrappers
constexpr int64 MaxSheetPixels = 48LL * 1024 * 1024; // tiles plus sheet including its title and labels
constexpr int64 MaxSheetBytes = 3LL * 1024 * 1024;  // what a picture is handed back at
constexpr int32 SheetJpegQuality = 88;
const FColor SheetEmpty(44, 48, 56);

struct FSheetPicture {
  int32 Number = 0;  // its place in paths, from 1
  FString Path;
  TSharedPtr<IImageWrapper> Image;  // read, its pixels not decoded yet
  EImageFormat Format = EImageFormat::Invalid;
  FIntPoint Size = FIntPoint::ZeroValue;
  FIntRect Part;  // what is shown of it
};

// The part of a picture of Size that Region names; the whole of it without one.
FIntRect PartOf(const TArray<double>& Region, FIntPoint Size) {
  FIntRect Part(FIntPoint::ZeroValue, Size);
  if (Region.Num() == 4) {
    const bool bParts = !Region.ContainsByPredicate([](double Each) { return Each > 1.0; });
    const FVector2D By = bParts ? FVector2D(Size.X, Size.Y) : FVector2D(1.0, 1.0);
    const auto Corner = [&](double X, double Y) { return FIntPoint(FMath::RoundToInt32(X * By.X), FMath::RoundToInt32(Y * By.Y)).ComponentMax(Part.Min).ComponentMin(Part.Max); };
    Part = FIntRect(Corner(Region[0], Region[1]), Corner(Region[0] + Region[2], Region[1] + Region[3]));
  }
  return Part;
}

// The picture in the file at Full; why not, for one that is none.
FString OpenPicture(IImageWrapperModule& Images, const FString& Full, const TArray<double>& Region, FSheetPicture& Out, int64& Remaining) {
  TArray<uint8> Bytes;
  int64 Size = 0;
  if (!ReadOutputBytes(Full, FMath::Min(Remaining, MaxSheetPictureFile), Bytes, Size)) {
    if (Size <= MaxSheetPictureFile && Size > Remaining) {
      Remaining = -1;
      return TEXT("The pictures together exceed 128 MB. Request fewer pictures per sheet.");
    }
    return FString::Printf(TEXT("%s is larger than 64 MB or could not be read."), *Out.Path);
  }
  Remaining -= Size;
  Out.Format = Images.DetectImageFormat(Bytes.GetData(), Bytes.Num());
  Out.Image = Out.Format != EImageFormat::Invalid ? Images.CreateImageWrapper(Out.Format) : nullptr;
  if (!Out.Image.IsValid() || !Out.Image->SetCompressed(Bytes.GetData(), Bytes.Num())) {
    return FString::Printf(TEXT("%s is no picture that can be read (PNG, JPEG, BMP, TGA, EXR)."), *Out.Path);
  }
  const int64 Width = Out.Image->GetWidth();
  const int64 Height = Out.Image->GetHeight();
  if (Width <= 0 || Height <= 0 || Width > MaxSheetPictureSide || Height > MaxSheetPictureSide) {
    return FString::Printf(TEXT("%s is %lldx%lld; a picture of at most 4096x4096 pixels is read."), *Out.Path, Width, Height);
  }
  Out.Size = FIntPoint(static_cast<int32>(Width), static_cast<int32>(Height));
  Out.Part = PartOf(Region, Out.Size);
  return Out.Part.Area() > 0 ? FString() : FString::Printf(TEXT("region lies outside %s, which is %lldx%lld."), *Out.Path, Width, Height);
}

// How many of Count tiles of this shape stand side by side where they come out largest in the box, the widest such row, and their
// size. 0, with why, for a box that is none.
int32 TilesAcross(int32 Count, FIntPoint Shape, const FString& Box, FIntPoint& OutTile, FString& OutError) {
  int32 Best = 0;
  OutTile = FIntPoint::ZeroValue;
  for (int32 Across = 1; Across <= Count; ++Across) {
    const int32 Down = FMath::DivideAndRoundUp(Count, Across);
    FIntPoint Sheet;
    if (!FitInsideResolutionForMcp(Box, FIntPoint(Across * Shape.X, Down * Shape.Y), Sheet, OutError)) {
      return 0;
    }
    const FIntPoint Tile(FMath::Max(1, Sheet.X / Across), FMath::Max(1, Sheet.Y / Down));
    if (Tile.X >= OutTile.X) {
      OutTile = Tile;
      Best = Across;
    }
  }
  return Best;
}

// The pixels fitted into a tile, whole and in its middle.
TArray<FColor> FitInTile(const TArray<FColor>& Pixels, FIntPoint Size, FIntPoint Tile) {
  const double Scale = FMath::Min3(1.0, static_cast<double>(Tile.X) / Size.X, static_cast<double>(Tile.Y) / Size.Y);
  const FIntPoint Fitted(FMath::Clamp(static_cast<int32>(Size.X * Scale + 0.5), 1, Tile.X), FMath::Clamp(static_cast<int32>(Size.Y * Scale + 0.5), 1, Tile.Y));
  TArray<FColor> Drawn;
  ResampleBitmapForMcp(Pixels, Size, Drawn, Fitted);
  if (Fitted == Tile) return Drawn;
  TArray<FColor> Out;
  Out.Init(SheetEmpty, Tile.X * Tile.Y);
  const FIntPoint At((Tile.X - Fitted.X) / 2, (Tile.Y - Fitted.Y) / 2);
  for (int32 Y = 0; Y < Fitted.Y; ++Y) {
    FMemory::Memcpy(&Out[(At.Y + Y) * Tile.X + At.X], &Drawn[Y * Fitted.X], Fitted.X * sizeof(FColor));
  }
  return Out;
}

TArray<double> NumbersOf(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field) {
  TArray<double> Out;
  const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
  if (Payload->TryGetArrayField(Field, Values)) {
    for (const TSharedPtr<FJsonValue>& Each : *Values) {
      Out.Add(Each->AsNumber());
    }
  }
  return Out;
}

}  // namespace

bool MakePictureSheet(const TArray<FString>& Paths, const FString& Box, const TSharedPtr<FJsonObject>& Resp, FString& OutMessage,
                      FString& OutCode, const TArray<FString>& Labels, const TArray<double>& Region) {
  const auto Fail = [&](const FString& Error, const TCHAR* Code) {
    OutMessage = Error;
    OutCode = Code;
    return false;
  };
  // mcp-cap: input (refused with an error that names the limit)
  if (Paths.Num() == 0 || Paths.Num() > MaxSheetPictures) {
    return Fail(FString::Printf(TEXT("paths takes 1 to %d pictures."), MaxSheetPictures), TEXT("INVALID_ARGUMENT"));
  }
  IImageWrapperModule& Images = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
  TArray<FSheetPicture> Pictures;
  TArray<FString> Left;
  FString LeftCode;
  int64 Remaining = MaxSheetInput;
  for (int32 At = 0; At < Paths.Num(); ++At) {
    FSheetPicture Picture;
    Picture.Number = At + 1;
    Picture.Path = Paths[At];
    FString Full, RootFull, Code, Why;
    if (ResolveOutputFile(Picture.Path, Full, RootFull, Code, Why, /*bToRead=*/true)) {
      Why = OpenPicture(Images, Full, Region, Picture, Remaining);
      if (Remaining < 0) return Fail(Why, TEXT("IMAGE_TOO_LARGE"));
      Code = TEXT("UNSUPPORTED_FILE");
    } else if (Code != TEXT("FILE_NOT_FOUND")) {
      return Fail(Why, *Code);
    }
    if (Why.IsEmpty()) {
      Pictures.Add(MoveTemp(Picture));
    } else {
      Left.Add(FString::Printf(TEXT("Left out %d: %s"), At + 1, *Why));
      LeftCode = LeftCode.IsEmpty() ? Code : LeftCode;
    }
  }
  if (Pictures.Num() == 0) {
    return Fail(FString::Printf(TEXT("None of the %d pictures could be read. %s"), Paths.Num(), *Left[0]), *LeftCode);
  }
  FIntPoint TileSize;
  FString Error;
  const int32 Across = TilesAcross(Pictures.Num(), Pictures[0].Part.Size(), Box.IsEmpty() ? FString(TEXT("1600x1200")) : Box, TileSize, Error);
  if (Across == 0) {
    return Fail(Error, TEXT("INVALID_ARGUMENT"));
  }
  const FString Title = FString::Printf(TEXT("%d pictures"), Pictures.Num());
  const FIntPoint SheetExtent = McpPerception::Sheet::SheetSize(Title, Pictures.Num(), TileSize, Across);
  const int64 PixelsNeeded = int64(TileSize.X) * TileSize.Y * Pictures.Num() + int64(SheetExtent.X) * SheetExtent.Y;
  // mcp-cap: input (refuse before decoding; all tiles coexist with the labelled sheet)
  if (PixelsNeeded > MaxSheetPixels) {
    return Fail(TEXT("The tiles and sheet together exceed 48 megapixels. Request a smaller resolution."), TEXT("IMAGE_TOO_LARGE"));
  }
  TArray<McpPerception::Sheet::FTile> Tiles;
  TArray<TSharedPtr<FJsonValue>> Rows;
  for (FSheetPicture& Picture : Pictures) {
    McpPerception::Sheet::FTile Tile;
    TArray<FColor> Pixels;
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    if (DecodePicture(*Picture.Image, Picture.Format == EImageFormat::EXR, Picture.Size, Pixels)) {
      if (Picture.Part.Size() != Picture.Size) {
        TArray<FColor> Shown;
        for (int32 Y = Picture.Part.Min.Y; Y < Picture.Part.Max.Y; ++Y) {
          Shown.Append(&Pixels[Y * Picture.Size.X + Picture.Part.Min.X], Picture.Part.Width());
        }
        Pixels = MoveTemp(Shown);
      }
      Tile.Pixels = FitInTile(Pixels, Picture.Part.Size(), TileSize);
      Row->SetObjectField(TEXT("brightness"), FMcpPictureBrightness::OfAll(Pixels).Say());
    } else {
      Tile.Pixels.Init(SheetEmpty, TileSize.X * TileSize.Y);
      Left.Add(FString::Printf(TEXT("%d is empty: the pixels of %s could not be decoded."), Picture.Number, *Picture.Path));
    }
    Picture.Image.Reset();
    // What the label's band shows uncut at the sheet's font.
    const FString Name = Labels.IsValidIndex(Picture.Number - 1) ? Labels[Picture.Number - 1] : FPaths::GetBaseFilename(Picture.Path);
    Tile.Label = FString::Printf(TEXT("%d  %s"), Picture.Number, *Name).Left(FMath::Max(4, TileSize.X / 8));
    Tiles.Add(MoveTemp(Tile));
    Row->SetNumberField(TEXT("number"), Picture.Number);
    Row->SetStringField(TEXT("path"), Picture.Path);
    Row->SetNumberField(TEXT("width"), Picture.Size.X);
    Row->SetNumberField(TEXT("height"), Picture.Size.Y);
    Rows.Add(MakeShared<FJsonValueObject>(Row));
  }
  int32 Width = 0, Height = 0;
  const TArray<FColor> Sheet = McpPerception::Sheet::Compose(Title, Tiles, TileSize, Width, Height, Across);
  TArray64<uint8> Bytes;
  FImageUtils::PNGCompressImageArray(Width, Height, TArrayView64<const FColor>(Sheet.GetData(), Sheet.Num()), Bytes);
  const TCHAR* Mime = TEXT("image/png");
  // A dozen views of a detailed level outgrow the limit as PNG at the default size already.
  if (Bytes.Num() > MaxSheetBytes) {
    const TSharedPtr<IImageWrapper> Jpeg = Images.CreateImageWrapper(EImageFormat::JPEG);
    Bytes.Reset();
    Mime = TEXT("image/jpeg");
    if (Jpeg.IsValid() && Jpeg->SetRaw(Sheet.GetData(), int64(Sheet.Num()) * 4, Width, Height, ERGBFormat::BGRA, 8)) {
      Bytes = Jpeg->GetCompressed(SheetJpegQuality);
    }
  }
  // mcp-cap: input (a sheet too large to hand back is refused, with the way to a smaller one)
  if (Bytes.Num() == 0 || Bytes.Num() > MaxSheetBytes) {
    return Fail(FString::Printf(TEXT("The sheet of %d pictures at %d x %d is past the 3 MB an image is handed back at: pass a smaller resolution."),
                                Pictures.Num(), Width, Height), TEXT("IMAGE_TOO_LARGE"));
  }
  Resp->SetArrayField(TEXT("pictures"), Rows);
  Resp->SetNumberField(TEXT("width"), Width);
  Resp->SetNumberField(TEXT("height"), Height);
  Resp->SetStringField(TEXT("mimeType"), Mime);
  Resp->SetStringField(TEXT("imageBase64"), FBase64::Encode(Bytes.GetData(), uint32(Bytes.Num())));
  for (const FString& Each : Left) {
    McpHandlerUtils::AppendWarning(Resp, Each);
  }
  OutMessage = FString::Printf(TEXT("%d pictures on one sheet, %d across, each %d x %d."), Pictures.Num(), Across, TileSize.X, TileSize.Y);
  return true;
}

bool HandleReadPictureSheet(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                            FSystemControlSocket RequestingSocket) {
  const TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetStringField(TEXT("kind"), TEXT("pictures"));
  TArray<FString> Paths = McpHandlerUtils::GetStringArrayField(Payload, TEXT("paths"));
  const FString Path = GetJsonStringField(Payload, TEXT("path"));
  TArray<double> Seconds = NumbersOf(Payload, TEXT("atSeconds"));
  TArray<FString> Labels;
  FMcpFilm Film;
  if (Paths.Num() == 0 && McpOpenFilm(Path, Film)) {
    // Spread evenly from its first picture to its last where no seconds are asked for.
    const int32 Count = FMath::Min(GetJsonIntField(Payload, TEXT("count"), 16), Film.Files.Num());
    for (int32 At = 0, Asked = Seconds.Num(); Asked == 0 && At < Count; ++At) {
      Seconds.Add(Film.Seconds * At / FMath::Max(1, Count - 1));
    }
    for (double& Second : Seconds) {
      const int32 Shown = Film.At(Second);
      if (Second > Film.Seconds + 0.05) {
        McpHandlerUtils::AppendWarning(Resp, FString::Printf(TEXT("The film ends at %.1f s: for %.1f s its last picture is shown."), Film.Seconds, Second));
      }
      Second = FMath::RoundToDouble(Film.Starts[Shown] * 100.0) / 100.0;
      Paths.Add(Film.Files[Shown]);
      Labels.Add(FString::Printf(TEXT("%.2f s"), Second));
    }
  } else if (Payload->HasField(TEXT("atSeconds")) || Payload->HasField(TEXT("count"))) {
    Self->SendAutomationError(RequestingSocket, RequestId, TEXT("atSeconds and count choose the pictures of a film, and path names none: give the folder a video capture wrote "
        "(frameDirectory in its reply) or its mp4, once the recording has ended."), TEXT("NOT_A_FILM"));
    return true;
  } else if (Paths.Num() == 0) {
    Paths.Add(Path);
  }
  FString Message, Code;
  if (!MakePictureSheet(Paths, GetJsonStringField(Payload, TEXT("resolution")).TrimStartAndEnd(), Resp, Message, Code, Labels, NumbersOf(Payload, TEXT("region")))) {
    Self->SendAutomationError(RequestingSocket, RequestId, Message, Code);
    return true;
  }
  if (Labels.Num() > 0) {
    for (const TSharedPtr<FJsonValue>& Row : Resp->GetArrayField(TEXT("pictures"))) {
      Row->AsObject()->SetNumberField(TEXT("atSeconds"), Seconds[static_cast<int32>(Row->AsObject()->GetNumberField(TEXT("number"))) - 1]);
    }
    Resp->SetNumberField(TEXT("filmSeconds"), FMath::RoundToDouble(Film.Seconds * 100.0) / 100.0);
    Message += FString::Printf(TEXT(" The film lasts %.1f s and has %d."), Film.Seconds, Film.Files.Num());
  }
  Self->SendAutomationResponse(RequestingSocket, RequestId, true, Message, Resp);
  return true;
}

}  // namespace McpSystemControlHandlers
