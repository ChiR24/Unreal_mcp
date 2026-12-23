import { Client } from '@modelcontextprotocol/client';
import { StdioClientTransport } from '@modelcontextprotocol/client/stdio';
import path from 'node:path';
import fs from 'node:fs/promises';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import net from 'node:net';
import { expectedCondition as conditionFromExpectation, splitExpectedConditions } from './expectation-utils.mjs';
import { ABSENT_CAPTURE, evaluateAssertions, resolveResponsePath, selectCaptureValues, withServerTimeout } from './test-runner-response-utils.mjs';
import { withFoldTwins } from './fold-twins.mjs';

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);
const repoRoot = path.resolve(__dirname, '..');
const reportsDir = path.join(__dirname, 'reports');

// CRITICAL: Include both singular and plural forms for flexible matching
const failureKeywords = ['failed', 'error', 'exception', 'invalid', 'not found', 'not_found', 'missing', 'timed out', 'timeout', 'unsupported', 'unknown', 'not implemented', 'not_implemented', 'traversal', 'blocked', 'denied', 'forbidden', 'security', 'violation', 'invalid_path', 'object_not_found', 'actor_not_found', 'actors not found', 'not exist'];
const successKeywords = ['success', 'created', 'updated', 'deleted', 'completed', 'done', 'ok', 'skipped', 'handled'];
const bridgeDisconnectedIndicators = [
  'unreal engine is not connected',
  'automation bridge connection failed',
  'automation bridge connection timeout',
  'automation bridge not connected',
  'ue_not_connected',
  'bridge disconnected',
  'connection lost',
  'econnrefused',
  'econnreset',
  'socket hang up'
];
const infrastructureErrorCodes = [
  'no_navmesh', 'no_nav_sys', 'no_world', 'no_component', 'no_smart_link',
  'not_found', 'invalid_class', 'create_failed', 'spawn_failed', 'already_exists',
  'asset_exists', 'invalid_bp', 'cdo_failed', 'level_already_exists', 'asset_not_found',
  'texture_error', 'invalid_texture', 'source_invalid', 'lock_failed', 'node_not_found',
  'physics_failed', 'function_not_found'
];
const baseCrashIndicators = ['econnreset', 'socket hang up', 'connection lost', 'bridge disconnected', 'ue_not_connected', 'automation bridge not connected'];
// A failure that says a link to the editor dropped. A bare "disconnect" also matched a handler's own refusal
// ("Nothing was disconnected: input ... has no link"), so it needs the thing that dropped named beside it.
const transportDisconnectPattern = /\b(?:socket|websocket|bridge|connection|transport|client|server|editor|session)\b[^.\n]{0,30}\bdisconnect/i;
// Defaults for spawning the MCP server.
let serverCommand = process.env.UNREAL_MCP_SERVER_CMD ?? 'node';
let serverArgs = process.env.UNREAL_MCP_SERVER_ARGS ? process.env.UNREAL_MCP_SERVER_ARGS.split(',') : [path.join(repoRoot, 'dist', 'cli.js')];
const serverCwd = process.env.UNREAL_MCP_SERVER_CWD ?? repoRoot;
const serverEnv = Object.assign({}, process.env);

const DEFAULT_RESPONSE_LOG_MAX_CHARS = 6000; // default max chars
const RESPONSE_LOGGING_ENABLED = process.env.UNREAL_MCP_TEST_LOG_RESPONSES !== '0';
const GATEWAY_CONTROL_FIELDS = ['action', 'subAction', 'params', 'consent'];
const GATEWAY_OPTION_FIELDS = [
  'idempotencyKey',
  'expectedCatalogRevision',
  'expectedRevisions',
  'preview',
  'savePolicy',
  'timeoutMs',
  'validationLevel',
  'taskPreference'
];
const MAX_GATEWAY_TIMEOUT_MS = 600_000;

export function toGatewayCall(toolName, args) {
  const action = typeof args?.action === 'string'
    ? args.action
    : typeof args?.subAction === 'string'
      ? args.subAction
      : undefined;
  if (action === undefined) {
    throw new TypeError(`Gateway call for '${toolName}' requires a string action or subAction.`);
  }

  const nested = args?.params !== null
    && typeof args?.params === 'object'
    && !Array.isArray(args.params)
    ? args.params
    : {};
  const params = { ...nested, ...args };
  for (const field of GATEWAY_CONTROL_FIELDS) delete params[field];

  const options = {};
  for (const field of GATEWAY_OPTION_FIELDS) {
    if (!Object.prototype.hasOwnProperty.call(params, field)) continue;
    options[field] = params[field];
    delete params[field];
  }

  return {
    name: 'unreal',
    arguments: {
      operation: 'execute',
      tool: toolName,
      action,
      params,
      ...(Object.keys(options).length === 0 ? {} : { options })
    }
  };
}

function clampString(value, maxChars) {
  if (typeof value !== 'string') return '';
  if (value.length <= maxChars) return value;
  return value.slice(0, maxChars) + `\n... (truncated, ${value.length - maxChars} chars omitted)`;
}

function tryParseJson(text) {
  if (typeof text !== 'string') return null;
  try {
    return JSON.parse(text);
  } catch {
    return null;
  }
}

export function normalizeMcpResponse(response) {
  const normalized = {
    isError: Boolean(response?.isError),
    structuredContent: response?.structuredContent ?? null,
    contentText: '',
    content: response?.content ?? undefined
  };

  if (normalized.structuredContent === null && Array.isArray(response?.content)) {
    for (const entry of response.content) {
      if (entry?.type !== 'text' || typeof entry.text !== 'string') continue;
      const parsed = tryParseJson(entry.text);
      if (parsed !== null) {
        normalized.structuredContent = parsed;
        break;
      }
    }
  }

  if (Array.isArray(response?.content) && response.content.length > 0) {
    normalized.contentText = response.content
      .map((entry) => (entry && typeof entry.text === 'string' ? entry.text : ''))
      .filter((text) => text.length > 0)
      .join('\n');
  }

  return normalized;
}

function logMcpResponse(toolName, normalizedResponse) {
  const maxChars = Number(process.env.UNREAL_MCP_TEST_RESPONSE_MAX_CHARS ?? DEFAULT_RESPONSE_LOG_MAX_CHARS);
  const payload = {
    isError: normalizedResponse.isError,
    structuredContent: normalizedResponse.structuredContent,
    contentText: normalizedResponse.contentText,
    content: normalizedResponse.content
  };
  const json = JSON.stringify(payload, null, 2);
  console.log(`[MCP RESPONSE] ${toolName}:`);
  console.log(clampString(json, Number.isFinite(maxChars) && maxChars > 0 ? maxChars : DEFAULT_RESPONSE_LOG_MAX_CHARS));
}

function collectResponseText(value) {
  if (value === null || value === undefined) return '';
  if (typeof value === 'string') return value;
  if (typeof value === 'number' || typeof value === 'boolean') return String(value);
  if (Array.isArray(value)) return value.map((entry) => collectResponseText(entry)).join(' ');
  if (typeof value === 'object') {
    return Object.values(value).map((entry) => collectResponseText(entry)).join(' ');
  }
  return '';
}

function hasCrashConnectionSignal({
  errorText = '',
  messageText = '',
  contentText = '',
  includeDisconnect = false
}) {
  const error = String(errorText).toLowerCase();
  const message = String(messageText).toLowerCase();
  const content = String(contentText).toLowerCase();
  const combined = `${error} ${message} ${content}`;
  const hasNamedIndicator = baseCrashIndicators.some(
    (indicator) => combined.includes(indicator)
  ) || (includeDisconnect && transportDisconnectPattern.test(combined));
  const hasStandalone1006 =
    error.trim() === '1006' || message.trim() === '1006';
  const hasExplicitCloseCode1006 =
    /\b(?:websocket|socket|connection)?\s*clos(?:e|ed)\b[^.\n]{0,40}\b(?:code\s*)?1006\b/i
      .test(combined) ||
    /\bclose\s+code\s*[:=]?\s*1006\b/i.test(combined);
  const hasNotConnected = /\bnot connected\b/i.test(combined);

  return hasNamedIndicator || hasStandalone1006 ||
    hasExplicitCloseCode1006 || hasNotConnected;
}

function isRecord(value) {
  return value !== null && typeof value === 'object' && !Array.isArray(value);
}

function findNestedFailure(value) {
  if (!isRecord(value)) return null;
  if (value.success === false || value.isError === true) return value;

  const dataFailure = findNestedFailure(value.data);
  if (dataFailure) return dataFailure;

  const resultFailure = findNestedFailure(value.result);
  if (resultFailure) return resultFailure;

  return null;
}

function firstNonEmptyString(...values) {
  for (const value of values) {
    if (typeof value === 'string' && value.length > 0) return value;
  }
  return null;
}

function normalizeConditionText(value) {
  return String(value).replace(/_/g, ' ').replace(/\s+/g, ' ').trim();
}

function conditionMatchesResponseText(condition, responseText) {
  const normalizedCondition = normalizeConditionText(condition);
  const normalizedResponseText = normalizeConditionText(responseText);
  if (!normalizedCondition || !normalizedResponseText) return false;
  if (responseText.includes(condition) || normalizedResponseText.includes(normalizedCondition)) return true;
  if (normalizedCondition === 'already exists') return /\b(already|asset|level) exists\b/.test(normalizedResponseText);
  return false;
}

const explicitFailureAlternatives = [
  'already exists',
  'already_exists',
  'name_taken',
  'asset exists',
  'asset_exists',
  'level already exists',
  'level_already_exists',
  'not found',
  'not_found',
  'object_not_found',
  'actor_not_found',
  'actors not found',
  'asset_not_found',
  'node_not_found',
  'function_not_found',
  'property_not_found',
  'component_not_found',
  'class_not_found',
  'does not exist',
  'not exist',
  'not loaded',
  'not_loaded',
  'content_missing',
  'not in pie',
  'not_in_pie',
  'cannot enable',
  'not enabled',
  'not partitioned',
  'not_partitioned',
  'not available',
  // An editor without a renderer (-nullrhi) refuses work only a rendering editor can do, before changing anything.
  'no_renderer',
  'world partition',
  'sc_disabled'
];
const normalizedExplicitFailureAlternatives = explicitFailureAlternatives.map(normalizeConditionText);

function isExplicitFailureAlternative(condition) {
  const normalizedCondition = normalizeConditionText(condition);
  return explicitFailureAlternatives.some((alternative, index) => {
    const normalizedAlternative = normalizedExplicitFailureAlternatives[index];
    return condition.includes(alternative) || normalizedCondition.includes(normalizedAlternative);
  });
}

function findMatchedExplicitFailureAlternative(conditions, responseText) {
  for (const condition of conditions.slice(1)) {
    if (!isExplicitFailureAlternative(condition)) continue;
    if (conditionMatchesResponseText(condition, responseText)) return condition;
  }
  return null;
}

function getExpectationIntent(expectation) {
  const expectedCondition = conditionFromExpectation(expectation);
  const lowerExpected = expectedCondition.toLowerCase();
  const expectedConditions = splitExpectedConditions(lowerExpected);
  const primaryCondition = expectedConditions[0] ?? '';

  return {
    expectedCondition,
    lowerExpected,
    expectedConditions,
    primaryCondition,
    containsFailure: failureKeywords.some((word) => lowerExpected.includes(word)),
    containsSuccess: successKeywords.some((word) => lowerExpected.includes(word)),
    primaryExpectsSuccess: successKeywords.some((word) => primaryCondition.includes(word)),
    primaryExpectsFailure: failureKeywords.some((word) => primaryCondition.includes(word)),
    primaryExpectsTimeout: primaryCondition === 'timeout' || primaryCondition.includes('timeout')
  };
}

