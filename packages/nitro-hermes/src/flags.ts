import { readFileSync } from 'node:fs'
import { resolve } from 'node:path'

/**
 * Production Static Hermes compiler flags shared by the release bundler and the
 * OpenHarmony build script (`packages/nitro-hermes/harmony/build-ohos.sh`). The
 * list lives in `shermes-flags.txt` so both build entry points use one definition.
 */
export const productionCompilerFlags: readonly string[] = readFileSync(resolve(import.meta.dir, 'shermes-flags.txt'), 'utf8')
  .split(/\r?\n/)
  .map(line => line.trim())
  .filter(line => line.length > 0 && !line.startsWith('#'))
