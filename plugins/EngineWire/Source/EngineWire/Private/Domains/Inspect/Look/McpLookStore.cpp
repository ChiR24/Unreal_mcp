// Copyright (c) 2025 EngineWire Contributors
//
// Looks (McpLook.h): baselines kept under Tests/EngineWire/Looks (a float EXR and the view it was taken from), image
// files read for comparison, and the error maps and frames a diff writes.

#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Inspect/Look/McpLookPair.h"

#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "HAL/FileManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "ImageUtils.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Modules/ModuleManager.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "RHI.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace McpLook
{
namespace
{
const TCHAR* SourceName(ESource Source)
{
    return Source == ESource::Hdr ? TEXT("hdr") : TEXT("ldr");
}

IImageWrapperModule& Images()
{
    return FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
}

FString WorldPackage(UWorld* World)
{
    return World && World->GetOutermost() ? UWorld::RemovePIEPrefix(World->GetOutermost()->GetName()) : FString();
}

TSharedPtr<FJsonObject> ViewToJson(const FView& View)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetObjectField(TEXT("location"), McpHandlerUtils::VectorToJson(View.Location));
    Out->SetObjectField(TEXT("rotation"), McpHandlerUtils::RotatorToJson(View.Rotation));
    Out->SetNumberField(TEXT("fov"), View.Fov);
    Out->SetNumberField(TEXT("width"), View.Size.X);
    Out->SetNumberField(TEXT("height"), View.Size.Y);
    Out->SetStringField(TEXT("source"), SourceName(View.Source));
    if (!View.Camera.IsEmpty())
    {
        Out->SetStringField(TEXT("camera"), View.Camera);
    }
    return Out;
}
} // namespace

FString BaselineFolder()
{
    return FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Tests/EngineWire/Looks"));
}

bool IsLookKept(const FString& Name)
{
    const FString Base = BaselineFolder() / Name;
    return IFileManager::Get().FileExists(*(Base + TEXT(".exr"))) && IFileManager::Get().FileExists(*(Base + TEXT(".json")));
}

bool ValidName(const FString& Name, FString& OutError)
{
    bool bOk = Name.Len() >= 1 && Name.Len() <= 64;
    for (const TCHAR Char : Name)
    {
        bOk &= FChar::IsAlnum(Char) || Char == TEXT('_') || Char == TEXT('-');
    }
    if (!bOk)
    {
        OutError = FString::Printf(TEXT("a look name is 1-64 letters, digits, '_' or '-'; '%s' is not"), *Name);
    }
    return bOk;
}

bool ParseSource(const FString& Text, ESource& Out)
{
    if (Text.IsEmpty() || Text.Equals(TEXT("ldr"), ESearchCase::IgnoreCase))
    {
        Out = ESource::Ldr;
        return true;
    }
    if (Text.Equals(TEXT("hdr"), ESearchCase::IgnoreCase))
    {
        Out = ESource::Hdr;
        return true;
    }
    return false;
}

bool Save(const FString& Name, const FView& View, const TArray<FLinearColor>& Pixels, UWorld* World, int32 WarmupFrames, bool bReplace,
          FString& OutPath, FString& OutCode, FString& OutError)
{
    OutCode = TEXT("INVALID_ARGUMENT");
    if (!ValidName(Name, OutError))
    {
        return false;
    }
    const FString Base = BaselineFolder() / Name;
    if (!bReplace && IsLookKept(Name))
    {
        OutCode = TEXT("NAME_TAKEN");
        OutError = FString::Printf(TEXT("a look named '%s' is already kept (%s.exr): send replace true to capture it again"), *Name, *Base);
        return false;
    }
    TSharedPtr<IImageWrapper> Exr = Images().CreateImageWrapper(EImageFormat::EXR);
    if (!Exr.IsValid() || !Exr->SetRaw(Pixels.GetData(), int64(Pixels.Num()) * sizeof(FLinearColor), View.Size.X, View.Size.Y, ERGBFormat::RGBAF, 32))
    {
        OutCode = TEXT("CAPTURE_FAILED");
        OutError = TEXT("the capture could not be encoded as EXR");
        return false;
    }
    const TArray64<uint8>& Bytes = Exr->GetCompressed();
    if (Bytes.IsEmpty() || Bytes.Num() > MAX_int32) { OutCode = TEXT("CAPTURE_FAILED"); OutError = TEXT("Invalid EXR size."); return false; }
    TSharedPtr<FJsonObject> Meta = ViewToJson(View);
    Meta->SetStringField(TEXT("imageDigest"), FSHA1::HashBuffer(Bytes.GetData(), Bytes.Num()).ToString());
    Meta->SetStringField(TEXT("name"), Name);
    Meta->SetStringField(TEXT("level"), WorldPackage(World));
    Meta->SetStringField(TEXT("engine"), FEngineVersion::Current().ToString(EVersionComponent::Patch));
    Meta->SetStringField(TEXT("rhi"), GDynamicRHI ? FString(GDynamicRHI->GetName()) : FString());
    Meta->SetNumberField(TEXT("warmupFrames"), WarmupFrames);
    const TSharedRef<FJsonObject> Quality = MakeShared<FJsonObject>();
    for (const TPair<FString, int32>& Level : QualityLevels()) { Quality->SetNumberField(Level.Key, Level.Value); }
    Meta->SetObjectField(TEXT("quality"), Quality);
    Meta->SetStringField(TEXT("capturedAt"), FDateTime::UtcNow().ToIso8601());
    FString Json;
    const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Json);
    FJsonSerializer::Serialize(Meta.ToSharedRef(), Writer);
    OutCode = TEXT("WRITE_FAILED");
    if (!PublishPair(Base, TArrayView<const uint8>(Bytes.GetData(), int32(Bytes.Num())), Json, bReplace, OutError)) return false;
    OutPath = Base + TEXT(".exr");
    return true;
}

