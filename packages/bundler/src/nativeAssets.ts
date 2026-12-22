import { createHash } from 'node:crypto'
import { readFile } from 'node:fs/promises'
import { extname, resolve } from 'node:path'
import { fileURLToPath, URL } from 'node:url'
import type { Plugin } from 'rolldown'
import type { ImageAsset } from './ImageAsset'
import type { NativeAsset } from './NativeAsset'
import { isImageAsset, readImageAsset } from './readImageAsset'
import { writeAndroidAssets, writeAssetCatalog, writeHarmonyAssets } from './writeAssets'

/** Assets the dev server sends to the app instead of packaging them. */
export interface DevServerAssets {
  /** Filled with every imported bitmap family, keyed by name, for the dev server's `/assets/<name>`. */
  images: Map<string, Extract<ImageAsset, { kind: 'bitmap' }>>
}

/** Packages the images and fonts retained in the JavaScript bundle, or sends them from a dev server. */
export function nativeAssets(
  entry: string,
  options: { assetCatalog?: string; androidAssetsDirectory?: string; harmonyAssetsDirectory?: string; devServer?: DevServerAssets },
): Plugin {
  const { assetCatalog, androidAssetsDirectory, harmonyAssetsDirectory, devServer } = options
  const outputCount = [assetCatalog, androidAssetsDirectory, harmonyAssetsDirectory].filter(value => value !== undefined).length
  if (outputCount > 1) {
    throw new Error('Select one native asset output: --asset-catalog, --android-assets-dir or --harmony-assets-dir.')
  }
  const assets = new Map<string, NativeAsset>()
  const prefix = '\0nitro-asset:'
  const namePrefix = '\0nitro-image-name:'
  const nameModule = 'nitro:asset-name'
  const templateUrl = new URL('./runtime/imageAsset.ts', import.meta.url)
  const templatePath = fileURLToPath(templateUrl)
  const devTemplateUrl = new URL('./runtime/devImageAsset.ts', import.meta.url)
  const devTemplatePath = fileURLToPath(devTemplateUrl)
  const entryPath = resolve(entry)
  let template: Promise<string> | undefined
  let devTemplate: Promise<string> | undefined

  return {
    name: 'native-assets',
    resolveId(source, importer) {
      if (source.startsWith(prefix) || source.startsWith(namePrefix)) return source
      if (importer !== undefined && assets.has(importer)) {
        if (source === nameModule) {
          const name = importer.slice(prefix.length)
          return `${namePrefix}${name}`
        }
        // Apps depend on the renderer, but only the bundler depends on nitro-ui-dev.
        const importerPath = source.startsWith('.') || source === 'nitro-ui-dev' ? templatePath : entryPath
        return this.resolve(source, importerPath)
      }
      return null
    },
    async load(id) {
      if (id.startsWith(namePrefix)) {
        const name = id.slice(namePrefix.length)
        return assetNameModule(name)
      }
      const importedAsset = assets.get(id)
      if (importedAsset !== undefined) {
        if (importedAsset.kind === 'font') {
          if (devServer === undefined) return assetNameModule(importedAsset.name)
          return devFontModule(importedAsset.name, importedAsset.data)
        }
        // Debug apps still load SVGs from the native resources the app build packages.
        if (devServer !== undefined && importedAsset.kind === 'bitmap') {
          devServer.images.set(importedAsset.name, importedAsset)
          this.addWatchFile(devTemplatePath)
          if (devTemplate === undefined) devTemplate = readFile(devTemplatePath, 'utf8')
          const code = await devTemplate
          return { code: code, moduleType: 'ts', moduleSideEffects: false }
        }
        this.addWatchFile(templatePath)
        if (template === undefined) template = readFile(templatePath, 'utf8')
        const code = await template
        return { code: code, moduleType: 'ts', moduleSideEffects: false }
      }

      const extension = extname(id)
      const suffix = extension.slice(1)
      const format = suffix.toLowerCase()
      let asset: NativeAsset
      if (format === 'ttf' || format === 'otf') {
        this.addWatchFile(id)
        const data = await readFile(id)
        const hash = createHash('sha256')
        hash.update(format)
        hash.update(data)
        const digest = hash.digest('hex')
        asset = { kind: 'font', name: `nitro_font_${digest}`, format: format, data: data }
      } else if (isImageAsset(id)) {
        asset = await readImageAsset(id, path => this.addWatchFile(path))
      } else {
        return null
      }
      const moduleId = `${prefix}${asset.name}`
      assets.set(moduleId, asset)

      const serializedModuleId = JSON.stringify(moduleId)
      const code = `
export { default } from ${serializedModuleId};
`.trim()
      return { code: code, moduleSideEffects: false }
    },
    async generateBundle(_options, bundle) {
      // The dev server sends the assets, so there is nothing to package.
      if (devServer !== undefined) return
      const includedAssets = new Set<NativeAsset>()
      const outputs = Object.values(bundle)
      for (const output of outputs) {
        if (output.type !== 'chunk') continue
        const modules = Object.entries(output.modules)
        for (const [id, module] of modules) {
          if (module.renderedLength === 0) continue
          const asset = assets.get(id)
          if (asset !== undefined) includedAssets.add(asset)
        }
      }

      if (androidAssetsDirectory !== undefined) {
        await writeAndroidAssets(androidAssetsDirectory, includedAssets)
        return
      }

      if (harmonyAssetsDirectory !== undefined) {
        await writeHarmonyAssets(harmonyAssetsDirectory, includedAssets)
        return
      }

      if (assetCatalog === undefined) {
        if (includedAssets.size > 0) {
          this.error('Image and font imports require --asset-catalog, --android-assets-dir or --harmony-assets-dir. Rebuild the app to package its native assets.')
        }
        return
      }

      await writeAssetCatalog(assetCatalog, includedAssets)
    },
  }
}

// Registers the font when the module runs, so `Text` can use it right away.
function devFontModule(name: string, data: Buffer) {
  const serializedName = JSON.stringify(name)
  const bytes = Array.from(data).join(',')
  const code = `
import { Fonts } from 'nitro-ui-renderer/hybrids';
Fonts.registerFont(${serializedName}, new Uint8Array([${bytes}]).buffer);
export default ${serializedName};
`.trim()
  return { code: code }
}

function assetNameModule(name: string) {
  const serializedName = JSON.stringify(name)
  const code = `
export default ${serializedName};
`.trim()
  return { code: code, moduleSideEffects: false }
}
