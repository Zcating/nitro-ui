import { Platform } from 'nitro-ui-core'

export const value = Platform.select({ ios: `on ${Platform.OS}`, android: 'android', harmony: 'harmony' })
