import { iOS, type HybridObject } from 'nitro-core'
import type { View, ViewController } from 'nitro-ui-renderer/hybrids'

export * from '#nitro/NavigationPreviewInteraction'

export interface NavigationPreviewAction {
  title: string
  icon?: View
  onPress: () => void
}

export interface NavigationPreviewConfiguration {
  controller: ViewController
  width: number
  height: number
  actions: NavigationPreviewAction[]
  onOpen: () => void
  onClose: () => void
}

@iOS({ language: 'swift', implementation: { className: 'HybridNavigationPreviewInteraction' } })
export declare class NavigationPreviewInteraction extends HybridObject {
  public constructor()
  attach(source: View): void
  detach(): void
  prepare?: (windowWidth: number, windowHeight: number) => NavigationPreviewConfiguration | undefined
}
