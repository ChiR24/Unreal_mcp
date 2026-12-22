#include "Domains/Texture/McpTextureShared.h"
#include "Domains/Texture/McpVectorShapes.h"

namespace McpVectorShapes
{
bool ReadColorValue(const TSharedPtr<FJsonValue>& Value, FLinearColor& Out)
{
    if (!Value.IsValid() || Value->Type == EJson::Null) return false;
    FString Hex;
    if (Value->TryGetString(Hex))
    {
        Hex.TrimStartAndEndInline();
        if (Hex.Equals(TEXT("none"), ESearchCase::IgnoreCase)) return false;
        if (Hex.StartsWith(TEXT("#"))) Hex.RightChopInline(1);
        if (Hex.Len() != 6 && Hex.Len() != 8) return false;
        for (const TCHAR C : Hex) { if (!FChar::IsHexDigit(C)) return false; }
        const FColor C = FColor::FromHex(Hex.Len() == 6 ? Hex + TEXT("FF") : Hex);
        // The colour as displayed, as every texture kind takes colours (0-1 channels written straight to 8 bits).
        Out = FLinearColor(C.R / 255.f, C.G / 255.f, C.B / 255.f, C.A / 255.f);
        return true;
    }
    TSharedPtr<FJsonObject> Holder = MakeShared<FJsonObject>();
    Holder->SetField(TEXT("c"), Value);
    const FLinearColor Sentinel(-1.f, -1.f, -1.f, -1.f);
    const FLinearColor Read = ExtractLinearColorField(Holder, TEXT("c"), Sentinel);
    if (Read.Equals(Sentinel)) return false;
    Out = Read;
    return true;
}

bool ReadColorField(const TSharedPtr<FJsonObject>& Params, const TCHAR* Field, FLinearColor& InOut, FString& OutError)
{
    const TSharedPtr<FJsonValue> Value = Params.IsValid() ? Params->TryGetField(Field) : nullptr;
    if (!Value.IsValid() || Value->Type == EJson::Null) return true;
    // Every channel a JSON number: a numeric string ("0.5") is refused, as the schema refuses it, not parsed.
    TArray<TSharedPtr<FJsonValue>> Channels;
    const TSharedPtr<FJsonObject>* Obj = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
    bool bShape = Value->Type == EJson::String;
    if (Value->TryGetObject(Obj) && Obj && Obj->IsValid())
    {
        bShape = (*Obj)->Values.Num() >= 3;
        for (const TCHAR* Key : {TEXT("r"), TEXT("g"), TEXT("b"), TEXT("a")})
        {
            if (const TSharedPtr<FJsonValue>* Channel = (*Obj)->Values.Find(Key)) Channels.Add(*Channel);
            else bShape &= FCString::Strcmp(Key, TEXT("a")) == 0;
        }
        bShape &= Channels.Num() == (*Obj)->Values.Num();
    }
    else if (Value->TryGetArray(Arr) && Arr)
    {
        Channels = *Arr;
        bShape = Arr->Num() == 3 || Arr->Num() == 4;
    }
    for (const TSharedPtr<FJsonValue>& Channel : Channels) bShape &= Channel.IsValid() && Channel->Type == EJson::Number;
    FString Word;
    if (Value->TryGetString(Word) && Word.TrimStartAndEnd().Equals(TEXT("none"), ESearchCase::IgnoreCase)) { InOut = FLinearColor(0, 0, 0, 0); return true; }
    if (bShape && ReadColorValue(Value, InOut)) return true;
    OutError = FString::Printf(TEXT("%s is not a colour: give {r, g, b, a} or [r, g, b(, a)] as numbers in 0-1, \"#rrggbb\" or \"#rrggbbaa\"."), Field);
    return false;
}
}

