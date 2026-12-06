#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class USkeletalMeshComponent;

#if __has_include("PhysicsEngine/WheeledVehicleMovementComponent4W.h")
#include "PhysicsEngine/WheeledVehicleMovementComponent4W.h"
#define MCP_HAS_WHEELED_VEHICLE_4W 1
#else
#define MCP_HAS_WHEELED_VEHICLE_4W 0
#endif

#if __has_include("PhysicsEngine/VehicleWheel.h")
#include "PhysicsEngine/VehicleWheel.h"
#define MCP_HAS_VEHICLE_WHEEL 1
#else
#define MCP_HAS_VEHICLE_WHEEL 0
#endif

#if __has_include("ChaosWheeledVehicleMovementComponent.h")
#include "ChaosWheeledVehicleMovementComponent.h"
#define MCP_HAS_CHAOS_WHEELED_VEHICLE 1
#elif __has_include("Chaos/ChaosWheeledVehicleMovementComponent.h")
#include "Chaos/ChaosWheeledVehicleMovementComponent.h"
#define MCP_HAS_CHAOS_WHEELED_VEHICLE 1
#else
#define MCP_HAS_CHAOS_WHEELED_VEHICLE 0
#endif

#if MCP_HAS_CHAOS_WHEELED_VEHICLE && !MCP_HAS_WHEELED_VEHICLE_4W
#undef MCP_HAS_WHEELED_VEHICLE_4W
#define MCP_HAS_WHEELED_VEHICLE_4W 1
#define UWheeledVehicleMovementComponent4W UChaosWheeledVehicleMovementComponent
#endif

namespace McpAnimationHandlers {
bool SetVehicleNumericOnStruct(UStruct *StructType, void *Container,
                               const TArray<FString> &PropertyNames,
                               double Value);
bool SetVehicleNumericOnObject(UObject *Obj,
                               const TArray<FString> &PropertyNames,
                               double Value);
bool SetVehicleNestedNumericOnObject(UObject *Obj,
                                     const TArray<FString> &OuterNames,
                                     const TArray<FString> &InnerNames,
                                     double Value);
bool ConfigureVehicleForwardGearRatios(UObject *Obj,
                                       const TArray<double> &Ratios);
int32 ConfigureVehicleWheels(UObject *VehicleMC,
                             const TSharedPtr<FJsonObject> &Payload);
void ConfigureVehicleEngine(UObject *VehicleMC,
                            const TSharedPtr<FJsonObject> &Payload);
void ConfigureVehicleTransmission(UObject *VehicleMC,
                                  const TSharedPtr<FJsonObject> &Payload);
#if MCP_HAS_CHAOS_WHEELED_VEHICLE
/** The wheels of a Chaos vehicle: each wheel on a bone of Mesh, its radius, width, grip, steering, drive and handbrake
 *  on a wheel Blueprint made (or reused) in wheelClassPath; rows report each wheel. 0 with OutError when one fails, with
 *  the wheel Blueprints it made taken back out. With no Movement only the plan is checked (each wheel, and that each
 *  wheel class can be used or made) and nothing is written. */
int32 ConfigureChaosWheels(UChaosWheeledVehicleMovementComponent *Movement, const USkeletalMeshComponent *Mesh,
                           const TSharedPtr<FJsonObject> &Payload, TArray<TSharedPtr<FJsonValue>> &OutRows, FString &OutError);
/** The engine's torque curve: engine.torqueCurve when given, else a default shape when it has none; given, default or
 *  kept, or invalid (nothing changed) for a curve given with no [rpm, torque] pair. With no Movement: ok or invalid. */
FString ConfigureChaosTorqueCurve(UChaosWheeledVehicleMovementComponent *Movement, const TSharedPtr<FJsonObject> &Payload);

/** Makes an automatic gearbox able to change up (ChangeUpRPM below the engine's MaxRPM) and its forward ratios fall gear
 *  to gear; what it changed, for the reply (empty when nothing). */
TSharedPtr<FJsonObject> ConfigureChaosGearbox(UChaosWheeledVehicleMovementComponent *Movement);
#endif
} // namespace McpAnimationHandlers