function normalizeResponseForEvaluation(response) {
  const normalized = normalizeMcpResponse(response);
  return { ...response, structuredContent: normalized.structuredContent, contentText: normalized.contentText };
}

function responseTextContext(response, outcome) {
  const actualMessage = outcome.actualMessage || response.message || null;
  const actualError = outcome.actualError || response.error || null;
  const contentText = typeof response.contentText === 'string'
    ? response.contentText
    : normalizeMcpResponse(response).contentText;
  const messageStr = (actualMessage || '').toString().toLowerCase();
  const errorStr = (actualError || '').toString().toLowerCase();
  const contentStr = contentText.toString().toLowerCase();

  return {
    actualMessage,
    actualError,
    contentText,
    messageStr,
    errorStr,
    contentStr,
    combined: `${messageStr} ${errorStr} ${contentStr}`
  };
}

function responseDetail(response) {
  if (response.isError) {
    return response.content?.map((entry) => ('text' in entry ? entry.text : JSON.stringify(entry))).join('\n');
  }
  if (response.structuredContent) return JSON.stringify(response.structuredContent);
  if (response.content?.length) {
    return response.content.map((entry) => ('text' in entry ? entry.text : JSON.stringify(entry))).join('\n');
  }
  return 'No structured response returned';
}

/**
 * A call that outlasts the editor's answer window is answered with its task (receipt.task, running or queued) while
 * Unreal keeps going. It is followed with manage_tools get_task_result (readTask) until the task ends or deadlineMs
 * passes, and judged on what the task answers, as a client following the receipt would: the call's own reply once it
 * is done, a failure when it ended without one (cancelled before it ran, or lost to an editor restart), and a
 * TASK_STILL_RUNNING failure when time ran out, since "still running" is no result. What it answers carries the task the
 * call was first answered with (answeredAsTask: taskId, state), so a case can assert it was answered as a task.
 *
 * With cancel ({ atProgress, send }), the task is cancelled once (send(taskId): manage_tools cancel_task) when a read
 * finds it running at atProgress (0-1) or past it, so the work is stopped part way, not before it began; it is then
 * followed until the stopped work's own reply arrives (a cancelled task keeps it as its outcome), and answeredAsTask
 * adds cancelledAtProgress and, when the task ended cancelled, stoppedWithinMs, the time from the cancel to that reply.
 */
export async function followTask(readTask, response, deadlineMs, pollMs = 3000, cancel) {
  const task = response?.structuredContent?.receipt?.task;
  if (!isRecord(task) || (task.state !== 'running' && task.state !== 'queued') || typeof task.taskId !== 'string') {
    return response;
  }
  console.log(`[TASK] ${task.taskId} ${task.state}; following it`);
  const answeredAsTask = { taskId: task.taskId, state: task.state };
  let cancelledAt;
  while (Date.now() < deadlineMs) {
    await new Promise((resolve) => setTimeout(resolve, Math.max(0, Math.min(pollMs, deadlineMs - Date.now()))));
    const read = await readTask(task.taskId).catch(() => null);
    if (read === null || isEditorBlocked(read)) continue;
    const content = normalizeMcpResponse(read).structuredContent;
    const found = isRecord(content?.result) ? content.result : content;
    if (!isRecord(found)) continue;
    if (cancel && cancelledAt === undefined && found.state === 'running' && typeof found.progress === 'number' && found.progress >= cancel.atProgress) {
      console.log(`[TASK] ${task.taskId} at ${found.progress}; cancelling it`);
      cancelledAt = Date.now();
      answeredAsTask.cancelledAtProgress = found.progress;
      await cancel.send(task.taskId).catch(() => null);
      continue;
    }
    if (found.state === 'running' || found.state === 'queued') continue;
    const outcome = found.outcome;
    // The cancel ends the task at once; the stopped work's own reply comes once it has stopped.
    if (cancelledAt !== undefined && found.state === 'cancelled' && !isRecord(outcome)) continue;
    // Only a task the cancel ended was stopped; one that ran on to its end (the cancel came too late) was not.
    if (cancelledAt !== undefined && found.state === 'cancelled') answeredAsTask.stoppedWithinMs = Date.now() - cancelledAt;
    if (isRecord(outcome)) {
      const structuredContent = { ...outcome, operation: 'execute' };
      const text = `${outcome.message ?? ''}\n\n${JSON.stringify(structuredContent)}`;
      return { isError: outcome.success !== true, structuredContent, content: [{ type: 'text', text }], answeredAsTask };
    }
    const message = typeof found.message === 'string' ? found.message : `Task ${task.taskId} ended ${found.state} without a result.`;
    return { isError: true, structuredContent: { ...found, success: false, message }, content: [{ type: 'text', text: message }], answeredAsTask };
  }
  const message = `Task ${task.taskId} was still running when the case's time ran out.`;
  return { ...response, isError: true, content: [{ type: 'text', text: message }], answeredAsTask,
    structuredContent: { ...response.structuredContent, success: false, errorCode: 'TASK_STILL_RUNNING', message } };
}

/**
 * A job polled by its id (package_project's jobId read with package_status): repeatWhile: { path, equals, pollMs } calls
 * the case again while the reply's value at path equals that value, until the case's time runs out, and is judged on
 * the last reply.
 */
export async function repeatWhileOutcome(call, response, repeatWhile, deadlineMs) {
  let latest = response;
  while (Date.now() < deadlineMs && resolveResponsePath(normalizeMcpResponse(latest), repeatWhile.path) === repeatWhile.equals) {
    await new Promise(r => setTimeout(r, repeatWhile.pollMs ?? 10000));
    latest = await call();
  }
  return latest;
}

/**
 * A case's minEngine ('5.7') names the oldest engine whose behaviour it judges: on an older editor it is skipped, with
 * what depends on it. engineVersion is what inspect get_project_settings answers (5.8.3-58210709+UE5); one that cannot
 * be read is not older, and the case is judged as usual.
 */
export function engineBefore(engineVersion, minEngine) {
  const parts = (text) => String(text ?? '').match(/^(\d+)\.(\d+)/)?.slice(1).map(Number);
  const have = parts(engineVersion);
  const want = parts(minEngine);
  if (!have || !want) return false;
  return have[0] < want[0] || (have[0] === want[0] && have[1] < want[1]);
}

function getTestCaseTimeoutMs(testCase) {
  return Number(process.env.UNREAL_MCP_TEST_CASE_TIMEOUT_MS ?? testCase.timeoutMs ?? testCase.arguments?.timeoutMs ?? '5000');
}

export function getResponseOutcome(response) {
  const structuredContent = isRecord(response?.structuredContent) ? response.structuredContent : {};
  const nestedFailure = findNestedFailure(structuredContent);
  const structuredSuccess = nestedFailure
    ? false
    : (typeof structuredContent.success === 'boolean' ? structuredContent.success : undefined);
  const actualSuccess = structuredSuccess ?? !(response?.isError || structuredContent.isError);
  const errorSource = nestedFailure ?? structuredContent;

  return {
    structuredContent,
    nestedFailure,
    structuredSuccess,
    actualSuccess,
    actualError: firstNonEmptyString(errorSource.error, errorSource.errorCode, structuredContent.error),
    actualMessage: firstNonEmptyString(errorSource.message, structuredContent.message)
  };
}

function isBridgeDisconnectedSignal(value) {
  const text = collectResponseText(value).toLowerCase();
  if (!text) return false;
  return bridgeDisconnectedIndicators.some((indicator) => text.includes(indicator));
}

async function persistResults(toolName, results) {
  await fs.mkdir(reportsDir, { recursive: true });
  const timestamp = new Date().toISOString().replace(/[:]/g, '-');
  const resultsPath = path.join(reportsDir, `${toolName}-test-results-${timestamp}.json`);
  const serializable = results.map((result) => ({
    scenario: result.scenario,
    toolName: result.toolName,
    arguments: result.arguments,
    expected: result.expected,
    status: result.status,
    durationMs: result.durationMs,
    detail: result.detail,
    responseSuccess: result.responseSuccess,
    responseIsError: result.responseIsError,
    responseError: result.responseError,
    responseMessage: result.responseMessage
  }));
  await fs.writeFile(resultsPath, JSON.stringify({ generatedAt: new Date().toISOString(), toolName, results: serializable }, null, 2));
  return resultsPath;
}

function summarize(toolName, results, resultsPath) {
  const totals = results.reduce((acc, result) => { acc.total += 1; acc[result.status] = (acc[result.status] ?? 0) + 1; return acc; }, { total: 0, passed: 0, failed: 0, skipped: 0 });
  console.log('\n' + '='.repeat(60));
  console.log(`${toolName} Test Summary`);
  console.log('='.repeat(60));
  console.log(`Total cases: ${totals.total}`);
  console.log(`✅ Passed: ${totals.passed ?? 0}`);
  console.log(`❌ Failed: ${totals.failed ?? 0}`);
  console.log(`⏭️  Skipped: ${totals.skipped ?? 0}`);
  if (totals.passed && totals.total > 0) console.log(`Pass rate: ${((totals.passed / totals.total) * 100).toFixed(1)}%`);
  console.log(`Results saved to: ${resultsPath}`);
  console.log('='.repeat(60));
}

/**
 * Evaluates whether a test case passed based on expected outcome
 */
