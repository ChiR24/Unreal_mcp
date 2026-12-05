// Copyright (c) 2025 EngineWire Contributors
//
// A verified hotfix applied to this editor session as UOnlineHotfixManager applies one in the game: config keys into
// the loaded branch and every object of the changed classes reloaded (class defaults too), console variables at
// hotfix priority, table rows and curve keys edited in memory with the tables' change events. Nothing is saved: the
// session sees what players would after the hotfix arrives.

#include "LiveOps/McpHotfix.h"

#include "Curves/CurveFloat.h"
#include "DataTableUtils.h"
#include "Engine/CurveTable.h"
#include "Engine/DataTable.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"

namespace McpHotfix
{
namespace
{
void ApplyKey(const FLine& Line, const FString& File)
{
	TArray<FString> Values;
	GConfig->GetArray(*Line.Section, *Line.Key, Values, File);
	if (Line.Op.IsEmpty())
	{
		GConfig->SetString(*Line.Section, *Line.Key, *Line.Value, File);
		return;
	}
	if (Line.Op == TEXT("!"))
	{
		Values.Reset();
	}
	else if (Line.Op == TEXT("-"))
	{
		Values.Remove(Line.Value);
	}
	else if (Line.Op == TEXT(".") || !Values.Contains(Line.Value))
	{
		Values.Add(Line.Value);
	}
	GConfig->SetArray(*Line.Section, *Line.Key, Values, File);
}

bool ApplyRow(const FLine& Line)
{
	TArray<FString> Tokens;
	Line.Value.ParseIntoArray(Tokens, TEXT(";"), false);
	UObject* Asset = Tokens.Num() == 5 && Tokens[1] == TEXT("RowUpdate") ? StaticLoadObject(UObject::StaticClass(), nullptr, *Tokens[0], nullptr, LOAD_Quiet | LOAD_NoWarn) : nullptr;
	if (UDataTable* Table = Cast<UDataTable>(Asset))
	{
		const FProperty* Property = PropertyAccessUtil::FindPropertyByName(FName(*Tokens[3]), Table->GetRowStruct());
		uint8* Row = Table->FindRowUnchecked(FName(*Tokens[2]));
		if (!Property || !Row)
		{
			return false;
		}
		const FNumericProperty* Number = CastField<FNumericProperty>(Property);
		void* At = Property->ContainerPtrToValuePtr<void>(Row);
		if (Number && Number->IsInteger())
		{
			Number->SetIntPropertyValue(At, static_cast<int64>(FCString::Atoi64(*Tokens[4])));
		}
		else if (Number)
		{
			Number->SetFloatingPointPropertyValue(At, FCString::Atod(*Tokens[4]));
		}
		else if (!DataTableUtils::AssignStringToProperty(Tokens[4], Property, Row).IsEmpty())
		{
			return false;
		}
		Table->HandleDataTableChanged(FName(*Tokens[2]));
		return true;
	}
	const float Time = Asset ? FCString::Atof(*Tokens[3]) : 0.0f;
	const float Value = Asset ? FCString::Atof(*Tokens[4]) : 0.0f;
	if (UCurveTable* Curves = Cast<UCurveTable>(Asset))
	{
		FRealCurve* Curve = Curves->FindCurveUnchecked(FName(*Tokens[2]));
		if (Curve)
		{
			Curve->UpdateOrAddKey(Time, Value);
			Curves->OnCurveTableChanged().Broadcast();
		}
		return Curve != nullptr;
	}
	if (UCurveFloat* Curve = Cast<UCurveFloat>(Asset))
	{
		Curve->FloatCurve.UpdateOrAddKey(Time, Value);
		return true;
	}
	return false;
}
} // namespace

int32 Apply(const FInspection& Inspection, const TArray<FLine>& Lines)
{
	const FString File = BranchFile(Inspection.Branch);
	if (File.IsEmpty())
	{
		return 0;
	}
	int32 Applied = 0;
	TSet<UClass*> Changed;
	for (const FLine& Line : Lines)
	{
		if (Line.Section == TEXT("ConsoleVariables"))
		{
			// One held above the hotfix's priority ignores the Set, so it is not counted as applied.
			IConsoleVariable* Cvar = IConsoleManager::Get().FindConsoleVariable(*Line.Key);
			if (Cvar && !Cvar->TestFlags(ECVF_ReadOnly) && !CvarOutranked(*Cvar))
			{
				Cvar->Set(*Line.Value, CvarPriority());
				++Applied;
			}
		}
		else if (Line.Section == TEXT("AssetHotfix"))
		{
			Applied += ApplyRow(Line) ? 1 : 0;
		}
		else if (UClass* Class = Line.Section.StartsWith(TEXT("/Script/")) ? FindObject<UClass>(nullptr, *Line.Section) : nullptr)
		{
			ApplyKey(Line, File);
			Changed.Add(Class);
			++Applied;
		}
	}
	// Every object of a changed class reloads its config, its class defaults included, as the hotfix manager does.
	for (UClass* Class : Changed)
	{
		TArray<UObject*> Objects;
		GetObjectsOfClass(Class, Objects, true, RF_NoFlags);
		for (UObject* Object : Objects)
		{
			if (IsValid(Object))
			{
				Object->ReloadConfig();
			}
		}
	}
	return Applied;
}
} // namespace McpHotfix
