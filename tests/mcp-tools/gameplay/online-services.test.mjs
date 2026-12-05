#!/usr/bin/env node
/**
 * Online services integration tests: EOS named as the subsystem has its plugin enabled and EOS Connect turned on so
 * logins can work, an artifact without its sandbox, deployment and client is incomplete, a complete one with a
 * generated encryption key has its secrets never echoed, voice (on by engine default) needs the EOSVoiceChat plugin
 * that configuring EOS voice enables, and
 * Epic Online Services with no platform config cannot start. Everything goes back to Null and the plugins are removed.
 */

import { runToolTests } from '../../test-runner.mjs';

const ARTIFACT = `McpTest_${Date.now()}`;
const R = 'structuredContent.result';
const KEY_SECTION = 'EOSSDK.Platform.McpKeyMove';
const os = (scenario, args, assertions, expected = 'success') => ({ scenario, toolName: 'manage_networking', arguments: { action: 'configure_online_services', ...args }, expected, assertions });
const EOS = { artifactName: ARTIFACT, productId: 'p0', sandboxId: 's0', deploymentId: 'd0', clientId: 'c0', clientSecret: 'shh-not-for-output' };

const testCases = [
  { scenario: 'VERIFY: the Null subsystem', toolName: 'manage_networking', arguments: { action: 'verify_online_services' }, expected: 'success', assertions: [
    { path: `${R}.service`, equals: 'Null', label: 'Null' },
    { path: `${R}.notes`, includesObject: { check: 'null_service' }, label: 'LAN only' }] },
  // A key named EncryptionKey in an EOS platform section works in the editor and is stripped from packaged builds
  // (BaseGame.ini IniKeyDenylist): the check finds it, and fixEncryptionKeys moves it to ClientEncryptionKey.
  { scenario: 'Setup: an EOS platform key under the name packaging strips', toolName: 'system_control', arguments: { action: 'set_project_setting', section: `[${KEY_SECTION}]`, key: 'EncryptionKey', value: 'a1'.repeat(32) }, expected: 'success' },
  { scenario: 'VERIFY: the stripped key is found', toolName: 'manage_networking', arguments: { action: 'verify_online_services' }, expected: 'success', assertions: [
    { path: `${R}.problems`, includesObject: { check: 'denylisted_encryption_key' }, label: 'denylisted_encryption_key' }] },
  os('CONFIG: fixEncryptionKeys moves it', { fixEncryptionKeys: true }, [
    { path: `${R}.changed`, includesObject: { section: KEY_SECTION, key: 'ClientEncryptionKey' }, label: 'moved to ClientEncryptionKey' },
    { path: `${R}.changed`, includesObject: { section: KEY_SECTION, key: 'EncryptionKey' }, label: 'EncryptionKey removed' }]),
  { scenario: 'VERIFY: nothing left for packaging to strip', toolName: 'manage_networking', arguments: { action: 'verify_online_services' }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' }] },
  { scenario: 'Cleanup: empty the moved key', toolName: 'system_control', arguments: { action: 'set_project_setting', section: `[${KEY_SECTION}]`, key: 'ClientEncryptionKey', value: '' }, expected: 'success' },
  os('CREATE: EOS as the subsystem', { service: 'eos' }, [
    { path: `${R}.service`, equals: 'EOS', label: 'EOS' },
    { path: `${R}.servicePlugin`, equals: true, label: 'its plugin enabled for the project' },
    { path: `${R}.pluginsEnabled`, includes: 'OnlineSubsystemEOS', label: 'OnlineSubsystemEOS enabled' },
    { path: `${R}.restartRequired`, equals: true, label: 'starts at the next editor start' },
    { path: `${R}.changed`, includesObject: { key: 'bUseEOSConnect', value: 'True' }, label: 'EOS Connect turned on so logins can work' },
    { path: `${R}.notes`, includesObject: { check: 'service_not_loaded' }, label: 'not running yet' }]),
  os('VERIFY: an artifact with a product only', { eos: { artifactName: ARTIFACT, productId: 'p0' } }, [
    { path: `${R}.problems`, includesObject: { check: 'eos_artifact_incomplete', count: 4 }, label: 'sandbox, deployment, client id and secret missing' },
    { path: `${R}.eos.artifact`, equals: ARTIFACT, label: 'the artifact in use' }]),
  os('CREATE: the complete artifact with a generated key', { eos: { ...EOS, encryptionKey: 'generate' } }, [
    { path: `${R}.problems`, includesObject: { check: 'voice_unavailable' }, label: 'the engine default voice has no EOS voice plugin' },
    { path: `${R}.eos.encryptionKey`, equals: true, label: 'a valid key' },
    { path: `${R}.eos.clientSecret`, equals: true, label: 'the secret present' },
    { path: `${R}.eos.connect`, equals: true, label: 'Connect login' },
    { path: `${R}.changed`, includesObject: { key: 'Artifacts', value: '1 artifact(s), secrets not shown' }, label: 'the secret not echoed' }]),
  os('CREATE: EOS voice chat', { voice: true, fixEncryptionKeys: true }, [
    { path: `${R}.voice`, equals: true, label: 'voice on' },
    { path: `${R}.pluginsEnabled`, includes: 'EOSVoiceChat', label: 'EOSVoiceChat enabled' },
    { path: `${R}.eos.voicePlugin`, equals: true, label: 'read back' },
    { path: `${R}.verdict`, equals: 'ok', label: 'now ok' }]),
  os('VERIFY: Epic Online Services with no platform config', { onlineServices: 'epic' }, [
    { path: `${R}.onlineServices`, equals: 'Epic', label: 'Epic' },
    { path: `${R}.pluginsEnabled`, includes: 'OnlineServicesEOS', label: 'OnlineServicesEOS enabled' },
    { path: `${R}.problems`, includesObject: { check: 'eos_platform_missing' }, label: 'eos_platform_missing' }]),
  os('ERROR: a key that is not 64 hex', { eos: { artifactName: ARTIFACT, encryptionKey: 'abc' } }, [], 'error|INVALID_ARGUMENT'),
  os('ERROR: a subsystem this engine lacks', { service: 'nosuchservice' }, [], 'error|PLUGIN_NOT_FOUND'),
  // Back to the engine defaults the first cases rely on: voice on, EOS Connect off.
  os('Cleanup: back to Null', { service: 'null', onlineServices: 'none', removeArtifact: ARTIFACT, voice: true }, [
    { path: `${R}.service`, equals: 'Null', label: 'Null' },
    { path: `${R}.onlineServices`, equals: '', label: 'no Online Services named' }]),
  ...['bUseEOSConnect', 'bUseEOSRTC'].map((key) => ({ scenario: `Cleanup: ${key} off again`, toolName: 'system_control', arguments: { action: 'set_project_setting', section: '[/Script/OnlineSubsystemEOS.EOSSettings]', key, value: 'False' }, expected: 'success' })),
  ...['OnlineSubsystemEOS', 'EOSVoiceChat', 'OnlineServicesEOS'].map((pluginName) => (
    { scenario: `Cleanup: ${pluginName} out of the project`, toolName: 'system_control', arguments: { action: 'disable_plugin', pluginName }, expected: 'success|not' })),
];

runToolTests('online-services', testCases);
