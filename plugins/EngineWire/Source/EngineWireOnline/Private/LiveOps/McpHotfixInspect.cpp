// Copyright (c) 2025 EngineWire Contributors
//
// A hotfix ini read line by line and each line checked as the hotfix manager would apply it: config sections against
// their class (a config class of this branch, a config property, a value its type imports), [ConsoleVariables]
// against the console variables (present, not read-only, not held above hotfix priority), [AssetHotfix] against the
// tables and curves it edits (as UOnlineHotfixManager::HotfixRowUpdate finds rows and columns and takes values).

#include "LiveOps/McpHotfix.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Algo/Find.h"
#include "Curves/CurveFloat.h"
#include "Curves/CurveLinearColor.h"
#include "Curves/CurveVector.h"
#include "DataTableUtils.h"
#include "Dom/JsonObject.h"
#include "Engine/CurveTable.h"
#include "Engine/DataTable.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/UnrealType.h"

namespace McpHotfix
{
namespace
{
void Add(FInspection& Out, const TCHAR* Check, const FLine& Line, const FString& Detail = FString())
{
	Out.Findings.Add({Check, FString::Printf(TEXT("line %d [%s] %s%s"), Line.Number, *Line.Section, *Line.Key, Detail.IsEmpty() ? TEXT("") : *(TEXT(": ") + Detail))});
}

// Whether Value imports into Property, as config and the data table hotfix take text (DataTableUtils), on a scratch value.
FString ImportError(const FProperty& Property, const FString& Value, const void* Initial = nullptr)
{
	TArray<uint8, TAlignedHeapAllocator<16>> Scratch;
	Scratch.SetNumZeroed(Property.GetSize());
	Property.InitializeValue(Scratch.GetData());
	if (Initial)
	{
		Property.CopyCompleteValue(Scratch.GetData(), Initial);
	}
	const FString Error = DataTableUtils::AssignStringToPropertyDirect(Value, &Property, Scratch.GetData());
	Property.DestroyValue(Scratch.GetData());
	return Error;
}

void InspectSetting(const FLine& Line, const UClass* Class, FInspection& Out)
{
	++Out.Settings;
	const FProperty* Property = FindFProperty<FProperty>(Class, *Line.Key);
	if (!Property)
	{
		return Add(Out, TEXT("unknown_property"), Line);
	}
	if (!Property->HasAnyPropertyFlags(CPF_Config))
	{
		return Add(Out, TEXT("not_config_property"), Line);
	}
	const FArrayProperty* Array = CastField<FArrayProperty>(Property);
	const FProperty* Taking = Array && !Line.Op.IsEmpty() ? Array->Inner : Property;
	const FString Error = Line.Op == TEXT("!") ? FString() : ImportError(*Taking, Line.Value);
	if (!Error.IsEmpty())
	{
		Add(Out, TEXT("bad_value"), Line, Error);
	}
}

void InspectCvar(const FLine& Line, FInspection& Out)
{
	++Out.Cvars;
	const IConsoleVariable* Cvar = IConsoleManager::Get().FindConsoleVariable(*Line.Key);
	if (!Cvar)
	{
		return Add(Out, TEXT("unknown_cvar"), Line);
	}
	if (Cvar->TestFlags(ECVF_ReadOnly))
	{
		return Add(Out, TEXT("cvar_read_only"), Line);
	}
	// Judged at the priority the apply uses (hotfix, or code on engines without one); it was judged only where the
	// engine has a hotfix priority.
	if (CvarOutranked(*Cvar))
	{
		const uint32 Held = static_cast<uint32>(Cvar->GetFlags()) & ECVF_SetByMask;
		Add(Out, TEXT("cvar_outranked"), Line, FString::Printf(TEXT("held by %s"), McpConsoleVariableSetByName(static_cast<EConsoleVariableFlags>(Held))));
	}
}

void InspectRowUpdate(const FLine& Line, UObject* Asset, const TArray<FString>& Tokens, FInspection& Out)
{
	const FString& Row = Tokens[2];
	const FString& Column = Tokens[3];
	const FString& Value = Tokens[4];
	if (Row.IsEmpty() || Column.IsEmpty() || Value.IsEmpty())
	{
		return Add(Out, TEXT("bad_line"), Line, TEXT("an empty row, column or value"));
	}
	if (const UDataTable* Table = Cast<UDataTable>(Asset))
	{
		const FProperty* Property = PropertyAccessUtil::FindPropertyByName(FName(*Column), Table->GetRowStruct());
		const uint8* RowData = Table->FindRowUnchecked(FName(*Row));
		if (!Property)
		{
			return Add(Out, TEXT("column_not_found"), Line, Column);
		}
		if (!RowData)
		{
			return Add(Out, TEXT("row_not_found"), Line, Row);
		}
		// An integer column takes a whole number only: the apply reads it with Atoi64, which cut 1.5 to 1.
		const FNumericProperty* Number = CastField<FNumericProperty>(Property);
		const FString Error = !Number ? ImportError(*Property, Value, Property->ContainerPtrToValuePtr<void>(RowData))
			: !Value.IsNumeric() ? TEXT("not a number")
			: Number->IsInteger() && Value.Contains(TEXT(".")) ? TEXT("not a whole number (the column is an integer)")
			: FString();
		if (!Error.IsEmpty())
		{
			Add(Out, TEXT("bad_value"), Line, Error);
		}
		return;
	}
	if (!Column.IsNumeric())
	{
		return Add(Out, TEXT("bad_value"), Line, TEXT("a curve column is a key time"));
	}
	if (const UCurveTable* Curves = Cast<UCurveTable>(Asset); Curves && !Curves->FindCurveUnchecked(FName(*Row)))
	{
		return Add(Out, TEXT("row_not_found"), Line, Row);
	}
	if (!Value.IsNumeric())
	{
		Add(Out, TEXT("bad_value"), Line, TEXT("not a number"));
	}
}

void InspectAsset(const FLine& Line, FInspection& Out)
{
	++Out.Rows;
	UClass* const Classes[] = {UDataTable::StaticClass(), UCurveTable::StaticClass(), UCurveFloat::StaticClass(), UCurveVector::StaticClass(), UCurveLinearColor::StaticClass()};
	UClass* const* Class = Algo::FindByPredicate(Classes, [&Line](const UClass* Each) { return Each->GetName() == Line.Key; });
	TArray<FString> Tokens;
	// Empty parts kept, so an empty row, column or value is named as that, not as a wrong part count.
	Line.Value.ParseIntoArray(Tokens, TEXT(";"), false);
	const FString Type = Tokens.Num() > 1 ? Tokens[1] : FString();
	const bool bShape = (Type == TEXT("RowUpdate") && Tokens.Num() == 5) || ((Type == TEXT("AddRow") || Type == TEXT("TableUpdate") || Type == TEXT("CurveUpdate")) && Tokens.Num() == 3);
	if (!Class || !bShape)
	{
		return Add(Out, TEXT("bad_line"), Line, !Class ? TEXT("not a table or curve type") : TEXT("RowUpdate takes 5 ;-separated parts, AddRow, TableUpdate and CurveUpdate 3"));
	}
	// A missing asset is this line's finding (asset_not_found), so the load does not also log the engine's warning.
	UObject* Asset = FPackageName::IsValidLongPackageName(Tokens[0], true) ? StaticLoadObject(*Class, nullptr, *Tokens[0], nullptr, LOAD_Quiet | LOAD_NoWarn) : nullptr;
	if (!Asset)
	{
		return Add(Out, TEXT("asset_not_found"), Line, Tokens[0]);
	}
	if (Type == TEXT("RowUpdate"))
	{
		return InspectRowUpdate(Line, Asset, Tokens, Out);
	}
	FString Data = Tokens[2].TrimStartAndEnd();
	Data.RemoveFromStart(TEXT("\""));
	Data.RemoveFromEnd(TEXT("\""));
	TSharedPtr<FJsonValue> Json;
	if ((Data.StartsWith(TEXT("{")) || Data.StartsWith(TEXT("[")) || Type == TEXT("AddRow")) && !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Data), Json))
	{
		Add(Out, TEXT("bad_value"), Line, TEXT("not JSON"));
	}
}
} // namespace

