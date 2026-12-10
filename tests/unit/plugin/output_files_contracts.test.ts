// Wiring contracts of system_control list_output_files / delete_output_file: which folders they reach, and the
// folders a delete leaves empty. Behaviour belongs to the integration cases in tests/mcp-tools/core/system-control.test.mjs.

import { readFileSync } from 'node:fs';
import { join } from 'node:path';

import { describe, expect, it } from 'vitest';

const DIR = join('plugins', 'EngineWire', 'Source', 'EngineWire', 'Private', 'Domains', 'SystemControl');
const FILE = join(DIR, 'McpSystemOutputFiles.cpp');
const SECURITY_DIR = join('plugins', 'EngineWire', 'Source', 'EngineWire', 'Private', 'Foundation', 'BridgeHelpers', 'Security');
/** Block and line comments removed, so no assertion can be satisfied by prose. */
const code = (file = FILE): string => readFileSync(file, 'utf8').replace(/\/\*[\s\S]*?\*\//gu, ' ').replace(/\/\/[^\n]*/gu, ' ');

describe('output files', () => {
  // Contact sheets and capture passes go to Saved/Captures and EngineWire keeps its own files under Saved/EngineWire
  // (layout images, the asset index, recipes, plugins remove_plugin moved aside): neither could be listed or deleted.
  // export_mesh writes to Saved/Exports by default and the thumbnail action's outputPath points at Saved/Thumbnails:
  // files there could not be removed without reaching into the project from a shell. export_texture writes to
  // Saved/TextureExports and start_video_capture to Saved/VideoCaptures by default: an app could not see them again.
  it('reach the captures, EngineWire, exports, thumbnails, texture export and video folders beside the screenshot and snapshot folders', () => {
    expect(code()).toMatch(/OutputRoots\[\] = \{TEXT\("Saved\/Screenshots"\), TEXT\("Saved\/Captures"\), TEXT\("Saved\/EngineWire"\),\s*TEXT\("Saved\/Exports"\), TEXT\("Saved\/Thumbnails"\), TEXT\("Saved\/TextureExports"\),\s*TEXT\("Saved\/VideoCaptures"\), TEXT\("Saved\/unreal-mcp"\), TEXT\("tmp\/unreal-mcp"\),\s*TEXT\("temp\/unreal-mcp"\)\};/u);
  });

  // A symbolic link or junction inside an output root sent the delete, and the walk that removes emptied folders,
  // outside the project; the shared project-file resolver refuses a link on the way.
  it('a delete and the listing resolve each file through the shared project-file resolver', () => {
    const source = code();
    expect(source).toContain('McpResolveProjectFilePath(Path, Full, ResolveError)');
    expect(source.indexOf('McpResolveProjectFilePath(Path, Full, ResolveError)')).toBeLessThan(source.indexOf('IFileManager::Get().Delete(*Full'));
    expect(source).toMatch(/FolderInProject\.Add\(Folder, McpResolveProjectFilePath\(Relative, Resolved, Ignored\)\)/u);
  });

  // read_output_file hands a saved picture or text back; it reaches exactly the files a delete reaches, through the
  // same roots and the same refusal of a link on the way.
  it('a read and a delete resolve their file through the one output-file check', () => {
    expect(code()).toMatch(/DeleteOneOutputFile\(FString Path, FString& OutErrorCode, FString& OutError\) \{\s*FString Full;\s*FString RootFull;\s*const bool bFound = ResolveOutputFile\(/u);
    expect(code(join(DIR, 'McpSystemOutputFileRead.cpp'))).toContain('if (!ResolveOutputFile(Path, Full, RootFull, ErrorCode, Error))');
  });

  // A caller held to some of the project's content paths (a team's scoped token) could read every output file:
  // other apps' screenshots and exports and EngineWire's own records under Saved/EngineWire. The read refuses it
  // before any file is resolved, as read_cpp_class does.
  it('a read refuses a path-restricted caller before it resolves any file', () => {
    const source = code(join(DIR, 'McpSystemOutputFileRead.cpp'));
    const refusal = source.indexOf('McpCapabilityPrincipal::ActiveRequestIsPathRestricted()');
    expect(refusal).toBeGreaterThan(source.indexOf('bool HandleReadOutputFile('));
    expect(refusal).toBeLessThan(source.indexOf('ResolveOutputFile(Path, Full, RootFull, ErrorCode, Error)'));
    expect(source.slice(refusal, refusal + 400)).toContain('TEXT("PATH_NOT_PERMITTED")');
  });

  it('a text page is cut from the whole file with its credentials already masked', () => {
    const source = code(join(DIR, 'McpSystemOutputFileRead.cpp'));
    const masked = source.indexOf('Text = McpMaskSecrets(Text);');
    expect(masked).toBeGreaterThan(source.indexOf('FFileHelper::BufferToString(Text,'));
    expect(masked).toBeLessThan(source.indexOf('Text.Mid(Offset, Count)'));
    expect(masked).toBeLessThan(source.indexOf('SetNumberField(TEXT("totalChars"), Text.Len())'));
  });

  // Every reply string is masked once more on its way out. A page cut between a name and its masked value
  // ("token=[R") was masked again and outgrew its count, so returned and nextOffset no longer matched the text sent.
  it('a page ends before any text the reply\'s own masking pass would change', () => {
    const source = code(join(DIR, 'McpSystemOutputFileRead.cpp'));
    const again = source.indexOf('McpMaskSecrets(Page)');
    expect(again).toBeGreaterThan(source.indexOf('FString Page = Text.Mid(Offset, Count);'));
    expect(again).toBeLessThan(source.indexOf('SetStringField(TEXT("text"), Page)'));
    expect(source.indexOf('Page.LeftInline(Count);')).toBeGreaterThan(again);
    expect(source.indexOf('SetNumberField(TEXT("returned"), Count)')).toBeGreaterThan(source.indexOf('Page.LeftInline(Count);'));
  });

  // The start of the mask ("token=[R") counted as masked, so a credential that was those characters ("password=[RED")
  // was left in the file and the page. Only the whole mask counts; a page cut inside one ends before that value.
  it('only the whole [REDACTED] counts as masked, and a page cut inside one ends before it', () => {
    const masker = code(join(SECURITY_DIR, 'McpSecretMaskText.cpp'));
    expect(masker).toContain('return End - Start == Marker.Len() && FCString::Strncmp(*Text + Start, *Marker, Marker.Len()) == 0;');
    const source = code(join(DIR, 'McpSystemOutputFileRead.cpp'));
    expect(source).toMatch(/if \(Same == Page\.Len\(\) && Again\.EndsWith\(Masked, ESearchCase::CaseSensitive\)\) \{\s*Same = Again\.Len\(\) - Masked\.Len\(\);/u);
  });

  // Only the pixel count was held to 4096x4096, so a 50000x300 strip passed, and fitting it multiplied a destination
  // index by a source side in 32 bits. Each side is held to 4096 now, and the resampler counts in 64 bits.
  it('a picture past 4096 on either side is refused before it is decoded, and the resampler index math is 64-bit', () => {
    const source = code(join(DIR, 'McpSystemOutputFileRead.cpp'));
    const refusal = source.indexOf('Width > MaxPictureSide || Height > MaxPictureSide');
    expect(refusal).toBeGreaterThan(0);
    expect(refusal).toBeLessThan(source.indexOf('DecodePicture(*Wrapper'));
    const resample = code(join('plugins', 'EngineWire', 'Source', 'EngineWire', 'Private', 'Foundation', 'Viewport', 'McpScreenshotResample.cpp'));
    expect(resample).toContain('int32((int64(DstX) * SrcSize.X) / DstSize.X)');
    expect(resample).toContain('int32((int64(DstY) * SrcSize.Y) / DstSize.Y)');
    expect(resample).not.toMatch(/\(Dst[XY] \* SrcSize/u);
  });

  // The picture path read width, height and returnBase64 through the screenshot resolver, inputs its record does not
  // declare (the gateway refuses them). It reads resolution alone, the box it declares.
  it('a picture is fitted inside the declared resolution alone', () => {
    const source = code(join(DIR, 'McpSystemOutputFileRead.cpp'));
    expect(source).not.toContain('ResolveScreenshotResolutionForMcp');
    expect(source).toContain('Payload->TryGetStringField(TEXT("resolution"), Resolution);');
    expect(source).toContain('FitInsideResolutionForMcp(Resolution, Source, Size, Error)');
  });

  it('a delete takes the folders it leaves empty, never the root and never a folder still holding something', () => {
    const source = code();
    expect(source).toMatch(/for \(FString Dir = FPaths::GetPath\(Full\); !bExistsAfter && Dir\.Len\(\) > RootFull\.Len\(\) &&\s*IFileManager::Get\(\)\.DeleteDirectory\(\*Dir, false, false\);/u);
    expect(source).not.toMatch(/DeleteDirectory\([^)]*true\)/u);
  });
});
