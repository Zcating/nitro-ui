/**
 * Bundles the example application for the HarmonyOS NitroUI runtime.
 * Emits the JavaScript bundle and bundled image/font assets into the entry
 * module's rawfile directory.
 */

import { mkdir } from 'node:fs/promises'
import { join, resolve } from 'node:path'
import { bundle } from 'nitro-ui-bundler'

const root = resolve(import.meta.dir, '..')
const entry = join(root, 'src/index.tsx')
const rawfile = join(root, 'harmony/entry/src/main/resources/rawfile')
const output = join(rawfile, 'nitro-ui-harmony.js')
const assets = join(rawfile, 'nitro-assets')

await mkdir(rawfile, { recursive: true })

await bundle(entry, output, {
  mode: 'production',
  platform: 'harmony',
  harmonyAssetsDirectory: assets,
})

console.log(`bundled ${output}`)
