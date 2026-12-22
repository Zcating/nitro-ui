/**
 * Bundles the spike's JavaScript for Hermes.
 *
 * Hermes evaluates plain scripts, so the bundle is an IIFE without `import` or
 * `export` statements. `process.env.NODE_ENV` is replaced so React picks its
 * production build.
 */

import { mkdir } from 'node:fs/promises'
import { dirname, join, resolve } from 'node:path'

const root = resolve(import.meta.dir, '..')
const entrypoint = join(root, 'src/entry.ts')
const outputDirectory = join(root, 'harmony/entry/src/main/resources/rawfile')
const output = join(outputDirectory, 'nitro-ui-harmony.js')

await mkdir(outputDirectory, { recursive: true })

const result = await Bun.build({
  entrypoints: [entrypoint],
  outdir: outputDirectory,
  target: 'browser',
  format: 'iife',
  naming: { entry: 'nitro-ui-harmony.js' },
  define: { 'process.env.NODE_ENV': '"production"' },
})

if (!result.success) {
  for (const log of result.logs) {
    console.error(log)
  }
  throw new Error('Failed to bundle the Harmony spike JavaScript.')
}

console.log(`bundled ${output}`)
