// Copyright (c) 2025 EngineWire Contributors
//
// read_output_file with paths: several pictures on one numbered sheet. A script takes its pictures as files, a dozen in one
// play of the game, and a caller with no shell of its own could look at them one call at a time only.

#include "Domains/SystemControl/McpSystemPrivate.h"

#include "Dom/JsonObject.h"
#include "Domains/Perception/McpPerceptionSheet.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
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
};

// The picture in the file at Full; why not, for one that is none.
FString OpenPicture(IImageWrapperModule& Images, const FString& Full, FSheetPicture& Out, int64& Remaining) {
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
  return FString();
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
  if (Fitted == Tile) {
    return Drawn;
  }
  TArray<FColor> Out;
  Out.Init(SheetEmpty, Tile.X * Tile.Y);
  const FIntPoint At((Tile.X - Fitted.X) / 2, (Tile.Y - Fitted.Y) / 2);
  for (int32 Y = 0; Y < Fitted.Y; ++Y) {
    FMemory::Memcpy(&Out[(At.Y + Y) * Tile.X + At.X], &Drawn[Y * Fitted.X], Fitted.X * sizeof(FColor));
  }
  return Out;
}

}  // namespace

bool MakePictureSheet(const TArray<FString>& Paths, const FString& Box, const TSharedPtr<FJsonObject>& Resp, FString& OutMessage,
                      FString& OutCode) {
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
      Why = OpenPicture(Images, Full, Picture, Remaining);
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
  const int32 Across = TilesAcross(Pictures.Num(), Pictures[0].Size, Box.IsEmpty() ? FString(TEXT("1600x1200")) : Box, TileSize, Error);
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
    if (DecodePicture(*Picture.Image, Picture.Format == EImageFormat::EXR, Picture.Size, Pixels)) {
      Tile.Pixels = FitInTile(Pixels, Picture.Size, TileSize);
    } else {
      Tile.Pixels.Init(SheetEmpty, TileSize.X * TileSize.Y);
      Left.Add(FString::Printf(TEXT("%d is empty: the pixels of %s could not be decoded."), Picture.Number, *Picture.Path));
    }
    Picture.Image.Reset();
    // What the label's band shows uncut at the sheet's font.
    Tile.Label = FString::Printf(TEXT("%d  %s"), Picture.Number, *FPaths::GetBaseFilename(Picture.Path)).Left(FMath::Max(4, TileSize.X / 8));
    Tiles.Add(MoveTemp(Tile));
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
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
  if (Left.Num() > 0) {
    Resp->SetArrayField(TEXT("warnings"), McpHandlerUtils::ToJsonStringArray(Left));
  }
  OutMessage = FString::Printf(TEXT("%d pictures on one sheet, %d across, each %d x %d."), Pictures.Num(), Across, TileSize.X, TileSize.Y);
  return true;
}

bool HandleReadPictureSheet(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                            FSystemControlSocket RequestingSocket) {
  const TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetStringField(TEXT("kind"), TEXT("pictures"));
  FString Message, Code;
  if (MakePictureSheet(McpHandlerUtils::GetStringArrayField(Payload, TEXT("paths")), GetJsonStringField(Payload, TEXT("resolution")).TrimStartAndEnd(), Resp, Message, Code)) {
    Self->SendAutomationResponse(RequestingSocket, RequestId, true, Message, Resp);
  } else {
    Self->SendAutomationError(RequestingSocket, RequestId, Message, Code);
  }
  return true;
}

}  // namespace McpSystemControlHandlers
