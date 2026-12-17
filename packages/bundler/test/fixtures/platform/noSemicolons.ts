import { Platform } from 'nitro-ui-core'

export const marker = { name: 'marker' }
Platform.select({ ios: () => console.log(marker), android: () => {}, harmony: () => {} })()

export function guarded(enabled: boolean) {
  if (enabled) Platform.select({ ios: () => console.log('guarded-ios'), android: () => {}, harmony: () => {} })()
}

export function returned() {
  return Platform.select({ ios: { name: 'returned-ios' }, android: { name: 'returned-android' }, harmony: { name: 'returned-harmony' } })
}
