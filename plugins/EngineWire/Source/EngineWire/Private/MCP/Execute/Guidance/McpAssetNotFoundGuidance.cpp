#include "MCP/Execute/Guidance/McpAssetNotFoundGuidance.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "MCP/Execute/Guidance/McpActorNotFoundGuidance.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"

namespace McpAssetNotFoundGuidance
{
namespace
{
const TCHAR* const Prefixes[] = {TEXT("wbp"), TEXT("bp"), TEXT("sm"), TEXT("sk"), TEXT("m"), TEXT("mi"), TEXT("t"),
	TEXT("abp"), TEXT("a"), TEXT("ns"), TEXT("dt"), TEXT("e"), TEXT("s"), TEXT("ls"), TEXT("cr"), TEXT("pa")};

// Lower-case letters and digits only, with a leading type prefix ("WBP_", "SM_") dropped when one is there, and the leading
// zeros of a number: Bug1 is Bug_01.
FString Loose(const FString& In)
{
	FString Name = In;
	int32 Underscore = INDEX_NONE;
	if (Name.FindChar(TEXT('_'), Underscore) && Underscore > 0 && Underscore < Name.Len() - 1)
	{
		const FString Head = Name.Left(Underscore).ToLower();
		for (const TCHAR* Prefix : Prefixes)
		{
			if (Head == Prefix) { Name = Name.Mid(Underscore + 1); break; }
		}
	}
	FString Out;
	bool bNumber = false;
	for (int32 At = 0; At < Name.Len(); ++At)
	{
		const TCHAR C = Name[At];
		if (C == TEXT('0') && !bNumber && At + 1 < Name.Len() && FChar::IsDigit(Name[At + 1])) continue;
		bNumber = FChar::IsDigit(C);
		if (FChar::IsAlnum(C)) Out.AppendChar(FChar::ToLower(C));
	}
	return Out;
}

int32 EditDistance(const FString& A, const FString& B)
{
	TArray<int32> Row;
	Row.SetNumUninitialized(B.Len() + 1);
	for (int32 J = 0; J <= B.Len(); ++J) Row[J] = J;
	for (int32 I = 1; I <= A.Len(); ++I)
	{
		int32 Diagonal = Row[0];
		Row[0] = I;
		for (int32 J = 1; J <= B.Len(); ++J)
		{
			const int32 Above = Row[J];
			Row[J] = FMath::Min3(Row[J] + 1, Row[J - 1] + 1, Diagonal + (A[I - 1] == B[J - 1] ? 0 : 1));
			Diagonal = Above;
		}
	}
	return Row[B.Len()];
}

bool IsPathKey(const FString& Key)
{
	return Key.EndsWith(TEXT("Path"), ESearchCase::IgnoreCase) || Key.Equals(TEXT("asset"), ESearchCase::IgnoreCase);
}
} // namespace

TArray<FString> MissingPaths(const TSharedPtr<FJsonObject>& Arguments)
{
	TArray<FString> Missing;
	if (!Arguments.IsValid()) return Missing;
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	for (const auto& Field : Arguments->Values)
	{
		FString Value;
		if (!IsPathKey(McpJsonKey(Field.Key)) || !Field.Value.IsValid() || !Field.Value->TryGetString(Value)) continue;
		const FString Package = FPackageName::ObjectPathToPackageName(Value.TrimStartAndEnd());
		if (!Package.StartsWith(TEXT("/")) || Package.StartsWith(TEXT("/Script/")) || Package.StartsWith(TEXT("/Temp/")) ||
			!FPackageName::IsValidLongPackageName(Package))
		{
			continue;
		}
		// Not FindPackage: a load that failed leaves an empty package of that name in memory. The registry holds
		// assets on disk and assets made in this session but not saved yet.
		TArray<FAssetData> Held;
		Registry.GetAssetsByPackageName(FName(*Package), Held, false);
		if (Held.Num() == 0 && !FPackageName::DoesPackageExist(Package)) Missing.AddUnique(Package);
	}
	return Missing;
}

TArray<FString> NearNames(const FString& Wanted, const TArray<TPair<FString, FString>>& Names, int32 Max)
{
	const FString Want = Loose(Wanted);
	TArray<FString> Out;
	if (Want.IsEmpty()) return Out;
	TArray<TPair<int32, FString>> Scored;
	const int32 Allowed = FMath::Max(2, Want.Len() / 3);
	for (const TPair<FString, FString>& Each : Names)
	{
		const FString Have = Loose(Each.Key);
		if (Have.Len() < 3) continue;
		const bool bHolds = Have.Contains(Want) || Want.Contains(Have);
		const int32 Distance = bHolds ? FMath::Abs(Have.Len() - Want.Len()) - 1000 : EditDistance(Want, Have);
		if (bHolds || Distance <= Allowed) Scored.Emplace(Distance, Each.Value);
	}
	Scored.Sort([](const TPair<int32, FString>& L, const TPair<int32, FString>& R)
	{
		return L.Key != R.Key ? L.Key < R.Key : L.Value < R.Value;
	});
	for (int32 I = 0; I < Scored.Num() && Out.Num() < Max; ++I) Out.AddUnique(Scored[I].Value);
	return Out;
}

TArray<FString> Nearest(const FString& Wanted, int32 Max)
{
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	FARFilter Filter;
	Filter.PackagePaths.Add(FName(TEXT("/Game")));
	Filter.bRecursivePaths = true;
	TArray<FAssetData> Assets;
	Registry.GetAssets(Filter, Assets);
	TArray<TPair<FString, FString>> Names;
	for (const FAssetData& Asset : Assets)
	{
		// A path-restricted caller is told only of assets inside its prefixes: the rest are absent to it.
		if (McpCapabilityPrincipal::ActiveRequestPermitsPath(Asset.PackageName.ToString()))
		{
			Names.Emplace(Asset.AssetName.ToString(), Asset.PackageName.ToString() + TEXT(".") + Asset.AssetName.ToString());
		}
	}
	return NearNames(FPackageName::GetShortName(Wanted), Names, Max);
}

void Add(const TSharedPtr<FJsonObject>& Receipt, const TSharedPtr<FJsonObject>& Arguments)
{
	FString Code;
	if (!Receipt.IsValid() || McpReceiptSucceeded(Receipt) || !Receipt->TryGetStringField(TEXT("errorCode"), Code) ||
		!(Code.Contains(TEXT("NOT_FOUND")) || Code.Contains(TEXT("LOAD_FAILED")) || Code == TEXT("INVALID_ASSET")))
	{
		return;
	}
	const TArray<FString> Missing = MissingPaths(Arguments);
	// A native class sent where an asset is asked for (a /Script path in any path argument but one named for a class): it
	// is no asset, and the refusal said only that none was found. Told from the path's shape: nothing is looked up.
	TArray<FString> Classes;
	if (Arguments.IsValid())
	{
		for (const auto& Field : Arguments->Values)
		{
			FString Value;
			const FString Key = McpJsonKey(Field.Key);
			const bool bAsked = IsPathKey(Key) && !Key.Contains(TEXT("class")) && Field.Value.IsValid() && Field.Value->TryGetString(Value);
			Value.TrimStartAndEndInline();
			if (bAsked && Value.StartsWith(TEXT("/Script/")) && Value.Contains(TEXT("."))) Classes.AddUnique(Value);
		}
	}
	if (Missing.Num() == 0 && Classes.Num() == 0) return;
	TArray<TSharedPtr<FJsonValue>> Suggestions;
	const TArray<TSharedPtr<FJsonValue>>* Had = nullptr;
	if (Receipt->TryGetArrayField(TEXT("suggestions"), Had)) Suggestions = *Had;
	TArray<TSharedPtr<FJsonValue>> Similar;
	for (const FString& Package : Missing)
	{
		const TArray<FString> Near = Nearest(Package);
		for (const FString& Path : Near) Similar.Add(MakeShared<FJsonValueString>(Path));
		Suggestions.Add(MakeShared<FJsonValueString>(Near.Num() > 0
			? FString::Printf(TEXT("No asset is at %s; the assets with the nearest names: %s."), *Package, *FString::Join(Near, TEXT(", ")))
			: FString::Printf(TEXT("No asset is at %s, and no asset under /Game has a name near '%s'."), *Package, *FPackageName::GetShortName(Package))));
	}
	for (const FString& Class : Classes)
	{
		Suggestions.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%s names a native class, not an asset: inspect inspect_class reads a "
			"class (send it as classPath): its properties, functions and parents."), *Class)));
	}
	Receipt->SetArrayField(TEXT("suggestions"), Suggestions);
	Receipt->SetArrayField(TEXT("similarAssets"), Similar);
}

FString Hint(const FString& Code, const TSharedPtr<FJsonObject>& Arguments)
{
	const TSharedPtr<FJsonObject> Receipt = MakeShared<FJsonObject>();
	Receipt->SetStringField(TEXT("status"), TEXT("error"));
	Receipt->SetStringField(TEXT("errorCode"), Code);
	McpActorNotFoundGuidance::Add(Receipt, Arguments);
	Add(Receipt, Arguments);
	FString Text;
	const TArray<TSharedPtr<FJsonValue>>* Said = nullptr;
	if (Receipt->TryGetArrayField(TEXT("suggestions"), Said))
	{
		for (const TSharedPtr<FJsonValue>& Each : *Said) Text += TEXT(" ") + Each->AsString();
	}
	return Text;
}
} // namespace McpAssetNotFoundGuidance
