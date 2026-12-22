// Copyright (c) 2025 EngineWire Contributors
// compile_measured_material and audit_measured_material's request parts (McpLookDev.h, Request): the MERL measurement
// loaded from its path, the proof frames' folder held to the project, light elevations, whole numbers and names
// checked, and the slab and shading path described in JSON.
#include "Domains/LookDev/McpLookDev.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/Paths.h"

namespace McpLookDev::Request {
TSharedPtr<FJsonValue> Json3(const FVector3d &V) {
  return MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(V.X), MakeShared<FJsonValueNumber>(V.Y), MakeShared<FJsonValueNumber>(V.Z)});
}

TSharedPtr<FJsonObject> DescribeSlab(const FSlab &S) {
  const TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
  O->SetField(TEXT("diffuseAlbedo"), Json3(S.Diffuse));
  O->SetField(TEXT("f0"), Json3(S.F0));
  O->SetField(TEXT("f90"), Json3(S.F90));
  O->SetNumberField(TEXT("roughness"), S.Roughness);
  O->SetNumberField(TEXT("hazeWeight"), S.HazeWeight);
  O->SetNumberField(TEXT("hazeRoughness"), S.HazeRoughness);
  return O;
}

// The renderer's path the model follows.
void DescribeShading(FJsonObject &O, const FShading &Sh) {
  O.SetStringField(TEXT("gbuffer"), GBufferName(Sh.GBuffer));
  O.SetStringField(TEXT("shadingQuality"), QualityName(Sh));
  O.SetBoolField(TEXT("energyConservation"), Sh.bEnergyConservation);
  O.SetBoolField(TEXT("roughDiffuse"), Sh.bRoughDiffuse);
}

bool ReadAngles(const TSharedPtr<FJsonObject> &Payload, const TCHAR *Field, TArray<double> &Out, FString &OutWhy) {
  if (!Payload->HasField(Field)) {
    return true;
  }
  const TArray<TSharedPtr<FJsonValue>> *Values = nullptr;
  if (!Payload->TryGetArrayField(Field, Values) || Values->IsEmpty()) {
    OutWhy = FString::Printf(TEXT("%s: a list of at least one light angle, degrees"), Field);
    return false;
  }
  // mcp-cap: input trainLightAngles|heldOutLightAngles (each angle is a frame the fit samples or the proof draws: refused past MaxAngles)
  if (Values->Num() > MaxAngles) {
    OutWhy = FString::Printf(TEXT("%s: at most %d light angles (%d given)"), Field, MaxAngles, Values->Num());
    return false;
  }
  Out.Reset();
  for (const TSharedPtr<FJsonValue> &V : *Values) {
    double E = -1;
    if (!V.IsValid() || !V->TryGetNumber(E) || !(E >= 1 && E <= 160)) {
      OutWhy = FString::Printf(TEXT("%s: each is the degrees between the light and the view, 1 to 160"), Field);
      return false;
    }
    // A frame given twice would weigh twice in the fit, or be drawn twice in the proof (and written over its own files).
    if (Out.Contains(E)) {
      OutWhy = FString::Printf(TEXT("%s: %g is given twice; give each light angle once"), Field, E);
      return false;
    }
    Out.Add(E);
  }
  return true;
}

namespace {
// Field as a finite number from Min to Max (no Max: at least Min), InOut kept when it is absent.
bool ReadNumber(const TSharedPtr<FJsonObject> &Payload, const TCHAR *Field, double Min, double Max, double &InOut, FString &OutWhy) {
  double Value = InOut;
  if (Payload->HasField(Field) && (!Payload->TryGetNumberField(Field, Value) || !FMath::IsFinite(Value) || Value < Min || Value > Max)) {
    OutWhy = Max < TNumericLimits<double>::Max() ? FString::Printf(TEXT("%s: a number from %g to %g"), Field, Min, Max)
                                                  : FString::Printf(TEXT("%s: a number of at least %g"), Field, Min);
    return false;
  }
  InOut = Value;
  return true;
}
} // namespace

