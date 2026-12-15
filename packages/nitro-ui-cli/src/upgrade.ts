import { join, resolve } from 'node:path'
import { z } from 'zod'
import manifest from '../package.json'
import nativeProject from '../native-project.json'
import { directoryExists, isMissingFile, writeChanged } from './files'
import { readAppConfig } from './appConfig'

export const platformSchema = z.enum(['ios', 'android', 'harmony'])
const baselineSchema = z.object({ version: z.number().int().nonnegative(), sdkVersion: z.string() })

async function readBaselineVersion(path: string): Promise<number | undefined> {
  try {
    const contents: unknown = await Bun.file(path).json()
    return baselineSchema.parse(contents).version
  } catch (error) {
    if (isMissingFile(error) === false) throw error
    return undefined
  }
}

export async function upgradeStatus(root: string) {
  const config = await readAppConfig(root)
  const platforms = []
  for (const platform of platformSchema.options) {
    const project = platform === 'ios' ? 'ios' : platform === 'android' ? config.android.project : config.harmony.project
    const directory = resolve(root, project)
    const present = await directoryExists(directory)
    const baselinePath = join(directory, 'nitro-ui.json')
    let adoptedVersion = 0
    if (present) {
      adoptedVersion = await readBaselineVersion(baselinePath)
        ?? await readBaselineVersion(join(directory, 'react-nitro.json'))
        ?? 0
    }
    const contract = nativeProject[platform]
    if (adoptedVersion > contract.version) throw new Error(`The ${platform} project requires a newer nitro-ui-cli. Upgrade the SDK before building.`)
    const pending = contract.migrations.filter((migration) => present && migration.version > adoptedVersion)
    const migrations = pending.map((migration) => {
      const path = resolve(import.meta.dir, '..', migration.file)
      return { version: migration.version, summary: migration.summary, path: path }
    })
    let status: 'absent' | 'current' | 'pending'
    if (present) status = migrations.length === 0 ? 'current' : 'pending'
    else status = 'absent'
    platforms.push({ platform: platform, status: status, adoptedVersion: adoptedVersion, requiredVersion: contract.version, baselinePath: baselinePath, migrations: migrations })
  }
  const pending = platforms.some((platform) => platform.status === 'pending')
  const status = pending ? 'pending' : 'current'
  const skill = resolve(import.meta.dir, '../skills/nitro-ui-upgrade/SKILL.md')
  return { status: status, sdkVersion: manifest.version, skill: skill, platforms: platforms }
}

export async function upgrade(root: string, complete: boolean, json: boolean, platform: string | undefined): Promise<void> {
  const selectionSchema = platformSchema.optional()
  const selected = selectionSchema.parse(platform)
  const before = await upgradeStatus(root)
  if (complete) {
    for (const item of before.platforms) {
      if (selected !== undefined && item.platform !== selected) continue
      if (item.status === 'absent') continue
      const baseline = { version: item.requiredVersion, sdkVersion: manifest.version }
      const contents = JSON.stringify(baseline, undefined, 2)
      await writeChanged(item.baselinePath, `${contents}\n`)
    }
  }
  const status = await upgradeStatus(root)
  if (json) {
    const contents = JSON.stringify(status, undefined, 2)
    console.log(contents)
  } else {
    for (const item of status.platforms) {
      if (selected !== undefined && item.platform !== selected) continue
      console.log(`${item.platform}: ${item.status} (revision ${item.adoptedVersion}/${item.requiredVersion}).`)
      for (const migration of item.migrations) console.log(`${migration.summary}\n${migration.path}`)
    }
  }
}