bool ImageSizeAllowed(int64 Width, int64 Height, FString& OutError)
{
    if (Width <= 0 || Height <= 0 || Width * Height > MaxImagePixels)
    {
        OutError = FString::Printf(TEXT("the image is %lldx%lld; a comparison reads images of at most %lld pixels (4096x4096)"), Width, Height, MaxImagePixels);
        return false;
    }
    return true;
}

bool ReadImage(const FString& AbsolutePath, TArray<FLinearColor>& OutPixels, FIntPoint& OutSize, bool& bOutFloat, FString& OutCode, FString& OutError, const FString& Digest)
{
    OutCode = TEXT("SOURCE_NOT_FOUND");
    TArray<uint8> Bytes;
    if (!FFileHelper::LoadFileToArray(Bytes, *AbsolutePath))
    {
        OutError = FString::Printf(TEXT("cannot read '%s'"), *AbsolutePath);
        return false;
    }
    if (!Digest.IsEmpty() && FSHA1::HashBuffer(Bytes.GetData(), Bytes.Num()).ToString() != Digest) {
        OutCode = TEXT("LOOK_CORRUPT"); OutError = TEXT("The image and view belong to different captures."); return false;
    }
    const EImageFormat Format = Images().DetectImageFormat(Bytes.GetData(), Bytes.Num());
    TSharedPtr<IImageWrapper> Wrapper = Format == EImageFormat::Invalid ? nullptr : Images().CreateImageWrapper(Format);
    if (!Wrapper.IsValid() || !Wrapper->SetCompressed(Bytes.GetData(), Bytes.Num()))
    {
        OutError = FString::Printf(TEXT("'%s' is not an image this editor reads (PNG, JPEG, BMP, TGA, EXR)"), *AbsolutePath);
        return false;
    }
    // The header's size, refused before the pixels are decoded or allocated.
    const int64 Width = Wrapper->GetWidth(), Height = Wrapper->GetHeight();
    if (!ImageSizeAllowed(Width, Height, OutError))
    {
        OutCode = TEXT("IMAGE_TOO_LARGE");
        OutError = FString::Printf(TEXT("'%s': %s"), *AbsolutePath, *OutError);
        return false;
    }
    OutSize = FIntPoint(int32(Width), int32(Height));
    bOutFloat = Format == EImageFormat::EXR;
    TArray64<uint8> Raw;
    OutPixels.SetNumUninitialized(OutSize.X * OutSize.Y);
    if (bOutFloat)
    {
        if (!Wrapper->GetRaw(ERGBFormat::RGBAF, 32, Raw) || Raw.Num() != int64(OutPixels.Num()) * sizeof(FLinearColor))
        {
            OutError = FString::Printf(TEXT("'%s' could not be read as 32-bit float RGBA"), *AbsolutePath);
            return false;
        }
        FMemory::Memcpy(OutPixels.GetData(), Raw.GetData(), Raw.Num());
        return true;
    }
    if (!Wrapper->GetRaw(ERGBFormat::BGRA, 8, Raw) || Raw.Num() != int64(OutPixels.Num()) * 4)
    {
        OutError = FString::Printf(TEXT("'%s' could not be read as 8-bit colour"), *AbsolutePath);
        return false;
    }
    for (int32 Index = 0; Index < OutPixels.Num(); ++Index)
    {
        // Display-encoded values kept as they are: LDR-FLIP decodes sRGB itself.
        OutPixels[Index] = FLinearColor(Raw[4 * Index + 2] / 255.f, Raw[4 * Index + 1] / 255.f, Raw[4 * Index] / 255.f, Raw[4 * Index + 3] / 255.f);
    }
    return true;
}

