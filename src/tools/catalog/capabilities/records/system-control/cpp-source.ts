/**
 * Project C++ source records (2): list_cpp_classes, read_cpp_class. create_cpp_class, edit_cpp_class and
 * remove_cpp_class (system-ops.ts) write a project's C++ classes; these two read them.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const PT = 'system_control';

const ROW = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;

export const CPP_SOURCE_RECORDS: readonly CapabilityRecordSource[] = [
  // A client with no shell on the editor's machine had no way to see the project's C++: it guessed folders in its own
  // sandbox, or read files through execute_python.
  buildCoreRecord({
    parentTool: PT,
    action: 'list_cpp_classes',
    domain: 'build',
    family: 'build',
    topics: ['list c++ classes', 'find c++ source', 'project c++ files', 'project source files', 'project modules', 'where is the c++ code'],
    summary: 'List the project\'s own C++ code: its modules (name, type, source folder as a full path, loaded or not), the classes, structs and enums each loaded module declares (name with prefix, parent, header and .cpp), and every source file under the project\'s Source folder (headers, .cpp files, Build.cs and Target.cs rules) with its size. Paths are relative to the project folder, as read_cpp_class takes them. Engine and plugin code is not listed, and a caller held to path prefixes gets nothing (PATH_NOT_PERMITTED).',
    whenToUse: ['The project\'s C++ code must be found, reviewed or explained: which classes it has and where their files are.', 'Before read_cpp_class or edit_cpp_class, to learn a class\'s name and files.'],
    whenNotToUse: ['A Blueprint class (use manage_blueprint or inspect).', 'An engine or plugin class (use inspect inspect_class).'],
    inputProps: {
      moduleName: { type: 'string', description: 'Only this project module (a wrong name lists the modules, MODULE_NOT_FOUND).' },
      filter: { type: 'string', description: 'Only classes whose name, and files whose path, hold this text (case-insensitive).' },
    },
    required: [],
    outputProps: {
      projectDir: { type: 'string', description: 'The project folder, full path.' },
      sourceDir: { type: 'string', description: 'The project\'s Source folder, full path.' },
      modules: { type: 'array', items: ROW, description: 'Each project module: name, type (Runtime, Editor ...), sourceFolder (full path), loaded.' },
      classes: { type: 'array', items: ROW, description: 'Each class, struct or enum a loaded project module declares: name (AMyActor, FMyRow, EMyState), kind (class, interface, struct or enum), module, parent (classes and structs that derive from one), header and source (project-relative; source only when one .cpp of the header\'s name is in the module).' },
      files: { type: 'array', items: ROW, description: 'Each source file under Source: path (project-relative), module (absent for a Target.cs), kind (header, source or rules), sizeBytes.' },
    },
    outputRequired: [],
    effect: 'read',
    exampleInput: { action: 'list_cpp_classes', moduleName: 'MyGame' },
    exampleOutput: {
      success: true,
      message: 'MyGame: 1 module, 2 classes, 5 source files.',
      projectDir: 'C:/Projects/MyGame/',
      sourceDir: 'C:/Projects/MyGame/Source/',
      modules: [{ name: 'MyGame', type: 'Runtime', sourceFolder: 'C:/Projects/MyGame/Source/MyGame/', loaded: true }],
      classes: [
        { name: 'APickupBase', kind: 'class', module: 'MyGame', parent: 'AActor', header: 'Source/MyGame/Public/PickupBase.h', source: 'Source/MyGame/Private/PickupBase.cpp' },
        { name: 'FLootRow', kind: 'struct', module: 'MyGame', parent: 'FTableRowBase', header: 'Source/MyGame/Public/PickupBase.h' },
      ],
      files: [
        { path: 'Source/MyGame.Target.cs', kind: 'rules', sizeBytes: 312 },
        { path: 'Source/MyGame/MyGame.Build.cs', module: 'MyGame', kind: 'rules', sizeBytes: 466 },
        { path: 'Source/MyGame/MyGame.cpp', module: 'MyGame', kind: 'source', sizeBytes: 182 },
        { path: 'Source/MyGame/Private/PickupBase.cpp', module: 'MyGame', kind: 'source', sizeBytes: 1290 },
        { path: 'Source/MyGame/Public/PickupBase.h', module: 'MyGame', kind: 'header', sizeBytes: 905 },
      ],
    },
  }),
  buildCoreRecord({
    parentTool: PT,
    action: 'read_cpp_class',
    domain: 'build',
    family: 'build',
    topics: ['read c++ code', 'read c++ class', 'show c++ source', 'open header file', 'view cpp file', 'review c++ code'],
    summary: 'Read a project C++ file as its lines: a class\'s header or .cpp by className (MyActor, AMyActor or /Script/<Module>.MyActor, found as edit_cpp_class finds it), or any source file under the project\'s Source folder by file (a path list_cpp_classes gives, Build.cs and Target.cs included). startLine and lineCount read part of a long file, such as the lines around a compile error. The lines are the file\'s exact text, so a piece of them can be an edit_cpp_class find. Nothing outside the project\'s Source folder is read, and nothing for a caller held to path prefixes (PATH_NOT_PERMITTED).',
    whenToUse: ['The code of a project C++ class must be read: to review or explain it, find a bug, or learn the exact text an edit_cpp_class edit replaces.', 'A module\'s Build.cs or a Target.cs must be read.'],
    whenNotToUse: ['The project\'s classes and files are not known yet (use list_cpp_classes).', 'An engine or plugin class (use inspect inspect_class).', 'A Blueprint graph (use manage_blueprint read_graph_as_code).'],
    inputProps: {
      className: { type: 'string', description: 'The class: its name with or without the prefix (MyActor or AMyActor), or /Script/<Module>.MyActor.' },
      moduleName: { type: 'string', description: 'With className: the project module that holds it; default every project module.' },
      part: { type: 'string', enum: ['header', 'source'], description: 'With className: header (<Name>.h, the default) or source (<Name>.cpp).' },
      file: { type: 'string', description: 'A source file under the project\'s Source folder: project-relative as list_cpp_classes gives it (Source/MyGame/Public/PickupBase.h), or a full path. Headers, .cpp files and .cs rules only.' },
      startLine: { type: 'integer', minimum: 1, description: 'The first line to return (default 1).' },
      lineCount: { type: 'integer', minimum: 1, description: 'How many lines to return (default to the end of the file).' },
    },
    required: [],
    requiredOneOf: ['className', 'file'],
    outputProps: {
      file: { type: 'string', description: 'The file read, project-relative.' },
      path: { type: 'string', description: 'The file read, full path.' },
      moduleName: { type: 'string', description: 'The project module that holds it (absent for a Target.cs).' },
      totalLines: { type: 'number', description: 'How many lines the whole file has.' },
      startLine: { type: 'number', description: 'The line number of lines[0].' },
      lines: { type: 'array', items: { type: 'string' }, description: 'The lines read, in order, each without its line ending: lines[i] is line startLine + i (in a later page, startLine + page.offset + i).' },
      lineEnding: { type: 'string', description: 'crlf or lf: how the file ends its lines (edit_cpp_class accepts finds written either way).' },
      nextCall: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'With className: the call that reads the class\'s other file (its .cpp after the header, its header after the .cpp).' },
    },
    outputRequired: [],
    effect: 'read',
    exampleInput: { action: 'read_cpp_class', className: 'APickupBase', part: 'source' },
    exampleOutput: {
      success: true,
      message: 'Source/MyGame/Private/PickupBase.cpp: lines 1-12 of 12.',
      file: 'Source/MyGame/Private/PickupBase.cpp',
      path: 'C:/Projects/MyGame/Source/MyGame/Private/PickupBase.cpp',
      moduleName: 'MyGame',
      totalLines: 12,
      startLine: 1,
      lines: ['#include "PickupBase.h"', '', 'APickupBase::APickupBase()', '{', '\tPrimaryActorTick.bCanEverTick = false;', '}', '', 'void APickupBase::Collect(int32 Amount)', '{', '\tValue -= Amount;', '\tOnCollected.Broadcast(Value);', '}'],
      lineEnding: 'crlf',
      nextCall: { tool: 'system_control', action: 'read_cpp_class', params: { className: 'APickupBase', moduleName: 'MyGame', part: 'header' } },
    },
  }),
];
