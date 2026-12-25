// McpDailyDataTests.cpp — the calls that keep a project's data (structs, tables, keys, sound classes, foliage types), sent as a
// client sends them: a value that does not fit is refused, and a reply says only what is so.

#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EditorAssetLibrary.h"
#include "FoliageType_InstancedStaticMesh.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Sound/SoundClass.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyStructsTest, "EngineWire.Daily.Structs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyKeysTest, "EngineWire.Daily.Keys", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailySavedTest, "EngineWire.Daily.Saved", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyOtherKindTest, "EngineWire.Daily.OtherKind", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyDataFileTest, "EngineWire.Daily.DataFile", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDailyStructsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    // T has S's members in another order, U another class in its map.
    const FString Read = Daily.Run(TEXT(R"ew(
(struct.edit_struct :edit "create_struct" :name "S_DAILY" :path "/Game/DAILY" :members (list
  (obj :memberName "Damage" :memberType "Float" :defaultValue "2.5") (obj :memberName "Kind" :memberType "Name") (obj :memberName "Parts" :memberType "Map<Name,Object:/Script/Engine.StaticMesh>")))
(struct.edit_struct :edit "create_struct" :name "T_DAILY" :path "/Game/DAILY" :members (list
  (obj :memberName "Kind" :memberType "Name") (obj :memberName "Damage" :memberType "Float" :defaultValue "2.5") (obj :memberName "Parts" :memberType "Map<Name,Object:/Script/Engine.StaticMesh>")))
(struct.edit_struct :edit "create_struct" :name "U_DAILY" :path "/Game/DAILY" :members (list
  (obj :memberName "Damage" :memberType "Float" :defaultValue "2.5") (obj :memberName "Kind" :memberType "Name") (obj :memberName "Parts" :memberType "Map<Name,Object:/Script/Engine.Texture2D>")))
(let turned (struct.get_struct :info "compare" :structPath "/Game/DAILY/S_DAILY" :otherStructPath "/Game/DAILY/T_DAILY"))
(let other (struct.get_struct :info "compare" :structPath "/Game/DAILY/S_DAILY" :otherStructPath "/Game/DAILY/U_DAILY"))
(return (list (len turned.diff) turned.diff.0.type (len other.diff) other.diff.0.field))
)ew"), {TEXT("struct.edit_struct")});
    if (Daily.bOff)
    {
        return true;
    }
    TestEqual(TEXT("another order is one difference, another class in a map one"), Read, FString(TEXT("1 order_mismatch 1 Parts")));
    const FString Refused = Daily.Run(TEXT(R"ew(
(let added (try (struct.edit_struct :edit "add_struct_member" :structPath "/Game/DAILY/S_DAILY" :memberName "Speed" :memberType "Float" :defaultValue "fast") "refused"))
(let now (struct.get_struct :info "members" :structPath "/Game/DAILY/S_DAILY"))
(datatable.edit_data_table :edit "create" :name "DT_DAILY" :path "/Game/DAILY" :rowStructPath "/Game/DAILY/S_DAILY")
(let in (datatable.edit_data_table :edit "import_rows" :dataTablePath "/Game/DAILY/DT_DAILY" :rows (list
  (obj :rowName "Axe" :rowData (obj :Damage 3)) (obj :rowName "axe" :rowData (obj :Damage 9)) (obj :rowName "Bow" :rowData (obj :Damage 4)))))
(let axe (datatable.inspect_data_table :info "row" :dataTablePath "/Game/DAILY/DT_DAILY" :rowName "Axe"))
(return (list added (len now.members) in.imported in.skipped axe.rowData.Damage))
)ew"), {TEXT("struct.edit_struct"), TEXT("datatable.edit_data_table")});
    TestEqual(TEXT("a default that is no number adds no member; of a row named twice the first counts"), Refused, FString(TEXT("refused 3 2 1 3")));
    return true;
}

// A key replaced by another takes the whole mapping along, what a player may set of it too.
bool FMcpDailyKeysTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"ew(
(manage_networking.configure_input :setting "create_action" :name "IA_DAILY" :path "/Game/DAILY" :valueType "Axis2D")
(manage_networking.configure_input :setting "create_mapping_context" :name "IMC_DAILY" :path "/Game/DAILY")
(manage_networking.configure_input :setting "add_mapping" :contextPath "/Game/DAILY/IMC_DAILY" :actionPath "/Game/DAILY/IA_DAILY" :key "W" :modifierType "SwizzleAxis")
)ew"));
    UInputMappingContext* Context = Daily.Asset<UInputMappingContext>(TEXT("IMC_"));
    if (Daily.bOff || !TestTrue(TEXT("a mapping context with a key"), Context && Context->GetMappings().Num() == 1))
    {
        return Daily.bOff;
    }
    // Set by reflection: engines before 5.3 have no such settings.
    const FObjectPropertyBase* Settings = FindFProperty<FObjectPropertyBase>(FEnhancedActionKeyMapping::StaticStruct(), TEXT("PlayerMappableKeySettings"));
    UObject* Own = Settings ? NewObject<UObject>(Context, Settings->PropertyClass) : nullptr;
    if (Own)
    {
        Settings->SetObjectPropertyValue_InContainer(const_cast<FEnhancedActionKeyMapping*>(&Context->GetMappings()[0]), Own);
    }
    Daily.Run(TEXT(R"((manage_networking.configure_input :setting "add_mapping" :contextPath "/Game/DAILY/IMC_DAILY" :actionPath "/Game/DAILY/IA_DAILY" :key "Up" :replaceKey "W"))"));
    if (TestEqual(TEXT("one mapping still"), Context->GetMappings().Num(), 1))
    {
        const FEnhancedActionKeyMapping& Now = Context->GetMappings()[0];
        TestTrue(TEXT("on the new key, its modifier with it"), Now.Key == EKeys::Up && Now.Modifiers.Num() == 1);
        TestTrue(TEXT("and what the player may set of it"), !Own || Settings->GetObjectPropertyValue_InContainer(&Now) == Own);
    }
    return true;
}

