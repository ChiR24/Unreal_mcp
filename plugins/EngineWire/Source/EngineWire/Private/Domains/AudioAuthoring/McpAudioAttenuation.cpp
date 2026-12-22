#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/AudioAuthoring/McpAudioAuthoringPrivate.h"

namespace McpAudioAuthoring
{
TSharedPtr<FJsonObject> HandleAttenuationActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response)
{
	if (SubAction == TEXT("create_attenuation_settings"))
	{
		FString Name = GetJsonStringField(Params, TEXT("name"), TEXT(""));
		FString Path = NormalizeAudioPath(GetJsonStringField(Params, TEXT("path"), TEXT("/Game/Audio/Attenuation")), false);
		bool bSave = GetJsonBoolField(Params, TEXT("save"), true);

		if (Name.IsEmpty())
		{
			return McpHandlerUtils::BuildErrorResponse(TEXT("MISSING_NAME"), TEXT("Name is required"));
		}

		FString PackagePath = Path / Name;
		FString CreateError, CreateCode;
		UPackage* Package = McpCreatePackageForNewAsset(PackagePath, CreateError, CreateCode);
		if (!Package)
		{
			return McpHandlerUtils::BuildErrorResponse(CreateCode, CreateError);
		}

		USoundAttenuationFactory* Factory = NewObject<USoundAttenuationFactory>();
		USoundAttenuation* NewAtten = Cast<USoundAttenuation>(Factory->FactoryCreateNew(USoundAttenuation::StaticClass(), Package, FName(*Name), RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
		if (!NewAtten)
		{
			return McpHandlerUtils::BuildErrorResponse(TEXT("CREATE_FAILED"), TEXT("Failed to create SoundAttenuation"));
		}

		if (Params->HasField(TEXT("innerRadius"))) { SetAttenuationInnerRadius(NewAtten->Attenuation, GetJsonNumberField(Params, TEXT("innerRadius"), 400.0)); }
		if (Params->HasField(TEXT("falloffDistance"))) { NewAtten->Attenuation.FalloffDistance = static_cast<float>(GetJsonNumberField(Params, TEXT("falloffDistance"), 3600.0)); }
		SaveAudioAsset(NewAtten, bSave);
		Response->SetBoolField(TEXT("success"), true);
		Response->SetStringField(TEXT("assetPath"), NewAtten->GetPathName());
		// Siblings of this capability name what they made ("SoundCue 'X' created");
		// these three fell through to the generic "Operation complete".
		Response->SetStringField(TEXT("message"),
			FString::Printf(TEXT("SoundAttenuation '%s' created"), *NewAtten->GetName()));
		McpHandlerUtils::AddVerification(Response, NewAtten);
		return Response;
	}

	// set_cue_concurrency, play_sound_at_location and create_ambient_sound take a concurrency asset, and nothing made one.
	if (SubAction == TEXT("create_sound_concurrency"))
	{
		const FString Name = GetJsonStringField(Params, TEXT("name"), TEXT(""));
		const FString Path = NormalizeAudioPath(GetJsonStringField(Params, TEXT("path"), TEXT("/Game/Audio/Concurrency")), false);
		if (Name.IsEmpty())
		{
			return McpHandlerUtils::BuildErrorResponse(TEXT("MISSING_NAME"), TEXT("Name is required"));
		}
		double MaxCount = 0.0;
		const bool bMaxCount = Params->TryGetNumberField(TEXT("maxCount"), MaxCount);
		if (bMaxCount && (MaxCount < 1.0 || MaxCount != FMath::FloorToDouble(MaxCount)))
		{
			return McpHandlerUtils::BuildErrorResponse(TEXT("INVALID_ARGUMENT"), TEXT("maxCount must be a whole number of voices, 1 or more"));
		}
		FString CreateError, CreateCode;
		UPackage* Package = McpCreatePackageForNewAsset(Path / Name, CreateError, CreateCode);
		if (!Package)
		{
			return McpHandlerUtils::BuildErrorResponse(CreateCode, CreateError);
		}
		USoundConcurrency* Concurrency = NewObject<USoundConcurrency>(Package, FName(*Name), RF_Public | RF_Standalone | RF_Transactional);
		if (bMaxCount)
		{
			Concurrency->Concurrency.MaxCount = static_cast<int32>(MaxCount);
		}
		FAssetRegistryModule::AssetCreated(Concurrency);
		SaveAudioAsset(Concurrency, GetJsonBoolField(Params, TEXT("save"), true));
		Response->SetBoolField(TEXT("success"), true);
		Response->SetStringField(TEXT("assetPath"), Concurrency->GetPathName());
		Response->SetNumberField(TEXT("maxCount"), Concurrency->Concurrency.MaxCount);
		Response->SetStringField(TEXT("message"), FString::Printf(TEXT("SoundConcurrency '%s' created"), *Concurrency->GetName()));
		McpHandlerUtils::AddVerification(Response, Concurrency);
		return Response;
	}

	if (SubAction == TEXT("configure_distance_attenuation"))
	{
		bool bSave = GetJsonBoolField(Params, TEXT("save"), true);
		TSharedPtr<FJsonObject> LoadError;
		USoundAttenuation* Atten = LoadAudioAssetOrError<USoundAttenuation>(Params, TEXT("ATTENUATION_NOT_FOUND"), TEXT("SoundAttenuation"), LoadError);
		if (!Atten) { return LoadError; }
		TOptional<FVector> BoxExtent;
		FString ExtentError;
		if (!ReadAttenuationBoxExtent(Params, Atten->Attenuation.AttenuationShape == EAttenuationShape::Box, BoxExtent, ExtentError))
		{
			return McpHandlerUtils::BuildErrorResponse(TEXT("INVALID_ARGUMENT"), ExtentError);
		}

		// Only when sent: defaulting to "linear" reset every curve a caller had chosen before.
		const FString FunctionType = GetJsonStringField(Params, TEXT("distanceAlgorithm")).ToLower();
		if (!FunctionType.IsEmpty() && !ParseAttenuationDistanceModel(FunctionType, Atten->Attenuation.DistanceAlgorithm))
		{
			return McpHandlerUtils::BuildErrorResponse(TEXT("INVALID_ARGUMENT"), FString::Printf(TEXT("distanceAlgorithm '%s' is not Linear, Logarithmic, Inverse or NaturalSound"), *FunctionType));
		}
		if (Params->HasField(TEXT("innerRadius"))) { SetAttenuationInnerRadius(Atten->Attenuation, GetJsonNumberField(Params, TEXT("innerRadius"), 400.0)); }
		ApplyAttenuationBoxExtent(Atten->Attenuation, BoxExtent);
		if (Params->HasField(TEXT("falloffDistance"))) { Atten->Attenuation.FalloffDistance = static_cast<float>(GetJsonNumberField(Params, TEXT("falloffDistance"), 3600.0)); }
		// Air absorption: a low-pass whose cutoff falls from LPFFrequencyAtMin to LPFFrequencyAtMax between the two
		// radii. Only reachable through dotted set_property paths before; a sent value turns the filter on.
		const TPair<const TCHAR*, float*> LowPass[] = {
			{TEXT("lpfRadiusMin"), &Atten->Attenuation.LPFRadiusMin}, {TEXT("lpfRadiusMax"), &Atten->Attenuation.LPFRadiusMax},
			{TEXT("lpfFrequencyAtMin"), &Atten->Attenuation.LPFFrequencyAtMin}, {TEXT("lpfFrequencyAtMax"), &Atten->Attenuation.LPFFrequencyAtMax}};
		bool bLowPassSent = false;
		for (const TPair<const TCHAR*, float*>& Field : LowPass)
		{
			double Value = 0.0;
			if (Params->TryGetNumberField(Field.Key, Value)) { *Field.Value = static_cast<float>(Value); bLowPassSent = true; }
		}
		if (bLowPassSent || Params->HasField(TEXT("attenuateWithLPF"))) { Atten->Attenuation.bAttenuateWithLPF = GetJsonBoolField(Params, TEXT("attenuateWithLPF"), true); }

		SaveAudioAsset(Atten, bSave);
		// Read back like its siblings: this one answered only "Operation complete", so a value it set went unseen.
		Response->SetStringField(TEXT("distanceAlgorithm"), McpEnumName(Atten->Attenuation.DistanceAlgorithm));
		Response->SetNumberField(TEXT("innerRadius"), GetAttenuationInnerRadius(Atten->Attenuation));
		AddAttenuationBoxExtent(Response, Atten->Attenuation);
		Response->SetNumberField(TEXT("falloffDistance"), Atten->Attenuation.FalloffDistance);
		Response->SetBoolField(TEXT("attenuateWithLPF"), Atten->Attenuation.bAttenuateWithLPF);
		for (const TPair<const TCHAR*, float*>& Field : LowPass) { Response->SetNumberField(Field.Key, *Field.Value); }
		Response->SetStringField(TEXT("message"), FString::Printf(TEXT("Distance attenuation of '%s' set"), *Atten->GetName()));
		McpHandlerUtils::AddVerification(Response, Atten);
		Response->SetBoolField(TEXT("success"), true);
		return Response;
	}

	if (SubAction == TEXT("configure_spatialization"))
	{
		bool bSave = GetJsonBoolField(Params, TEXT("save"), true);
		TSharedPtr<FJsonObject> LoadError;
		USoundAttenuation* Atten = LoadAudioAssetOrError<USoundAttenuation>(Params, TEXT("ATTENUATION_NOT_FOUND"), TEXT("SoundAttenuation"), LoadError);
		if (!Atten) { return LoadError; }

		const FString Algorithm = GetJsonStringField(Params, TEXT("spatialization")).ToLower();
		const bool bHasSpatialize = Params->HasField(TEXT("spatialize"));
		if (Algorithm.IsEmpty() && !bHasSpatialize)
		{
			return McpHandlerUtils::BuildErrorResponse(TEXT("INVALID_ARGUMENT"), TEXT("Pass spatialize and/or spatialization. Nothing was changed."));
		}
		if (Algorithm == TEXT("default") || Algorithm == TEXT("panner")) { Atten->Attenuation.SpatializationAlgorithm = ESoundSpatializationAlgorithm::SPATIALIZATION_Default; }
		else if (Algorithm == TEXT("binaural") || Algorithm == TEXT("hrtf")) { Atten->Attenuation.SpatializationAlgorithm = ESoundSpatializationAlgorithm::SPATIALIZATION_HRTF; }
		else if (!Algorithm.IsEmpty())
		{
			return McpHandlerUtils::BuildErrorResponse(TEXT("INVALID_ARGUMENT"), FString::Printf(TEXT("spatialization '%s' is not Default or Binaural"), *Algorithm));
		}
		// spatialize defaulted to true, so setting only the algorithm switched spatialization on.
		if (bHasSpatialize)
		{
			Atten->Attenuation.bSpatialize = GetJsonBoolField(Params, TEXT("spatialize"), true);
		}

		SaveAudioAsset(Atten, bSave);
		Response->SetBoolField(TEXT("spatialize"), Atten->Attenuation.bSpatialize);
		FString AlgoName = TEXT("panner");
		switch (Atten->Attenuation.SpatializationAlgorithm)
		{
		case ESoundSpatializationAlgorithm::SPATIALIZATION_HRTF:
			AlgoName = TEXT("HRTF");
			break;
		default:
			break;
		}
		Response->SetStringField(TEXT("spatializationAlgorithm"), AlgoName);
		McpHandlerUtils::AddVerification(Response, Atten);
		Response->SetBoolField(TEXT("success"), true);
		return Response;
	}

	if (SubAction == TEXT("configure_occlusion"))
	{
		bool bSave = GetJsonBoolField(Params, TEXT("save"), true);
		TSharedPtr<FJsonObject> LoadError;
		USoundAttenuation* Atten = LoadAudioAssetOrError<USoundAttenuation>(Params, TEXT("ATTENUATION_NOT_FOUND"), TEXT("SoundAttenuation"), LoadError);
		if (!Atten) { return LoadError; }

		// enable, occlusionVolumeScale and occlusionFilterScale, as set_audio_occlusion spells them. enable is written
		// only when sent: a call that set only the volume turned occlusion on.
		if (Params->HasField(TEXT("enable")))
		{
			Atten->Attenuation.bEnableOcclusion = GetJsonBoolField(Params, TEXT("enable"), true);
		}
		if (Params->HasField(TEXT("occlusionFilterScale"))) { Atten->Attenuation.OcclusionLowPassFilterFrequency = static_cast<float>(20000.0 * GetJsonNumberField(Params, TEXT("occlusionFilterScale"), 1.0)); }
		if (Params->HasField(TEXT("occlusionVolumeScale"))) { Atten->Attenuation.OcclusionVolumeAttenuation = static_cast<float>(GetJsonNumberField(Params, TEXT("occlusionVolumeScale"), 0.0)); }
		if (Params->HasField(TEXT("occlusionInterpolationTime"))) { Atten->Attenuation.OcclusionInterpolationTime = static_cast<float>(GetJsonNumberField(Params, TEXT("occlusionInterpolationTime"), 0.5)); }

		SaveAudioAsset(Atten, bSave);
		Response->SetBoolField(TEXT("enableOcclusion"), Atten->Attenuation.bEnableOcclusion);
		Response->SetNumberField(TEXT("occlusionLowPassFilterFrequency"), Atten->Attenuation.OcclusionLowPassFilterFrequency);
		Response->SetNumberField(TEXT("occlusionVolumeAttenuation"), Atten->Attenuation.OcclusionVolumeAttenuation);
		Response->SetNumberField(TEXT("occlusionInterpolationTime"), Atten->Attenuation.OcclusionInterpolationTime);
		McpHandlerUtils::AddVerification(Response, Atten);
		Response->SetBoolField(TEXT("success"), true);
		return Response;
	}

	if (SubAction == TEXT("configure_reverb_send"))
	{
		bool bSave = GetJsonBoolField(Params, TEXT("save"), true);
		TSharedPtr<FJsonObject> LoadError;
		USoundAttenuation* Atten = LoadAudioAssetOrError<USoundAttenuation>(Params, TEXT("ATTENUATION_NOT_FOUND"), TEXT("SoundAttenuation"), LoadError);
		if (!Atten) { return LoadError; }

		// Only when sent, as its siblings: a new wet level switched a send turned off back on.
		if (Params->HasField(TEXT("enableReverbSend"))) { Atten->Attenuation.bEnableReverbSend = GetJsonBoolField(Params, TEXT("enableReverbSend"), true); }
		if (Params->HasField(TEXT("reverbWetLevelMin"))) { Atten->Attenuation.ReverbWetLevelMin = static_cast<float>(GetJsonNumberField(Params, TEXT("reverbWetLevelMin"), 0.3)); }
		if (Params->HasField(TEXT("reverbWetLevelMax"))) { Atten->Attenuation.ReverbWetLevelMax = static_cast<float>(GetJsonNumberField(Params, TEXT("reverbWetLevelMax"), 0.95)); }
		if (Params->HasField(TEXT("reverbDistanceMin"))) { Atten->Attenuation.ReverbDistanceMin = static_cast<float>(GetJsonNumberField(Params, TEXT("reverbDistanceMin"), 0.0)); }
		if (Params->HasField(TEXT("reverbDistanceMax"))) { Atten->Attenuation.ReverbDistanceMax = static_cast<float>(GetJsonNumberField(Params, TEXT("reverbDistanceMax"), 0.0)); }

		SaveAudioAsset(Atten, bSave);
		Response->SetBoolField(TEXT("enableReverbSend"), Atten->Attenuation.bEnableReverbSend);
		Response->SetNumberField(TEXT("reverbWetLevelMin"), Atten->Attenuation.ReverbWetLevelMin);
		Response->SetNumberField(TEXT("reverbWetLevelMax"), Atten->Attenuation.ReverbWetLevelMax);
		Response->SetNumberField(TEXT("reverbDistanceMin"), Atten->Attenuation.ReverbDistanceMin);
		Response->SetNumberField(TEXT("reverbDistanceMax"), Atten->Attenuation.ReverbDistanceMax);
		McpHandlerUtils::AddVerification(Response, Atten);
		Response->SetBoolField(TEXT("success"), true);
		return Response;
	}

	return nullptr;
}
}
