import { mkdir, rm, writeFile } from 'node:fs/promises'
import { join } from 'node:path'
import type { ImageScale } from './ImageAsset'
import type { NativeAsset } from './NativeAsset'

const densities: Record<ImageScale, string> = { 1: 'mdpi', 2: 'xhdpi', 3: 'xxhdpi' }

export async function writeAndroidAssets(directory: string, assets: Iterable<NativeAsset>): Promise<void> {
  await rm(directory, { recursive: true, force: true })
  await mkdir(directory, { recursive: true })
  for (const asset of assets) {
    if (asset.kind === 'font') {
      const fonts = join(directory, 'font')
      await mkdir(fonts, { recursive: true })
      const path = join(fonts, `${asset.name}.${asset.format}`)
      await writeFile(path, asset.data)
    } else if (asset.kind === 'vector') {
      const vectors = join(directory, 'svg')
      await mkdir(vectors, { recursive: true })
      const path = join(vectors, `${asset.name}.svg`)
      await writeFile(path, asset.data)
    } else {
      for (const variant of asset.variants) {
        const density = densities[variant.scale]
        const drawables = join(directory, `drawable-${density}`)
        await mkdir(drawables, { recursive: true })
        const path = join(drawables, `${asset.name}.${asset.format}`)
        await writeFile(path, variant.data)
      }
    }
  }
}

export async function writeHarmonyAssets(directory: string, assets: Iterable<NativeAsset>): Promise<void> {
  await rm(directory, { recursive: true, force: true })
  await mkdir(directory, { recursive: true })
  for (const asset of assets) {
    if (asset.kind === 'font') {
      const path = join(directory, `${asset.name}.${asset.format}`)
      await writeFile(path, asset.data)
    } else if (asset.kind === 'vector') {
      const path = join(directory, `${asset.name}.svg`)
      await writeFile(path, asset.data)
    } else {
      const variants = [...asset.variants].sort((a, b) => b.scale - a.scale)
      const variant = variants[0]
      if (variant === undefined) continue
      const path = join(directory, `${asset.name}.${asset.format}`)
      await writeFile(path, variant.data)
    }
  }
}

export async function writeAssetCatalog(directory: string, assets: Iterable<NativeAsset>): Promise<void> {
  await rm(directory, { recursive: true, force: true })
  await mkdir(directory, { recursive: true })
  const info = { author: 'xcode', version: 1 }
  const catalog = JSON.stringify({ info: info })
  const catalogPath = join(directory, 'Contents.json')
  await writeFile(catalogPath, catalog)
  for (const asset of assets) {
    if (asset.kind === 'font') {
      await writeDataAsset(directory, asset.name, `font.${asset.format}`, asset.data)
      continue
    }
    if (asset.kind === 'bitmap' && asset.format === 'webp') {
      // actool cannot compile a WebP image set or select scales within a data set.
      for (const variant of asset.variants) {
        const name = `${asset.name}_${variant.scale}x`
        await writeDataAsset(directory, name, 'image.webp', variant.data)
      }
      continue
    }

    const imageset = join(directory, `${asset.name}.imageset`)
    await mkdir(imageset)
    let contents: string
    if (asset.kind === 'vector') {
      const path = join(imageset, 'image.svg')
      await writeFile(path, asset.data)
      contents = JSON.stringify({
        images: [{ filename: 'image.svg', idiom: 'universal' }],
        info: info,
        properties: { 'preserves-vector-representation': true },
      })
    } else {
      const images: { filename: string; idiom: string; scale: string }[] = []
      for (const variant of asset.variants) {
        const filename = `image@${variant.scale}x.${asset.format}`
        const path = join(imageset, filename)
        await writeFile(path, variant.data)
        images.push({ filename: filename, idiom: 'universal', scale: `${variant.scale}x` })
      }
      contents = JSON.stringify({ images: images, info: info })
    }
    const contentsPath = join(imageset, 'Contents.json')
    await writeFile(contentsPath, contents)
  }
}

async function writeDataAsset(directory: string, name: string, filename: string, bytes: Buffer): Promise<void> {
  const dataset = join(directory, `${name}.dataset`)
  await mkdir(dataset)
  const path = join(dataset, filename)
  await writeFile(path, bytes)
  const contents = JSON.stringify({
    data: [{ filename: filename, idiom: 'universal' }],
    info: { author: 'xcode', version: 1 },
  })
  const contentsPath = join(dataset, 'Contents.json')
  await writeFile(contentsPath, contents)
}
