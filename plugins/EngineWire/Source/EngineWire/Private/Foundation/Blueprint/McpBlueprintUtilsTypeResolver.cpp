#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineUtils.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Components/ActorComponent.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/AssetRegistryHelpers.h"
#include "EditorAssetLibrary.h"
#include "EdGraphSchema_K2.h"


namespace McpBlueprintUtils
{

bool ResolveBaseType(
    const FString& Token,
    FEdGraphPinType& OutPin,
    const FName& InSelfStructPath,
    FString& OutError);

static FTypeResolutionResult ResolvePinTypeRecursive(
    const FString& TypeSpec,
    const FName& InSelfStructPath,
    bool bInContainer = false)
{
    FTypeResolutionResult Result;
    FString Clean = TypeSpec;
    Clean.TrimStartAndEndInline();
    Clean.RemoveFromEnd(TEXT("*"));
    // Float[] and TArray<Float> are other languages' words for Array<Float>.
    if (Clean.RemoveFromEnd(TEXT("[]")))
    {
        Clean = FString::Printf(TEXT("Array<%s>"), *Clean);
    }
    for (const TCHAR* Cpp : {TEXT("TArray<"), TEXT("TSet<"), TEXT("TMap<")})
    {
        Clean.RightChopInline(Clean.StartsWith(Cpp) ? 1 : 0);
    }
    if (Clean.IsEmpty())
    {
        Result.OutError = TEXT("Empty type specification");
        return Result;
    }

    const FString Lower = Clean.ToLower();

    // A pin holds one container of plain values (FEdGraphPinType has one ContainerType): Array<Array<int>> came out as
    // Array<int>, and a type nested thousands deep recursed once a level, copying the rest of the text each time.
    for (const TCHAR* Prefix : {TEXT("array:"), TEXT("set:"), TEXT("map:"), TEXT("array<"), TEXT("set<"), TEXT("map<")})
    {
        if (bInContainer && Lower.StartsWith(Prefix))
        {
            Result.OutError = FString::Printf(TEXT("'%s' is a container inside a container, which no Blueprint pin holds"), *Clean);
            return Result;
        }
    }

    if (Lower.StartsWith(TEXT("array:")))
    {
        FTypeResolutionResult Inner = ResolvePinTypeRecursive(Clean.Mid(6), InSelfStructPath, true);
        if (!Inner.bSuccess) { Result.OutError = Inner.OutError; return Result; }
        Inner.PinType.ContainerType = EPinContainerType::Array;
        Result.bSuccess = true; Result.PinType = Inner.PinType;
        return Result;
    }
    if (Lower.StartsWith(TEXT("set:")))
    {
        FTypeResolutionResult Inner = ResolvePinTypeRecursive(Clean.Mid(4), InSelfStructPath, true);
        if (!Inner.bSuccess) { Result.OutError = Inner.OutError; return Result; }
        Inner.PinType.ContainerType = EPinContainerType::Set;
        Result.bSuccess = true; Result.PinType = Inner.PinType;
        return Result;
    }
    if (Lower.StartsWith(TEXT("map:")))
    {
        FString MapInner = Clean.Mid(4);
        FString KeyStr, ValueStr;
        bool bHasComma = false;
        {
            int32 Depth = 0;
            for (int32 i = 0; i < MapInner.Len(); ++i)
            {
                TCHAR Ch = MapInner[i];
                if (Ch == TEXT('<')) { ++Depth; }
                else if (Ch == TEXT('>')) { --Depth; }
                else if (Ch == TEXT(',') && Depth == 0)
                {
                    KeyStr = MapInner.Left(i);
                    ValueStr = MapInner.Mid(i + 1);
                    bHasComma = true;
                    break;
                }
            }
        }
        if (!bHasComma)
        {
            // No key/value comma: treat the single token as the map VALUE and
            // default the KEY to Int. This keeps round-trips forgiving for the
            // common single-type Map shorthand (e.g. "Map:Float" => Map<Int,Float>).
            KeyStr = TEXT("Int");
            ValueStr = MapInner;
        }
        KeyStr.TrimStartAndEndInline();
        ValueStr.TrimStartAndEndInline();
        if (KeyStr.IsEmpty() || ValueStr.IsEmpty())
        {
            Result.OutError = FString::Printf(
                TEXT("Map type '%s' has an empty key or value half"), *Clean);
            return Result;
        }

        FTypeResolutionResult KeyPin = ResolvePinTypeRecursive(KeyStr, InSelfStructPath, true);
        if (!KeyPin.bSuccess) { Result.OutError = KeyPin.OutError; return Result; }
        FTypeResolutionResult ValuePin = ResolvePinTypeRecursive(ValueStr, InSelfStructPath, true);
        if (!ValuePin.bSuccess) { Result.OutError = ValuePin.OutError; return Result; }

        const FName KC = KeyPin.PinType.PinCategory;
        const bool bValidKey = (KC == UEdGraphSchema_K2::PC_Byte ||
                                KC == UEdGraphSchema_K2::PC_Int ||
                                KC == UEdGraphSchema_K2::PC_Int64 ||
                                KC == UEdGraphSchema_K2::PC_Name ||
                                KC == UEdGraphSchema_K2::PC_String ||
                                KC == UEdGraphSchema_K2::PC_Enum);
        if (!bValidKey)
        {
            Result.OutError = FString::Printf(
                TEXT("Unsupported map key type '%s' in '%s' (only Byte, Int, Int64, Name, String and Enum are valid map keys)"),
                *KeyStr, *Clean);
            return Result;
        }

        FEdGraphPinType MapPin;
        MapPin.PinCategory = KeyPin.PinType.PinCategory;
        MapPin.PinSubCategory = KeyPin.PinType.PinSubCategory;
        MapPin.PinSubCategoryObject = KeyPin.PinType.PinSubCategoryObject;
        MapPin.PinValueType.TerminalCategory = ValuePin.PinType.PinCategory;
        MapPin.PinValueType.TerminalSubCategory = ValuePin.PinType.PinSubCategory;
        MapPin.PinValueType.TerminalSubCategoryObject = ValuePin.PinType.PinSubCategoryObject;
        MapPin.ContainerType = EPinContainerType::Map;
        Result.bSuccess = true;
        Result.PinType = MapPin;
        return Result;
    }

    if (Lower.StartsWith(TEXT("array<")) && Clean.EndsWith(TEXT(">")))
    {
        return ResolvePinTypeRecursive(
            FString(TEXT("Array:")) + Clean.Mid(6, Clean.Len() - 7), InSelfStructPath, bInContainer);
    }
    if (Lower.StartsWith(TEXT("set<")) && Clean.EndsWith(TEXT(">")))
    {
        return ResolvePinTypeRecursive(
            FString(TEXT("Set:")) + Clean.Mid(4, Clean.Len() - 5), InSelfStructPath, bInContainer);
    }
    if (Lower.StartsWith(TEXT("map<")) && Clean.EndsWith(TEXT(">")))
    {
        FString Inner = Clean.Mid(4, Clean.Len() - 5);
        return ResolvePinTypeRecursive(
            FString(TEXT("Map:")) + Inner, InSelfStructPath, bInContainer);
    }

    if (!ResolveBaseType(Clean, Result.PinType, InSelfStructPath, Result.OutError))
    {
        Result.PinType = FEdGraphPinType();
    }
    else
    {
        Result.bSuccess = true;
    }
    return Result;
}

FTypeResolutionResult ResolvePinType(
    const FString& TypeSpec,
    const FName& InSelfStructPath)
{
    return ResolvePinTypeRecursive(TypeSpec, InSelfStructPath);
}

FEdGraphPinType MakePinType(const FString& InType)
{
    FTypeResolutionResult Result = ResolvePinType(InType);
    if (!Result.bSuccess)
    {
        UE_LOG(LogEngineWireSubsystem, Warning, TEXT("McpBlueprintUtils::MakePinType: %s"), *Result.OutError);
        FEdGraphPinType Wildcard;
        Wildcard.PinCategory = UEdGraphSchema_K2::PC_Wildcard;
        return Wildcard;
    }
    return Result.PinType;
}

FString DescribeInvalidParam(const TArray<TSharedPtr<FJsonValue>>& Params, const TCHAR* Field)
{
    for (int32 Index = 0; Index < Params.Num(); ++Index)
    {
        const TSharedPtr<FJsonObject>* Param = nullptr;
        FString Name;
        FString Type;
        if (Params[Index].IsValid() && Params[Index]->TryGetObject(Param) && Param)
        {
            (*Param)->TryGetStringField(TEXT("name"), Name);
            (*Param)->TryGetStringField(TEXT("type"), Type);
        }
        if (Name.TrimStartAndEnd().IsEmpty())
        {
            return FString::Printf(TEXT("%s[%d] has no name: each entry is {name, type}."), Field, Index);
        }
        const FTypeResolutionResult Resolved = ResolvePinType(Type);
        if (!Resolved.bSuccess)
        {
            return FString::Printf(TEXT("%s[%d] has type '%s', which no pin takes (%s). Types: bool, byte, int, int64, "
                                        "float, double, string, name, text, vector, vector2d, rotator, transform, color, "
                                        "linearcolor, object, class, a class, struct or enum name, Object:/Script/Engine.Actor, "
                                        "Struct:<path> or Enum:<path>, and Array<T>, Set<T> or Map<Key,Value>."),
                                   Field, Index, *Type, *Resolved.OutError);
        }
    }
    return FString();
}

FString DescribePinType(const FEdGraphPinType& PinType)
{
    FString BaseType = PinType.PinCategory.ToString();

    if (PinType.PinSubCategoryObject.IsValid())
    {
        if (const UObject* SubObj = PinType.PinSubCategoryObject.Get())
        {
            BaseType = SubObj->GetName();
        }
    }
    else if (PinType.PinSubCategory != NAME_None)
    {
        BaseType = PinType.PinSubCategory.ToString();
    }

    FString ContainerWrappedType = BaseType;
    switch (PinType.ContainerType)
    {
    case EPinContainerType::Array:
        ContainerWrappedType = FString::Printf(TEXT("Array<%s>"), *BaseType);
        break;
    case EPinContainerType::Set:
        ContainerWrappedType = FString::Printf(TEXT("Set<%s>"), *BaseType);
        break;
    case EPinContainerType::Map:
    {
        FString ValueType = PinType.PinValueType.TerminalCategory.ToString();
        if (PinType.PinValueType.TerminalSubCategoryObject.IsValid())
        {
            if (const UObject* ValueObj = PinType.PinValueType.TerminalSubCategoryObject.Get())
            {
                ValueType = ValueObj->GetName();
            }
        }
        else if (PinType.PinValueType.TerminalSubCategory != NAME_None)
        {
            ValueType = PinType.PinValueType.TerminalSubCategory.ToString();
        }
        ContainerWrappedType = FString::Printf(TEXT("Map<%s,%s>"), *BaseType, *ValueType);
        break;
    }
    default:
        break;
    }

    return ContainerWrappedType;
}

}

