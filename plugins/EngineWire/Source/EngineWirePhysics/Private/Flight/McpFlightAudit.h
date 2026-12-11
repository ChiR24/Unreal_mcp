// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Flight/McpFlight.h"

#include "Dom/JsonObject.h"

// audit_flight's rules over an aircraft (McpFlightAudit.cpp), shared by compile_flight's own proof:
//   trim             steady wings-level flight exists at the speed: below the stall, throttle 0..1, elevator in range
//   flying_qualities every mode meets MIL-F-8785C Level 1 for the flight phase category
//   gust             every sharp-edged vertical gust up to gustCms keeps the angle of attack below the stall for all
//                    time (ProveGust: proved, violated by a flown gust, or unproved)
//   principal_axes   the body's products of inertia about its own axes are small (the model has none)
namespace McpFlight
{
struct FAuditOptions
{
    TCHAR Category = TEXT('B');
    double GustCms = 0.0;      // 0: no gust proof
    double ProductRatio = 0.0; // the largest |I_ij| / sqrt(I_ii I_jj) about the body's own axes (from the physics body)
};

/** The audit's report: verdict ok, problems (a rule fails) or unproved (no failure, but the gust proof found no
 *  certificate), problems[], notes[], trim, modes[], gust and mass. OutTrim gets the trim found. */
TSharedPtr<FJsonObject> AuditAircraft(const FAircraft& Aircraft, double Speed, const FAuditOptions& Options, FTrim& OutTrim);
} // namespace McpFlight
