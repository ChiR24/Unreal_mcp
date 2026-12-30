#include "Domains/SystemControl/McpSystemPrivate.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Security/McpSecretMask.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Viewport/McpPictureBrightness.h"
#include "Foundation/Viewport/McpScreenshotResample.h"
#include "HAL/FileManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "ImageUtils.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Serialization/Archive.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// read_output_file: a file the MCP wrote, handed back. An app on the far side of the bridge cannot open the project's
// Saved folder, so a screenshot taken with returnBase64 false, a level layout map or a thumbnail sheet past the inline
// cap could be listed and deleted but never seen again. A picture comes back as an image: the file itself when it is a
// PNG that fits the box, else fitted into it (its alpha kept) and encoded as PNG. Any other file without NUL bytes
// comes back as text, credentials masked, a page at a time; a JSON file as its value where asJson asks for it: an agent with
// hundreds of rows to apply retyped them into scripts, for a script had no way to a file's numbers.
namespace McpSystemControlHandlers {
bool ReadOutputBytes(const FString& Full, int64 Limit, TArray<uint8>& Bytes, int64& Size) {
  TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Full, FILEREAD_Silent));
  Size = File ? File->TotalSize() : -1;
  if (Size < 0 || Size > Limit || Size > MAX_int32 - 2) return false;
  Bytes.Reserve(static_cast<int32>(Size) + 2); // the padding LoadFileToArray leaves for text decoding
  Bytes.SetNumUninitialized(static_cast<int32>(Size));
  if (Size) File->Serialize(Bytes.GetData(), Size);
  return File->Close() && !File->IsError();
}

bool DecodePicture(IImageWrapper& Wrapper, bool bFloat, FIntPoint Size, TArray<FColor>& Out) {
  TArray64<uint8> Raw;
  const int64 Pixels = int64(Size.X) * Size.Y;
  if (bFloat) {
    if (!Wrapper.GetRaw(ERGBFormat::RGBAF, 32, Raw) || Raw.Num() != Pixels * int64(sizeof(FLinearColor))) {
      return false;
    }
    const FLinearColor* Linear = reinterpret_cast<const FLinearColor*>(Raw.GetData());
    Out.SetNumUninitialized(int32(Pixels));
    for (int32 Index = 0; Index < Out.Num(); ++Index) {
      Out[Index] = Linear[Index].ToFColor(true);
    }
    return true;
  }
  if (!Wrapper.GetRaw(ERGBFormat::BGRA, 8, Raw) || Raw.Num() != Pixels * 4) {
    return false;
  }
  Out.SetNumUninitialized(int32(Pixels));
  FMemory::Memcpy(Out.GetData(), Raw.GetData(), Raw.Num());
  return true;
}

