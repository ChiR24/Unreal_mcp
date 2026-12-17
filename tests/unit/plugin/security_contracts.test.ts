import { readdirSync, readFileSync } from 'node:fs';
import { resolve } from 'node:path';

import { describe, expect, it } from 'vitest';

const privateSource = (...parts: string[]): string =>
  readFileSync(
    resolve(
      process.cwd(),
      'plugins/EngineWire/Source/EngineWire/Private',
      ...parts,
    ),
    'utf8',
  );

// The C++ with each line's // comment removed (a // inside a string literal stays), so a commented-out statement
// does not count as code.
const withoutLineComments = (source: string): string =>
  source
    .split('\n')
    .map((line) => {
      let inString = false;
      for (let i = 0; i < line.length; i += 1) {
        const ch = line[i];
        if (inString && ch === '\\') {
          i += 1;
        } else if (ch === '"') {
          inString = !inString;
        } else if (!inString && ch === '/' && line[i + 1] === '/') {
          return line.slice(0, i);
        }
      }
      return line;
    })
    .join('\n');

describe('plugin security contracts', () => {
  it('never delivers an automation response to an unrelated active socket', () => {
    const source = privateSource(
      'Transport',
      'Connection',
      'McpConnectionManagerResponses.cpp',
    );
    const responseFunction = source.slice(
      source.indexOf('void FMcpConnectionManager::SendAutomationResponse'),
      source.indexOf('void FMcpConnectionManager::SendProgressUpdate'),
    );

    expect(responseFunction).not.toContain(
      'for (const TSharedPtr<FMcpBridgeWebSocket> &Sock : ActiveSockets)',
    );
    expect(responseFunction).not.toContain('SendControlMessage(FallbackEvent)');
  });

  it('resolves import sources through the project file security boundary', () => {
    const source = privateSource(
      'Domains',
      'AssetWorkflow',
      'Operations',
      'McpAssetImportDuplicate.cpp',
    );

    expect(source).toMatch(/McpResolveProjectFilePath\(\s*SourcePath/u);
    expect(source.search(/McpResolveProjectFilePath\(\s*SourcePath/u)).toBeLessThan(
      source.indexOf('FPaths::FileExists(ResolvedSourcePath)'),
    );
  });

  // A link made after the resolver's check carried a plain path write outside the project; the checked writer opens
  // the file first and refuses one that is not where the path says.
  it('writes a file the caller places through the checked writer', () => {
    const writers = [
      ['Domains', 'AssetWorkflow', 'Analysis', 'McpAssetReports.cpp'],
      ['Domains', 'AssetWorkflow', 'Operations', 'McpAssetThumbnails.cpp'],
      ['Domains', 'Environment', 'McpEnvBuildSnapshots.cpp'],
      ['Domains', 'Landscape', 'McpLandscapeHeightmapFile.cpp'],
      ['Domains', 'Inspect', 'McpInspectActorQuery.cpp'],
      ['Domains', 'Inspect', 'View', 'McpInspectCapturePasses.cpp'],
      ['Foundation', 'Viewport', 'McpEditorScreenshotSupport.cpp'],
      ['Domains', 'Ui', 'McpUiScreenshot.cpp'],
      ['Domains', 'SystemControl', 'McpSystemGameTarget.cpp'],
    ];
    for (const parts of writers) {
      const source = privateSource(...parts);
      expect(source, parts.join('/')).toMatch(/McpWriteProject(File|Text)\(/u);
      expect(source, parts.join('/')).not.toMatch(/FFileHelper::Save(String|Array)ToFile/u);
    }
  });

  // A folder the caller chose let one consented call write a file of the caller's name and content anywhere the editor
  // can write; and the downloader names the file after the URL's last segment, where a backslash is a separator.
  it('downloads a Fab pack only into the Fab library folder', () => {
    const source = privateSource('Domains', 'AssetWorkflow', 'Fab', 'McpAssetFabDownload.cpp');
    expect(source).not.toMatch(/TryGetStringField\(TEXT\("destinationDirectory"\)/u);
    expect(source).toContain('const FString Destination = McpContentSources::FabLibraryDir();');
    expect(source.indexOf('DownloadUrl.Contains(TEXT("\\\\"))')).toBeGreaterThan(-1);
    expect(source.indexOf('DownloadUrl.Contains(TEXT("\\\\"))')).toBeLessThan(source.indexOf('McpContentSources::FabLibraryDir()'));
  });

  // NUL saved into nothing while the reply read back what it sent; CON or COM1 opened a device in place of a file.
  it('refuses a Windows device name as a save slot', () => {
    const source = privateSource('Domains', 'SystemControl', 'McpSystemSaveGames.cpp');
    expect(source).toContain('McpIsReservedDeviceSegment(OutSlot)');
  });

  // Each name costs a scan of every actor of the editor and Play worlds: the lists take the source setting's limits.
  it('holds the Take Recorder track actor lists to the source limits', () => {
    const source = privateSource('Domains', 'Sequence', 'RecordReplay', 'McpSeqTakeRecorderTracks.cpp');
    expect(source).toMatch(/TEXT\("actorNames"\), TEXT\("actors"\), TEXT\("sourceActors"\)\}\)\s*if \(!ReadTakeRecorderStringArray\(/u);
    expect(source).toContain('ReadTakeRecorderName(Payload, TEXT("actorName"), RequestedNames, Error)');
  });

  it('compares capability tokens in constant time on both transports', () => {
    // The shared helper exists and performs a length-safe, byte-wise constant
    // comparison (no data-dependent early exit that would leak match length).
    let helper = '';
    try {
      helper = privateSource('Foundation', 'McpSecureTokenCompare.h');
    } catch {
      helper = '';
    }
    expect(helper).toContain('inline bool McpConstantTimeTokenEquals');
    expect(helper).toContain('Diff |=');

    // Native HTTP transport uses it for the X-MCP-Capability-Token check.
    const nativeConn = privateSource(
      'MCP',
      'Transport',
      'McpNativeTransportConnection.cpp',
    );
    expect(nativeConn).toContain('McpConstantTimeTokenEquals(HttpReq.CapabilityToken, EffectiveToken)');
    // The effective token is resolved from the store (auto-generated + file-backed).
    expect(nativeConn).toContain('McpCapabilityTokenStore::ResolveEffectiveToken');

    // WebSocket bridge_hello uses it for the capabilityToken check.
    const wsMessages = privateSource(
      'Transport',
      'Connection',
      'McpConnectionManagerMessages.cpp',
    );
    expect(wsMessages).toContain('McpConstantTimeTokenEquals(ReceivedToken, CapabilityToken)');
  });

  it('stores the capability token through a shared header-only store', () => {
    const store = privateSource(
      'Foundation',
      'BridgeHelpers',
      'Security',
      'McpCapToken.h',
    );
    // The store exists and exposes the shared resolution function.
    expect(store).toContain('ResolveEffectiveToken');
    // Token path: <ProjectRoot>/Saved/MCP/capability-token
    expect(store).toContain('TEXT("MCP")');
    expect(store).toContain('TEXT("capability-token")');
    // 32 random bytes → 64 lowercase hex chars, no trailing newline.
    expect(store).toMatch(/TEXT\("%02x"\)/); // hex encoding via TEXT("%02x")
    // SECRET HYGIENE: token value is never logged; file path may appear on error.
    expect(store).not.toMatch(/\*Token\b.*UE_LOG|UE_LOG.*\bToken\b/);
  });

  it('refuses every non-loopback native startup: it has no TLS (fail-closed)', () => {
    const lifecycle = privateSource(
      'MCP',
      'Transport',
      'McpNativeTransportLifecycle.cpp',
    );
    // An allowed non-loopback host refuses to start (return false) whatever the token setting: the token would cross
    // the network in clear text, so remote clients come in through a tunnel to loopback.
    const refusal = lifecycle.indexOf('SECURITY: refusing to bind native MCP to non-loopback');
    expect(refusal).toBeGreaterThan(-1);
    expect(lifecycle.slice(lifecycle.lastIndexOf('else if (!bIsLoopback)', refusal), refusal)).not.toContain('bRequireCapabilityToken');
    expect(lifecycle.slice(refusal, lifecycle.indexOf('McpSetNativeListenerLoopback', refusal))).toMatch(/return false;\s*\}\s*$/u);
    // Disallowed-host loopback fallback must be preserved (separate branch).
    expect(lifecycle).toContain('falling back to 127.0.0.1');
  });

  it('refuses non-loopback WebSocket startup unless capability token is required and destroys the listen socket before returning (fail-closed)', () => {
    const server = withoutLineComments(privateSource(
      'Transport',
      'WebSocket',
      'McpBridgeWebSocketServer.cpp',
    ));
    // The non-loopback bind branch couples LAN exposure to token auth and
    // refuses to start the listener (return 0) when the token is not required.
    // There is NO unauthenticated loopback fallback for the unsafe explicit
    // non-loopback path — the operator must enable Require Capability Token.
    expect(server).toContain(
      'SECURITY: refusing to bind WebSocket bridge to non-loopback',
    );
    expect(server).toContain('bRequireCapabilityToken');
    // Default loopback behavior and the disallowed-host loopback fallback must
    // still be preserved (separate branches).
    expect(server).toContain('Falling back to 127.0.0.1');

    // The refusal must not leak the already-created listen socket: it must
    // explicitly destroy it before the function returns (the ON_SCOPE_EXIT
    // guard is only a backstop).
    const secIdx = server.indexOf(
      'SECURITY: refusing to bind WebSocket bridge to non-loopback',
    );
    const destroyIdx = server.indexOf('DestroyListenSocket();', secIdx);
    const retIdx = server.indexOf('return 0;', secIdx);
    // Both must live after the refusal log, and the destroy must precede return.
    expect(destroyIdx).toBeGreaterThan(secIdx);
    expect(retIdx).toBeGreaterThan(secIdx);
    expect(destroyIdx).toBeLessThan(retIdx);

    // The same branch refuses a LAN bind without TLS: the token travels in bridge_hello, which anyone on the network
    // reads from a plain socket. It destroys the listen socket and returns as the token refusal does.
    const tlsIdx = server.indexOf("to non-loopback '%s' without TLS");
    expect(tlsIdx).toBeGreaterThan(retIdx);
    // It sits in that same branch, the one a LAN bind with Allow Non Loopback takes, not in the branch that falls
    // back to loopback, and directly in it: no condition of its own wraps it (one on the token setting would let a
    // listener with the token required start plain).
    const lanIdx = server.indexOf('else if (bAllowNonLoopback)');
    expect(lanIdx).toBeGreaterThan(-1);
    expect(lanIdx).toBeLessThan(secIdx);
    expect(server.slice(lanIdx, tlsIdx)).not.toMatch(/\}\s*else\b/u);
    const fallbackIdx = server.indexOf('is not a loopback address and bAllowNonLoopback is false');
    expect(fallbackIdx).toBeGreaterThan(tlsIdx);
    const ifMatches = [...server.slice(0, tlsIdx).matchAll(/\bif\s*\(/gu)];
    const tlsIf = ifMatches[ifMatches.length - 1];
    expect(tlsIf).toBeDefined();
    const tlsIfIdx = tlsIf?.index ?? -1;
    const braces = (text: string): number => {
      const code = text.replace(/"(?:[^"\\]|\\.)*"/gu, '""');
      return (code.match(/\{/gu) ?? []).length - (code.match(/\}/gu) ?? []).length;
    };
    expect(braces(server.slice(server.indexOf('{', lanIdx), tlsIfIdx))).toBe(1);
    // The refusal is for TLS being off, and for that alone: joined to any other setting, a listener could start
    // plain. Any spelling of "TLS is off" will do, with or without spaces and parentheses.
    const condStart = tlsIfIdx + (tlsIf?.[0].length ?? 0);
    let depth = 1;
    let condEnd = condStart;
    while (condEnd < server.length && depth > 0) {
      if (server[condEnd] === '(') depth += 1;
      else if (server[condEnd] === ')') depth -= 1;
      condEnd += 1;
    }
    const tlsCondition = server.slice(condStart, condEnd - 1).replace(/[\s()]/gu, '');
    expect(tlsCondition).toMatch(/^(?:!bUseTls|bUseTls==false|false==bUseTls)$/u);
    expect(server.slice(tlsIdx, server.indexOf('}', tlsIdx))).toMatch(/DestroyListenSocket\(\);\s*return 0;\s*$/u);
  });

  it('sets the WebSocket TLS up without the engine SSL manager, whose answer is false in every editor build', () => {
    // FSslManager::InitializeSsl() initialises OpenSSL only in a monolithic build and returns false in a modular one.
    // Taking that for a failure refused every wss client on every engine; the module's own OpenSSL initialises itself.
    const tls = privateSource('Transport', 'WebSocket', 'McpBridgeWebSocketTls.cpp').replace(/\/\/[^\n]*/gu, '');
    expect(tls).not.toContain('InitializeSsl(');
    // What makes the listener's TLS worth having stays: a TLS 1.2 floor, a certificate, its key, and the two matching.
    for (const check of [
      'SSL_CTX_set_min_proto_version(SslContext, TLS1_2_VERSION)',
      'SSL_CTX_use_certificate_file(',
      'SSL_CTX_use_PrivateKey_file(',
      'SSL_CTX_check_private_key(SslContext) != 1',
    ]) {
      expect(tls).toContain(check);
    }
  });

  it('accepts in-project absolute file paths but still enforces containment', () => {
    // The resolver lives in the header the sanitizer header includes at its end.
    const source = privateSource(
      'Foundation',
      'BridgeHelpers',
      'Security',
      'McpProjectPathsResolve.h',
    );
    const resolver = source.slice(
      source.indexOf('bool McpResolveProjectFilePath'),
    );

    // An absolute path is no longer rejected up front...
    expect(resolver).not.toMatch(
      /ProjectRelativePath\.IsEmpty\(\)\s*\|\|\s*!FPaths::IsRelative/u,
    );
    expect(resolver).toContain('const bool bWasAbsolute');

    // ...but it must still be collapsed and then containment-checked. The
    // containment call is the security boundary, so it has to come after the
    // absolute branch and before any success return.
    const absoluteBranch = resolver.indexOf('if (bWasAbsolute)');
    const traversalGuard = resolver.indexOf('CollapseRelativeDirectories');
    const containment = resolver.indexOf('McpValidateProjectSnapshotFilePath(');
    const successReturn = resolver.indexOf('OutAbsolutePath = MoveTemp');

    expect(absoluteBranch).toBeGreaterThan(-1);
    expect(traversalGuard).toBeGreaterThan(absoluteBranch);
    expect(containment).toBeGreaterThan(traversalGuard);
    expect(successReturn).toBeGreaterThan(containment);
  });

  it('bounds render workload controls before applying CVars', () => {
    const consoleSource = privateSource(
      'Domains',
      'Render',
      'McpRenderConsole.cpp',
    );
    const renderTargetSource = privateSource(
      'Domains',
      'Texture',
      'McpTextureRenderTarget.cpp',
    );

    expect(consoleSource).toContain('ReadBoundedNumberSetting');
    expect(consoleSource).toContain('SamplesPerPixel');
    expect(consoleSource).toContain('MaxBounces');
    expect(consoleSource).toContain('MaxRoughness');
    expect(consoleSource).toContain('Radius');

    const boundedReader = consoleSource.slice(
      consoleSource.indexOf('bool ReadBoundedNumberSetting'),
      consoleSource.indexOf('void ApplyNumberSetting'),
    );
    expect(boundedReader).toContain('!Settings->TryGetNumberField(Field, Value)');
    expect(boundedReader).toContain('!FMath::IsFinite(Value)');
    expect(boundedReader).toContain('Value < MinValue || Value > MaxValue');
    expect(boundedReader).toContain('Value != FMath::FloorToDouble(Value)');
    expect(consoleSource).not.toContain('void AddNumberSetting');

    expect(renderTargetSource).toContain('MaxAllocationBytes = 512ll * 1024ll * 1024ll');
    expect(renderTargetSource).toContain('MaxRenderTargetDimension = 8192');
    expect(renderTargetSource).not.toContain('Width > 16384');
  });

  // One pass over every plugin source file: 0.1 s alone, but over the 10 s default on a loaded
  // machine (the suite's other whole-tree tests carry 60 s for the same reason).
  it('never calls UPackage::SavePackage outside the Safety wrappers', () => {
    const root = resolve(process.cwd(), 'plugins/EngineWire/Source');
    const offenders = readdirSync(root, { recursive: true, encoding: 'utf8' })
      .filter((file) => file.endsWith('.cpp') || file.endsWith('.h'))
      .filter((file) => readFileSync(resolve(root, file), 'utf8').includes('UPackage::SavePackage'));
    expect(offenders).toEqual([]);
  }, 60_000);
});
