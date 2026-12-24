/**
 * Source contracts for host_lan_server and a caller held to some paths (Domains/Sessions/McpSessionsLanReach.cpp). The
 * engine's travel loads a map named by a file on disk, or by a bare name it looks up in the registry, and joins a
 * server at an address, none of which the gate's path checks read as content; and it starts the game mode the URL's
 * last game= option names, through the project's game mode aliases. So such a caller's map must be a package path
 * inside its paths that holds a map, and its game mode a class inside them or the engine's, judged before any URL is
 * travelled. Some travel options (closed, restart, DemoRec, "-Name"...) have the engine load something else, record a
 * replay or remove a project setting; those are refused for a host and a join alike. A join's address the engine reads no
 * host from would have it load a map by name, so it is refused for every caller.
 *
 * EngineWire.PathGate.LanTravel proves the behaviour; these fail if the judgement moves after the travel, stops
 * reading the game mode as the engine does, or makes a FURL of a "-Name" option.
 */

import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';

const SESSIONS = resolve(process.cwd(), 'plugins/EngineWire/Source/EngineWire/Private/Domains/Sessions');
const strip = (source: string): string =>
  source.replace(/\r\n?/gu, '\n').replace(/\/\*[\s\S]*?\*\//gu, ' ').replace(/\/\/[^\n]*/gu, ' ');
const read = (file: string): string => strip(readFileSync(resolve(SESSIONS, file), 'utf8'));
const lan = read('McpSessionsLan.cpp');
const reach = read('McpSessionsLanReach.cpp');

describe('host_lan_server for a caller held to paths', () => {
  it('judges the map and game mode of the URL it built before the reply or any travel', () => {
    const host = lan.slice(lan.indexOf('bool HandleHostLanServer('), lan.indexOf('bool HandleConfigureLanPlay('));
    const judged = host.search(/McpLanTravelRefusal\(\s*MapName\s*,\s*FullMapPath\s*,\s*TravelURL\s*\)/u);
    expect(judged).toBeGreaterThan(host.indexOf('FString TravelURL = FullMapPath + FullTravelOptions'));
    expect(judged).toBeLessThan(host.indexOf('ServerTravel('));
    expect(judged).toBeLessThan(host.lastIndexOf('SendAutomationResponse('));
    expect(host.slice(judged)).toMatch(/^[^;]*;\s*if\s*\(\s*!TravelRefusal\.IsEmpty\(\)\s*\)\s*\{\s*Subsystem->SendAutomationError\([^;]*McpAuthorizationCodes::PathNotPermitted\);\s*return true;/u);
  });

  it('holds the map to a package path the caller may reach, and nothing else to an unheld caller', () => {
    expect(reach).toMatch(/if\s*\(\s*!ActiveRequestIsPathRestricted\(\)\s*\)\s*\{\s*return FString\(\);/u);
    expect(reach).toMatch(/!FPackageName::IsValidLongPackageName\(MapPath\)\s*\|\|\s*!ActiveRequestPermitsPath\(MapPath\)/u);
  });

  it('reads the game mode as UGameInstance::CreateGameModeForURL does: every option, the last game= winning, through the aliases', () => {
    expect(reach).toMatch(/const FURL Url\(nullptr, \*TravelURL, TRAVEL_Absolute\);/u);
    expect(reach).toMatch(/for \(const FString& Option : Url\.Op\)\s*\{\s*FParse::Value\(\*Option, TEXT\("GAME="\), GameParam\);\s*\}/u);
    expect(reach).toMatch(/ActiveRequestPermitsReference\(GameModePackage\(GameParam\)\)/u);
    expect(reach).toMatch(/= UGameMapsSettings::GetGameModeForName\(GameParam\);\s*ConstructorHelpers::StripObjectClass\(ClassPath\);\s*const FString Package = FPackageName::ObjectPathToPackageName\(ClassPath\);/u);
    expect(reach).toMatch(/FPackageName::FindScriptPackageName\(FName\(\*Package\)\)/u);
  });

  it('answers a path that holds no map before the travel ends the world, loading nothing', () => {
    const host = lan.slice(lan.indexOf('bool HandleHostLanServer('), lan.indexOf('bool HandleConfigureLanPlay('));
    const missing = host.search(/if\s*\(\s*McpLanMapMissing\(\s*FullMapPath\s*\)\s*\)\s*\{[^}]*TEXT\("LEVEL_NOT_FOUND"\)\);\s*return true;/u);
    expect(missing).toBeGreaterThan(host.indexOf('McpLanTravelRefusal('));
    expect(missing).toBeLessThan(host.indexOf('ServerTravel('));
    const judge = reach.slice(reach.indexOf('bool McpLanMapMissing('));
    expect(judge).toMatch(/if\s*\(\s*!McpCapabilityPrincipal::ActiveRequestIsPathRestricted\(\)\s*\)\s*\{\s*return false;/u);
    expect(judge).not.toMatch(/LoadPackage|LoadObject|\.GetAsset\(/u);
  });

  it('refuses each option that loads something else, records or writes, and looks for "-Name" before it makes a FURL', () => {
    for (const key of ['closed', 'failed', 'restart', 'SeamlessTravel', 'Mutator', 'DemoRec', 'NetDriverDef']) {
      expect(reach).toContain(`{TEXT("${key}"), TEXT(`);
    }
    const options = reach.slice(reach.indexOf('FString McpLanOptionRefusal('), reach.indexOf('FString McpLanTravelRefusal('));
    const removal = options.indexOf('TravelURL.Find(TEXT("?-")');
    expect(removal).toBeGreaterThan(-1);
    expect(removal).toBeLessThan(options.indexOf('const FURL Url('));
    const travel = reach.slice(reach.indexOf('FString McpLanTravelRefusal('));
    expect(travel.indexOf('McpLanOptionRefusal(TravelURL)')).toBeGreaterThan(-1);
    expect(travel.indexOf('McpLanOptionRefusal(TravelURL)')).toBeLessThan(travel.indexOf('const FURL Url('));
  });

  it('refuses an address the engine reads no host from, "#" before a FURL is made of it', () => {
    const join = lan.slice(lan.indexOf('bool HandleJoinLanServer('));
    const cut = join.search(/Address\.FindChar\(TEXT\('#'\), AddressBadChar\)/u);
    const judged = join.search(/if\s*\(\s*!McpLanNamesServer\(URL\)\s*\)\s*\{[^}]*TEXT\("INVALID_ARGUMENT"\)\);\s*return true;/u);
    expect(cut).toBeGreaterThan(-1);
    expect(judged).toBeGreaterThan(cut);
    expect(judged).toBeLessThan(join.indexOf('ClientTravel('));
    expect(reach).toMatch(/return Url\.Valid && Url\.IsInternal\(\) && !Url\.Host\.IsEmpty\(\);/u);
  });

  it('judges a join by the same options before it travels', () => {
    const join = lan.slice(lan.indexOf('bool HandleJoinLanServer('));
    const judged = join.search(/McpLanOptionRefusal\(URL\);\s*if\s*\(\s*!OptionRefusal\.IsEmpty\(\)\s*\)\s*\{[^}]*McpAuthorizationCodes::PathNotPermitted\);\s*return true;/u);
    expect(judged).toBeGreaterThan(-1);
    expect(judged).toBeLessThan(join.indexOf('ClientTravel('));
  });
});