bool Load(const FString& Name, FView& OutView, TArray<FLinearColor>& OutPixels, TSharedPtr<FJsonObject>& OutMeta, FString& OutCode,
          FString& OutError)
{
    OutCode = TEXT("INVALID_ARGUMENT");
    if (!ValidName(Name, OutError))
    {
        return false;
    }
    const FString Base = BaselineFolder() / Name;
    FString Json;
    OutCode = TEXT("LOOK_NOT_FOUND");
    if (!FFileHelper::LoadFileToString(Json, *(Base + TEXT(".json"))))
    {
        OutError = FString::Printf(TEXT("no look named '%s' is kept (capture it with inspect capture_look)"), *Name);
        return false;
    }
    const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
    if (!FJsonSerializer::Deserialize(Reader, OutMeta) || !OutMeta.IsValid())
    {
        OutCode = TEXT("LOOK_CORRUPT");
        OutError = FString::Printf(TEXT("%s.json is not valid JSON"), *Base);
        return false;
    }
    OutView.Location = ExtractVectorField(OutMeta, TEXT("location"), FVector::ZeroVector);
    OutView.Rotation = ExtractRotatorField(OutMeta, TEXT("rotation"), FRotator::ZeroRotator);
    OutView.Fov = float(GetJsonNumberField(OutMeta, TEXT("fov"), 90.0));
    OutView.Size = FIntPoint(GetJsonIntField(OutMeta, TEXT("width"), 0), GetJsonIntField(OutMeta, TEXT("height"), 0));
    OutView.Camera = GetJsonStringField(OutMeta, TEXT("camera"));
    ParseSource(GetJsonStringField(OutMeta, TEXT("source")), OutView.Source);
    FIntPoint Size;
    bool bFloat = false;
    FString ImageCode;
    if (!ReadImage(Base + TEXT(".exr"), OutPixels, Size, bFloat, ImageCode, OutError, GetJsonStringField(OutMeta, TEXT("imageDigest"))) || Size != OutView.Size)
    {
        OutCode = TEXT("LOOK_CORRUPT");
        OutError = OutError.IsEmpty() ? FString::Printf(TEXT("%s.exr is %dx%d but its record says %dx%d"), *Base, Size.X, Size.Y,
                                                        OutView.Size.X, OutView.Size.Y) : OutError;
        return false;
    }
    return true;
}

bool WriteErrorMap(const FString& AbsolutePath, const McpFlip::FResult& Result, FString& OutError)
{
    const TArray<FColor> Image = McpFlip::Magma(Result.Error);
    TArray64<uint8> Png;
    FImageUtils::PNGCompressImageArray(Result.Size.X, Result.Size.Y, TArrayView64<const FColor>(Image.GetData(), Image.Num()), Png);
    return McpWriteProjectFile(AbsolutePath, TArrayView<const uint8>(Png.GetData(), int32(Png.Num())), OutError);
}

bool WriteCapture(const FString& AbsolutePathNoExtension, const TArray<FLinearColor>& Pixels, const FIntPoint& Size, ESource Source,
                  FString& OutPath, FString& OutError)
{
    if (Source == ESource::Hdr)
    {
        TSharedPtr<IImageWrapper> Exr = Images().CreateImageWrapper(EImageFormat::EXR);
        if (!Exr.IsValid() || !Exr->SetRaw(Pixels.GetData(), int64(Pixels.Num()) * sizeof(FLinearColor), Size.X, Size.Y, ERGBFormat::RGBAF, 32))
        {
            OutError = TEXT("the capture could not be encoded as EXR");
            return false;
        }
        const TArray64<uint8>& Bytes = Exr->GetCompressed();
        OutPath = AbsolutePathNoExtension + TEXT(".exr");
        return McpWriteProjectFile(OutPath, TArrayView<const uint8>(Bytes.GetData(), int32(Bytes.Num())), OutError);
    }
    TArray<FColor> Image;
    Image.SetNumUninitialized(Pixels.Num());
    for (int32 Index = 0; Index < Pixels.Num(); ++Index)
    {
        Image[Index] = Pixels[Index].ToFColor(false); // already display-encoded
        Image[Index].A = 255;
    }
    TArray64<uint8> Png;
    FImageUtils::PNGCompressImageArray(Size.X, Size.Y, TArrayView64<const FColor>(Image.GetData(), Image.Num()), Png);
    OutPath = AbsolutePathNoExtension + TEXT(".png");
    return McpWriteProjectFile(OutPath, TArrayView<const uint8>(Png.GetData(), int32(Png.Num())), OutError);
}
} // namespace McpLook