namespace {

constexpr int64 MaxReadBytes = 64LL * 1024 * 1024;
constexpr int32 MaxPictureSide = 4096;
constexpr int64 MaxInlinePngBytes = 3LL * 1024 * 1024;  // the screenshot's own inline cap
constexpr int32 DefaultTextChars = 20000;
constexpr int32 MaxTextChars = 60000;
constexpr int64 MaxJsonBytes = 8LL * 1024 * 1024;

struct FReadReply {
  UEngineWireSubsystem* Self;
  const FString& RequestId;
  FSystemControlSocket Socket;
  bool Fail(const FString& Error, const TCHAR* Code) const {
    Self->SendAutomationError(Socket, RequestId, Error, Code);
    return true;
  }
};

bool SendPicture(const FReadReply& Reply, const TSharedPtr<FJsonObject>& Payload, const TArray<uint8>& Bytes,
                 EImageFormat Format, const FString& Path, const TSharedPtr<FJsonObject>& Resp) {
  IImageWrapperModule& Images = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
  TSharedPtr<IImageWrapper> Wrapper = Images.CreateImageWrapper(Format);
  if (!Wrapper.IsValid() || !Wrapper->SetCompressed(Bytes.GetData(), Bytes.Num())) {
    return Reply.Fail(FString::Printf(TEXT("%s looks like a picture but could not be read."), *Path), TEXT("IMAGE_DECODE_FAILED"));
  }
  // The size from the header, refused before any pixel is decoded. Each side is held to 4096, as the refusal says: a
  // limit on the pixel count alone let a 50000x300 strip through.
  const int64 Width = Wrapper->GetWidth();
  const int64 Height = Wrapper->GetHeight();
  if (Width <= 0 || Height <= 0 || Width > MaxPictureSide || Height > MaxPictureSide) {
    return Reply.Fail(FString::Printf(TEXT("%s is %lldx%lld; a picture of at most 4096x4096 pixels is read."), *Path,
                                      Width, Height), TEXT("IMAGE_TOO_LARGE"));
  }
  const FIntPoint Source(static_cast<int32>(Width), static_cast<int32>(Height));
  // The box is resolution alone (the screenshot inputs width, height and returnBase64 are not this reader's): an
  // image is always handed back, so without one it fits the inline box a screenshot's image does.
  FString Resolution;
  Payload->TryGetStringField(TEXT("resolution"), Resolution);
  if (Resolution.TrimStartAndEnd().IsEmpty()) {
    Resolution = McpInlineScreenshotBox;
  }
  FIntPoint Size = Source;
  FString Error;
  if (!FitInsideResolutionForMcp(Resolution, Source, Size, Error)) {
    return Reply.Fail(Error, TEXT("INVALID_ARGUMENT"));
  }
  const bool bAsSaved = Format == EImageFormat::PNG && Size == Source && Bytes.Num() <= MaxInlinePngBytes;
  TArray<FColor> Pixels;
  const bool bDecoded = DecodePicture(*Wrapper, Format == EImageFormat::EXR, Source, Pixels);
  if (bDecoded) {
    Resp->SetObjectField(TEXT("brightness"), FMcpPictureBrightness::OfAll(Pixels).Say());
  }
  TArray64<uint8> Png;
  if (bAsSaved) {
    Png.Append(Bytes.GetData(), Bytes.Num());
  } else {
    if (!bDecoded) {
      return Reply.Fail(FString::Printf(TEXT("The pixels of %s could not be decoded."), *Path), TEXT("IMAGE_DECODE_FAILED"));
    }
    if (Size != Source) {
      // A saved picture's alpha is its own (an exported icon's clear background), unlike a capture's: kept.
      TArray<FColor> Fitted;
      ResampleBitmapForMcp(Pixels, Source, Fitted, Size, /*bKeepAlpha=*/true);
      Pixels = MoveTemp(Fitted);
    }
    FImageUtils::PNGCompressImageArray(Size.X, Size.Y, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
  }
  // mcp-cap: input (a picture past the limit is refused with IMAGE_TOO_LARGE; nothing is cut from it)
  if (Png.Num() == 0 || Png.Num() > MaxInlinePngBytes) {
    return Reply.Fail(FString::Printf(TEXT("%s at %dx%d is %lld bytes of PNG, past the 3 MB an image is handed back at: "
                                           "pass a smaller resolution."), *Path, Size.X, Size.Y, int64(Png.Num())),
                      Png.Num() == 0 ? TEXT("IMAGE_DECODE_FAILED") : TEXT("IMAGE_TOO_LARGE"));
  }
  Resp->SetStringField(TEXT("kind"), TEXT("picture"));
  Resp->SetNumberField(TEXT("sourceWidth"), Source.X);
  Resp->SetNumberField(TEXT("sourceHeight"), Source.Y);
  Resp->SetNumberField(TEXT("width"), Size.X);
  Resp->SetNumberField(TEXT("height"), Size.Y);
  Resp->SetBoolField(TEXT("asSaved"), bAsSaved);
  Resp->SetStringField(TEXT("mimeType"), TEXT("image/png"));
  Resp->SetStringField(TEXT("imageBase64"), FBase64::Encode(Png.GetData(), uint32(Png.Num())));
  const FString Message = bAsSaved
      ? FString::Printf(TEXT("%s: a %dx%d picture, as saved."), *Path, Size.X, Size.Y)
      : FString::Printf(TEXT("%s: a %dx%d %s picture, shown as a %dx%d PNG."), *Path, Source.X, Source.Y,
                        *FPaths::GetExtension(Path).ToLower(), Size.X, Size.Y);
  Reply.Self->SendAutomationResponse(Reply.Socket, Reply.RequestId, true, Message, Resp);
  return true;
}

bool SendText(const FReadReply& Reply, const TSharedPtr<FJsonObject>& Payload, const TArray<uint8>& Bytes,
              const FString& Path, const TSharedPtr<FJsonObject>& Resp) {
  // UTF-16 starts with its byte order mark and is full of NUL bytes; any other NUL means a binary file.
  const bool bUtf16 = Bytes.Num() >= 2 && ((Bytes[0] == 0xFF && Bytes[1] == 0xFE) || (Bytes[0] == 0xFE && Bytes[1] == 0xFF));
  if (!bUtf16 && Bytes.Contains(0)) {
    return Reply.Fail(FString::Printf(TEXT("%s is neither a picture (PNG, JPEG, BMP, TGA, EXR) nor text."), *Path),
                      TEXT("UNSUPPORTED_FILE"));
  }
  FString Text;
  FFileHelper::BufferToString(Text, Bytes.GetData(), Bytes.Num());
  // Credentials are masked in the whole text before a page is cut from it: a page that began inside `token=abc` would
  // hand the value back with no marker left for the reply's own masking to find. Offsets and totalChars count the
  // masked text, so no page shows any of the value.
  Text = McpMaskSecrets(Text);
  double OffsetNumber = 0.0;
  double MaxNumber = DefaultTextChars;
  Payload->TryGetNumberField(TEXT("offset"), OffsetNumber);
  Payload->TryGetNumberField(TEXT("maxChars"), MaxNumber);
  const int32 Offset = int32(FMath::Clamp(OffsetNumber, 0.0, double(Text.Len())));
  // The reply masks every string once more: the page ends where that pass would first change it (McpMaskedPageLength),
  // so returned and nextOffset match the text sent and the next page starts there.
  const int32 Count = McpMaskedPageLength(Text, Offset, int32(FMath::Clamp(MaxNumber, 1.0, double(MaxTextChars))));
  const FString Page = Text.Mid(Offset, Count);
  Resp->SetStringField(TEXT("kind"), TEXT("text"));
  Resp->SetStringField(TEXT("text"), Page);
  Resp->SetNumberField(TEXT("offset"), Offset);
  Resp->SetNumberField(TEXT("returned"), Count);
  Resp->SetNumberField(TEXT("totalChars"), Text.Len());
  const bool bHasMore = Offset + Count < Text.Len();
  Resp->SetBoolField(TEXT("hasMore"), bHasMore);
  if (bHasMore) {
    Resp->SetNumberField(TEXT("nextOffset"), Offset + Count);
  }
  const FString Message = FString::Printf(TEXT("%s: characters %d to %d of %d."), *Path, Offset, Offset + Count, Text.Len());
  Reply.Self->SendAutomationResponse(Reply.Socket, Reply.RequestId, true, Message, Resp);
  return true;
}

// How deep Text's lists and objects lie in one another: a few KB can nest thousands of levels, past what the stack holds.
int32 JsonDepth(const FString& Text) {
  int32 Depth = 0;
  int32 Deepest = 0;
  bool bInText = false;
  for (int32 At = 0; At < Text.Len(); ++At) {
    const TCHAR Char = Text[At];
    if (Char == TEXT('"')) {
      bInText = !bInText;
    } else if (bInText) {
      At += Char == TEXT('\\') ? 1 : 0;
    } else if (Char == TEXT('[') || Char == TEXT('{')) {
      Deepest = FMath::Max(Deepest, ++Depth);
    } else if (Char == TEXT(']') || Char == TEXT('}')) {
      --Depth;
    }
  }
  return Deepest;
}

// The file's value under data. The reply's own masking walks it by its keys, as it does every reply and script step.
bool SendJson(const FReadReply& Reply, const TArray<uint8>& Bytes, const FString& Path, const TSharedPtr<FJsonObject>& Resp) {
  FString Text;
  FFileHelper::BufferToString(Text, Bytes.GetData(), Bytes.Num());
  if (JsonDepth(Text) > McpMaxReplyTreeDepth) {
    return Reply.Fail(FString::Printf(TEXT("%s nests its lists and objects more than %d deep."), *Path, McpMaxReplyTreeDepth), TEXT("INVALID_JSON"));
  }
  TSharedPtr<FJsonValue> Value;
  const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
  if (!FJsonSerializer::Deserialize(Reader, Value) || !Value.IsValid()) {
    return Reply.Fail(FString::Printf(TEXT("%s is no JSON: %s"), *Path, *Reader->GetErrorMessage()), TEXT("INVALID_JSON"));
  }
  FString Holds = TEXT("one value");
  if (Value->Type == EJson::Array) {
    Holds = FString::Printf(TEXT("a list of %d"), Value->AsArray().Num());
  } else if (Value->Type == EJson::Object) {
    Holds = FString::Printf(TEXT("an object of %d field(s)"), Value->AsObject()->Values.Num());
  }
  Resp->SetStringField(TEXT("kind"), TEXT("json"));
  Resp->SetField(TEXT("data"), Value);
  Reply.Self->SendAutomationResponse(Reply.Socket, Reply.RequestId, true, FString::Printf(TEXT("%s: %s, in data."), *Path, *Holds), Resp);
  return true;
}

}  // namespace

bool HandleReadOutputFile(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                          FSystemControlSocket RequestingSocket) {
  const FReadReply Reply{Self, RequestId, RequestingSocket};
  // The output folders lie in the project's Saved (or tmp, temp) folder, under none of the paths a caller held to some
  // of the project's content is allowed: they hold other apps' screenshots and exports, and EngineWire's own records.
  if (McpCapabilityPrincipal::ActiveRequestIsPathRestricted()) {
    return Reply.Fail(TEXT("The MCP's output files lie in the project's Saved, tmp or temp folder, under none of the caller's allowed paths. Nothing was read."),
                      TEXT("PATH_NOT_PERMITTED"));
  }
  FString Path;
  Payload->TryGetStringField(TEXT("path"), Path);
  FMcpFilm Film;
  if (Payload->HasField(TEXT("paths")) || Payload->HasField(TEXT("region")) || Payload->HasField(TEXT("atSeconds")) || Payload->HasField(TEXT("count")) || McpOpenFilm(Path, Film)) {
    return HandleReadPictureSheet(Self, RequestId, Payload, RequestingSocket);
  }
  FString Full;
  FString RootFull;
  FString ErrorCode;
  FString Error;
  if (!ResolveOutputFile(Path, Full, RootFull, ErrorCode, Error, /*bToRead=*/true)) {
    if (ErrorCode == TEXT("FILE_NOT_FOUND") && IFileManager::Get().DirectoryExists(*Full)) {
      Error += TEXT(" It is a folder; a film's is shown once the recording has ended (stop_video_capture, or its durationSeconds).");
    }
    return Reply.Fail(Error, *ErrorCode);
  }
  // mcp-cap: input (over the file limit is refused before any bytes are read)
  const bool bJson = GetJsonBoolField(Payload, TEXT("asJson"), false);
  const int64 Limit = bJson ? MaxJsonBytes : MaxReadBytes;
  int64 SizeBytes = 0;
  TArray<uint8> Bytes;
  if (!ReadOutputBytes(Full, Limit, Bytes, SizeBytes)) {
    if (SizeBytes > Limit) {
      return Reply.Fail(FString::Printf(TEXT("%s is %lld bytes; a file of at most %lld MB is read."), *Path, SizeBytes, Limit / (1024 * 1024)),
                        TEXT("FILE_TOO_LARGE"));
    }
    return Reply.Fail(FString::Printf(TEXT("%s could not be read (in use or not readable)."), *Path), TEXT("READ_FAILED"));
  }
  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetStringField(TEXT("path"), Path);
  Resp->SetNumberField(TEXT("sizeBytes"), double(Bytes.Num()));
  Resp->SetStringField(TEXT("modified"), IFileManager::Get().GetTimeStamp(*Full).ToIso8601());
  if (bJson) {
    return SendJson(Reply, Bytes, Path, Resp);
  }
  IImageWrapperModule& Images = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
  const EImageFormat Format = Images.DetectImageFormat(Bytes.GetData(), Bytes.Num());
  return Format != EImageFormat::Invalid ? SendPicture(Reply, Payload, Bytes, Format, Path, Resp)
                                         : SendText(Reply, Payload, Bytes, Path, Resp);
}

}  // namespace McpSystemControlHandlers