export function evaluateExpectation(testCase, response) {
  const expectation = testCase.expected;
  const {
    expectedCondition,
    lowerExpected,
    expectedConditions,
    primaryCondition,
    containsFailure,
    containsSuccess,
    primaryExpectsSuccess,
    primaryExpectsFailure
  } = getExpectationIntent(expectation);

  const responseOutcome = getResponseOutcome(response);
  const structuredSuccess = responseOutcome.structuredSuccess;
  const actualSuccess = responseOutcome.actualSuccess;
  const { actualError, actualMessage, messageStr, errorStr, contentStr, combined } = responseTextContext(response, responseOutcome);
  const isObjectExpectation = typeof expectation === 'object' && expectation !== null;
  const serializedResponse = JSON.stringify(response).toLowerCase();
  const hasSpecificFailureAlternative = expectedConditions.some(
    (condition, index) =>
      index > 0 &&
      condition !== 'error' &&
      !successKeywords.some((keyword) => condition.includes(keyword))
  );
  const matchedExplicitFailureAlternative = !actualSuccess && primaryExpectsSuccess
    ? findMatchedExplicitFailureAlternative(expectedConditions, combined)
    : null;

  // Hard placeholder signals must fail before success alternatives are evaluated.
  // Engine capability fallbacks such as "unsupported" or "not available" remain
  // valid only when the expectation explicitly allows them. Restrict the hard
  // list to placeholder-shaped indicators that are uniquely tied to
  // not-yet-implemented actions, not the bare token "unknown" (which would
  // also match legitimate "Unknown subAction." dispatcher errors and other
  // surface messages).
  const hardPluginFailureIndicators = ['does not match prefix', 'not implemented', 'not_implemented'];
  const hardPluginFailureText = `${messageStr} ${errorStr}`;
  const hasHardPluginFailure = hardPluginFailureIndicators.some(term => hardPluginFailureText.includes(term));
  if (primaryExpectsSuccess && hasHardPluginFailure) {
    return {
      passed: false,
      reason: `Expected success but plugin reported failure: ${actualMessage || actualError}`
    };
  }

  // Object expectations can intentionally assert exact controlled error codes
  // (for example NOT_PARTITIONED guards). Honor those before the generic
  // "expected success" rejection below so tests don't need broad `error|...`
  // strings that can mask unrelated failures.
  if (isObjectExpectation && !actualSuccess && expectation.errorPattern) {
    // A | separates codes any one of which may answer (a refusal that differs by engine version).
    const patterns = String(expectation.errorPattern).toLowerCase().split('|');
    if (patterns.some((pattern) => serializedResponse.includes(pattern) || combined.includes(pattern))) {
      return { passed: true, reason: `Error pattern matched: ${expectation.errorPattern}` };
    }
    return { passed: false, reason: `Error pattern not matched: ${expectation.errorPattern}` };
  }

  // Pipe alternatives can intentionally allow specific idempotent failure
  // outcomes such as `success|already exists` and cleanup cases like
  // `success|not found`. Keep rejecting broad fallbacks like `success|error`.
  if (matchedExplicitFailureAlternative) {
    return { passed: true, reason: `Expected explicit failure alternative met: ${matchedExplicitFailureAlternative}` };
  }

  // CRITICAL: If response explicitly indicates an error (isError: true or structuredContent.success: false
  // or structuredContent.isError: true) and the PRIMARY expectation is success (not just a fallback alternative),
  // FAIL immediately. This prevents false positives where tests like "success|handled|error" pass even when
  // the engine returns success: false.
  if ((response.isError === true || response.structuredContent?.isError === true || structuredSuccess === false) && !primaryExpectsFailure) {
    const errorReason = actualError || actualMessage || response.error || response.message || 'Unknown error';
    return {
      passed: false,
      reason: `Response indicates error but test expected success (primary intent: ${primaryCondition}): ${errorReason}`
    };
  }

  // CRITICAL FIX: Detect infrastructure errors that should FAIL tests even if
  // structuredContent.success is true or the expectation allows success as fallback.
  // This prevents false positives where tests like "error|success|handled" pass
  // even when the engine returns NO_NAVMESH, NOT_FOUND, NO_COMPONENT, etc.
  // Note: 'actor_not_found' is a valid error for negative tests - do NOT add it here
  // as that would fail tests that expect actor_not_found as the error.
  const hasInfrastructureError = infrastructureErrorCodes.some(code =>
    errorStr === code || errorStr.includes(code) || messageStr.includes(code)
  );

  if (hasInfrastructureError && !primaryExpectsFailure) {
    return {
      passed: false,
      reason: `Infrastructure error detected but test expected success (primary intent: ${primaryCondition}): ${actualError || actualMessage}`
    };
  }

  // CRITICAL FIX: Detect crash/connection loss in error responses that should FAIL tests
  // unless explicitly expected. This prevents false positives where tests like "error|notfound"
  // pass on crash because "error" matches any error message.
  // IMPORTANT: Only check crash indicators when response indicates FAILURE. A success response
  // that contains "disconnect" (like "Disconnect operation completed.") is NOT a crash.
  // CRITICAL FIX: Also detect "not connected" messages that indicate bridge disconnection
  // FIX: Only check for crash indicators if response is NOT a success (success: true)
  // This prevents false positives where "Node disconnection partial" (a valid success message)
  // incorrectly matches "disconnect" as a substring.
  const hasCrashIndicator = hasCrashConnectionSignal({
    errorText: errorStr,
    messageText: messageStr,
    contentText: contentStr,
    includeDisconnect: !actualSuccess
  });

  // Only fail on crash indicators if response is NOT successful.
  // "Node disconnection partial" is a SUCCESS message, not a crash indicator.
  const isActuallyCrash = hasCrashIndicator && !actualSuccess;

  const explicitlyExpectsCrash = lowerExpected.includes('disconnect') ||
    lowerExpected.includes('crash') ||
    lowerExpected.includes('connection lost') ||
    lowerExpected.includes('ue_not_connected') ||
    lowerExpected.includes('not connected');

  // Only treat as crash if response indicates failure AND crash indicators found
  if (isActuallyCrash && !explicitlyExpectsCrash) {
    return {
      passed: false,
      reason: `Crash/connection loss detected but test did not expect it: ${actualError || actualMessage}`
    };
  }

  // CRITICAL FIX: Detect timeout in structured responses that should FAIL tests
  // unless "timeout" is the PRIMARY expectation. This prevents false positives where
  // tests like "error" or "error|timeout" pass on timeout when the timeout is an
  // infrastructure failure, not a validation error.
  // IMPORTANT: Use word-boundary matching to avoid false positives from "timeoutMs"
  // in valid parameter lists (e.g., "Valid params: action, name, path, timeoutMs").
  // A reply that succeeded did not time out: one that carries editor log lines (get_editor_focus quotes the recent
  // log, where "HTTP header read timeout" can appear) is not a timeout either.
  const hasTimeout = !actualSuccess && (/\btimeout\b/i.test(combined) || combined.includes('timed out'));
  const explicitlyExpectsTimeout = primaryCondition === 'timeout' || primaryCondition.includes('timeout');

  if (hasTimeout && !explicitlyExpectsTimeout) {
    return {
      passed: false,
      reason: `Timeout detected (infrastructure failure) but test did not expect timeout as primary condition (expected: ${primaryCondition}): ${actualError || actualMessage}`
    };
  }

  // CRITICAL FIX: Detect attachment failure for add_*_volume actions.
  // When a volume is created but attachment fails (e.g., static volume to movable actor),
  // the test should FAIL because the requested attachment did not succeed.
  const attachmentSucceeded = response.structuredContent?.attachmentSucceeded;
  if (attachmentSucceeded === false && primaryExpectsSuccess && !lowerExpected.includes('attachment failed')) {
    return {
      passed: false,
      reason: `Attachment failed for volume operation: ${actualMessage}. Volume was created but could not be attached to target actor.`
    };
  }

  if (isObjectExpectation && actualSuccess && expectation.successPattern) {
    const pattern = String(expectation.successPattern).toLowerCase();
    if (serializedResponse.includes(pattern) || combined.includes(pattern)) {
      return { passed: true, reason: `Success pattern matched: ${expectation.successPattern}` };
    }
    return { passed: false, reason: `Success pattern not matched: ${expectation.successPattern}` };
  }

  // Handle multi-condition expectations using "or" or pipe separators
  // e.g., "success or LOAD_FAILED" or "success|no_instances|load_failed"
  if (expectedConditions.length > 1) {
    for (const condition of expectedConditions) {
      if (successKeywords.some((kw) => condition.includes(kw)) && actualSuccess === true) {
        return { passed: true, reason: JSON.stringify(response.structuredContent) };
      }
      if (condition === 'handled' && response.structuredContent && response.structuredContent.handled === true) {
        return { passed: true, reason: 'Handled gracefully' };
      }

      // Special-case timeout expectations so that MCP transport timeouts
      // (e.g. "Request timed out") satisfy conditions where "timeout" is
      // the PRIMARY expected outcome (not just an alternative).
      // This prevents false positives where "error|timeout" passes on timeout
      // when the primary expectation is actually "error" (validation failure).
      // Use word-boundary matching to avoid false positives from "timeoutMs"
      if ((condition === 'timeout' || condition.includes('timeout')) && primaryCondition === condition) {
        if (/\btimeout\b/i.test(combined) || combined.includes('timed out')) {
          return { passed: true, reason: `Expected timeout condition met: ${condition}` };
        }
      }

      // CRITICAL FIX: Only match failure keywords in response if PRIMARY intent expects failure
      // This prevents false positives where "success|handled|object_not_found" passes when
      // response is success=false with "object_not_found" error - primary was "success"!
      const conditionIsFailure = failureKeywords.some((kw) => condition.includes(kw));
      const conditionIsSuccess = successKeywords.some((kw) => condition.includes(kw));

      // CRITICAL FIX: If condition is "error" and response.isError is true, match it
      // This handles cases where the error message doesn't contain the word "error" but
      // isError: true clearly indicates an error state.
      if (
        condition === 'error' &&
        !hasSpecificFailureAlternative &&
        (response.isError === true || response.structuredContent?.isError === true)
      ) {
        return { passed: true, reason: `Expected condition met: isError=true` };
      }
      if (condition === 'error' && hasSpecificFailureAlternative) {
        continue;
      }

      // Only allow substring match if:
      // 1. Condition is a success keyword AND actualSuccess is true, OR
      // 2. Condition is a failure keyword AND primary expects failure, OR
      // 3. Condition is neither success nor failure keyword (neutral like "handled")
      if (combined.includes(condition)) {
        if (conditionIsSuccess && actualSuccess === true) {
          return { passed: true, reason: `Expected condition met: ${condition}` };
        }
        if (conditionIsFailure && primaryExpectsFailure) {
          return { passed: true, reason: `Expected condition met: ${condition}` };
        }
        if (!conditionIsSuccess && !conditionIsFailure) {
          // Neutral keyword (like "handled") - but still require that actualSuccess matches primary intent
          if ((primaryExpectsSuccess && actualSuccess === true) || (primaryExpectsFailure && actualSuccess === false)) {
            return { passed: true, reason: `Expected condition met: ${condition}` };
          }
        }
      }
    }
    // If none of the OR/pipe conditions matched, it's a failure
    return { passed: false, reason: `None of the expected conditions matched: ${expectedCondition}` };
  }

  // Also flag common automation/plugin failure phrases.
  // Placeholder/not-implemented responses must never satisfy success tests.
  // Keep "unknown" in the broader list because it appears in legitimate
  // dispatcher messages (e.g. "Unknown subAction."), but the hard short-circuit
  // above intentionally excludes it so capability fallbacks are not over-rejected.
  const pluginFailureIndicators = ['does not match prefix', 'unknown', 'unavailable', 'unsupported', 'not implemented', 'not_implemented'];
  const pluginFailureText = `${messageStr} ${errorStr}`;
  const hasPluginFailure = pluginFailureIndicators.some(term => pluginFailureText.includes(term));

  if (!containsFailure && hasPluginFailure) {
    return {
      passed: false,
      reason: `Expected success but plugin reported failure: ${actualMessage || actualError}`
    };
  }

  // CRITICAL: Check if message says "failed" but success is true (FALSE POSITIVE)
  // A count of none ("21 compiled: 0 failed, 8 flagged") reports no failure.
  if (actualSuccess && (
    messageStr.replace(/\b0 failed\b/g, '').includes('failed') ||
    messageStr.includes('python execution failed') ||
    errorStr.includes('failed')
  )) {
    return {
      passed: false,
      reason: `False positive: success=true but message indicates failure: ${actualMessage}`
    };
  }

  // CRITICAL FIX: UE_NOT_CONNECTED errors should ALWAYS fail tests unless explicitly expected
  if (actualError === 'UE_NOT_CONNECTED') {
    const explicitlyExpectsDisconnection = lowerExpected.includes('not connected') ||
      lowerExpected.includes('ue_not_connected') ||
      lowerExpected.includes('disconnected');
    if (!explicitlyExpectsDisconnection) {
      return {
        passed: false,
        reason: `Test requires Unreal Engine connection, but got: ${actualError} - ${actualMessage}`
      };
    }
  }

  // For tests that expect specific error types, validate the actual error matches
  const expectedFailure = containsFailure && !containsSuccess;
  if (expectedFailure && !actualSuccess) {
    // Test expects failure and got failure - but verify it's the RIGHT kind of failure
    const lowerReason = actualMessage?.toLowerCase() || actualError?.toLowerCase() || contentStr || '';

    // Check for specific error types (not just generic "error" keyword)
    // Include security-related keywords for path traversal / injection tests
    // Include engine-specific error codes (OBJECT_NOT_FOUND, ACTOR_NOT_FOUND)
    // Support both lowercase (for readability) and uppercase (engine output) variants
    // CRITICAL FIX: Include plural forms like 'actors not found' to match 'actor_not_found'
    // The engine may return "Actors not found" (plural) for batch operations
    const specificErrorTypes = ['not found', 'not_found', 'invalid', 'missing', 'already exists', 'does not exist', 'sc_disabled', 'invalid_path', 'security', 'blocked', 'violation', 'object_not_found', 'actor_not_found', 'actors not found', 'CLASS_NOT_FOUND', 'ACTOR_NOT_FOUND', 'OBJECT_NOT_FOUND', 'COMPONENT_NOT_FOUND', 'PHYSICS_FAILED', 'FUNCTION_NOT_FOUND', 'NOT_FOUND', 'PROPERTY_NOT_FOUND'];
    const expectedErrorType = specificErrorTypes.find(type => lowerExpected.includes(type.toLowerCase()));
    // Normalize underscores/spaces for comparison (engine may return NOT_FOUND or "not found")
    const normalizedReason = lowerReason.replace(/_/g, ' ');
    const normalizedExpected = expectedErrorType ? expectedErrorType.toLowerCase().replace(/_/g, ' ') : '';
    let errorTypeMatch = expectedErrorType ?
      (normalizedReason.includes(normalizedExpected) || lowerReason.includes(expectedErrorType.toLowerCase()) || lowerReason.includes(expectedErrorType.toUpperCase())) :
      failureKeywords.some(keyword => lowerExpected.includes(keyword) && lowerReason.includes(keyword));

    // Also check detail field if main error check failed (handles wrapped exceptions)
    if (!errorTypeMatch && response.detail && typeof response.detail === 'string') {
      const lowerDetail = response.detail.toLowerCase();
      if (expectedErrorType) {
        if (lowerDetail.includes(expectedErrorType)) errorTypeMatch = true;
      } else {
        // If no specific error type, just check if detail contains expected string
        if (lowerDetail.includes(lowerExpected)) errorTypeMatch = true;
      }
    }

    // If expected outcome specifies an error type, actual error should match it
    if (lowerExpected.includes('not found') || lowerExpected.includes('not_found') || lowerExpected.includes('invalid') ||
      lowerExpected.includes('missing') || lowerExpected.includes('already exists') ||
      lowerExpected.includes('sc_disabled') || lowerExpected.includes('security') ||
      lowerExpected.includes('blocked') || lowerExpected.includes('violation') ||
      lowerExpected.includes('object_not_found') || lowerExpected.includes('actor_not_found') ||
      lowerExpected.includes('actors not found') ||  // CRITICAL FIX: Handle plural form
      lowerExpected.includes('class_not_found') || lowerExpected.includes('component_not_found') ||
      lowerExpected.includes('physics_failed') || lowerExpected.includes('function_not_found') ||
      lowerExpected.includes('property_not_found')) {

      // CRITICAL FIX: Special handling for actor_not_found vs "actors not found" (plural)
      // The engine may return "Actors not found" for batch operations even for single actor
      if ((lowerExpected.includes('actor_not_found') || lowerExpected.includes('actors not found')) &&
          (normalizedReason.includes('actors not found') || normalizedReason.includes('actor not found'))) {
        return { passed: true, reason: `Expected error type matched (actor/actors not found): ${actualMessage || actualError}` };
      }

      const passed = errorTypeMatch;
      const reason = responseDetail(response);
      return { passed, reason };
    }
  }

  // Default evaluation logic
  const passed = expectedFailure ? !actualSuccess : !!actualSuccess;
  const reason = responseDetail(response);
  return { passed, reason };
}

