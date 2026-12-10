/**
 * Matchmaking record (1 action), answered by the EngineWireOnlineSessions domain pack
 * (plugins/EngineWire/Source/EngineWireOnlineSessions/Private/Matchmaking/): test_matchmaking.
 */
import type { CapabilityRecordSource, JsonObject } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const T = 'manage_networking' as const;
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const STRINGS = (description: string): JsonObject => ({ type: 'array', items: { type: 'string' }, description });
const num = (description: string): JsonObject => ({ type: 'number', description });
const bool = (description: string): JsonObject => ({ type: 'boolean', description });
const OBJ = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });

export const MATCHMAKING_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: T, action: 'test_matchmaking', domain: 'networking', family: 'audit',
    topics: ['matchmaking test', 'find sessions', 'session search', 'host and find a match', 'session attributes', 'lan matchmaking'],
    summary: 'Run one matchmaking round on the project\'s online subsystem as a game does: a session is created (under its own name; the game\'s sessions are untouched) with maxPlayers, advertise, lan and joinInProgress and the attributes asked for (hiddenAttributes set DontAdvertise), a search runs with query (default the attributes), the round\'s own session is picked from the results, its attributes and open slots are read back, its connect string is resolved, and the session is destroyed. Problems: create_failed, search_failed, not_joinable (not advertised, or no open public slot once the host takes one), not_found, attribute_not_advertised, attribute_mismatch, no_connect_string, no_game_port. With join (in Play, the game hosting as a listen server) a second player joins the round\'s session: the searcher joins it through the session interface (JoinSession) and resolves the joined session\'s address, a client process of the game (this editor\'s executable, -game, no rendering) travels there, and the host\'s net driver is watched: its connection, its login (a PlayerController), then replication (actor channels open to it, packets from it, and its acknowledgement of the pawn the server gave it, a round trip only a client receiving replication makes; a game mode that gives no pawn is judged on channels and packets); the client is then closed. Join problems: join_failed, client_not_connected, client_not_logged_in, not_replicating. Notes: query_filters_ignored (results off the query came back: the subsystem does not filter, the game must), lan_only (Null), timed_out. Works in the editor or in Play. Refused with ONLINE_SUBSYSTEM_UNAVAILABLE (no online subsystem with sessions) or ONLINE_INSTANCES_UNSUPPORTED (an engine whose online utilities take every named instance in the editor for a Play world, so a host and a searcher cannot run side by side).',
    whenToUse: ['A game hosts and finds matches through sessions: will players matching on these attributes find the host and get an address to join.'],
    whenNotToUse: ['Setting the online service up (configure_online_services); hosting a LAN game by travel (host_lan_server).'],
    inputProps: {
      maxPlayers: num('Public slots (NumPublicConnections, default 4).'),
      lan: bool('A LAN match (default true on the Null subsystem).'),
      advertise: bool('bShouldAdvertise (default true).'),
      joinInProgress: bool('bAllowJoinInProgress (default true).'),
      attributes: OBJ('Session attributes the host sets: name -> string, number or bool.'),
      hiddenAttributes: STRINGS('Attributes set DontAdvertise.'),
      query: OBJ('What the search asks for: name -> value, each Equals (default the attributes).'),
      timeoutSeconds: num('Time limit for create and search (default 15).'),
      join: bool('A second player joins the session found, as a real client process, and the host checks it connects, logs in and replicates (Play only; default false).'),
      joinTimeoutSeconds: num('Time limit for the join, client start-up included (default 240, 10 to 600).'),
    },
    required: [],
    outputProps: {
      verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: a player searching for these attributes finds the host and can join it.' },
      problems: ROWS('Each problem: check, count, text, at.'),
      notes: ROWS('Worth knowing: query_filters_ignored, lan_only, timed_out.'),
      subsystem: { type: 'string', description: 'The online subsystem the round ran on (NULL, EOS, STEAM ...).' },
      created: bool('The session was created.'), found: bool('The search returned it.'),
      results: num('Search results.'), openSlots: num('Open public slots on the session found (or created).'), pingMs: num('Search ping estimate.'),
      createMs: num('Time to create.'), searchMs: num('Time to search.'), connectString: { type: 'string', description: 'The address a player travels to.' },
      hostedByGame: bool('The Play world hosted the session.'),
      join: OBJ('With join: joined, joinResult, connectString, clientLaunched, connected, clientAddress, loggedIn, loginMs, actorChannels, packetsFromClient, pawnGiven, pawnAcknowledged, error, clientLog (the client\'s own lines on its connection).'),
    },
    outputRequired: ['verdict', 'subsystem'],
    // It creates a session on the online service, and with join starts a client process: a write, asked for explicitly.
    effect: 'write', policyOverride: { consent: 'explicit' }, behavior: { longRunning: true, safeToRetry: false }, costLatency: 'long-running', costResources: 'high', editorStates: ['edit', 'pie'],
    exampleInput: { action: 'test_matchmaking', maxPlayers: 4, attributes: { MODE: 'duel', REGION: 'eu' } },
    exampleOutput: { success: true, message: 'Matchmaking round on NULL (found, 1 results): ok.', verdict: 'ok', subsystem: 'NULL', created: true, found: true, results: 1, openSlots: 3, connectString: '192.168.1.20:7777' },
  }),
];
