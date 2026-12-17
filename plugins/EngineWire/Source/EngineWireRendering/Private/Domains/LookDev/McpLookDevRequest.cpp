// Copyright (c) 2025 EngineWire Contributors
// compile_measured_material and audit_measured_material's request parts (McpLookDev.h, Request): the MERL measurement
// loaded from its path, light elevations and names checked, and the slab and shading path described in JSON.
#include "Domains/LookDev/McpLookDev.h"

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
  const TArray<TSharedPtr<FJsonValue>> *Values = nullptr;
  if (!Payload->TryGetArrayField(Field, Values)) {
    return true;
  }
  Out.Reset();
  for (const TSharedPtr<FJsonValue> &V : *Values) {
    double E = -1;
    if (!V.IsValid() || !V->TryGetNumber(E) || E < 1 || E > 160) {
      OutWhy = FString::Printf(TEXT("%s: each is the degrees between the light and the view, 1 to 160"), Field);
      return false;
    }
    Out.Add(E);
  }
  if (Out.IsEmpty() || Out.Num() > 8) {
    OutWhy = FString::Printf(TEXT("%s: 1 to 8 elevations"), Field);
    return false;
  }
  return true;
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
} // namespace McpLookDev::Request
