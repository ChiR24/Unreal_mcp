// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Datalog/McpRuleSets.h"

#include "EngineWireLog.h"
#include "Foundation/Datalog/McpDatalogBuiltin.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace McpRuleSets
{
namespace
{
void AddFunctors(McpDatalog::FEngine& Engine)
{
	using McpDatalog::FValue;
	for (const bool bLower : {true, false})
	{
		Engine.SetFunctor(bLower ? TEXT("lower") : TEXT("upper"), [bLower](TArrayView<const FValue> Args, FValue& Out)
		{
			if (Args.Num() != 1 || Args[0].Type != McpDatalog::EType::Symbol)
			{
				return false;
			}
			Out = FValue::Symbol(bLower ? Args[0].Text.ToLower() : Args[0].Text.ToUpper());
			return true;
		});
	}
}

FString PathOf(const FString& Name)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("EngineWire"));
	return Plugin.IsValid() ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Rules"), Name + TEXT(".dl")) : FString();
}
} // namespace

bool Load(const FString& Name, McpDatalog::FEngine& Out, FString& OutError)
{
	// Loaded engines by rule set; a failed load is not kept, so a fixed file is read again.
	static TMap<FString, McpDatalog::FEngine> Loaded;
	if (const McpDatalog::FEngine* Known = Loaded.Find(Name))
	{
		Out = *Known;
		return true;
	}
	const FString Path = PathOf(Name);
	FString Text;
	if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Text, *Path))
	{
		OutError = FString::Printf(TEXT("rule set %s not found (Resources/Rules/%s.dl)"), *Name, *Name);
		UE_LOG(LogEngineWireSubsystem, Error, TEXT("%s"), *OutError);
		return false;
	}
	McpDatalog::FEngine Engine;
	AddFunctors(Engine);
	const FString Error = Engine.LoadSouffle(Text);
	if (!Error.IsEmpty())
	{
		OutError = FString::Printf(TEXT("rule set %s: %s"), *Name, *Error);
		UE_LOG(LogEngineWireSubsystem, Error, TEXT("%s"), *OutError);
		return false;
	}
	Out = Loaded.Add(Name, MoveTemp(Engine));
	return true;
}

bool Run(const FString& Name, const McpDatalog::FFactSet& Facts, McpDatalog::FEngine& Out, FString& OutError)
{
	if (!Load(Name, Out, OutError))
	{
		return false;
	}
	FString Error;
	if (!Out.Reset(Facts, Error))
	{
		OutError = FString::Printf(TEXT("rule set %s: %s"), *Name, *Error);
		return false;
	}
	return true;
}

TArray<TArray<McpDatalog::FValue>> Sorted(const McpDatalog::FEngine& Engine, const FString& Relation)
{
	using McpDatalog::FValue;
	TArray<TArray<FValue>> Rows = Engine.Rows(Relation);
	Rows.Sort([](const TArray<FValue>& A, const TArray<FValue>& B)
	{
		for (int32 Col = 0; Col < FMath::Min(A.Num(), B.Num()); ++Col)
		{
			const int32 C = McpDatalog::Builtin::Compare(A[Col], B[Col]);
			if (C != 0)
			{
				return C < 0;
			}
		}
		return A.Num() < B.Num();
	});
	return Rows;
}

int64 FirstNumber(const McpDatalog::FEngine& Engine, const FString& Relation, int64 Default)
{
	const TArray<TArray<McpDatalog::FValue>> Rows = Sorted(Engine, Relation);
	return Rows.Num() > 0 && Rows[0].Num() > 0 && Rows[0][0].Type == McpDatalog::EType::Number ? Rows[0][0].Int : Default;
}
} // namespace McpRuleSets
