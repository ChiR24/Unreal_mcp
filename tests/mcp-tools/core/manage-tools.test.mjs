#!/usr/bin/env node
/**
 * manage_tools Tool Integration Tests
 * Covers all 8 actions with proper setup/teardown sequencing.
 */

import { runToolTests } from '../../test-runner.mjs';

const testCases = [
  // === SETUP ===
  { scenario: 'Setup: reset dynamic tool state', toolName: 'manage_tools', arguments: { action: 'reset' }, expected: 'success' },

  // === INFO ===
  { scenario: 'INFO: list_tools', toolName: 'manage_tools', arguments: { action: 'list_tools' }, expected: 'success', assertions: [{ path: 'structuredContent.tools', includesObject: { name: 'manage_tools', enabled: true, category: 'core' }, label: 'manage_tools remains visible and protected' }] },
  { scenario: 'INFO: list_categories', toolName: 'manage_tools', arguments: { action: 'list_categories' }, expected: 'success', assertions: [{ path: 'structuredContent.categories', includesObject: { name: 'gameplay' }, label: 'gameplay category is registered' }] },
  // === TOGGLE ===
  { scenario: 'TOGGLE: enable_tools', toolName: 'manage_tools', arguments: { action: 'enable_tools', tools: ['system_control'] }, expected: 'success', assertions: [{ path: 'structuredContent.enabled', length: 1, label: 'enable_tools reports the requested tool' }] },
  { scenario: 'TOGGLE: disable_tools', toolName: 'manage_tools', arguments: { action: 'disable_tools', tools: ['system_control'] }, expected: 'success', assertions: [{ path: 'structuredContent.disabled', length: 1, label: 'disable_tools reports the requested tool' }] },
  { scenario: 'TOGGLE: enable_category', toolName: 'manage_tools', arguments: { action: 'enable_category', category: 'gameplay' }, expected: 'success', assertions: [{ path: 'structuredContent.category', equals: 'gameplay', label: 'enable_category echoes category' }] },
  { scenario: 'TOGGLE: disable_category', toolName: 'manage_tools', arguments: { action: 'disable_category', category: 'gameplay' }, expected: 'success', assertions: [{ path: 'structuredContent.category', equals: 'gameplay', label: 'disable_category echoes category' }] },
  // === INFO ===
  { scenario: 'INFO: get_status', toolName: 'manage_tools', arguments: { action: 'get_status' }, expected: 'success', assertions: [{ path: 'structuredContent.categories', includesObject: { name: 'gameplay', enabled: false }, label: 'get_status reflects disabled gameplay category' }] },
  { scenario: 'INFO: get_task_result names a task no call answered as still running', toolName: 'manage_tools', arguments: { action: 'get_task_result', taskId: 'no-such-task', waitSeconds: 5 }, expected: 'error|TASK_NOT_FOUND' },
  { scenario: 'ERROR: cancel_task names a task no call answered as still running', toolName: 'manage_tools', arguments: { action: 'cancel_task', taskId: 'no-such-task' }, expected: 'error|TASK_NOT_FOUND' },
  { scenario: 'INFO: get_playbook reads the Blueprint logic playbook', toolName: 'manage_tools', arguments: { action: 'get_playbook', name: 'blueprint-logic' }, expected: 'success', assertions: [{ path: 'structuredContent.steps', includesObject: { capability: 'blueprint.read_graph_as_code' }, label: 'the playbook names its capabilities' }] },
  { scenario: 'INFO: list_extensions lists the extension providers found', toolName: 'manage_tools', arguments: { action: 'list_extensions' }, expected: 'success', assertions: [{ path: 'structuredContent.result.apiVersion', gte: 1, label: 'the extension API is named' }] },
  { scenario: 'INFO: list_consent_windows lists the open consent windows', toolName: 'manage_tools', arguments: { action: 'list_consent_windows' }, expected: 'success', assertions: [{ path: 'structuredContent.windows', minLength: 0, label: 'the windows come back as a list' }] },
  // An id no window has, so a test run never closes a window the user opened.
  { scenario: 'ACTION: revoke_consent_window names a window that is not open', toolName: 'manage_tools', arguments: { action: 'revoke_consent_window', id: 'no-such-window' }, expected: 'error|WINDOW_NOT_FOUND' },
  // Remote access: the owner's view (admin). No case makes a connect link: in this shared editor a new link can end one
  // the owner is waiting to use (at most 4 wait), and until it is used the link in the reply, which the runner prints
  // and saves, signs an app in. The create_connect_link cases are refused before any link exists.
  { scenario: 'INFO: get_remote_access says whether cloud apps can connect', toolName: 'manage_tools', arguments: { action: 'get_remote_access' }, expected: 'success', assertions: [{ path: 'structuredContent.tunnel.state', exists: true, label: 'the tunnel state is named' }] },
  { scenario: 'INFO: list_remote_apps lists the signed-in apps', toolName: 'manage_tools', arguments: { action: 'list_remote_apps' }, expected: 'success', assertions: [{ path: 'structuredContent.apps', minLength: 0, label: 'the apps come back as a list' }] },
  { scenario: 'ERROR: create_connect_link refuses a link that waits more than an hour', toolName: 'manage_tools', arguments: { action: 'create_connect_link', scopes: ['read'], folders: ['/Game/MCPTest'], minutes: 61 }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ERROR: create_connect_link never grants admin', toolName: 'manage_tools', arguments: { action: 'create_connect_link', scopes: ['admin'] }, expected: 'error|INVALID_PARAMETER_VALUE' },
  { scenario: 'ERROR: create_connect_link refuses a folder that is not a content path', toolName: 'manage_tools', arguments: { action: 'create_connect_link', folders: ['../Saved'] }, expected: 'error|INVALID_ARGUMENT' },
  // An id no app has, so a test run never signs out an app the user approved.
  { scenario: 'ERROR: revoke_remote_app names an app that is not signed in', toolName: 'manage_tools', arguments: { action: 'revoke_remote_app', id: 'no-such-app' }, expected: 'error|APP_NOT_FOUND' },
  // === ACTION ===
  { scenario: 'ACTION: reset', toolName: 'manage_tools', arguments: { action: 'reset' }, expected: 'success' },

  // === CLEANUP ===
  { scenario: 'Cleanup: reset dynamic tool state', toolName: 'manage_tools', arguments: { action: 'reset' }, expected: 'success' },
];

runToolTests('manage-tools', testCases);