export function summarizeResponseForReport(response) {
  const outcome = getResponseOutcome(response);
  return {
    responseSuccess: typeof outcome.structuredSuccess === 'boolean' ? outcome.structuredSuccess : undefined,
    responseIsError: response?.isError === true || outcome.structuredContent.isError === true || outcome.nestedFailure !== null,
    responseError: outcome.actualError ?? undefined,
    responseMessage: outcome.actualMessage ?? undefined
  };
}

// Whether a parameter sent with this value asks for the consent it can raise: the plugin's rule (AsksFor in
// McpPrequeueRecordPolicy.cpp), where null, false and an empty list or object ask for nothing.
const asksFor = (value) => value !== undefined && value !== null && value !== false
  && !(typeof value === 'object' && Object.keys(value).length === 0);
const CONSENT_RANK = { none: 0, explicit: 1, elevated: 2 };

// The consent grant a {tool}.{action}'s record demands, stricter for a parameter the call sends that raises it, or
// undefined when it demands none. The test author is the acknowledging human, so a call without its own `consent`
// carries this one; `consent: null` sends none.
let consentByAction;
function recordConsent(tool, action, args) {
  if (consentByAction === undefined) {
    const registryPath = path.join(repoRoot, 'src/tools/catalog/capabilities/generated/canonical-registry.generated.json');
    consentByAction = new Map();
    for (const record of JSON.parse(readFileSync(registryPath, 'utf8')).records) {
      if (record.policy.consent === 'none' && record.policy.consentRaisedBy === undefined) continue;
      for (const legacy of record.legacyIds) consentByAction.set(`${legacy.tool}.${legacy.action}`, record);
    }
  }
  const record = consentByAction.get(`${tool}.${action}`);
  if (record === undefined) return undefined;
  const acknowledge = Object.entries(record.policy.consentRaisedBy ?? {})
    .filter(([param]) => asksFor(args[param]))
    .reduce((held, [, mode]) => (CONSENT_RANK[mode] > CONSENT_RANK[held] ? mode : held), record.policy.consent);
  return acknowledge === 'none' ? undefined : { capability: record.id, acknowledge };
}

// The native door accepts only a nonce describe minted for the grant's capability, once. A grant the case or the
// record supplies without one gets a fresh nonce from describe; its capability and acknowledgement stay as written,
// so a deliberately wrong grant still meets its own refusal.
async function withMintedNonce(client, consent) {
  if (!isRecord(consent) || typeof consent.nonce === 'string' || typeof consent.capability !== 'string') return consent;
  const reply = await client.callTool({ name: 'unreal', arguments: { operation: 'describe', capability: consent.capability } });
  const nonce = normalizeMcpResponse(reply).structuredContent?.consentGrant?.nonce;
  return typeof nonce === 'string' ? { ...consent, nonce } : consent;
}

export function createToolCaller(client, { useProgressTimeouts = false } = {}) {
  return async function callToolOnce(callOptions, baseTimeoutMs) {
    const configuredDefault = Number(process.env.UNREAL_MCP_TEST_CALL_TIMEOUT_MS ?? '60000');
    const envDefault = Number.isFinite(configuredDefault) && configuredDefault > 0
      ? Math.min(Math.trunc(configuredDefault), MAX_GATEWAY_TIMEOUT_MS)
      : 60_000;
    const explicitTimeout = callOptions?.name === 'unreal'
      ? callOptions?.arguments?.options?.timeoutMs
      : callOptions?.arguments?.timeoutMs ?? callOptions?.arguments?.params?.timeoutMs;
    const parsedTimeout = Number(explicitTimeout);
    const perCall = Number.isFinite(parsedTimeout) && parsedTimeout > 0
      ? Math.trunc(parsedTimeout)
      : undefined;
    const base = typeof baseTimeoutMs === 'number' && Number.isFinite(baseTimeoutMs) && baseTimeoutMs > 0
      ? baseTimeoutMs
      : (perCall ?? envDefault);
    const serverTimeoutMs = Math.min(Math.trunc(base), MAX_GATEWAY_TIMEOUT_MS);
    const clientTimeoutMs = useProgressTimeouts
      ? Number(process.env.UNREAL_MCP_TEST_CLIENT_TIMEOUT_MS ?? '300000') || 300000
      : serverTimeoutMs;
    const timeoutLabel = useProgressTimeouts
      ? `server timeout: ${serverTimeoutMs}ms, client timeout: ${clientTimeoutMs}ms`
      : `timeout ${clientTimeoutMs}ms`;

    const gatewayCall = callOptions.name === 'unreal'
      ? callOptions
      : toGatewayCall(callOptions.name, callOptions.arguments ?? {});
    // Consent is an execute envelope sibling carried at the CASE level (never
    // inside `arguments`), so the parameter audit never mistakes it for an
    // action param. Attach it to whichever form produced the gateway request.
    const consent = await withMintedNonce(client, callOptions.consent === undefined && callOptions.name !== 'unreal'
      ? recordConsent(callOptions.name, callOptions.arguments?.action, callOptions.arguments ?? {})
      : callOptions.consent);
    if (isRecord(consent)) {
      gatewayCall.arguments = { ...gatewayCall.arguments, consent };
    }
    // Execute options a case states for itself (expect, require) ride at the case level for the
    // same reason: inside `arguments` they would read as action params, which the gateway refuses.
    if (isRecord(callOptions.options)) {
      gatewayCall.arguments = { ...gatewayCall.arguments, options: { ...gatewayCall.arguments.options, ...callOptions.options } };
    }
    const outgoing = withServerTimeout(gatewayCall, serverTimeoutMs);
    const callTarget = outgoing.name === 'unreal' && typeof outgoing.arguments?.tool === 'string'
      ? `${outgoing.name}:${outgoing.arguments.tool}`
      : outgoing.name;
    console.log(`[CALL] ${callTarget} (${timeoutLabel})`);
    const calledAt = Date.now();
    const callPromise = client.callTool(outgoing, { timeout: clientTimeoutMs });

    let timeoutId;
    const timeoutPromise = new Promise((_, rej) => {
      timeoutId = setTimeout(() => rej(new Error(`Local test runner timeout after ${clientTimeoutMs}ms`)), clientTimeoutMs);
      if (timeoutId && typeof timeoutId.unref === 'function') {
        timeoutId.unref();
      }
    });

    try {
      const response = await Promise.race([callPromise, timeoutPromise]);
      const readTask = (taskId) => client.callTool(toGatewayCall('manage_tools', { action: 'get_task_result', taskId }), { timeout: 60_000 });
      const cancel = isRecord(callOptions.cancelTask)
        ? { atProgress: Number(callOptions.cancelTask.atProgress ?? 0), send: (taskId) => client.callTool(toGatewayCall('manage_tools', { action: 'cancel_task', taskId }), { timeout: 60_000 }) }
        : undefined;
      const answered = await followTask(readTask, response, calledAt + Math.max(clientTimeoutMs, base), callOptions.cancelTask?.pollMs ?? 3000, cancel);
      // EDITOR_BLOCKED is answered before the call runs, while the editor is held (a long frame on a software GPU, a
      // modal); the refusal asks to send the call again once it is free, as a client following it does.
      if (isEditorBlocked(answered) && (callOptions.blockedSince ?? Date.now()) + EDITOR_BLOCKED_BUDGET_MS > Date.now()) {
        console.log(`[BLOCKED] the editor is held; sending ${callTarget} again in 5 s`);
        await new Promise((resolve) => setTimeout(resolve, 5000));
        return callToolOnce({ ...callOptions, blockedSince: callOptions.blockedSince ?? Date.now() }, baseTimeoutMs);
      }
      return answered;
    } finally {
      if (timeoutId) clearTimeout(timeoutId);
    }
  };
}

