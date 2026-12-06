// Copyright (c) 2025 EngineWire Contributors
// Where the sun and the moon are. The sun by NOAA's solar position algorithm (Meeus, Astronomical Algorithms, ch. 25:
// within a minute of arc for years 1950 to 2050), its elevation corrected for refraction as NOAA does; the moon by
// the low-precision lunar series of the Astronomical Almanac (about a quarter of a degree), its phase from its
// elongation and its brightness from the phase angle (Allen's magnitude law, full moon 0.32 lux outside the
// atmosphere). Azimuth is from north towards east.
#include "Domains/Lighting/Mood/McpLightingMood.h"

namespace McpLightingMood {
namespace {
double Rad(double D) { return FMath::DegreesToRadians(D); }
double Deg(double R) { return FMath::RadiansToDegrees(R); }
double Wrap(double D) { return D - 360.0 * FMath::FloorToDouble(D / 360.0); }

// NOAA's refraction correction (degrees) for a true elevation (degrees).
double Refraction(double Elevation) {
  if (Elevation > 85.0) {
    return 0.0;
  }
  const double T = FMath::Tan(Rad(Elevation));
  double Arcsec;
  if (Elevation > 5.0) {
    Arcsec = 58.1 / T - 0.07 / (T * T * T) + 0.000086 / FMath::Pow(T, 5.0);
  } else if (Elevation > -0.575) {
    Arcsec = 1735.0 + Elevation * (-518.2 + Elevation * (103.4 + Elevation * (-12.79 + Elevation * 0.711)));
  } else {
    Arcsec = -20.774 / T;
  }
  return Arcsec / 3600.0;
}

// Elevation and azimuth from an hour angle and declination at Latitude (all degrees).
FSky Horizon(double HourAngle, double Declination, double Latitude) {
  const double Lat = Rad(Latitude), Dec = Rad(Declination), Ha = Rad(HourAngle);
  const double CosZenith = FMath::Clamp(FMath::Sin(Lat) * FMath::Sin(Dec) + FMath::Cos(Lat) * FMath::Cos(Dec) * FMath::Cos(Ha), -1.0, 1.0);
  FSky Out;
  const double True = 90.0 - Deg(FMath::Acos(CosZenith));
  Out.Elevation = True + Refraction(True);
  Out.Azimuth = Wrap(Deg(FMath::Atan2(FMath::Sin(Ha), FMath::Cos(Ha) * FMath::Sin(Lat) - FMath::Tan(Dec) * FMath::Cos(Lat))) + 180.0);
  return Out;
}

struct FSolar {
  double Declination, EquationOfTime, Longitude; // degrees, minutes, apparent ecliptic longitude degrees
};
FSolar Solar(double Jd) {
  const double T = (Jd - 2451545.0) / 36525.0;
  const double L0 = Wrap(280.46646 + T * (36000.76983 + T * 0.0003032));
  const double M = 357.52911 + T * (35999.05029 - 0.0001537 * T);
  const double E = 0.016708634 - T * (0.000042037 + 0.0000001267 * T);
  const double C = FMath::Sin(Rad(M)) * (1.914602 - T * (0.004817 + 0.000014 * T)) + FMath::Sin(Rad(2 * M)) * (0.019993 - 0.000101 * T) + FMath::Sin(Rad(3 * M)) * 0.000289;
  const double Omega = 125.04 - 1934.136 * T;
  const double Apparent = L0 + C - 0.00569 - 0.00478 * FMath::Sin(Rad(Omega));
  const double Eps0 = 23.0 + (26.0 + (21.448 - T * (46.815 + T * (0.00059 - T * 0.001813))) / 60.0) / 60.0;
  const double Eps = Eps0 + 0.00256 * FMath::Cos(Rad(Omega));
  FSolar Out;
  Out.Declination = Deg(FMath::Asin(FMath::Sin(Rad(Eps)) * FMath::Sin(Rad(Apparent))));
  const double Y = FMath::Square(FMath::Tan(Rad(Eps / 2.0)));
  Out.EquationOfTime = 4.0 * Deg(Y * FMath::Sin(2 * Rad(L0)) - 2 * E * FMath::Sin(Rad(M)) + 4 * E * Y * FMath::Sin(Rad(M)) * FMath::Cos(2 * Rad(L0)) -
                                 0.5 * Y * Y * FMath::Sin(4 * Rad(L0)) - 1.25 * E * E * FMath::Sin(2 * Rad(M)));
  Out.Longitude = Apparent;
  return Out;
}
} // namespace

double JulianDay(const FPlace &Place, double LocalHours) {
  int32 Y = Place.Year, M = Place.Month;
  if (M <= 2) {
    --Y;
    M += 12;
  }
  const int32 A = Y / 100, B = 2 - A + A / 4;
  const double Day = Place.Day + (LocalHours - Place.UtcOffset) / 24.0;
  return FMath::FloorToDouble(365.25 * (Y + 4716)) + FMath::FloorToDouble(30.6001 * (M + 1)) + Day + B - 1524.5;
}

FSky Sun(const FPlace &Place, double LocalHours) {
  const FSolar S = Solar(JulianDay(Place, LocalHours));
  const double TrueSolarMinutes = (LocalHours - Place.UtcOffset) * 60.0 + S.EquationOfTime + 4.0 * Place.Longitude;
  return Horizon(TrueSolarMinutes / 4.0 - 180.0, S.Declination, Place.Latitude);
}

FSky Moon(const FPlace &Place, double LocalHours, double &OutLit, double &OutLux) {
  const double Jd = JulianDay(Place, LocalHours), D = Jd - 2451545.0, T = D / 36525.0;
  const double L = 218.316 + 13.176396 * D, M = 134.963 + 13.064993 * D, F = 93.272 + 13.229350 * D;
  const double Mp = 357.529 + 0.98560028 * D, Dm = 297.850 + 12.190749 * D; // the sun's anomaly, the moon's elongation
  const double Lambda = L + 6.289 * FMath::Sin(Rad(M)) + 1.274 * FMath::Sin(Rad(2 * Dm - M)) + 0.658 * FMath::Sin(Rad(2 * Dm)) - 0.186 * FMath::Sin(Rad(Mp));
  const double Beta = 5.128 * FMath::Sin(Rad(F));
  const double Eps = 23.439 - 0.0000004 * D;
  const double Ra = Deg(FMath::Atan2(FMath::Sin(Rad(Lambda)) * FMath::Cos(Rad(Eps)) - FMath::Tan(Rad(Beta)) * FMath::Sin(Rad(Eps)), FMath::Cos(Rad(Lambda))));
  const double Dec = Deg(FMath::Asin(FMath::Sin(Rad(Beta)) * FMath::Cos(Rad(Eps)) + FMath::Cos(Rad(Beta)) * FMath::Sin(Rad(Eps)) * FMath::Sin(Rad(Lambda))));
  const double Gmst = 280.46061837 + 360.98564736629 * D + 0.000387933 * T * T;
  FSky Out = Horizon(Wrap(Gmst + Place.Longitude - Ra), Dec, Place.Latitude);
  // The moon is about 60 earth radii away: its parallax lowers it by up to 0.95 degrees.
  Out.Elevation -= 0.9507 * FMath::Cos(Rad(Out.Elevation));
  const double Elongation = Deg(FMath::Acos(FMath::Clamp(FMath::Cos(Rad(Beta)) * FMath::Cos(Rad(Lambda - Solar(Jd).Longitude)), -1.0, 1.0)));
  const double PhaseAngle = 180.0 - Elongation;
  OutLit = (1.0 + FMath::Cos(Rad(PhaseAngle))) / 2.0;
  const double Magnitude = -12.73 + 0.026 * FMath::Abs(PhaseAngle) + 4e-9 * FMath::Pow(PhaseAngle, 4.0);
  OutLux = 0.32 * FMath::Pow(10.0, -0.4 * (Magnitude + 12.73));
  return Out;
}

double NoonHour(const FPlace &Place) {
  double Hours = 12.0 + Place.UtcOffset - Place.Longitude / 15.0;
  for (int32 I = 0; I < 3; ++I) { // the equation of time moves with the hour
    Hours = 12.0 + Place.UtcOffset - Place.Longitude / 15.0 - Solar(JulianDay(Place, Hours)).EquationOfTime / 60.0;
  }
  return Hours;
}

bool HourFor(const FPlace &Place, double Elevation, bool bMorning, double &OutHours) {
  const double Noon = NoonHour(Place);
  // Rising: from the lowest point (12 h before noon) up to noon; setting: from noon down to 12 h after.
  double Lo = bMorning ? Noon - 12.0 : Noon, Hi = bMorning ? Noon : Noon + 12.0;
  const auto Above = [&](double H) { return Sun(Place, H).Elevation - Elevation; };
  const double A = Above(Lo), B = Above(Hi);
  if (A * B > 0) {
    return false;
  }
  for (int32 I = 0; I < 60; ++I) {
    const double Mid = (Lo + Hi) / 2.0;
    ((Above(Mid) > 0) == (A > 0) ? Lo : Hi) = Mid;
  }
  // Not wrapped: an hour before this date's midnight or after the next is on the day before or after, and the sun and
  // moon are placed for that moment (JulianDay takes any hour).
  OutHours = (Lo + Hi) / 2.0;
  return true;
}

FRotator LightRotation(const FSky &Sky, double NorthYaw) {
  // A directional light shines along its forward axis: from the body, down towards the ground.
  return FRotator(-Sky.Elevation, Wrap(NorthYaw + Sky.Azimuth + 180.0), 0.0);
}
} // namespace McpLightingMood