FInspection Inspect(const FString& FileName, const TArray<FLine>& Lines)
{
	FInspection Out;
	Out.File = FileName;
	Out.Branch = BranchName(FileName);
	Out.bKnownBranch = !BranchFile(Out.Branch).IsEmpty();
	TSet<FString> Noted;
	for (const FLine& Line : Lines)
	{
		if (Line.Section == TEXT("ConsoleVariables"))
		{
			InspectCvar(Line, Out);
		}
		else if (Line.Section == TEXT("AssetHotfix"))
		{
			if (Out.Branch == TEXT("Game"))
			{
				InspectAsset(Line, Out);
			}
			else
			{
				Add(Out, TEXT("asset_hotfix_not_game"), Line);
			}
		}
		else if (Line.Section.StartsWith(TEXT("/Script/")) && !Line.Section.Contains(TEXT(" ")))
		{
			const UClass* Class = FindObject<UClass>(nullptr, *Line.Section);
			if (!Class || !Class->HasAnyClassFlags(CLASS_Config) || Class->ClassConfigName.ToString() != Out.Branch)
			{
				if (!Noted.Contains(Line.Section))
				{
					Add(Out, !Class ? TEXT("unknown_class") : !Class->HasAnyClassFlags(CLASS_Config) ? TEXT("not_config_class") : TEXT("wrong_file"), Line,
						Class && Class->HasAnyClassFlags(CLASS_Config) ? FString::Printf(TEXT("read from %s"), *Class->ClassConfigName.ToString()) : FString());
					Noted.Add(Line.Section);
				}
				continue;
			}
			InspectSetting(Line, Class, Out);
		}
		else if (!Noted.Contains(Line.Section))
		{
			Add(Out, Line.Section.Contains(TEXT(" ")) ? TEXT("per_object_config") : TEXT("unchecked_section"), Line);
			Noted.Add(Line.Section);
		}
	}
	return Out;
}
} // namespace McpHotfix
