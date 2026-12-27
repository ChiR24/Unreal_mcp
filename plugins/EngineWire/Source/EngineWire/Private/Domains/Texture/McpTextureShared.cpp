#include "Domains/Texture/McpTextureShared.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "Foundation/BridgeHelpers/Assets/McpTextureBuilds.h"
#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
#include "Foundation/BridgeHelpers/Reflection/McpEnumName.h"

namespace McpTextureHandlers
{
namespace
{
constexpr int32 MaxGeneratedTextureDimension = 4096;
constexpr int64 MaxGeneratedTexturePixels = 2048LL * 2048LL;

float Noise2D(float X, float Y, int32 Seed)
{
    const int32 IntX = FMath::FloorToInt(X);
    const int32 IntY = FMath::FloorToInt(Y);
    const float FracX = X - IntX;
    const float FracY = Y - IntY;
    auto Hash = [Seed](int32 HashX, int32 HashY) -> float
    {
        uint32 N = uint32(HashX) + uint32(HashY) * 57u + uint32(Seed) * 131u; // unsigned: it is meant to wrap
        N = (N << 13) ^ N;
        return 1.0f - ((N * (N * N * 15731u + 789221u) + 1376312589u) & 0x7fffffffu) / 1073741824.0f;
    };
    const float SmoothX = FracX * FracX * (3.0f - 2.0f * FracX);
    const float SmoothY = FracY * FracY * (3.0f - 2.0f * FracY);
    const float I0 = FMath::Lerp(Hash(IntX, IntY), Hash(IntX + 1, IntY), SmoothX);
    const float I1 = FMath::Lerp(Hash(IntX, IntY + 1), Hash(IntX + 1, IntY + 1), SmoothX);
    return FMath::Lerp(I0, I1, SmoothY);
}
}

bool ValidateGeneratedTextureDimensions(double WidthValue, double HeightValue,
                                        const TCHAR* WidthName, const TCHAR* HeightName,
                                        int32& OutWidth, int32& OutHeight,
                                        FString& OutError)
{
    if (!FMath::IsFinite(WidthValue) || !FMath::IsFinite(HeightValue) ||
        WidthValue != FMath::FloorToDouble(WidthValue) || HeightValue != FMath::FloorToDouble(HeightValue))
    {
        OutError = FString::Printf(TEXT("%s and %s must be finite whole numbers"), WidthName, HeightName);
        return false;
    }
    if (WidthValue < 1.0 || HeightValue < 1.0 ||
        WidthValue > static_cast<double>(MaxGeneratedTextureDimension) ||
        HeightValue > static_cast<double>(MaxGeneratedTextureDimension))
    {
        OutError = FString::Printf(TEXT("%s and %s must be between 1 and %d"),
                                   WidthName, HeightName, MaxGeneratedTextureDimension);
        return false;
    }
    const int32 Width = static_cast<int32>(WidthValue);
    const int32 Height = static_cast<int32>(HeightValue);
    if (static_cast<int64>(Width) * static_cast<int64>(Height) > MaxGeneratedTexturePixels)
    {
        OutError = FString::Printf(TEXT("%s x %s exceeds the generated texture pixel limit of %lld"),
                                   WidthName, HeightName, MaxGeneratedTexturePixels);
        return false;
    }
    OutWidth = Width;
    OutHeight = Height;
    return true;
}

bool ValidateTextureIterationCount(double Value, const TCHAR* Name,
                                   int32 MinValue, int32 MaxValue,
                                   int32& OutValue, FString& OutError)
{
    if (!FMath::IsFinite(Value) || Value != FMath::FloorToDouble(Value))
    {
        OutError = FString::Printf(TEXT("%s must be a finite whole number"), Name);
        return false;
    }
    if (Value < static_cast<double>(MinValue) || Value > static_cast<double>(MaxValue))
    {
        OutError = FString::Printf(TEXT("%s must be between %d and %d"), Name, MinValue, MaxValue);
        return false;
    }
    OutValue = static_cast<int32>(Value);
    return true;
}

// Empty means REFUSED, not "unchanged": the shared canonicalizer rejects a
// value whose resolved target it cannot vouch for. Replaying its steps here in
// a different order (alias map before separator normalization) is what let
// "\Content\..." mean one thing to the pre-queue gate and another here.
FString NormalizeTexturePath(const FString& Path)
{
    return McpCanonicalizeContentPath(Path, /*bAssumeGameRoot=*/true);
}

TArray<uint8> ReadSourceBGRA(UTexture2D* Texture)
{
    TArray<uint8> Pixels;
    if (!Texture || !Texture->Source.IsValid() || Texture->Source.GetNumSlices() != 1 || Texture->Source.GetNumLayers() != 1 ||
        Texture->Source.GetNumBlocks() != 1 || (Texture->Source.GetFormat() != TSF_BGRA8 && Texture->Source.GetFormat() != TSF_G8)) return Pixels;
    const int64 Count = int64(Texture->Source.GetSizeX()) * Texture->Source.GetSizeY();
    if (Count <= 0 || Count > MAX_int32 / 4) return Pixels;
    const int32 NumPixels = int32(Count);
    const bool bGray = Texture->Source.GetFormat() == TSF_G8;
    if (Texture->Source.CalcMipSize(0) != Count * (bGray ? 1 : 4)) return Pixels;
    const uint8* Mip = Texture->Source.LockMipReadOnly(0);
    if (!Mip)
    {
        return Pixels;
    }
    Pixels.SetNumUninitialized(NumPixels * 4);
    if (bGray)
    {
        uint8* Out = Pixels.GetData();
        for (int32 i = 0; i < NumPixels; ++i, Out += 4)
        {
            Out[0] = Out[1] = Out[2] = Mip[i];
            Out[3] = 255;
        }
    }
    else
    {
        FMemory::Memcpy(Pixels.GetData(), Mip, NumPixels * 4);
    }
    Texture->Source.UnlockMip(0);
    return Pixels;
}

UTexture2D* LoadTextureAt(const FString& RawPath, const TCHAR* Field, FString& OutPath, FString& OutError)
{
    OutPath = NormalizeTexturePath(RawPath);
    UTexture2D* Texture = OutPath.IsEmpty() ? nullptr : LoadObject<UTexture2D>(nullptr, *OutPath);
    if (!Texture)
    {
        OutError = RawPath.IsEmpty() ? FString::Printf(TEXT("%s is required"), Field)
                                     : FString::Printf(TEXT("%s: no texture at '%s'"), Field, *RawPath);
    }
    return Texture;
}

UTexture2D* LoadSourceTexture(const FString& RawPath, const TCHAR* Field, FString& OutPath, FString& OutError,
                              bool bConvertToBGRA8, FString* OutErrorCode)
{
    UTexture2D* Texture = LoadTextureAt(RawPath, Field, OutPath, OutError);
    if (!Texture)
    {
        return nullptr;
    }
    if (!Texture->Source.IsValid() || Texture->Source.GetNumSlices() != 1 || Texture->Source.GetNumLayers() != 1 ||
        Texture->Source.GetNumBlocks() != 1 || (bConvertToBGRA8 && Texture->Source.GetNumMips() != 1)) {
        OutError = TEXT("This edit needs a single source image; authored mips, layers and slices were left unchanged.");
        return nullptr;
    }
    const ETextureSourceFormat Format = Texture->Source.GetFormat();
    if (Format != TSF_BGRA8 && Format != TSF_G8)
    {
        OutError = FString::Printf(TEXT("%s '%s' has a %s source; only 8-bit BGRA8 and G8 sources can be read"),
                                   Field, *OutPath,
                                   *McpEnumName(Format));
        return nullptr;
    }
    // bConvertToBGRA8 is the in-place edit (curves, levels, filters): engine content edited and saved changes the engine
    // every project shares, and the G8 conversion below would already have rewritten it in memory.
    if (bConvertToBGRA8 && McpSafeOperations::IsEngineContentPackage(Texture->GetOutermost()->GetName()))
    {
        OutError = FString::Printf(TEXT("%s '%s' is engine content, which is not changed: duplicate it into /Game and edit the copy"), Field, *OutPath);
        if (OutErrorCode)
        {
            *OutErrorCode = TEXT("ENGINE_CONTENT");
        }
        return nullptr;
    }
    if (bConvertToBGRA8)
    {
        // Loading or the edit before may still be building it: with its pixels changed under that build the engine logs an error.
        McpFinishTextureBuilds({Texture});
    }
    if (bConvertToBGRA8 && Format == TSF_G8)
    {
        const TArray<uint8> Pixels = ReadSourceBGRA(Texture);
        if (Pixels.IsEmpty())
        {
            OutError = FString::Printf(TEXT("%s '%s': failed to read the G8 source data"), Field, *OutPath);
            return nullptr;
        }
        Texture->Source.Init(Texture->Source.GetSizeX(), Texture->Source.GetSizeY(), 1, 1, TSF_BGRA8, Pixels.GetData());
    }
    return Texture;
}

bool ResolveOutputTarget(const TSharedPtr<FJsonObject>& Params, const FString& DefaultPath, const FString& DefaultName,
                         FString& OutPath, FString& OutName, FString& OutError)
{
    const FString OutputPath = GetJsonStringField(Params, TEXT("outputPath"));
    const FString Path = OutputPath.IsEmpty() ? GetJsonStringField(Params, TEXT("path")) : FPaths::GetPath(OutputPath);
    const FString Name = OutputPath.IsEmpty() ? GetJsonStringField(Params, TEXT("name")) : FPaths::GetBaseFilename(OutputPath);
    OutPath = NormalizeTexturePath(Path.IsEmpty() ? DefaultPath : Path);
    OutName = SanitizeAssetName(Name.IsEmpty() ? DefaultName : Name);
    if (OutPath.IsEmpty() || OutName.IsEmpty())
    {
        OutError = OutPath.IsEmpty() ? TEXT("Invalid output path") : TEXT("name (or outputPath) is required and must be a valid asset name");
        return false;
    }
    return true;
}

bool CanWriteDerived(const FString& Path, const FString& Name, const UTexture2D* Input)
{
    const FString Package = NormalizeTexturePath(Path / Name);
    return Input && !Input->GetOutermost()->GetName().Equals(Package, ESearchCase::IgnoreCase) &&
        LoadObject<UTexture2D>(nullptr, *McpToObjectPath(Package), nullptr, LOAD_NoWarn | LOAD_Quiet) != Input;
}

TArray<int32> ChannelOffsets(const FString& Channel)
{
    auto Is = [&Channel](const TCHAR* Letter, const TCHAR* Word)
    {
        return Channel.Equals(Letter, ESearchCase::IgnoreCase) || Channel.Equals(Word, ESearchCase::IgnoreCase);
    };
    if (Is(TEXT("R"), TEXT("Red"))) return {2};
    if (Is(TEXT("G"), TEXT("Green"))) return {1};
    if (Is(TEXT("B"), TEXT("Blue"))) return {0};
    if (Is(TEXT("A"), TEXT("Alpha"))) return {3};
    if (Is(TEXT("RGBA"), TEXT("RGBA"))) return {0, 1, 2, 3};
    return Channel.IsEmpty() || Is(TEXT("RGB"), TEXT("RGB")) ? TArray<int32>{0, 1, 2} : TArray<int32>();
}

FString ChannelRefusal(const FString& Channel)
{
    return FString::Printf(TEXT("channel '%s' is not RGB, RGBA, R, G, B or A. Nothing was changed."), *Channel);
}

FAssetData GetTextureAssetDataByObjectPath(const FString& ObjectPath)
{
    return FAssetRegistryModule::GetRegistry().GetAssetByObjectPath(MCP_ASSET_REGISTRY_OBJECT_PATH(ObjectPath));
}

float FBMNoise(float X, float Y, int32 Octaves, float Persistence, float Lacunarity, int32 Seed)
{
    float Total = 0.0f;
    float Amplitude = 1.0f;
    float Frequency = 1.0f;
    float MaxValue = 0.0f;
    for (int32 Index = 0; Index < Octaves; ++Index)
    {
        Total += Noise2D(X * Frequency, Y * Frequency, Seed + Index) * Amplitude;
        MaxValue += FMath::Abs(Amplitude); // a persistence below 0 summed to nothing, and the picture was no number
        Amplitude *= Persistence;
        Frequency *= Lacunarity;
    }
    return Total / MaxValue;
}
}
