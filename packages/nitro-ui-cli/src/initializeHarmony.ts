import { cp, lstat, readFile, writeFile } from 'node:fs/promises'
import { join, resolve } from 'node:path'
import { z } from 'zod'
import manifest from '../package.json'
import nativeProject from '../native-project.json'
import { isMissingFile } from './files'

export async function initializeHarmony(options: {
  root: string
  bundleName: string
  displayName: string
}): Promise<void> {
  const { root, bundleName, displayName } = options
  const bundleSchema = z.string().max(127).regex(/^[A-Za-z][A-Za-z0-9_]*(?:\.[A-Za-z][A-Za-z0-9_]*)+$/)
  bundleSchema.parse(bundleName)
  const nameSchema = z.string().regex(/^[A-Za-z][A-Za-z0-9]*$/)
  nameSchema.parse(displayName)
  const source = resolve(import.meta.dir, '../harmony/project')
  const directory = join(root, 'harmony')
  try {
    await lstat(directory)
    throw new Error(`${directory} already exists. Native projects are initialized only once.`)
  } catch (error) {
    if (isMissingFile(error) === false) throw error
  }
  await cp(source, directory, { recursive: true, force: false, errorOnExist: true })
  const files = [
    'AppScope/app.json5',
    'AppScope/resources/base/element/string.json',
    'oh-package.json5',
    'entry/oh-package.json5',
    'entry/src/main/resources/base/element/string.json',
  ]
  for (const file of files) {
    const path = join(directory, file)
    const contents = await readFile(path, 'utf8')
    const configuredName = contents.replaceAll('__APP_NAME__', displayName)
    const configuredPackage = configuredName.replaceAll('__PACKAGE_NAME__', displayName.toLowerCase())
    const configuredBundle = configuredPackage.replaceAll('__BUNDLE_NAME__', bundleName)
    const configured = configuredBundle.replaceAll('__VERSION_NAME__', manifest.version)
    await writeFile(path, configured)
  }
  const baseline = { version: nativeProject.harmony.version, sdkVersion: manifest.version }
  const contents = JSON.stringify(baseline, undefined, 2)
  const baselinePath = join(directory, 'nitro-ui.json')
  await writeFile(baselinePath, `${contents}\n`)
}
