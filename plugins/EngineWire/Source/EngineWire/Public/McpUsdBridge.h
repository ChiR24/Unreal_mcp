// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"

class AActor;
class UWorld;

/** One check of a USD stage: a problem (the stage does not hold up) or a note (worth knowing), the places it names and how many. */
struct FMcpUsdFinding
{
	bool bProblem = true;
	FString Check;
	FString Text;
	TArray<FString> At;
	int32 Count = 0;
};

/** What a USD verification found, as plain data: the findings, the facts read (layers, meshes, metersPerUnit...), and on a
 *  live stage each layer's state against its file. */
struct FMcpUsdReport
{
	TArray<FMcpUsdFinding> Findings;
	TArray<TPair<FString, double>> Numbers;
	TArray<TPair<FString, FString>> Strings;
	TArray<TPair<FString, FString>> Layers;  // file, state (in_sync, unsaved_edits, stale, conflict)

	/** Adds a finding when Count (At's size when negative) is above zero. */
	void Add(bool bProblem, const TCHAR* Check, const FString& Text, const TArray<FString>& At, int32 Count = -1)
	{
		Count = Count < 0 ? At.Num() : Count;
		if (Count > 0)
		{
			Findings.Add({bProblem, Check, Text, At, Count});
		}
	}
	void Number(const TCHAR* Key, double Value) { Numbers.Emplace(Key, Value); }
	void String(const TCHAR* Key, const FString& Value) { Strings.Emplace(Key, Value); }
};

/**
 * The OpenUSD reader and USD Stage driver (EngineWireUSD), offered to the World pack, which owns the manage_asset USD
 * actions and their replies. OpenUSD's headers need RTTI and the engine's JSON types are built without it, so the module
 * that links OpenUSD hands back plain data. Registered only where that module was built with the SDK; HasStageActor says
 * whether the USD Stage actor can be reached (EngineWire's EngineWireUSDStage bridge plugin is on). Game thread only.
 */
class IMcpUsdBridge : public IModularFeature
{
public:
	static FName FeatureName() { return FName(TEXT("McpUsdBridge")); }

	static IMcpUsdBridge* Get()
	{
		IModularFeatures& Features = IModularFeatures::Get();
		return Features.IsModularFeatureAvailable(FeatureName()) ? &Features.GetModularFeature<IMcpUsdBridge>(FeatureName()) : nullptr;
	}

	virtual ~IMcpUsdBridge() = default;

	/** Every check of the USD file at Path, opened on its own; false with Error when OpenUSD cannot open it. */
	virtual bool VerifyFile(const FString& Path, FMcpUsdReport& Out, FString& Error) = 0;

	virtual bool HasStageActor() const = 0;

	/** The USD Stage actor of the editor level labelled or named Name, or null. */
	virtual AActor* FindStageActor(const FString& Name) const = 0;

	/** Every check of the actor's open stage, then the live ones: a component per mesh where its prim puts it, and each
	 *  layer against its file. */
	virtual void VerifyLive(AActor& StageActor, FMcpUsdReport& Out) = 0;

	/** Puts the USD file at Path in World on the USD Stage actor labelled Label (spawned at Location when there is none),
	 *  one undo step, and records each layer's file as the baseline; null with Error when the stage does not open. */
	virtual AActor* OpenStage(UWorld& World, const FString& Path, const FString& Label, const FVector& Location, bool& bSpawned, FString& Error) = 0;

	/** Carries edits across (Direction auto, push or pull): saves edited layers, reloads layers whose file changed. Each
	 *  list names files; Left names the layers left out of step, with their state. */
	virtual bool Sync(AActor& StageActor, const FString& Direction, TArray<FString>& Pushed, TArray<FString>& Pulled, TArray<FString>& Left, FString& Error) = 0;
};