const EDITOR_BLOCKED_BUDGET_MS = 180_000;

function isEditorBlocked(response) {
  const content = response?.structuredContent;
  return content?.errorCode === 'EDITOR_BLOCKED' || content?.error === 'EDITOR_BLOCKED'
    || (Array.isArray(response?.content) && response.content.some((part) => typeof part?.text === 'string' && part.text.startsWith('Error [EDITOR_BLOCKED]')));
}

// The server under test is the stdio proxy, so the editor must be serving its native /mcp endpoint.
function nativeEndpointTarget() {
  const url = new URL(process.env.UNREAL_MCP_URL ?? 'http://127.0.0.1:3000/mcp');
  return { host: url.hostname, ports: [Number(url.port) || 80] };
}

async function waitForAnyPort(host, ports, timeoutMs = 10000) {
  const start = Date.now();
  while (Date.now() - start < timeoutMs) {
    for (const port of ports) {
      try {
        await new Promise((resolve, reject) => {
          const sock = new net.Socket();
          let settled = false;
          sock.setTimeout(1000);
          sock.once('connect', () => { settled = true; sock.destroy(); resolve(true); });
          sock.once('timeout', () => { if (!settled) { settled = true; sock.destroy(); reject(new Error('timeout')); } });
          sock.once('error', () => { if (!settled) { settled = true; sock.destroy(); reject(new Error('error')); } });
          sock.connect(port, host);
        });
        console.log(`✅ Native /mcp appears to be listening on ${host}:${port}`);
        return port;
      } catch {
        // Ignore and try the next port until the overall timeout expires.
      }
    }
    await new Promise((resolve) => setImmediate(resolve));
  }
  throw new Error(`Timed out waiting for native /mcp on ports: ${ports.join(',')}`);
}

async function getLatestMtime(dir) {
  let latest = 0;
  try {
    const entries = await fs.readdir(dir, { withFileTypes: true });
    for (const entry of entries) {
      const fullPath = path.join(dir, entry.name);
      if (entry.isDirectory()) {
        const child = await getLatestMtime(fullPath);
        if (child > latest) latest = child;
      } else {
        try {
          const stat = await fs.stat(fullPath);
          const mtime = stat.mtimeMs || 0;
          if (mtime > latest) latest = mtime;
        } catch {
          // Ignore files that disappear while scanning mtimes.
        }
      }
    }
  } catch {
    // Ignore missing directories when deciding whether dist is stale.
  }
  return latest;
}

// A failed build used to fall through to running src/ with ts-node, so `npm
// test` could report a full green while dist/ was broken or absent -- the
// artifact the package actually ships. A build that was attempted and FAILED
// is a defect, so it stops the run unless the caller says otherwise. Choosing
// source deliberately (stale dist, UNREAL_MCP_NO_AUTO_BUILD) is unaffected:
// that path never calls this.
function onBuildFailure(buildErr) {
  if (process.env.UNREAL_MCP_ALLOW_TS_FALLBACK === '1') {
    console.warn('Build failed — UNREAL_MCP_ALLOW_TS_FALLBACK=1, running TypeScript source instead:', String(buildErr));
    return;
  }
  const fatal = new Error(
    `Build failed, so dist/ was not tested: ${String(buildErr)}
` +
    'Fix the build, or set UNREAL_MCP_ALLOW_TS_FALLBACK=1 to run TypeScript source and accept that dist/ is unverified.',
  );
  // The stat/mtime try block encloses the build call, so without this marker
  // its catch would swallow the refusal and fall back regardless.
  fatal.isBuildFailure = true;
  throw fatal;
}

async function runNpmBuild() {
  const { spawn } = await import('node:child_process');
  await new Promise((resolve, reject) => {
    const npmCmd = process.platform === 'win32' ? 'npm.cmd' : 'npm';
    const child = process.platform === 'win32'
      ? spawn(`${npmCmd} run build`, { cwd: repoRoot, stdio: 'inherit', shell: true })
      : spawn(npmCmd, ['run', 'build'], { cwd: repoRoot, stdio: 'inherit' });
    child.on('close', (code) => (code === 0 ? resolve() : reject(new Error(`Build failed with code ${code}`))));
    child.on('error', (err) => reject(err));
  });
}

async function resolveServerLaunch() {
  const distPath = path.join(repoRoot, 'dist', 'cli.js');
  const srcDir = path.join(repoRoot, 'src');
  let useDist = false;
  let distExists = false;

  try {
    await fs.access(distPath);
    distExists = true;
  } catch {
    distExists = false;
  }

  if (process.env.UNREAL_MCP_FORCE_DIST === '1') {
    useDist = true;
    console.log('Forcing use of dist build via UNREAL_MCP_FORCE_DIST=1');
  } else if (distExists) {
    try {
      const distStat = await fs.stat(distPath);
      const srcLatest = await getLatestMtime(srcDir);
      const srcIsNewer = srcLatest > (distStat.mtimeMs || 0);
      const autoBuildEnabled = process.env.UNREAL_MCP_AUTO_BUILD === '1';
      const autoBuildDisabled = process.env.UNREAL_MCP_NO_AUTO_BUILD === '1';
      if (srcIsNewer) {
        if (!autoBuildEnabled && !autoBuildDisabled) {
          console.log('Detected newer source files than dist; attempting automatic build to refresh dist/ (set UNREAL_MCP_NO_AUTO_BUILD=1 to disable)');
        }
        if (autoBuildEnabled || !autoBuildDisabled) {
          try {
            await runNpmBuild();
            console.log('Build succeeded — using dist/ for live tests');
            useDist = true;
          } catch (buildErr) {
            onBuildFailure(buildErr);
            useDist = false;
          }
        } else {
          console.log('Detected newer source files than dist but automatic build is disabled.');
          console.log('Set UNREAL_MCP_AUTO_BUILD=1 to enable automatic builds, or run `npm run build` manually.');
          useDist = false;
        }
      } else {
        useDist = true;
        console.log('Using built dist for live tests');
      }
    } catch (buildErr) {
      if (buildErr?.isBuildFailure === true) throw buildErr;
      console.warn('Could not stat dist/src — falling back to TypeScript source for live tests:', String(buildErr));
      useDist = false;
      console.log('Preferring TypeScript source for tests to pick up local changes (set UNREAL_MCP_FORCE_DIST=1 to force dist)');
    }
  } else {
    console.log('dist not found — attempting to run `npm run build` to produce dist/ for live tests');
    try {
      await runNpmBuild();
      useDist = true;
      console.log('Build succeeded — using dist/ for live tests');
    } catch (buildErr) {
      onBuildFailure(buildErr);
      useDist = false;
    }
  }

  if (!useDist) {
    return {
      command: process.env.UNREAL_MCP_SERVER_CMD ?? 'npx',
      args: ['ts-node-esm', path.join(repoRoot, 'src', 'cli.ts')]
    };
  }

  return {
    command: process.env.UNREAL_MCP_SERVER_CMD ?? serverCommand,
    args: process.env.UNREAL_MCP_SERVER_ARGS?.split(',') ?? serverArgs
  };
}

async function createConnectedClient(clientName, waitMs) {
  const { host, ports } = nativeEndpointTarget();
  console.log(`Waiting up to ${waitMs}ms for native /mcp on ${host}:${ports.join(',')}`);
  try {
    await waitForAnyPort(host, ports, waitMs);
  } catch (err) {
    throw new Error(`Native /mcp did not become available before tests started (is Enable Native MCP Server on?): ${err.message}`);
  }

  const launch = await resolveServerLaunch();
  const transport = new StdioClientTransport({
    command: launch.command,
    args: launch.args,
    cwd: serverCwd,
    stderr: 'inherit',
    env: serverEnv
  });
  const client = new Client({ name: clientName, version: '1.0.0' });

  await client.connect(transport);
  await client.listTools({});
  console.log('✅ Connected to Unreal MCP Server\n');

  return { transport, client };
}

const capturedPlaceholderPattern = /\$\{captured:([^}]+)\}/g;
/** @type {(captureKey: string) => void} */
const noopMissingCapture = () => {};

/**
 * Resolves ${captured:key} placeholders in nested test arguments.
 *
 * @param {unknown} value
 * @param {Record<string, unknown>} capturedValues
 * @param {(captureKey: string) => void} onMissingCapture
 * @returns {unknown}
 */
export function resolveCapturedValues(value, capturedValues, onMissingCapture = noopMissingCapture) {
  if (typeof value === 'string') {
    // A value that is one placeholder and nothing else keeps the captured value's own type, so a captured
    // true goes back as a boolean, not the text "true".
    const whole = /^\$\{captured:([^}]+)\}$/.exec(value);
    if (whole && capturedValues[whole[1]] !== undefined && typeof capturedValues[whole[1]] !== 'string') {
      return capturedValues[whole[1]];
    }
    return value.replace(capturedPlaceholderPattern, (match, captureKey) => {
      const captured = capturedValues[captureKey];
      if (captured === undefined || captured === ABSENT_CAPTURE) {
        onMissingCapture(captureKey);
        return match;
      }
      return captured;
    });
  }

  if (Array.isArray(value)) {
    return value.map((entry) => resolveCapturedValues(entry, capturedValues, onMissingCapture)).filter((entry) => entry !== ABSENT_CAPTURE);
  }

  if (value && typeof value === 'object') {
    return Object.fromEntries(
      Object.entries(value).map(([key, entry]) => [key, resolveCapturedValues(entry, capturedValues, onMissingCapture)])
        .filter(([, entry]) => entry !== ABSENT_CAPTURE)
    );
  }

  return value;
}

/**
 * Main test runner function
 */
