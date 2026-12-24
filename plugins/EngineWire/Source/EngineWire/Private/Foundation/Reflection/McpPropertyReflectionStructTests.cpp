// McpPropertyReflectionStructTests.cpp — an engine struct is read as an object of its fields, and what was read is taken back.

#include "Foundation/Reflection/McpPropertyReflection.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Blueprint.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Policies/CondensedJsonPrintPolicy.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpStructJsonTest, "EngineWire.Foundation.StructJson", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpStructJsonTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const auto Of = [](UObject* Object, const TCHAR* Name) { return Object->GetClass()->FindPropertyByName(Name); };
    const auto Read = [&](UObject* Object, const TCHAR* Name) { return McpPropertyReflection::ExportPropertyToJsonValue(Object, Of(Object, Name)); };
    const auto Text = [](const TSharedPtr<FJsonValue>& Value)
    {
        FString Out;
        const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
        FJsonSerializer::Serialize(Value.ToSharedRef(), TEXT(""), Writer);
        return Out;
    };
    UStaticMesh* const Mesh = NewObject<UStaticMesh>();
    UStaticMesh* const Other = NewObject<UStaticMesh>();
    FString Error;

    // Its bounds: places as lists, in an object, written and read again.
    const TSharedPtr<FJsonObject> Bounds = MakeShared<FJsonObject>();
    Bounds->SetArrayField(TEXT("Origin"), {MakeShared<FJsonValueNumber>(1), MakeShared<FJsonValueNumber>(2), MakeShared<FJsonValueNumber>(3)});
    Bounds->SetArrayField(TEXT("boxExtent"), {MakeShared<FJsonValueNumber>(4), MakeShared<FJsonValueNumber>(5), MakeShared<FJsonValueNumber>(6)});
    Bounds->SetNumberField(TEXT("SphereRadius"), 7);
    TestTrue(TEXT("a struct with lists for its places is taken"), McpPropertyReflection::ApplyJsonValueToAnyProperty(Mesh, Of(Mesh, TEXT("ExtendedBounds")), MakeShared<FJsonValueObject>(Bounds), Error));
    TestEqual(TEXT("and read back as an object"), Text(Read(Mesh, TEXT("ExtendedBounds"))), FString(TEXT("{\"Origin\":[1,2,3],\"BoxExtent\":[4,5,6],\"SphereRadius\":7}")));

    // A list of structs, with a reference, one that is empty, and a field of four: what is read fits another mesh as it stands.
    UMaterialInterface* const Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial"));
    Mesh->GetStaticMaterials().Add(FStaticMaterial(nullptr, TEXT("Bare")));
    Mesh->GetStaticMaterials().Add(FStaticMaterial(Material, TEXT("Hull")));
    Mesh->GetStaticMaterials()[1].UVChannelData.LocalUVDensities[2] = 8.0f;
    Other->GetStaticMaterials().Add(FStaticMaterial(Material, TEXT("Old")));
    const TSharedPtr<FJsonValue> Slots = Read(Mesh, TEXT("StaticMaterials"));
    const TSharedPtr<FJsonObject> Hull = Slots.IsValid() && Slots->Type == EJson::Array && Slots->AsArray().Num() == 2 ? Slots->AsArray()[1]->AsObject() : nullptr;
    const TSharedPtr<FJsonObject>* Channels = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Densities = nullptr;
    if (TestTrue(TEXT("each slot is an object"), Hull.IsValid() && Hull->TryGetObjectField(TEXT("UVChannelData"), Channels) && (*Channels)->TryGetArrayField(TEXT("LocalUVDensities"), Densities)))
    {
        TestEqual(TEXT("with its name"), Hull->GetStringField(TEXT("MaterialSlotName")), FString(TEXT("Hull")));
        TestEqual(TEXT("its material's path"), Hull->GetStringField(TEXT("MaterialInterface")), Material->GetPathName());
        TestTrue(TEXT("and all four of a field of four"), Densities->Num() == 4 && (*Densities)[2]->AsNumber() == 8.0 && (*Densities)[0]->AsNumber() == 0.0);
    }
    TestTrue(FString::Printf(TEXT("the list is taken by another mesh (%s)"), *Error), McpPropertyReflection::ApplyJsonValueToAnyProperty(Other, Of(Other, TEXT("StaticMaterials")), Slots, Error));
    TestEqual(TEXT("which then reads the same, the empty reference too"), Text(Read(Other, TEXT("StaticMaterials"))), Text(Slots));

    // A place far out, in full: a float holds eight units there. Four numbers are none, and leave it.
    const auto Place = [](std::initializer_list<double> Numbers)
    {
        TArray<TSharedPtr<FJsonValue>> Out;
        for (const double Number : Numbers) Out.Add(MakeShared<FJsonValueNumber>(Number));
        return TSharedPtr<FJsonValue>(MakeShared<FJsonValueArray>(Out));
    };
    FProperty* const Extension = Of(Mesh, TEXT("PositiveBoundsExtension"));
    TestTrue(TEXT("a list is a place"), McpPropertyReflection::ApplyJsonValueToAnyProperty(Mesh, Extension, Place({123456789.25, 1, 2}), Error));
    TestEqual(TEXT("kept to the quarter"), Extension->ContainerPtrToValuePtr<FVector>(Mesh)->X, 123456789.25);
    TestFalse(TEXT("four numbers are no place"), McpPropertyReflection::ApplyJsonValueToAnyProperty(Mesh, Extension, Place({4, 5, 6, 7}), Error));
    TestTrue(FString::Printf(TEXT("and leave it (%s)"), *Error), Extension->ContainerPtrToValuePtr<FVector>(Mesh)->X == 123456789.25 && Error.Contains(TEXT("three numbers")));

    // A whole number JSON cannot hold goes as text both ways; as a number it would be another one.
    FBPVariableDescription Variable, Copy;
    Variable.PropertyFlags = 9007199254740993ull;
    FProperty* const Flags = FBPVariableDescription::StaticStruct()->FindPropertyByName(TEXT("PropertyFlags"));
    const TSharedPtr<FJsonValue> Large = McpPropertyReflection::ExportPropertyToJsonValue(&Variable, Flags);
    TestEqual(TEXT("2^53 + 1 to its last digit"), Text(Large), FString(TEXT("\"9007199254740993\"")));
    TestTrue(TEXT("and back"), McpPropertyReflection::ApplyJsonValueToAnyProperty(&Copy, Flags, Large, Error) && Copy.PropertyFlags == Variable.PropertyFlags);
    TestFalse(TEXT("sent as a number it is refused"), McpPropertyReflection::ApplyJsonValueToAnyProperty(&Copy, Flags, MakeShared<FJsonValueNumber>(9007199254740993.0), Error));
    Variable.PropertyFlags = 77;
    TestEqual(TEXT("a small one is a number"), Text(McpPropertyReflection::ExportPropertyToJsonValue(&Variable, Flags)), FString(TEXT("77")));

    // One that says itself in a word of its own keeps it.
    UMaterialExpressionConstant* const Node = NewObject<UMaterialExpressionConstant>();
    Node->MaterialExpressionGuid = FGuid(1, 2, 3, 4);
    TestEqual(TEXT("an id is a word"), Text(Read(Node, TEXT("MaterialExpressionGuid"))), FString(TEXT("\"00000001000000020000000300000004\"")));
    return true;
}
#endif
