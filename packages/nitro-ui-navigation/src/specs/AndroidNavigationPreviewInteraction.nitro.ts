import { Android, type HybridObject } from 'nitro-core'
import type { View } from 'nitro-ui-renderer/hybrids'
import type { NavigationPreviewConfiguration } from './NavigationPreviewInteraction.nitro'

export * from '#nitro/AndroidNavigationPreviewInteraction'

@Android({ language: 'kotlin', implementation: { className: 'HybridAndroidNavigationPreviewInteraction' } })
export declare class AndroidNavigationPreviewInteraction extends HybridObject {
  public constructor()
  present(source: View): void
  dismiss(): void
  prepare?: (windowWidth: number, windowHeight: number) => NavigationPreviewConfiguration | undefined
}
