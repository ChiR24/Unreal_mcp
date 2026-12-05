#!/usr/bin/env node
/**
 * Iris integration tests: verify_iris reads whether Iris is built and on, and judges named structs as Iris's
 * descriptor builder does; a Blueprint replicating a struct whose NetSerialize Iris skips is found
 * (ignored_net_serialize). configure_iris turns Iris on with push model and the subobject list, writes the settings
 * to DefaultEngine.ini, clears a Replication Graph named beside it, and turns everything back off.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/IrisTest_${ts}`;
const BP = `${DIR}/BP_IrisSpec`;
const R = 'structuredContent.result';
const cvar = (command) => ({ scenario: `Setup: ${command}`, toolName: 'control_editor', arguments: { action: 'console_command', command }, expected: 'success' });

const testCases = [
  { scenario: 'VERIFY: Iris is built and the structs are judged', toolName: 'manage_networking', arguments: { action: 'verify_iris', paths: [], structs: ['FHitResult', 'GameplayEffectSpecHandle', 'FRepAttachment', 'FNoSuchStruct'] }, expected: 'success', assertions: [
    { path: `${R}.irisBuilt`, equals: true, label: 'the target is built with Iris' },
    { path: `${R}.structs`, includesObject: { struct: 'FHitResult', underIris: 'custom_serializer' }, label: 'FHitResult has an Iris NetSerializer' },
    { path: `${R}.structs`, includesObject: { struct: 'GameplayEffectSpecHandle', underIris: 'ignored_serialize' }, label: 'the spec handle NetSerialize is skipped' },
    { path: `${R}.structs`, includesObject: { struct: 'FRepAttachment', underIris: 'struct_serializer' }, label: 'a plain struct goes property by property' },
    { path: `${R}.structs`, includesObject: { struct: 'FNoSuchStruct', underIris: 'not_found' }, label: 'an unknown struct' },
    { path: `${R}.replicatedClasses`, equals: 0, label: 'paths [] checks no Blueprints' }] },
  { scenario: 'Setup: an actor Blueprint', toolName: 'manage_blueprint', arguments: { action: 'create_blueprint', name: 'BP_IrisSpec', savePath: DIR, parentClass: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: it holds an effect spec handle', toolName: 'manage_blueprint', arguments: { action: 'add_variable', blueprintPath: BP, variableName: 'LastSpec', variableType: 'Struct:/Script/GameplayAbilities.GameplayEffectSpecHandle' }, expected: 'success' },
  { scenario: 'Setup: the handle replicates', toolName: 'manage_networking', arguments: { action: 'set_property_replicated', blueprintPath: BP, propertyName: 'LastSpec', replicated: true }, expected: 'success' },
  cvar('net.IsPushModelEnabled 0'),
  { scenario: 'VERIFY: the replicated handle loses its NetSerialize under Iris', toolName: 'manage_networking', arguments: { action: 'verify_iris', paths: [DIR] }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'problems', label: 'problems' },
    { path: `${R}.problems`, includesObject: { check: 'ignored_net_serialize', count: 1 }, label: 'ignored_net_serialize' },
    { path: `${R}.replicatedClasses`, equals: 1, label: 'the Blueprint checked' },
    { path: `${R}.replicatedProperties`, equals: 1, label: 'its one replicated property' },
    { path: `${R}.notes`, includesObject: { check: 'push_model_off' }, label: 'push model off' }] },
  { scenario: 'VERIFY: classPaths reaches the same Blueprint', toolName: 'manage_networking', arguments: { action: 'verify_iris', paths: [], classPaths: [BP] }, expected: 'success', assertions: [
    { path: `${R}.problems`, includesObject: { check: 'ignored_net_serialize' }, label: 'found by class path' }] },
  { scenario: 'CREATE: Iris on, kept in the project', toolName: 'manage_networking', arguments: { action: 'configure_iris', enable: true, persist: true, paths: [] }, expected: 'success', assertions: [
    { path: `${R}.irisEnabled`, equals: true, label: 'Iris on' },
    { path: `${R}.pushModel`, equals: true, label: 'push model follows it' },
    { path: `${R}.changed`, includesObject: { variable: 'net.Iris.UseIrisReplication', to: '1' }, label: 'the Iris variable set' },
    { path: `${R}.changed`, includesObject: { variable: 'net.IsPushModelEnabled', from: 'false', to: 'true' }, label: 'push model turned on' },
    { path: `${R}.persisted`, includes: 'net.Iris.UseIrisReplication', label: 'written to DefaultEngine.ini' },
    { path: `${R}.persisted`, length: 3, label: 'the three settings written' }] },
  { scenario: 'CREATE: the Replication Graph cleared', toolName: 'manage_networking', arguments: { action: 'configure_iris', clearReplicationGraph: true, paths: [] }, expected: 'success', assertions: [
    { path: `${R}.persisted`, includes: 'ReplicationDriverClassName', label: 'driver line cleared' },
    { path: `${R}.replicationDriver`, equals: '', label: 'no replication driver' }] },
  { scenario: 'VERIFY: pushModel false is honoured with Iris on', toolName: 'manage_networking', arguments: { action: 'configure_iris', enable: true, pushModel: false, paths: [DIR] }, expected: 'success', assertions: [
    { path: `${R}.pushModel`, equals: false, label: 'push model off' },
    { path: `${R}.notes`, includesObject: { check: 'push_model_off' }, label: 'noted' }] },
  { scenario: 'Cleanup: Iris off, kept in the project', toolName: 'manage_networking', arguments: { action: 'configure_iris', enable: false, pushModel: false, subObjectList: false, persist: true, paths: [] }, expected: 'success', assertions: [
    { path: `${R}.irisEnabled`, equals: false, label: 'Iris off' },
    { path: `${R}.changed`, includesObject: { variable: 'net.Iris.UseIrisReplication', to: '0' }, label: 'set back' },
    { path: `${R}.notes`, includesObject: { check: 'iris_disabled' }, label: 'iris_disabled' }] },
  { scenario: 'Cleanup: the Blueprint folder', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

runToolTests('iris', testCases);
