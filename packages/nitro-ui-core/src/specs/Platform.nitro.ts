import { Android, iOS, type HybridObject } from 'nitro-core'

export * from '#nitro/Platform'

export type PlatformOS = 'ios' | 'android' | 'harmony'

/** Reports the platform the app runs on. */
@Android({
  language: 'kotlin',
  implementation: { className: 'HybridPlatform' },
})
@iOS({
  language: 'swift',
  implementation: {
    className: 'HybridPlatform',
  },
})
export declare class Platform extends HybridObject {
  static readonly OS: PlatformOS
}