namespace McpTextureHandlers
{
// invert, desaturate and adjust_levels edit the texture in place.
TSharedPtr<FJsonObject> HandleTextureColorAction(const FString& SubAction, const TSharedPtr<FJsonObject>& Params)
{
    TSharedPtr<FJsonObject> Response = McpHandlerUtils::CreateResultObject();
    // Refused before the load, which rewrites a G8 source as BGRA8.
    const FString Channel = GetJsonStringField(Params, TEXT("channel"));
    const TArray<int32> Channels = ChannelOffsets(Channel);
    if (Channels.IsEmpty())
    {
        TEXTURE_ERROR_RESPONSE(ChannelRefusal(Channel));
    }
    // Points told from 0 to 255 (16 and 235) both clamped to 1: every pixel went black, was saved, and the reply said adjusted.
    const float InBlack = FMath::Clamp(static_cast<float>(GetJsonNumberField(Params, TEXT("inBlack"), 0.0)), 0.0f, 1.0f);
    const float InWhite = FMath::Clamp(static_cast<float>(GetJsonNumberField(Params, TEXT("inWhite"), 1.0)), 0.0f, 1.0f);
    if (SubAction == TEXT("adjust_levels") && InWhite <= InBlack)
    {
        TEXTURE_ERROR_RESPONSE(TEXT("inWhite must be above inBlack, both from 0 to 1 (not 0 to 255). The texture was not changed."));
    }
    FString AssetPath;
    FString Error;
    FString ErrorCode;
    UTexture2D* Texture = LoadSourceTexture(GetJsonStringField(Params, TEXT("assetPath")), TEXT("assetPath"), AssetPath, Error, /*bConvertToBGRA8=*/true, &ErrorCode);
    if (!Texture)
    {
        if (!ErrorCode.IsEmpty()) { Response->SetStringField(TEXT("errorCode"), ErrorCode); }
        TEXTURE_ERROR_RESPONSE(Error);
    }

    const int32 NumPixels = Texture->Source.GetSizeX() * Texture->Source.GetSizeY();
    uint8* MipData = Texture->Source.LockMip(0);
    if (!MipData)
    {
        TEXTURE_ERROR_RESPONSE(TEXT("Failed to lock texture mip data"));
    }

    if (SubAction == TEXT("invert"))
    {
        for (int32 i = 0; i < NumPixels; ++i)
        {
            for (const int32 c : Channels) MipData[i * 4 + c] = 255 - MipData[i * 4 + c];
        }
        Response->SetStringField(TEXT("message"), TEXT("Texture colors inverted"));
    }
    else if (SubAction == TEXT("desaturate"))
    {
        const float Amount = FMath::Clamp(static_cast<float>(GetJsonNumberField(Params, TEXT("amount"), 1.0)), 0.0f, 1.0f);
        for (int32 i = 0; i < NumPixels; ++i)
        {
            uint8* Pixel = MipData + i * 4;
            const float Gray = 0.2126f * Pixel[2] + 0.7152f * Pixel[1] + 0.0722f * Pixel[0];
            for (int32 c = 0; c < 3; ++c) Pixel[c] = static_cast<uint8>(FMath::Lerp(static_cast<float>(Pixel[c]), Gray, Amount));
        }
        Response->SetStringField(TEXT("message"), FString::Printf(TEXT("Texture desaturated (amount: %.2f)"), Amount));
    }
    else
    {
        const float InvGamma = 1.0f / FMath::Max(static_cast<float>(GetJsonNumberField(Params, TEXT("gamma"), 1.0)), 0.01f);
        const float InRange = InWhite - InBlack;
        for (int32 i = 0; i < NumPixels; ++i)
        {
            for (const int32 c : Channels)
            {
                const float Val = FMath::Clamp((MipData[i * 4 + c] / 255.0f - InBlack) / InRange, 0.0f, 1.0f);
                MipData[i * 4 + c] = static_cast<uint8>(FMath::Clamp(FMath::Pow(Val, InvGamma) * 255.0f, 0.0f, 255.0f));
            }
        }
        Response->SetStringField(TEXT("message"), TEXT("Levels adjusted"));
    }

    Texture->Source.UnlockMip(0);
    Texture->UpdateResource();
    Texture->MarkPackageDirty();
    Response->SetBoolField(TEXT("saved"), GetJsonBoolField(Params, TEXT("save"), true) && McpSafeAssetSave(Texture));
    Response->SetBoolField(TEXT("success"), true);
    Response->SetStringField(TEXT("assetPath"), AssetPath);
    return Response;
}
}
