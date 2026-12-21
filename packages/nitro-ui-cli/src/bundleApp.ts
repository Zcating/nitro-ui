import { join, resolve } from 'node:path'
import { z } from 'zod'
import { bundle } from 'nitro-ui-bundler'
import { bundleRelease, bundleStaticFramework } from 'nitro-ui-bundler/release'
import { readAppConfig } from './appConfig'
import { writeChanged } from './files'

function artifactOutputsInvalid(
  platform: string | undefined,
  androidAssetsPath: string | undefined,
  harmonyAssetsPath: string | undefined,
  assetCatalogPath: string | undefined,
): boolean {
  if (assetCatalogPath !== undefined) return true
  if (platform === 'android') return androidAssetsPath === undefined || harmonyAssetsPath !== undefined
  if (platform === 'harmony') return harmonyAssetsPath === undefined || androidAssetsPath !== undefined
  return true
}

export async function bundleApp(options: {
  root: string
  release: boolean
  output: string | undefined
  entry: string | undefined
  assetCatalog: string | undefined
  androidAssetsDirectory: string | undefined
  harmonyAssetsDirectory?: string
  staticFrameworkOutput?: string
  platform: string | undefined
  xcode: boolean
}): Promise<void> {
  const {
    root,
    release,
    output,
    entry,
    assetCatalog,
    androidAssetsDirectory,
    harmonyAssetsDirectory,
    staticFrameworkOutput,
    xcode,
  } = options
  const platform = z.enum(['ios', 'android', 'harmony']).optional().parse(options.platform)
  const config = await readAppConfig(root)
  const entryPath = resolve(root, entry ?? config.entry)
  const { reactCompiler } = config
  const appPlugins = { root: root, entries: config.bundler.plugins }
  const selectedAssets = [assetCatalog, androidAssetsDirectory, harmonyAssetsDirectory].filter(
    (directory) => directory !== undefined,
  ).length
  if (selectedAssets > 1) {
    throw new Error('Select one native asset output: --asset-catalog, --android-assets-dir or --harmony-assets-dir.')
  }
  if (harmonyAssetsDirectory !== undefined && platform !== 'harmony') {
    throw new Error('--harmony-assets-dir requires --platform harmony.')
  }
  if (xcode) {
    const directory = process.env.TARGET_BUILD_DIR
    const resources = process.env.UNLOCALIZED_RESOURCES_FOLDER_PATH
    const derivedFiles = process.env.DERIVED_FILE_DIR
    if (directory === undefined || resources === undefined || derivedFiles === undefined) throw new Error('The --xcode option requires an Xcode build environment.')
    if (staticFrameworkOutput !== undefined) throw new Error('Xcode sets the native framework output in DERIVED_FILE_DIR.')
    if (androidAssetsDirectory !== undefined) throw new Error('Select one native asset output: --asset-catalog or --android-assets-dir.')
    const frameworkSource = join(derivedFiles, 'NitroUIFramework.c')
    const assetCatalogPath = join(derivedFiles, 'NitroUIImages.xcassets')
    if (process.env.CONFIGURATION === 'Debug') {
      const destination = join(directory, resources, 'main.js')
      await writeChanged(frameworkSource, '')
      await bundle(entryPath, destination, { assetCatalog: assetCatalogPath, platform: 'ios', reactCompiler: reactCompiler, appPlugins: appPlugins })
    } else {
      const destination = join(directory, resources, 'main.hbc')
      await bundleStaticFramework(entryPath, destination, frameworkSource, assetCatalogPath, 'ios', reactCompiler, appPlugins)
    }
    return
  }

  if (output === undefined) throw new Error('Specify --output or --xcode.')
  const destination = resolve(root, output)
  let assetCatalogPath: string | undefined
  if (assetCatalog !== undefined) assetCatalogPath = resolve(root, assetCatalog)
  let androidAssetsPath: string | undefined
  if (androidAssetsDirectory !== undefined) androidAssetsPath = resolve(root, androidAssetsDirectory)
  let harmonyAssetsPath: string | undefined
  if (harmonyAssetsDirectory !== undefined) harmonyAssetsPath = resolve(root, harmonyAssetsDirectory)
  if (staticFrameworkOutput !== undefined) {
    if (release === false || artifactOutputsInvalid(platform, androidAssetsPath, harmonyAssetsPath, assetCatalogPath)) {
      throw new Error('--static-framework-output requires an Android Release bundle with --android-assets-dir, or a HarmonyOS Release bundle with --harmony-assets-dir.')
    }
    const frameworkSource = resolve(root, staticFrameworkOutput)
    if (platform === 'harmony') {
      if (harmonyAssetsPath === undefined) throw new Error('--static-framework-output requires --harmony-assets-dir for HarmonyOS.')
      await bundleStaticFramework(entryPath, destination, frameworkSource, harmonyAssetsPath, 'harmony', reactCompiler, appPlugins)
    } else {
      if (androidAssetsPath === undefined) throw new Error('--static-framework-output requires --android-assets-dir for Android.')
      await bundleStaticFramework(entryPath, destination, frameworkSource, androidAssetsPath, 'android', reactCompiler, appPlugins)
    }
  } else if (platform === 'harmony') {
    await bundle(entryPath, destination, {
      mode: release ? 'production' : 'development',
      platform: 'harmony',
      harmonyAssetsDirectory: harmonyAssetsPath,
      reactCompiler: reactCompiler,
      appPlugins: appPlugins,
    })
  } else if (release) {
    await bundleRelease(entryPath, destination, assetCatalogPath, androidAssetsPath, platform, reactCompiler, appPlugins)
  } else {
    await bundle(entryPath, destination, {
      assetCatalog: assetCatalogPath,
      androidAssetsDirectory: androidAssetsPath,
      platform: platform,
      reactCompiler: reactCompiler,
      appPlugins: appPlugins,
    })
  }
}
