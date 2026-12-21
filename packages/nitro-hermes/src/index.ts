import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';

export { productionCompilerFlags } from './flags';
export const hermesSourceDirectory = resolve(import.meta.dir, '../hermes');
export const hermesBuildDirectory = resolve(import.meta.dir, '../.build/hermes-cmake');
const host = `${process.platform}-${process.arch}`;
const packageName = host === 'win32-x64' ? 'nitro-hermes-windows64' : `nitro-hermes-${host}`;
const manifest = import.meta.resolve(`${packageName}/package.json`);
const manifestPath = fileURLToPath(manifest);
const directory = dirname(manifestPath);
export const hermesBinDirectory = resolve(directory, 'bin');
/** The file extension of the host compilers: `.exe` on Windows. */
export const executableSuffix = process.platform === 'win32' ? '.exe' : '';
export const shermesPath = resolve(hermesBinDirectory, `shermes${executableSuffix}`);
export const hermescPath = resolve(hermesBinDirectory, `hermesc${executableSuffix}`);
