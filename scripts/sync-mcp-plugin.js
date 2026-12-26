#!/usr/bin/env node
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { enginePluginFiles } from './package-plugin.mjs';

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);

const SOURCE_RELATIVE = ['..', 'plugins', 'EngineWire'];
const sourceDir = path.resolve(__dirname, ...SOURCE_RELATIVE);

function showHelp() {
  const scriptName = path.basename(process.argv[1]);
  console.log(`Usage: node ${scriptName} [--engine <engine_plugins_dir>] [--project <project_plugins_dir>] [--dry-run] [--clean-engine] [--clean-project]`);
  console.log('Copies the EngineWire plugin from this repository into Engine and/or Project plugin directories.');
  console.log('--engine <dir>         Path to the Engine/Plugins directory (the script appends EngineWire automatically).');
  console.log('--project <dir>        Path to the Project/Plugins directory (the script appends EngineWire automatically).');
  console.log('--dry-run              Log the operations without modifying the filesystem.');
  console.log('--clean-engine         Remove the destination engine plugin directory before copying.');
  console.log('--clean-project        Remove the destination project plugin directory before copying.');
  console.log('--help                 Show this message.');
}

function parseArgs(argv) {
  const args = {
    engine: null,
    project: null,
    dryRun: false,
    cleanEngine: false,
    cleanProject: false,
    help: false
  };

  function readOptionValue(optionName) {
    const value = argv[++i];
    if (!value || value.startsWith('--')) {
      throw new Error(`Missing value for ${optionName}`);
    }
    return value;
  }

  let i = 2;
  for (; i < argv.length; i += 1) {
    const token = argv[i];
    switch (token) {
      case '--engine':
        args.engine = readOptionValue(token);
        break;
      case '--project':
        args.project = readOptionValue(token);
        break;
      case '--dry-run':
        args.dryRun = true;
        break;
      case '--clean-engine':
        args.cleanEngine = true;
        break;
      case '--clean-project':
        args.cleanProject = true;
        break;
      case '--help':
      case '-h':
        args.help = true;
        break;
      default:
        console.error(`Unknown argument: ${token}`);
        args.help = true;
        break;
    }
  }

  return args;
}

function ensureSourceExists() {
  if (!fs.existsSync(sourceDir) || !fs.statSync(sourceDir).isDirectory()) {
    throw new Error(`Source directory missing: ${sourceDir}`);
  }
}

function resolveDestination(rootDir, label) {
  if (!rootDir) {
    return null;
  }

  const fullPath = path.resolve(rootDir, 'EngineWire');
  if (!fs.existsSync(path.dirname(fullPath))) {
    throw new Error(`Destination parent directory does not exist for ${label}: ${path.dirname(fullPath)}`);
  }

  return fullPath;
}

function removeDir(targetPath, dryRun) {
  if (!fs.existsSync(targetPath)) {
    return;
  }

  if (dryRun) {
    console.log(`[dry-run] Would remove directory: ${targetPath}`);
    return;
  }

  fs.rmSync(targetPath, { recursive: true, force: true });
  console.log(`Removed existing directory: ${targetPath}`);
}

function copyDir(targetPath, dryRun) {
  if (dryRun) {
    console.log(`[dry-run] Would copy ${sourceDir} -> ${targetPath}`);
    return;
  }

  fs.cpSync(sourceDir, targetPath, { recursive: true });
  console.log(`Copied ${sourceDir} -> ${targetPath}`);
}

// The plugin was called McpAutomationBridge before. A copy left beside EngineWire would load
// as well, and the two would fight over the same ports.
function removeLegacyCopy(targetPath, dryRun) {
  removeDir(path.join(path.dirname(targetPath), 'McpAutomationBridge'), dryRun);
}

function main() {
  const args = parseArgs(process.argv);

  if (args.help || (!args.engine && !args.project)) {
    showHelp();
    return;
  }

  ensureSourceExists();

  // Check both destinations before a clean sync removes anything. A former bridge declares the same module
  // as the new internal one. Never delete it automatically: a .uproject may still require the old plugin.
  const engineDest = resolveDestination(args.engine, 'engine');
  const projectDest = resolveDestination(args.project, 'project');
  const retired = new Set(['enginewiregroom', 'enginewireplanarcut']);
  for (const dest of [engineDest, projectDest].filter(Boolean)) {
    for (const [name, descriptor] of enginePluginFiles(path.dirname(dest))) {
      if (retired.has(name.toLowerCase())) {
        throw new Error(`${descriptor} conflicts with the internal ${name} module. Remove the old bridge reference from affected .uproject files and move the old plugin outside Plugins before syncing. Nothing was copied or removed.`);
      }
    }
  }

  if (engineDest) {
    if (args.cleanEngine) {
      removeDir(engineDest, args.dryRun);
    }
    copyDir(engineDest, args.dryRun);
    removeLegacyCopy(engineDest, args.dryRun);
  }

  if (projectDest) {
    if (args.cleanProject) {
      removeDir(projectDest, args.dryRun);
    }
    copyDir(projectDest, args.dryRun);
    removeLegacyCopy(projectDest, args.dryRun);
  }

  console.log('Done. Clean sync removes plugin binaries/intermediates; rebuild the project if Unreal cannot find the module.');
}

try {
  main();
} catch (err) {
  console.error(`Error: ${err.message}`);
  process.exitCode = 1;
}
