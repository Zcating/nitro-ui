import { Platform as NativePlatform } from './specs/Platform.nitro'

export const Platform = {
  /**
   * The platform the app runs on.
   * Release bundles replace it with their platform.
   */
  OS: NativePlatform.OS,

  /**
   * Returns the value for the platform the app runs on.
   * Release bundles keep only the value for their platform.
   */
  select<IOS, Android, Harmony>(values: { ios: IOS; android: Android; harmony: Harmony }): IOS | Android | Harmony {
    return values[NativePlatform.OS]
  },
}