// saved is true of an asset that was saved, and only then; a foliage type changed in one bound keeps the other.
bool FMcpDailySavedTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"ew(
(let made (manage_audio.create_audio_asset :kind "sound_class" :name "SCL_DAILY" :path "/Game/DAILY" :save false))
(let kept (manage_audio.configure_sound_class :setting "properties" :assetPath "/Game/DAILY/SCL_DAILY" :volume 0.5 :save true))
(let open (manage_audio.configure_sound_class :setting "properties" :assetPath "/Game/DAILY/SCL_DAILY" :volume 0.4 :save false))
(let mix (manage_audio.create_audio_asset :kind "sound_mix" :name "SMX_DAILY" :path "/Game/DAILY" :save false))
(let turned (manage_audio.configure_sound_class :setting "mix_modifier" :assetPath "/Game/DAILY/SMX_DAILY" :soundClassPath "/Game/DAILY/SCL_DAILY" :volumeAdjuster 0.5 :save false))
(return (map r (list made kept open mix turned) (if r.saved 1 0)))
)ew"));
    if (Daily.bOff)
    {
        return true;
    }
    TestEqual(TEXT("made and left open, saved, changed and left open; a mix the same"), Read, FString(TEXT("0 1 0 0 0")));
    const FString Bushes = Daily.Run(TEXT(R"ew(
(build_environment.create_foliage_type :kind "type" :name "FT_DAILY" :path "/Game/DAILY" :meshPath "/Engine/BasicShapes/Cube.Cube" :minScale 0.5 :maxScale 2)
(build_environment.create_foliage_type :kind "type" :name "FT_DAILY" :path "/Game/DAILY" :meshPath "/Engine/BasicShapes/Cube.Cube" :minScale 1.5)
(let none (try (build_environment.paint_foliage_instances :foliageTypePath "/Game/DAILY/FT_DAILY" :position (obj :x 0 :y 0 :z 0) :radius 200 :density 0) "refused"))
(return (list none))
)ew"));
    const UFoliageType* Type = Daily.Asset<UFoliageType>(TEXT("FT_"));
    TestTrue(TEXT("a foliage type given a new least size keeps its largest"), Type && Type->ScaleX.Min == 1.5f && Type->ScaleX.Max == 2.0f);
    TestEqual(TEXT("a density of 0 paints nothing and says so"), Bushes, FString(TEXT("refused")));
    Daily.bStops = true;
    TestTrue(TEXT("a step that names no asset is told the nearest, as a direct call is"),
             Daily.Run(TEXT(R"((inspect.inspect_object :objectPath "/Game/DAILY/Types/FT_DAILY"))")).Contains(TEXT("nearest names: /Game/") + Daily.Name + TEXT("/FT_")));
    return true;
}

