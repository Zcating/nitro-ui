import nitroui from 'libnitroui.so'
import { NodeContent, UIContext } from '@kit.ArkUI'
import { resourceManager } from '@kit.LocalizationKit'

/** Options passed from ArkTS to the native NitroUI host. */
export interface NitroUIOptions {
  /** The ArkUI UIContext used for frame callbacks. */
  uiContext: UIContext
  /** The NodeContent that hosts the native view tree. */
  content: NodeContent
  /** The application's ResourceManager, used for rawfile assets. */
  resourceManager: resourceManager.ResourceManager
  /** Writable application files directory. */
  filesDirectory: string
  /** Viewport width in vp. */
  width: number
  /** Viewport height in vp. */
  height: number
  /** Display density (px per vp). */
  density: number
  /** Safe area top inset in vp. */
  safeAreaTop: number
  /** Safe area right inset in vp. */
  safeAreaRight: number
  /** Safe area bottom inset in vp. */
  safeAreaBottom: number
  /** Safe area left inset in vp. */
  safeAreaLeft: number
  /**
   * Optional dev server URL (for example `http://localhost:8081`). When set, the
   * runtime shows the dev launcher, downloads `client.js` and `app.js` for the
   * `harmony` platform and evaluates them instead of the bundled script.
   */
  devServerURL?: string
  /**
   * Registers a font file written by the native renderer with ArkUI's font
   * manager. Call text.FontCollection.getGlobalInstance().loadFontSync with
   * `file://` + filePath so native text nodes can use the family name set
   * through NODE_FONT_FAMILY.
   */
  registerFont?: (familyName: string, filePath: string) => void
}

/**
 * The OpenHarmony host of NitroUI. Starts the Static Hermes runtime, the ArkUI
 * renderer and the JavaScript application inside the given NodeContent.
 */
export class NitroUI {
  static start(options: NitroUIOptions): void {
    nitroui.start(options)
  }

  static stop(): void {
    nitroui.stop()
  }
}

export { nitroui }
export default NitroUI
