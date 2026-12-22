import { join, resolve } from 'node:path'
import { z } from 'zod'
import { readAppConfig, type AppConfig } from './appConfig'
import { directoryExists, writeChanged } from './files'
import { initializeHarmony } from './initializeHarmony'

const appManifestSchema = z.object({
  app: z.object({
    bundleName: z.string().min(1),
  }),
})
const moduleManifestSchema = z.object({
  module: z.object({
    mainElement: z.string().min(1),
  }),
})

export type HarmonyProject = {
  directory: string
  bundleName: string
  entryModule: string
  ability: string
}

async function parseManifest<T>(path: string, schema: z.ZodType<T>): Promise<T> {
  const text = await Bun.file(path).text()
  const contents: unknown = Bun.JSONC.parse(text)
  return schema.parse(contents)
}

export async function readHarmonyProject(root: string, config: AppConfig): Promise<HarmonyProject | undefined> {
  const directory = resolve(root, config.harmony.project)
  if (await directoryExists(directory) === false) return undefined
  const app = await parseManifest(join(directory, 'AppScope/app.json5'), appManifestSchema)
  const module = await parseManifest(join(directory, 'entry/src/main/module.json5'), moduleManifestSchema)
  return {
    directory: directory,
    bundleName: app.app.bundleName,
    entryModule: 'entry',
    ability: module.module.mainElement,
  }
}

export async function ensureHarmonyProject(root: string): Promise<HarmonyProject> {
  const config = await readAppConfig(root)
  const existing = await readHarmonyProject(root, config)
  if (existing !== undefined) return existing
  await initializeHarmony({
    root: root,
    bundleName: `com.example.${config.name.toLowerCase()}`,
    displayName: config.name,
  })
  const created = await readHarmonyProject(root, config)
  if (created === undefined) throw new Error('The HarmonyOS project could not be read after it was created.')
  return created
}

/** Records the resolved project paths under `.nitro/` and returns the project when the app has one. */
export async function prepareHarmony(root: string, frameworkDirectory: string, config: AppConfig): Promise<HarmonyProject | undefined> {
  const project = await readHarmonyProject(root, config)
  if (project === undefined) return undefined
  const metadata = {
    projectRoot: root,
    cliDirectory: frameworkDirectory,
    projectDirectory: project.directory,
    entryModule: project.entryModule,
    bundleName: project.bundleName,
    ability: project.ability,
  }
  const serialized = JSON.stringify(metadata, undefined, 2)
  await writeChanged(join(root, '.nitro/harmony/project.json'), `${serialized}\n`)
  return project
}