// What reads or writes one kind of asset refuses another: a sound class was "read" as gameplay ability info, and took a sequence's tags.
bool FMcpDailyOtherKindTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"ew(
(manage_audio.create_audio_asset :kind "sound_class" :name "SCL_DAILY" :path "/Game/DAILY")
(let info (try (manage_gas.get_gas_info :assetPath "/Game/DAILY/SCL_DAILY") "refused"))
(let tags (try (sequence.set_metadata :path "/Game/DAILY/SCL_DAILY" :metadata (obj :Owner "me")) "refused"))
(return (list info tags))
)ew"));
    USoundClass* Class = Daily.Asset<USoundClass>(TEXT("SCL_"));
    if (Daily.bOff || !TestNotNull(TEXT("a sound class"), Class))
    {
        return Daily.bOff;
    }
    TestEqual(TEXT("neither is answered as done"), Read, FString(TEXT("refused refused")));
    TestTrue(TEXT("and nothing was written into it"), UEditorAssetLibrary::GetMetadataTag(Class, TEXT("Owner")).IsEmpty());
    return true;
}

// Rows a caller keeps in a file go into a script with their numbers; a credential among them is masked as in any reply, and what
// is no JSON, nests past any use or lies in another folder is refused.
bool FMcpDailyDataFileTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Base = FPaths::ProjectSavedDir() / TEXT("Imports") / Daily.Name;
    const TPair<const TCHAR*, FString> Files[] = {
        {TEXT(".json"), TEXT(R"js({"rows": [{"name": "Rust [\"old\"]", "rough": 0.6, "tint": [1, 0.5, 0]}, {"name": "Moss", "rough": 0.9}], "apiKey": "abc-123-def-456"})js")},
        {TEXT("_bad.json"), TEXT("rows: 3")},
        {TEXT("_deep.json"), FString::ChrN(5000, TEXT('[')) + FString::ChrN(5000, TEXT(']'))}};
    ON_SCOPE_EXIT
    {
        for (const auto& File : Files) IFileManager::Get().Delete(*(Base + File.Key), false, true, true);
    };
    for (const auto& File : Files)
    {
        if (!TestTrue(TEXT("a file to read"), FFileHelper::SaveStringToFile(File.Value, *(Base + File.Key)))) return false;
    }
    const FString Read = Daily.Run(TEXT(R"ew(
(let file (system_control.read_output_file :path "Saved/Imports/DAILY.json" :asJson true))
(let rough (map row file.data.rows row.rough))
(let refused (map path (list "Saved/Imports/DAILY_bad.json" "Saved/Imports/DAILY_deep.json" "Config/DefaultEngine.ini" "Saved/Imports/../MCP/capability-token")
  (try (system_control.read_output_file :path path :asJson true).kind "no")))
(return (list file.kind (len file.data.rows) (+ (nth rough 0) (nth rough 1)) file.data.rows.0.name file.data.rows.0.tint.1 file.data.apiKey (nth refused 0) (nth refused 1) (nth refused 2) (nth refused 3)))
)ew"));
    if (!Daily.bOff)
    {
        TestEqual(TEXT("two rows with their numbers, the key masked, four refusals"), Read, FString(TEXT("json 2 1.5 Rust [\"old\"] 0.5 [REDACTED] no no no no")));
    }
    return true;
}
#endif
