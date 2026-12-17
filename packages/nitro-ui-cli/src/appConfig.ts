import { join } from 'node:path'
import { z } from 'zod'

export const appConfigSchema = z.object({
  name: z.string().regex(/^[A-Za-z][A-Za-z0-9]*$/),
  layoutEngine: z.string().min(1).optional(),
  /** Runs the React Compiler on the app's own code. Set to false to turn it off. */
  reactCompiler: z.boolean().default(true),
  entry: z.string().min(1).default('src/index.tsx'),
  bundler: z.object({
    plugins: z.array(z.union([z.string().min(1), z.tuple([z.string().min(1), z.unknown()])])).default([]),
  }).prefault({}),
  modules: z.array(z.string().min(1)).default(['Modules/*']),
  ios: z.object({
    project: z.string().min(1).default('ios/NitroUI.xcodeproj'),
    scheme: z.string().min(1).default('NitroUI'),
    target: z.string().min(1).optional(),
  }).prefault({}),
  android: z.object({
    project: z.string().min(1).default('android'),
    module: z.string().regex(/^[A-Za-z][A-Za-z0-9_:]*$/).default('app'),
    debugVariant: z.string().regex(/^[A-Za-z][A-Za-z0-9]*$/).default('debug'),
    releaseVariant: z.string().regex(/^[A-Za-z][A-Za-z0-9]*$/).default('release'),
  }).prefault({}),
  harmony: z.object({
    project: z.string().min(1).default('harmony'),
  }).prefault({}),
  harness: z.object({
    /** Host processes that tests reach at `http://localhost:<port>`, such as a local HTTP test server. */
    servers: z.array(z.object({
      command: z.array(z.string().min(1)).min(1),
      port: z.number().int().min(1).max(65535),
    })).default([]),
  }).prefault({}),
})

export type AppConfig = z.infer<typeof appConfigSchema>

export async function readAppConfig(root: string): Promise<AppConfig> {
  const path = join(root, 'app.json')
  const contents: unknown = await Bun.file(path).json()
  return appConfigSchema.parse(contents)
}
