#include "Domains/Inspect/McpInspectShared.h"

namespace McpInspectHandlers {

namespace {
// Mirrors the editor's inheritance rule for IsBlueprintBase / BlueprintType:
// the nearest class in the chain that declares the key decides.
bool McpResolveInheritedBoolMetadata(const UClass *Class, const TCHAR *TrueKey, const TCHAR *FalseKey)
{
    for (const UClass *Current = Class; Current; Current = Current->GetSuperClass())
    {
        if (FalseKey && Current->HasMetaData(FalseKey))
        {
            return false;
        }
        if (Current->HasMetaData(TrueKey))
        {
            return Current->GetBoolMetaData(TrueKey);
        }
    }
    return false;
}
} // namespace

// inspect_class payload: identity, module/package, flags, and properties (name/type/category, and defaultValue: the
// CDO value as text). Listed: the ones the class itself declares, what it inherits counted per ancestor (a Character
// with all of it was 178 rows and 36 KB, one small-model run's largest reply); or the ones Wanted names, where an
// entry no property bears exactly lists every property whose name holds it; or every one (bInherited). At most 200.
// The default sits in its row, not in an object beside the list: the reply pager cuts rows, and what stays beside
// them is sent with every page. The row's name and defaultValue are the pair the secret mask reads.
void McpDescribeClass(UClass *Class, TSharedPtr<FJsonObject> Resp, const TArray<FString> &Wanted, bool bInherited)
{
    if (!Class || !Resp.IsValid())
    {
        return;
    }
    UClass *Super = Class->GetSuperClass();
    const FString Package = Class->GetOutermost()->GetName();
    Resp->SetStringField(TEXT("className"), Class->GetName());
    Resp->SetStringField(TEXT("classPath"), Class->GetPathName());
    Resp->SetStringField(TEXT("parentClass"), Super ? Super->GetName() : TEXT("None"));
    Resp->SetStringField(TEXT("parentClassPath"), Super ? Super->GetPathName() : TEXT(""));
    Resp->SetStringField(TEXT("package"), Package);
    Resp->SetStringField(TEXT("module"), Package.StartsWith(TEXT("/Script/")) ? Package.RightChop(8) : FString());
    Resp->SetBoolField(TEXT("isNative"), Class->HasAnyClassFlags(CLASS_Native));
    Resp->SetBoolField(TEXT("isBlueprintGenerated"), Class->ClassGeneratedBy != nullptr);
    if (Class->ClassGeneratedBy)
    {
        Resp->SetStringField(TEXT("generatedBy"), Class->ClassGeneratedBy->GetPathName());
    }
    Resp->SetStringField(TEXT("classFlags"), FString::Printf(TEXT("0x%08X"), static_cast<uint32>(Class->GetClassFlags())));
    TArray<TSharedPtr<FJsonValue>> Ancestors;
    for (const UClass *Ancestor = Super; Ancestor; Ancestor = Ancestor->GetSuperClass())
    {
        Ancestors.Add(MakeShared<FJsonValueString>(Ancestor->GetName()));
    }
    Resp->SetArrayField(TEXT("ancestors"), Ancestors);

    TSharedPtr<FJsonObject> Flags = McpHandlerUtils::CreateResultObject();
    Flags->SetBoolField(TEXT("abstract"), Class->HasAnyClassFlags(CLASS_Abstract));
    Flags->SetBoolField(TEXT("blueprintable"), McpResolveInheritedBoolMetadata(Class, TEXT("IsBlueprintBase"), nullptr));
    Flags->SetBoolField(TEXT("blueprintType"), McpResolveInheritedBoolMetadata(Class, TEXT("BlueprintType"), TEXT("NotBlueprintType")));
    Flags->SetBoolField(TEXT("deprecated"), Class->HasAnyClassFlags(CLASS_Deprecated));
    Flags->SetBoolField(TEXT("transient"), Class->HasAnyClassFlags(CLASS_Transient));
    Flags->SetBoolField(TEXT("config"), Class->HasAnyClassFlags(CLASS_Config));
    Flags->SetBoolField(TEXT("interface"), Class->HasAnyClassFlags(CLASS_Interface));
    Flags->SetBoolField(TEXT("isActor"), Class->IsChildOf(AActor::StaticClass()));
    Flags->SetBoolField(TEXT("isComponent"), Class->IsChildOf(UActorComponent::StaticClass()));
    Resp->SetObjectField(TEXT("flags"), Flags);

    constexpr int32 MaxProperties = 200;
    // Per Wanted entry: whether a property bears exactly that name (then it alone is meant), and whether any matched.
    TArray<bool> Whole;
    TArray<bool> Found;
    Whole.Init(false, Wanted.Num());
    Found.Init(false, Wanted.Num());
    for (TFieldIterator<FProperty> It(Class); It; ++It)
    {
        for (int32 Index = 0; Index < Wanted.Num(); ++Index)
        {
            Whole[Index] = Whole[Index] || It->GetName().Equals(Wanted[Index], ESearchCase::IgnoreCase);
        }
    }
    TArray<TSharedPtr<FJsonValue>> Properties;
    TMap<FString, int32> Inherited; // by declaring ancestor, nearest first
    UObject *Cdo = Class->GetDefaultObject();
    int32 Total = 0;
    int32 Listed = 0;
    for (TFieldIterator<FProperty> It(Class); It; ++It)
    {
        FProperty *Property = *It;
        if (!Property)
        {
            continue;
        }
        ++Total;
        const UClass *Owner = Property->GetOwnerClass();
        bool bList = bInherited || Owner == Class;
        for (int32 Index = 0; Index < Wanted.Num(); ++Index)
        {
            const bool bHit = !Wanted[Index].IsEmpty() &&
                              (Whole[Index] ? Property->GetName().Equals(Wanted[Index], ESearchCase::IgnoreCase)
                                            : Property->GetName().Contains(Wanted[Index], ESearchCase::IgnoreCase));
            Found[Index] = Found[Index] || bHit;
            bList = Index == 0 ? bHit : (bList || bHit);
        }
        if (!bList)
        {
            if (Wanted.Num() == 0 && Owner)
            {
                ++Inherited.FindOrAdd(Owner->GetName());
            }
            continue;
        }
        ++Listed;
        if (Properties.Num() >= MaxProperties)
        {
            continue;
        }
        TSharedPtr<FJsonObject> Entry = McpHandlerUtils::CreateResultObject();
        Entry->SetStringField(TEXT("name"), Property->GetName());
        Entry->SetStringField(TEXT("type"), McpPropertyReflection::GetPropertyTypeName(Property));
        Entry->SetStringField(TEXT("category"), Property->GetMetaData(TEXT("Category")));
        Entry->SetStringField(TEXT("declaredIn"), Owner ? Owner->GetName() : TEXT(""));
        Entry->SetBoolField(TEXT("editable"), Property->HasAnyPropertyFlags(CPF_Edit));
        Entry->SetBoolField(TEXT("blueprintVisible"), Property->HasAnyPropertyFlags(CPF_BlueprintVisible));
        Entry->SetBoolField(TEXT("deprecated"), Property->HasAnyPropertyFlags(CPF_Deprecated));
        if (Cdo && !Property->HasAnyPropertyFlags(CPF_Deprecated))
        {
            Entry->SetStringField(TEXT("defaultValue"), McpPropertyReflection::GetPropertyValueAsString(Cdo, Property));
        }
        Properties.Add(MakeShared<FJsonValueObject>(Entry));
    }
    Resp->SetArrayField(TEXT("properties"), Properties);
    Resp->SetNumberField(TEXT("propertyCount"), Total);
    Resp->SetBoolField(TEXT("propertiesTruncated"), Listed > Properties.Num());
    if (Inherited.Num() > 0)
    {
        TSharedPtr<FJsonObject> Counts = McpHandlerUtils::CreateResultObject();
        for (const TPair<FString, int32> &Ancestor : Inherited)
        {
            Counts->SetNumberField(Ancestor.Key, Ancestor.Value);
        }
        Resp->SetObjectField(TEXT("inheritedProperties"), Counts);
    }
    TArray<FString> Missing;
    for (int32 Index = 0; Index < Wanted.Num(); ++Index)
    {
        if (!Found[Index])
        {
            Missing.Add(Wanted[Index]);
        }
    }
    if (Missing.Num() > 0)
    {
        Resp->SetArrayField(TEXT("missingProperties"), McpHandlerUtils::ToJsonStringArray(Missing));
    }
    Resp->SetStringField(TEXT("defaultObjectPath"), Cdo ? Cdo->GetPathName() : TEXT(""));
    int32 FunctionCount = 0;
    for (TFieldIterator<UFunction> It(Class); It; ++It)
    {
        ++FunctionCount;
    }
    Resp->SetNumberField(TEXT("functionCount"), FunctionCount);
}

} // namespace McpInspectHandlers