export async function runToolTests(toolName, suiteCases, { folder, absentOn = [] } = {}) {
  // `absentOn` names the refusals a pack gives on an engine without its feature (CLOTH_NOT_BUILT): a case refused with
  // one is counted skipped, saying so, rather than failed; anything else the case gets is judged as usual.
  // `folder` brackets the suite: created first, deleted last.
  const bracketed = folder === undefined ? suiteCases : [
    { scenario: 'Setup: create test folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: folder }, expected: 'success|already exists' },
    ...suiteCases,
    { scenario: 'Cleanup: delete test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: folder, force: true }, expected: 'success|not found' },
  ];
  // The parameter audit imports every suite to read its cases without running them.
  if (Array.isArray(globalThis.__capturedToolSuites)) {
    globalThis.__capturedToolSuites.push({ name: toolName, cases: bracketed });
    return;
  }
  // Every folded family's advertised primary runs once, derived from the first
  // case that exercises one of the names it folded (tests/fold-twins.mjs).
  const testCases = withFoldTwins(bracketed);
  console.log(`Total test cases: ${testCases.length}`);
  console.log('='.repeat(60));
  console.log('');

    // === CAPTURED VALUES SUPPORT ===
    // Stores values captured from previous test responses for use in subsequent tests
    // Test cases can capture a direct field or filter an array with where/selectField,
    // then use ${captured:key} in later arguments.
    const capturedValues = {};

    /**
     * Captures values from a response based on captureResult configuration
     */
    function captureResultValues(testCase, response) {
      if (!testCase.captureResult || !response?.structuredContent) return;

      for (const { key, value } of selectCaptureValues(
        response.structuredContent,
        testCase.captureResult
      )) {
        capturedValues[key] = value;
        console.log(`📦 Captured: ${key} = ${value === ABSENT_CAPTURE ? '(absent)' : value}`);
      }
    }


  let transport;
  let client;
  const results = [];
  // callToolOnce is assigned after the MCP client is initialized. Declare here so
  // the test loop can call it regardless of block scoping rules.
  let callToolOnce;

  try {
    ({ transport, client } = await createConnectedClient('unreal-mcp-test-runner', 10000));

    // Forward timeoutMs to the server while allowing the MCP client timeout to
    // stay longer so server-side progress can extend long-running automation.
    callToolOnce = createToolCaller(client, { useProgressTimeouts: true });

    // Retry helper with exponential backoff for setup operations
    // Helps handle transient failures like Intel GPU driver crashes
    async function callWithRetry(callOptions, options = {}) {
      const {
        maxRetries = 3,
        baseDelayMs = 1000,
        maxDelayMs = 10000,
        timeoutMs = 15000,
        operationName = callOptions.name
      } = options;

      let lastError = null;
      for (let attempt = 1; attempt <= maxRetries; attempt++) {
        try {
          const result = await callToolOnce(callOptions, timeoutMs);
          // Check for success in structured response
          if (result?.structuredContent?.success === false) {
            throw new Error(result.structuredContent.error || result.structuredContent.message || 'Operation failed');
          }
          if (attempt > 1) {
            console.log(`  ✅ ${operationName} succeeded on attempt ${attempt}/${maxRetries}`);
          }
          return result;
        } catch (err) {
          lastError = err;
          const errorMsg = String(err?.message || err);
          const isDriverCrash = errorMsg.toLowerCase().includes('disconnect') ||
                                errorMsg.toLowerCase().includes('1006') ||
                                errorMsg.toLowerCase().includes('crash') ||
                                errorMsg.toLowerCase().includes('exception');

          if (attempt < maxRetries) {
            const delay = Math.min(baseDelayMs * Math.pow(2, attempt - 1), maxDelayMs);
            const reason = isDriverCrash ? 'driver instability detected' : 'transient failure';
            console.warn(`  ⚠️  ${operationName} failed (attempt ${attempt}/${maxRetries}, ${reason}), retrying in ${delay}ms...`);
            await new Promise(r => setTimeout(r, delay));
          }
        }
      }
      throw lastError;
    }

    // The actors the setup below places in the harness level. They are removed before the run and again after it, every
    // copy of each (a run that stopped early left one more each time), so a suite leaves the level as it found it.
    const SETUP_ACTORS = ['TestBox', 'TestSphere', 'TestActor', 'ParentActor', 'ChildActor', 'NavTestActor', 'TestSpline',
      'SplineControlPoints', 'NavLinkProxy_Test', 'SmartNavLink_Test', 'TestNavMeshBounds'];
    /** Removes them from the open level; returns how many it removed. */
    async function removeSetupActors() {
      let removed = 0;
      for (const actorName of SETUP_ACTORS) {
        for (let copy = 0; copy < 32; copy++) {
          const response = await callToolOnce({ name: 'control_actor', arguments: { action: 'delete', actorName } }, 5000).catch(() => null);
          if (!response || !getResponseOutcome(response).actualSuccess) break;
          removed++;
        }
      }
      return removed;
    }

    // The setup actors go in a level of the harness's own (/Game/MCPTest/MainLevel, also the level the
    // manage_level_structure suite streams from), never in the level that was open: a suite that saves the packages
    // it dirtied would write them into that level for good. Unsaved changes there stop the run, unless they are the
    // harness's own (under /Game/MCPTest), which are dropped. An untitled level (/Temp) is listed only once something was
    // done in it, never the one the editor starts in, so before the run it holds someone's work and stops the run too.
    // At the end of the run (endOfRun) an untitled level is one the run's own cases opened, since the run started in
    // MainLevel (deleting the level that is open opens one), and it is dropped. Returns the unsaved packages that are
    // not the harness's own, when there are any (MainLevel was not opened then).
    const HARNESS_LEVEL = '/Game/MCPTest/MainLevel';
    async function openHarnessLevel(endOfRun) {
      const open = (discardUnsaved) => callToolOnce({
        name: 'manage_level_structure',
        arguments: { action: 'create_level', levelName: 'MainLevel', levelPath: '/Game/MCPTest', bCreateWorldPartition: false, save: true, loadAfterCreate: true, discardUnsaved }
      }, 30000);
      const first = getResponseOutcome(await open(false));
      if (first.actualSuccess) return [];
      const unsaved = [];
      const collect = (value) => {
        if (Array.isArray(value)) { value.forEach(collect); return; }
        if (!isRecord(value)) return;
        if (Array.isArray(value.unsavedPackages)) unsaved.push(...value.unsavedPackages.map(String));
        Object.values(value).forEach(collect);
      };
      collect(first.structuredContent);
      if (unsaved.length === 0) throw new Error(`Could not open the harness level ${HARNESS_LEVEL}: ${first.actualMessage ?? first.actualError ?? 'no reason given'}`);
      const foreign = [...new Set(unsaved)].filter((name) => !name.startsWith('/Game/MCPTest/') && !(endOfRun && name.startsWith('/Temp/')));
      if (foreign.length > 0) return foreign;
      const second = getResponseOutcome(await open(true));
      if (!second.actualSuccess) throw new Error(`Could not open the harness level ${HARNESS_LEVEL}: ${second.actualMessage ?? second.actualError ?? 'no reason given'}`);
      return [];
    }

    // After the run the setup actors are removed from MainLevel, wherever the run ended. A suite that opens a level of
    // its own often saves MainLevel first, setup actors and all (create_level with saveDirtyPackages), so removing them
    // from the level open at the end left them in MainLevel on disk. The editor goes back to MainLevel, and the removal
    // is saved when it is the only change MainLevel has: read back from disk because the run had left it, or kept open
    // with nothing unsaved. Kept open with the run's unsaved changes, it is not saved, so none of those is written.
    async function cleanHarnessLevel() {
      // The map open: the reply names it as persistentLevelPath only when the current level is a streamed sublevel of
      // it; otherwise the current level is the map, and levelPath is its path.
      const openLevel = async () => {
        const reply = normalizeResponseForEvaluation(await callToolOnce({ name: 'manage_level', arguments: { action: 'get_current_level' } }, 10000));
        const map = resolveResponsePath(reply, 'structuredContent.result.persistentLevelPath') ?? resolveResponsePath(reply, 'structuredContent.result.levelPath');
        return { map, unsaved: resolveResponsePath(reply, 'structuredContent.result.unsaved') };
      };
      const endedIn = (await openLevel()).map;
      const left = typeof endedIn === 'string' && endedIn !== HARNESS_LEVEL;
      const foreign = await openHarnessLevel(true);
      if (foreign.length > 0) {
        console.warn(`⚠️  The setup actors stay in ${HARNESS_LEVEL}: going back to it would drop unsaved changes that are not the harness's own (${foreign.join(', ')}).`);
        return;
      }
      const back = await openLevel();
      const onlyRemoval = back.map === HARNESS_LEVEL && (left || back.unsaved === false);
      if (await removeSetupActors() === 0 || !onlyRemoval) return;
      const saved = getResponseOutcome(await callToolOnce({ name: 'manage_level', arguments: { action: 'save', levelPath: HARNESS_LEVEL } }, 30000));
      if (!saved.actualSuccess) console.warn(`⚠️  ${HARNESS_LEVEL} keeps the setup actors on disk: ${saved.actualMessage ?? saved.actualError ?? 'the save failed'}`);
    }

    console.log(`🗺️  Opening the harness level ${HARNESS_LEVEL}...`);
    const foreignUnsaved = await openHarnessLevel(false);
    if (foreignUnsaved.length > 0) {
      const untitled = foreignUnsaved.some((name) => name.startsWith('/Temp/')) ? ' An untitled level is kept with manage_level save_as.' : '';
      throw new Error(`The open level has unsaved changes (${foreignUnsaved.join(', ')}). Save or discard them before running the suites, so the harness's setup actors stay out of that level.${untitled}`);
    }

    // === CLEANUP: Delete existing test assets from previous runs ===
    console.log('🧹 Cleaning up existing test assets...');
    try {
      await removeSetupActors();

      // Delete test assets (blueprints, materials)
      await callToolOnce({ name: 'manage_asset', arguments: { action: 'delete_asset', path: '/Game/MCPTest/BP_Test' } }, 10000).catch(() => {});
      await callToolOnce({ name: 'manage_asset', arguments: { action: 'delete_asset', path: '/Game/MCPTest/ConvertedMesh' } }, 10000).catch(() => {});
      await callToolOnce({ name: 'manage_asset', arguments: { action: 'delete_asset', path: '/Game/MCPTest/TestLandscape' } }, 10000).catch(() => {});
      // Delete asset test artifacts
      await callToolOnce({ name: 'manage_asset', arguments: { action: 'delete_asset', path: '/Game/MCPTest/TestMesh' } }, 10000).catch(() => {});
      await callToolOnce({ name: 'manage_asset', arguments: { action: 'delete_asset', path: '/Game/MCPTest/TestMat' } }, 10000).catch(() => {});

      // Delete foliage types
      await callToolOnce({ name: 'manage_asset', arguments: { action: 'delete_asset', path: '/Game/Foliage/Grass' } }, 10000).catch(() => {});
      await callToolOnce({ name: 'manage_asset', arguments: { action: 'delete_asset', path: '/Game/Foliage/Tree' } }, 10000).catch(() => {});

      console.log('✅ Cleanup complete\n');
    } catch (cleanupErr) {
      console.warn('⚠️  Cleanup had issues:', cleanupErr?.message || cleanupErr);
    }

    // Setup test assets before running tests
    console.log('🔧 Setting up test assets...');
    try {
      // Create test folder
      await callToolOnce({
        name: 'manage_asset',
        arguments: { action: 'create_folder', path: '/Game/MCPTest' }
      }, 10000).catch(() => { /* Folder may already exist */ });

      // Spawn TestActor with a mesh for physics tests (apply_force requires a mesh)
      // Use /Engine/EngineMeshes/Cube (exists in UE 5.3-5.7) instead of /Engine/BasicShapes/Cube (doesn't exist)
      // Use retry logic for critical actors that many tests depend on
      await callWithRetry({
        name: 'control_actor',
        arguments: {
          action: 'spawn',
          classPath: '/Script/Engine.StaticMeshActor',
          actorName: 'TestActor',
          meshPath: '/Engine/EngineMeshes/Cube',
          location: { x: 0, y: 0, z: 0 },
          rotation: { pitch: 0, yaw: 0, roll: 0 },
          scale: { x: 1, y: 1, z: 1 }
        }
      }, { maxRetries: 3, timeoutMs: 20000, operationName: 'spawn TestActor' }).catch(err => console.warn('⚠️  TestActor may already exist:', err?.message || err));

      // Enable physics on TestActor for apply_force tests
      // Set collision to QueryAndPhysics and enable SimulatePhysics on the StaticMeshComponent
      await callToolOnce({
        name: 'control_actor',
        arguments: {
          action: 'set_component_property',
          actorName: 'TestActor',
          componentName: 'StaticMeshComponent0',
          properties: {
            'CollisionEnabled': 'QueryAndPhysics',
            'SimulatePhysics': true,
            'bSimulatePhysics': true
          }
        }
      }, 10000).catch(err => console.warn('⚠️  Physics setup for TestActor failed:', err?.message || err));

      // Spawn ParentActor for attach/detach tests
      await callToolOnce({
        name: 'control_actor',
        arguments: {
          action: 'spawn',
          classPath: '/Script/Engine.StaticMeshActor',
          actorName: 'ParentActor',
          meshPath: '/Engine/EngineMeshes/Cube',
          location: { x: 200, y: 0, z: 0 }
        }
      }, 15000).catch(err => console.warn('⚠️  ParentActor may already exist:', err?.message || err));

      // Spawn ChildActor for attach/detach tests
      await callToolOnce({
        name: 'control_actor',
        arguments: {
          action: 'spawn',
          classPath: '/Script/Engine.StaticMeshActor',
          actorName: 'ChildActor',
          meshPath: '/Engine/EngineMeshes/Cube',
          location: { x: 300, y: 0, z: 0 }
        }
      }, 15000).catch(err => console.warn('⚠️  ChildActor may already exist:', err?.message || err));

      // Create Test Blueprint (critical for many tests - use retry)
      await callWithRetry({
        name: 'manage_blueprint',
        arguments: {
          action: 'create',
          name: 'BP_Test',
          savePath: '/Game/MCPTest',
          parentClass: 'Actor'
        }
      }, { maxRetries: 3, timeoutMs: 20000, operationName: 'create BP_Test blueprint' }).catch(err => console.warn('⚠️  BP_Test may already exist:', err?.message || err));

      // === Asset Test Setup for manage_asset tests ===
      // Create TestMat material for material graph/stats tests
      await callToolOnce({
        name: 'manage_asset',
        arguments: {
          action: 'create_material',
          name: 'TestMat',
          path: '/Game/MCPTest'
        }
      }, 15000).catch(err => console.warn('⚠️  TestMat material may already exist:', err?.message || err));

      // Create TestMesh for generate_lods and nanite_rebuild_mesh tests
      await callToolOnce({
        name: 'manage_asset',
        arguments: {
          action: 'duplicate',
          sourcePath: '/Engine/EngineMeshes/Cube',
          destinationPath: '/Game/MCPTest/TestMesh'
        }
      }, 15000).catch(err => console.warn('⚠️  TestMesh may already exist:', err?.message || err));
      // === End Asset Test Setup ===

      // === Foliage Setup for build_environment tests ===
      // Create Foliage folder
      await callToolOnce({
        name: 'manage_asset',
        arguments: { action: 'create_folder', path: '/Game/Foliage' }
      }, 10000).catch(() => { /* Folder may already exist */ });

      // Create Grass foliage type using create_foliage_type action
      await callToolOnce({
        name: 'build_environment',
        arguments: {
          action: 'create_foliage_type',
          name: 'Grass',
          meshPath: '/Engine/BasicShapes/Sphere',
          density: 100
        }
      }, 15000).catch(err => console.warn('⚠️  Grass foliage type may already exist:', err?.message || err));

      // Create Tree foliage type
      await callToolOnce({
        name: 'build_environment',
        arguments: {
          action: 'create_foliage_type',
          name: 'Tree',
          meshPath: '/Engine/BasicShapes/Sphere',
          density: 50
        }
      }, 15000).catch(err => console.warn('⚠️  Tree foliage type may already exist:', err?.message || err));

      // === End Foliage Setup ===

      // === Geometry Setup for manage_geometry tests ===
      // Create TestBox for geometry manipulation tests
      await callToolOnce({
        name: 'manage_geometry',
        arguments: { action: 'create_box', name: 'TestBox', width: 100, height: 100, depth: 100 }
      }, 15000).catch(err => console.warn('⚠️  TestBox may already exist:', err?.message || err));

      // Create TestSphere for boolean operation tests
      await callToolOnce({
        name: 'manage_geometry',
        arguments: { action: 'create_sphere', name: 'TestSphere', radius: 50 }
      }, 15000).catch(err => console.warn('⚠️  TestSphere may already exist:', err?.message || err));

      // === End Geometry Setup ===

      // === Navigation Setup for manage_ai navigation tests ===
      // Create NavMeshBoundsVolume so RecastNavMesh can be generated
      await callToolOnce({
        name: 'manage_level_structure',
        arguments: {
          action: 'create_nav_mesh_bounds_volume',
          volumeName: 'TestNavMeshBounds',
          location: { x: 0, y: 0, z: 0 },
          extent: { x: 2000, y: 2000, z: 500 }
        }
      }, 15000).catch(err => console.warn('⚠️  TestNavMeshBounds may already exist:', err?.message || err));

      // Trigger navigation rebuild to generate RecastNavMesh
      await callToolOnce({
        name: 'manage_ai',
        arguments: { action: 'rebuild_navigation' }
      }, 30000).catch(err => console.warn('⚠️  Navigation rebuild may have failed:', err?.message || err));

      // BP_Test comes from the Test Blueprint setup above.
      // Add NavModifier component to BP_Test blueprint
      await callToolOnce({
        name: 'manage_ai',
        arguments: {
          action: 'create_nav_modifier_component',
          blueprintPath: '/Game/MCPTest/BP_Test',
          componentName: 'NavModifier',
          areaClass: '/Script/NavigationSystem.NavArea_Obstacle'
        }
      }, 15000).catch(err => console.warn('⚠️  NavModifier component may already exist:', err?.message || err));

      // Spawn actor from BP_Test for set_nav_area_class tests
      // Use control_actor spawn_blueprint to spawn actor from blueprint
      await callToolOnce({
        name: 'control_actor',
        arguments: { action: 'spawn_blueprint', blueprintPath: '/Game/MCPTest/BP_Test', actorName: 'NavTestActor', location: [0, 0, 100] }
      }, 15000).catch(err => console.warn('⚠️  NavTestActor may already exist:', err?.message || err));
      // === End Navigation Setup ===

      // === Spline Setup for build_environment spline tests ===
      // Create TestSpline for spline manipulation tests
      await callToolOnce({
        name: 'build_environment',
        arguments: { action: 'create_spline_actor', actorName: 'TestSpline', location: {x:0,y:0,z:0} }
      }, 15000).catch(err => console.warn('⚠️  TestSpline may already exist:', err?.message || err));

      // === End Spline Setup ===

      console.log('✅ Test assets setup complete\n');
    } catch (setupErr) {
      console.warn('⚠️  Test asset setup had issues (tests may fail if assets missing):', setupErr?.message || setupErr);
    }

    // Helper function to reset geometry for manage_geometry tests
    // This prevents polygon explosion from accumulating across tests
    let geometryResetCounter = 0;
    async function resetGeometryActors() {
      try {
        // Delete existing geometry actors
        await callToolOnce({
          name: 'control_actor',
          arguments: { action: 'delete', actorName: 'TestBox' }
        }, 5000).catch(() => { /* ignore if doesn't exist */ });

        await callToolOnce({
          name: 'control_actor',
          arguments: { action: 'delete', actorName: 'TestSphere' }
        }, 5000).catch(() => { /* ignore if doesn't exist */ });

        // Recreate fresh geometry
        await callToolOnce({
          name: 'manage_geometry',
          arguments: { action: 'create_box', name: 'TestBox', width: 100, height: 100, depth: 100 }
        }, 10000);

        await callToolOnce({
          name: 'manage_geometry',
          arguments: { action: 'create_sphere', name: 'TestSphere', radius: 50 }
        }, 10000);
      } catch (err) {
        console.warn('⚠️  Geometry reset failed:', err?.message || err);
      }
    }

    // Run each test case
    // Rate limit: 600 req/min = 10 req/sec, so add 100ms delay between tests
    const TEST_THROTTLE_MS = Number(process.env.UNREAL_MCP_TEST_THROTTLE_MS ?? 100);

    // Destructive operations (subdivide, bevel, shell, ...) can create millions of
    // triangles, eventually causing OOM crashes, so geometry is reset periodically.
    const GEOMETRY_RESET_INTERVAL = 5; // Reset every 5 destructive geometry tests

    // Operations that cause exponential triangle growth - reset BEFORE each of these.
    const HIGH_IMPACT_OPS = ['poke', 'subdivide', 'triangulate', 'array_radial', 'array_linear'];

    const geometryActionOf = (candidate) =>
      (candidate?.toolName === 'manage_geometry' ? candidate.arguments?.action || '' : '');

    const skippedScenarios = new Set();
    let engineVersion; // read once, by the first case with a minEngine
    for (let i = 0; i < testCases.length; i++) {
      const testCase = testCases[i];
      const testCaseTimeoutMs = getTestCaseTimeoutMs(testCase);
      const startTime = performance.now();

      // `dependsOn` names an earlier case whose result this one reads: when that case was skipped (its feature absent
      // on this engine), this one is skipped with it instead of judging a state that was never made.
      if (testCase.dependsOn && skippedScenarios.has(testCase.dependsOn)) {
        console.log(`[SKIPPED] ${testCase.scenario} => depends on "${testCase.dependsOn}", skipped on this engine`);
        results.push({ scenario: testCase.scenario, toolName: testCase.toolName, arguments: testCase.arguments, expected: testCase.expected,
          status: 'skipped', durationMs: 0, detail: `depends on "${testCase.dependsOn}", which was skipped` });
        skippedScenarios.add(testCase.scenario); // what depends on this case is skipped with it
        continue;
      }

      if (testCase.minEngine) {
        if (engineVersion === undefined) {
          const settings = await callToolOnce({ name: 'inspect', arguments: { action: 'get_project_settings' } }, 30000).catch(() => undefined);
          engineVersion = String(resolveResponsePath(normalizeMcpResponse(settings), 'structuredContent.result.engineVersion') ?? '');
        }
        if (engineBefore(engineVersion, testCase.minEngine)) {
          console.log(`[SKIPPED] ${testCase.scenario} => judges UE ${testCase.minEngine} and later; this editor runs ${engineVersion}`);
          results.push({ scenario: testCase.scenario, toolName: testCase.toolName, arguments: testCase.arguments, expected: testCase.expected,
            status: 'skipped', durationMs: 0, detail: `judges UE ${testCase.minEngine} and later; this editor runs ${engineVersion}` });
          skippedScenarios.add(testCase.scenario);
          continue;
        }
      }

      // Reset BEFORE the high-impact op runs. This used to sit at the bottom of the
      // loop, which reset only once the op had already exploded the mesh it was
      // meant to protect.
      const upcomingGeometryAction = geometryActionOf(testCase);
      if (HIGH_IMPACT_OPS.some(op => upcomingGeometryAction.includes(op))) {
        console.log('  🔄 Resetting geometry before high-impact operation: ' + upcomingGeometryAction);
        await resetGeometryActors();
      }

      try {
        // Log test start to Unreal Engine console without echoing scenario text.
        // Scenario names can contain words like "delete" that are correctly
        // blocked by the console command safety validator.
        await callToolOnce({
          name: 'system_control',
          arguments: { action: 'console_command', command: `Log Starting MCP test ${i + 1} of ${testCases.length}` }
        }, 5000).catch(() => { });
      } catch (e) { /* ignore */ }

      try {
        // Resolve captured values in arguments before executing
        const missingCaptures = [];
        const resolvedArgs = resolveCapturedValues(
          testCase.arguments,
          capturedValues,
          captureKey => missingCaptures.push(captureKey)
        );
        if (missingCaptures.length > 0) {
          throw new Error(
            `Missing captured test values: ${Array.from(new Set(missingCaptures)).join(', ')}`
          );
        }
        // `alongside: { afterMs, toolName, arguments, expected, assertions, timeoutMs }` sends a second call afterMs
        // into this case's own and judges it by its own expectation: it must answer while the case's call is still
        // running, as a client sees an editor that keeps answering during a long search.
        let ownAnswered = false;
        const alongside = testCase.alongside
          ? (async () => {
            await new Promise((resolve) => setTimeout(resolve, testCase.alongside.afterMs ?? 1000));
            const reply = await callToolOnce({ name: testCase.alongside.toolName, arguments: resolveCapturedValues(testCase.alongside.arguments, capturedValues) },
              testCase.alongside.timeoutMs ?? 30000);
            return { reply: normalizeResponseForEvaluation(reply), beforeOwn: !ownAnswered };
          })().catch((error) => ({ error }))
          : undefined;
        const firstResponse = await callToolOnce(
          {
            name: testCase.toolName,
            arguments: resolvedArgs,
            ...(testCase.consent === undefined ? {} : { consent: testCase.consent }),
            ...(testCase.options === undefined ? {} : { options: testCase.options }),
            ...(testCase.cancelTask === undefined ? {} : { cancelTask: testCase.cancelTask })
          },
          testCaseTimeoutMs
        ).finally(() => { ownAnswered = true; });
        const remainingDeadline = () => Date.now() + testCaseTimeoutMs - (performance.now() - startTime);
        const callAgain = () => callToolOnce({ name: testCase.toolName, arguments: resolvedArgs }, testCaseTimeoutMs);
        const response = testCase.repeatWhile
          ? await repeatWhileOutcome(callAgain, firstResponse, testCase.repeatWhile, remainingDeadline())
          : firstResponse;

        const endTime = performance.now();
        const durationMs = endTime - startTime;

        const normalizedResponse = normalizeResponseForEvaluation(response);
        if (RESPONSE_LOGGING_ENABLED) {
          logMcpResponse(testCase.toolName + " :: " + testCase.scenario, normalizeMcpResponse(normalizedResponse));
        }
        let { passed, reason } = evaluateExpectation(testCase, normalizedResponse);
        if (passed && testCase.assertions) {
          const assertionResult = evaluateAssertions(testCase, normalizedResponse);
          if (!assertionResult.passed) {
            passed = false;
            reason = assertionResult.reason;
          }
        }
        if (passed && alongside) {
          const side = await alongside;
          const judged = side.error ? { passed: false, reason: String(side.error?.message ?? side.error) } : evaluateExpectation(testCase.alongside, side.reply);
          const asserted = judged.passed && testCase.alongside.assertions ? evaluateAssertions(testCase.alongside, side.reply) : judged;
          if (!asserted.passed) {
            passed = false;
            reason = `alongside ${testCase.alongside.toolName}: ${asserted.reason}`;
          } else if (!side.beforeOwn) {
            passed = false;
            reason = `alongside ${testCase.alongside.toolName} answered only after this case's own call did`;
          }
        }
        const absentCode = !passed && !getResponseOutcome(normalizedResponse).actualSuccess
          ? absentOn.find((code) => JSON.stringify(normalizedResponse).includes(code))
          : undefined;
        if (absentCode) {
          skippedScenarios.add(testCase.scenario);
          console.log(`[SKIPPED] ${testCase.scenario} => the feature is absent on this engine (${absentCode})`);
          results.push({ scenario: testCase.scenario, toolName: testCase.toolName, arguments: testCase.arguments, expected: testCase.expected,
            status: 'skipped', durationMs, detail: `the feature is absent on this engine: refused ${absentCode}`, ...summarizeResponseForReport(normalizedResponse) });
          continue;
        }
        // Capture results if specified in test case
        if (passed && testCase.captureResult) {
          captureResultValues(testCase, normalizedResponse);
        }

        const responseSummary = summarizeResponseForReport(normalizedResponse);

        if (!passed) {
          console.log(`[FAILED] ${testCase.scenario} (${durationMs.toFixed(1)} ms) => ${reason}`);
          results.push({
            scenario: testCase.scenario,
            toolName: testCase.toolName,
            arguments: testCase.arguments,
            expected: testCase.expected,
            status: 'failed',
            durationMs,
            detail: reason,
            ...responseSummary,
            response: normalizedResponse
          });
          if (isBridgeDisconnectedSignal(normalizedResponse) || isBridgeDisconnectedSignal(reason)) {
            console.log('🛑 Automation bridge is not connected; aborting remaining tests to avoid wasting time.');
            break;
          }
        } else {
          console.log(`[PASSED] ${testCase.scenario} (${durationMs.toFixed(1)} ms)`);
          results.push({
            scenario: testCase.scenario,
            toolName: testCase.toolName,
            arguments: testCase.arguments,
            expected: testCase.expected,
            status: 'passed',
            durationMs,
            detail: reason,
            ...responseSummary
          });
        }

      } catch (error) {
        const endTime = performance.now();
        const durationMs = endTime - startTime;
        const errorMessage = String(error?.message || error || '');
        const lowerExpected = (testCase.expected || '').toString().toLowerCase();
        const lowerError = errorMessage.toLowerCase();

        // CRITICAL: Detect crash/connection loss indicators that should ALWAYS fail tests
        // unless the test explicitly expects disconnection. This prevents false positives
        // where tests like "error|not found" pass on crash/connection loss because
        // "error" matches any error message.
        const isCrashError = hasCrashConnectionSignal({
          errorText: lowerError,
          includeDisconnect: true
        });
        const explicitlyExpectsCrash = lowerExpected.includes('disconnect') ||
          lowerExpected.includes('crash') ||
          lowerExpected.includes('connection lost') ||
          lowerExpected.includes('ue_not_connected');

        if (isCrashError && !explicitlyExpectsCrash) {
          console.log(`[FAILED] ${testCase.scenario} (${durationMs.toFixed(1)} ms) => CRASH/CONNECTION LOSS: ${errorMessage}`);
          results.push({
            scenario: testCase.scenario,
            toolName: testCase.toolName,
            arguments: testCase.arguments,
            expected: testCase.expected,
            status: 'failed',
            durationMs,
            detail: `Infrastructure failure (crash/disconnection): ${errorMessage}`,
            responseSuccess: false,
            responseIsError: true,
            responseError: errorMessage
          });
          console.log('🛑 Automation bridge is not connected; aborting remaining tests to avoid wasting time.');
          break;
        }

        const { primaryExpectsTimeout } = getExpectationIntent(testCase.expected || '');

        // If the test's PRIMARY expectation is a timeout, then an MCP/client timeout
        // should be treated as the expected outcome. Accept both "timeout" and "timed out"
        // phrasing from different MCP client implementations.
        //
        // CRITICAL: This fixes the bug where tests like "error|timeout|success" would pass
        // on timeout even though the PRIMARY expectation is "error" (validation failure).
        // A timeout in such cases is an infrastructure failure, not a validation success.
        if (primaryExpectsTimeout && (lowerError.includes('timeout') || lowerError.includes('timed out'))) {
          console.log(`[PASSED] ${testCase.scenario} (${durationMs.toFixed(1)} ms)`);
          results.push({
            scenario: testCase.scenario,
            toolName: testCase.toolName,
            arguments: testCase.arguments,
            expected: testCase.expected,
            status: 'passed',
            durationMs,
            detail: errorMessage,
            responseSuccess: false,
            responseIsError: true,
            responseError: errorMessage
          });
          continue;
        }

        console.log(`[FAILED] ${testCase.scenario} (${durationMs.toFixed(1)} ms) => Error: ${errorMessage}`);
        results.push({
          scenario: testCase.scenario,
          toolName: testCase.toolName,
          arguments: testCase.arguments,
          expected: testCase.expected,
          status: 'failed',
          durationMs,
          detail: errorMessage,
          responseSuccess: false,
          responseIsError: true,
          responseError: errorMessage
        });
        if (isBridgeDisconnectedSignal(errorMessage)) {
          console.log('🛑 Automation bridge is not connected; aborting remaining tests to avoid wasting time.');
          break;
        }
      }

      // Throttle to avoid rate limiting (600 req/min = 10 req/sec)
      if (TEST_THROTTLE_MS > 0 && i < testCases.length - 1) {
        await new Promise(resolve => setTimeout(resolve, TEST_THROTTLE_MS));
      }

      // Periodic cleanup after the destructive ops that only grow the mesh slowly.
      // The high-impact ops are handled at the top of the loop instead.
      const ranGeometryAction = geometryActionOf(testCase);
      const wasDestructiveGeometryOp = [
        'subdivide', 'extrude', 'inset', 'outset', 'bevel', 'offset_faces', 'shell', 'chamfer',
        'boolean_union', 'boolean_subtract', 'boolean_intersection', 'remesh_uniform', 'poke',
        'array_linear', 'array_radial', 'cylindrify', 'spherify', 'bend', 'twist', 'taper',
        'noise_deform', 'smooth', 'relax', 'stretch', 'triangulate'
      ].some(op => ranGeometryAction.includes(op));

      if (wasDestructiveGeometryOp && !HIGH_IMPACT_OPS.some(op => ranGeometryAction.includes(op))) {
        geometryResetCounter++;
        if (geometryResetCounter % GEOMETRY_RESET_INTERVAL === 0) {
          console.log('  🔄 Resetting geometry actors to prevent polygon accumulation...');
          await resetGeometryActors();
        }
      }
    }

    console.log(`🧹 Removing the setup actors from ${HARNESS_LEVEL}...`);
    await cleanHarnessLevel().catch((err) => console.warn('⚠️  Removing the setup actors had issues:', err?.message || err));

    const resultsPath = await persistResults(toolName, results);
    summarize(toolName, results, resultsPath);

    const hasFailures = results.some((result) => result.status === 'failed');
    process.exitCode = hasFailures ? 1 : 0;

  } catch (error) {
    console.error('Test runner failed:', error);
    // Set exit code but rethrow so wrappers can catch failures via Promise.all
    // or similar. The old behavior (process.exit(1)) skipped the rethrow and
    // terminated the process immediately; this is the supported propagation
    // shape for callers that wrap runToolTests in try/catch.
    process.exitCode = 1;
    throw error;
  } finally {
    if (client) {
      try {
        await client.close();
      } catch {
        // ignore
      }
    }
    if (transport) {
      try {
        await transport.close();
      } catch {
        // ignore
      }
    }
  }
}
