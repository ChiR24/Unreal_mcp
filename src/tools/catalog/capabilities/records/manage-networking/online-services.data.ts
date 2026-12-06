/**
 * Online services records (2 actions), answered by the EngineWireOnline domain pack
 * (plugins/EngineWire/Source/EngineWireOnline/Private/Services/): verify_online_services, configure_online_services.
 */
import type { CapabilityRecordSource, JsonObject } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const T = 'manage_networking' as const;
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const STRINGS = (description: string): JsonObject => ({ type: 'array', items: { type: 'string' }, description });
const bool = (description: string): JsonObject => ({ type: 'boolean', description });
const str = (description: string): JsonObject => ({ type: 'string', description });

const CHECKS: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: the services start and log in as configured (notes may remain).' },
  problems: ROWS('Each problem: check (service_plugin_missing, service_disabled, eos_login_not_configured, eos_artifact_missing, eos_artifact_incomplete, eos_encryption_key_invalid, denylisted_encryption_key, services_plugin_missing, eos_platform_missing, voice_unavailable), count, text, at.'),
  notes: ROWS('Worth knowing: null_service, service_not_loaded, services_disagree, steam_test_app; check, count, text, at.'),
  service: str('The Online Subsystem the engine starts ([OnlineSubsystem] DefaultPlatformService; Null when none).'),
  servicePlugin: bool('Its plugin is enabled for the project.'),
  serviceRunning: bool('Its module runs in this editor now.'),
  onlineServices: str('[OnlineServices] DefaultServices (Online Services), or empty.'),
  voice: bool('[OnlineSubsystem] bHasVoiceEnabled.'),
  eos: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'With EOS: artifact (the one in use), artifacts, clientSecret and encryptionKey (set or not, never shown; a malformed one is the problem eos_encryption_key_invalid), eas, connect, voicePlugin.' },
};

export const ONLINE_SERVICES_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: T, action: 'verify_online_services', domain: 'networking', family: 'audit',
    topics: ['eos setup check', 'epic online services config', 'online subsystem not loading', 'eos login not configured', 'eos artifact', 'matchmaking service', 'voice chat eos', 'steam app id'],
    summary: 'Check the project\'s online services as the engine starts them, changing nothing: the Online Subsystem named by DefaultPlatformService (it falls back to Null, LAN sessions only, when its plugin is off or [OnlineSubsystem<Name>] bEnabled is false), Online Services (DefaultServices), Epic Online Services\' artifact in use (DefaultArtifactName, else the unnamed one) with its product, sandbox, deployment, client and 64-hex encryption key, the EOS login flags (neither bUseEAS nor bUseEOSConnect fails every login), EOSShared platform configs, an EncryptionKey key that packaged builds strip (IniKeyDenylist), and voice (bHasVoiceEnabled; with EOS the EOSVoiceChat plugin and RTC). Secrets are reported as present, never shown.',
    whenToUse: ['Before testing or shipping online play: will EOS (or Steam) start, log players in, find sessions and carry voice.', 'Online features silently act like LAN only.'],
    whenNotToUse: ['Session or voice settings of the game itself (configure_session_interface, configure_voice_settings); changing the setup (configure_online_services).'],
    inputProps: {},
    required: [],
    outputProps: CHECKS, outputRequired: ['verdict'],
    effect: 'read', costLatency: 'interactive',
    exampleInput: { action: 'verify_online_services' },
    exampleOutput: { success: true, message: 'Online services checked (EOS): problems.', verdict: 'problems', problems: [{ check: 'eos_login_not_configured', count: 1, text: 'EOS has neither bUseEAS nor bUseEOSConnect on ...' }], service: 'EOS', servicePlugin: true },
  }),
  buildCoreRecord({
    parentTool: T, action: 'configure_online_services', domain: 'networking', family: 'config',
    topics: ['set up eos', 'enable epic online services', 'set default online subsystem', 'eos artifact credentials', 'enable eos voice chat', 'generate eos encryption key'],
    summary: 'Set up online services in DefaultEngine.ini (each key in place, and in the loaded config) and enable the plugins they need in the project file: service as the Online Subsystem (eos, steam, null or another subsystem name; its plugin enabled, a false bEnabled cleared), onlineServices (epic, null, or none to remove DefaultServices), an EOS artifact (eos: productId, sandboxId, deploymentId, clientId, clientSecret, artifactName (default the one in use, else the project name), encryptionKey as 64 hex or generate, login connect, eas or both; with EOS and no login flag on, EOS Connect is turned on), removeArtifact, voice (bHasVoiceEnabled; with EOS the EOSVoiceChat plugin and RTC), and fixEncryptionKeys (default true) moving EncryptionKey keys to ClientEncryptionKey. Answers with verify_online_services\'s checks, changed [{section, key, value}] (secrets not shown), pluginsEnabled and restartRequired (new plugins start at the next editor start). PLUGIN_NOT_FOUND, INVALID_ARGUMENT, WRITE_FAILED.',
    whenToUse: ['A project moves to EOS or Steam, gets its EOS credentials, or verify_online_services found a problem.'],
    whenNotToUse: ['Only checking (verify_online_services); game session rules (configure_session_interface).'],
    inputProps: {
      service: str('The Online Subsystem: eos, steam, null or another subsystem\'s name.'),
      onlineServices: { type: 'string', enum: ['epic', 'null', 'none'], description: 'The Online Services backend, or none to stop naming one.' },
      eos: {
        type: 'object', additionalProperties: false, description: 'The EOS artifact to add or update.',
        properties: {
          artifactName: str('Artifact name (default the one in use, else the project name).'),
          productId: str('Product id.'), sandboxId: str('Sandbox id.'), deploymentId: str('Deployment id.'),
          clientId: str('Client id.'), clientSecret: str('Client secret (written, never shown).'),
          encryptionKey: str('64 hexadecimal characters, or generate for a new one.'),
          login: { type: 'string', enum: ['connect', 'eas', 'both'], description: 'How players log in: EOS Connect, Epic accounts (EAS) or both.' },
        },
      },
      removeArtifact: str('An EOS artifact to remove, by name.'),
      voice: bool('Voice chat on or off.'),
      fixEncryptionKeys: bool('Move EncryptionKey keys that packaged builds strip to ClientEncryptionKey (default true).'),
    },
    required: [],
    outputProps: { ...CHECKS, changed: ROWS('Each key written: section, key, value (secrets not shown).'), pluginsEnabled: STRINGS('Plugins enabled for the project.'), restartRequired: bool('A plugin enabled now starts at the next editor start.') },
    outputRequired: ['verdict', 'changed'],
    effect: 'write', costLatency: 'interactive',
    exampleInput: { action: 'configure_online_services', service: 'eos', eos: { productId: 'p', sandboxId: 's', deploymentId: 'd', clientId: 'c', clientSecret: '...', encryptionKey: 'generate', login: 'connect' }, voice: true },
    exampleOutput: { success: true, message: 'Online services configured (9 settings, restart the editor for the new plugins): ok.', verdict: 'ok', changed: [{ section: 'OnlineSubsystem', key: 'DefaultPlatformService', value: 'EOS' }], pluginsEnabled: ['OnlineSubsystemEOS', 'EOSVoiceChat'], restartRequired: true },
  }),
];