bool ReadJudge(const TSharedPtr<FJsonObject> &Payload, FJudgeOptions &Out, FString &OutWhy, FString &OutCode) {
  OutCode = TEXT("INVALID_ARGUMENT");
  if (!ReadNumber(Payload, TEXT("exposureTolerance"), 0.001, 4, Out.Tolerance, OutWhy) || !ReadNumber(Payload, TEXT("flipThreshold"), 0, 1, Out.Threshold, OutWhy) ||
      !ReadNumber(Payload, TEXT("tau"), 0.00001, TNumericLimits<double>::Max(), Out.Tau, OutWhy) || !ReadWhole(Payload, TEXT("frameSize"), 64, 1024, Out.Size, OutWhy) ||
      !ReadAngles(Payload, TEXT("heldOutLightAngles"), Out.Angles, OutWhy)) {
    return false;
  }
  return ReadFramesDir(Payload, Out.FramesDir, OutWhy, OutCode);
}

bool ValidName(const FString &Name) {
  if (Name.IsEmpty() || Name.Len() > 64) {
    return false;
  }
  for (const TCHAR C : Name) {
    if (!FChar::IsAlnum(C) && C != '_' && C != '-') {
      return false;
    }
  }
  return true;
}

bool LoadMeasurement(const TSharedPtr<FJsonObject> &Payload, FMerl &Out, FString &OutWhy, FString &OutCode) {
  FString Path;
  if (!Payload->TryGetStringField(TEXT("measurement"), Path) || Path.IsEmpty()) {
    OutWhy = TEXT("measurement: the path of a MERL .binary file on the editor's machine");
    OutCode = TEXT("MISSING_REQUIRED_PARAMETER");
    return false;
  }
  // A measurement may lie anywhere on the editor's machine; a caller held to some of the project's paths reads only a file
  // inside the project folder, asked before anything is read, so nothing outside answers whether it exists.
  FString Inside, NotInside;
  if (McpCapabilityPrincipal::ActiveRequestIsPathRestricted()) {
    if (!McpResolveProjectFilePath(Path, Inside, NotInside)) {
      OutWhy = FString::Printf(TEXT("measurement: %s is outside the project folder, and this caller reads only files inside it"), *Path);
      OutCode = TEXT("PATH_NOT_PERMITTED");
      return false;
    }
    Path = Inside;
  }
  if (!FPaths::FileExists(Path)) {
    OutWhy = FString::Printf(TEXT("measurement: no file %s"), *Path);
    OutCode = TEXT("MEASUREMENT_NOT_FOUND");
    return false;
  }
  if (!Out.Load(Path, OutWhy)) {
    OutCode = TEXT("INVALID_MEASUREMENT");
    return false;
  }
  return true;
}

bool ReadFramesDir(const TSharedPtr<FJsonObject> &Payload, FString &OutDir, FString &OutWhy, FString &OutCode) {
  OutDir.Reset();
  FString Given;
  if (!Payload->TryGetStringField(TEXT("framesDir"), Given) || Given.IsEmpty()) {
    return true;
  }
  if (!McpResolveProjectFilePath(Given, OutDir, OutWhy)) {
    OutWhy = FString::Printf(TEXT("framesDir: %s"), *OutWhy);
    OutCode = TEXT("SECURITY_VIOLATION");
    return false;
  }
  return true;
}

bool ReadWhole(const TSharedPtr<FJsonObject> &Payload, const TCHAR *Field, int32 Min, int32 Max, int32 &InOut, FString &OutWhy) {
  double Value = InOut;
  if (Payload->HasField(Field) && (!Payload->TryGetNumberField(Field, Value) || Value != FMath::RoundToDouble(Value) || Value < Min || Value > Max)) {
    OutWhy = FString::Printf(TEXT("%s: a whole number from %d to %d"), Field, Min, Max);
    return false;
  }
  InOut = int32(Value);
  return true;
}
} // namespace McpLookDev::Request
