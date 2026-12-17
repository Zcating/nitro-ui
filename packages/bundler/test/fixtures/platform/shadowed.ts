import { Platform } from 'nitro-ui-core'

type Selector = { OS: string; select: (values: { ios: string; android: string }) => string }
const local: Selector = { OS: 'local', select: values => values.android }

export function parameter(Platform: Selector) {
  return Platform.select({ ios: 'parameter-ios', android: 'parameter-android' })
}

export function destructured({ Platform }: { Platform: Selector }) {
  return Platform.OS
}

export function hoisted() {
  {
    var Platform = local
  }
  return Platform.OS
}

export function block() {
  {
    const Platform = local
    Platform.OS
  }
  return Platform.select({ ios: 'after-block-ios', android: 'after-block-android', harmony: 'after-block-harmony' })
}

export function caught() {
  try {
    throw local
  } catch (Platform) {
    return (Platform as Selector).OS
  }
}

export function loop() {
  for (const Platform of [local]) return Platform.OS
  return ''
}

export const named = function Platform() {
  return (Platform as unknown as Selector).OS
}

export const imported = () => Platform.select({ ios: 'imported-ios', android: 'imported-android', harmony: 'imported-harmony' })
