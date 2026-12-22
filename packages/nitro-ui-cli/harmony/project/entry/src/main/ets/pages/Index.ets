import { common } from '@kit.AbilityKit'
import { display, window, NodeContent } from '@kit.ArkUI'
import { text } from '@kit.ArkGraphics2D'
import { NitroUI } from 'nitro-ui-ohos'

/**
 * Host page for the app's NitroUI runtime.
 *
 * The page owns a NodeContent that ArkUI exposes to native code through
 * `ContentSlot`. The NitroUI runtime renders the React tree into native ArkUI
 * nodes attached to that content.
 */
@Entry
@Component
struct Index {
  @State private content: NodeContent = new NodeContent()
  @State private splashVisible: boolean = false
  private started: boolean = false

  aboutToAppear(): void {
    this.startRuntime()
  }

  aboutToDisappear(): void {
    if (this.started) {
      this.started = false
      try {
        NitroUI.stop()
      } catch (error) {
        console.error(`NitroUI: stop failed: ${error}`)
      }
    }
  }

  /**
   * Routes the system back key / back gesture into NitroUI navigation.
   * Returning true consumes the event (keyboard hidden, modal or inspector
   * dismissed, or a screen popped); false runs the platform default.
   */
  onBackPress(): boolean {
    const handled = NitroUI.dispatchBackPress()
    console.warn(`NitroUI: system back handled=${handled}`)
    return handled
  }

  private async startRuntime(): Promise<void> {
    if (this.started) {
      return
    }
    this.started = true
    try {
      const uiContext = this.getUIContext()
      const context = uiContext.getHostContext() as common.UIAbilityContext
      const displayInfo = display.getDefaultDisplaySync()
      let width = uiContext.px2vp(displayInfo.width)
      let height = uiContext.px2vp(displayInfo.height)
      let density = displayInfo.densityPixels > 0 ? displayInfo.densityPixels : 1
      let safeAreaTop = 0
      let safeAreaRight = 0
      let safeAreaBottom = 0
      let safeAreaLeft = 0
      let mainWindow: window.Window | undefined = undefined

      try {
        const win = await window.getLastWindow(context)
        mainWindow = win
        const rect = win.getWindowProperties().windowRect
        if (rect.width > 0 && rect.height > 0) {
          width = uiContext.px2vp(rect.width)
          height = uiContext.px2vp(rect.height)
        }
        const system = win.getWindowAvoidArea(window.AvoidAreaType.TYPE_SYSTEM)
        let cutout = system
        try {
          cutout = win.getWindowAvoidArea(window.AvoidAreaType.TYPE_CUTOUT)
        } catch (ignored) {
        }
        safeAreaTop = uiContext.px2vp(Math.max(system.topRect.height, cutout.topRect.height))
        safeAreaBottom = uiContext.px2vp(Math.max(system.bottomRect.height, cutout.bottomRect.height))
        safeAreaLeft = uiContext.px2vp(Math.max(system.leftRect.width, cutout.leftRect.width))
        safeAreaRight = uiContext.px2vp(Math.max(system.rightRect.width, cutout.rightRect.width))
      } catch (ignored) {
      }

      const devServerURL = AppStorage.get<string>('nitroDevServerURL')
      console.warn(`NitroUI: starting runtime viewport=${width}x${height} density=${density} insets=${safeAreaTop},${safeAreaRight},${safeAreaBottom},${safeAreaLeft} devServerURL=${devServerURL ?? ''}`)
      NitroUI.start({
        uiContext: this.getUIContext(),
        content: this.content,
        resourceManager: context.resourceManager,
        filesDirectory: context.filesDir,
        width: width,
        height: height,
        density: density,
        safeAreaTop: safeAreaTop,
        safeAreaRight: safeAreaRight,
        safeAreaBottom: safeAreaBottom,
        safeAreaLeft: safeAreaLeft,
        devServerURL: devServerURL,
        window: mainWindow,
        onSplashScreenChange: (visible: boolean) => {
          this.splashVisible = visible
        },
        registerFont: (familyName: string, filePath: string) => {
          try {
            text.FontCollection.getGlobalInstance().loadFontSync(familyName, 'file://' + filePath)
          } catch (error) {
            console.error(`NitroUI: registerFont failed for ${familyName}: ${error}`)
          }
        },
      })
    } catch (error) {
      this.started = false
      console.error(`NitroUI: start failed: ${error}`)
    }
  }

  build() {
    Stack() {
      ContentSlot(this.content)
      if (this.splashVisible) {
        Column() {
          Image($r('app.media.app_icon'))
            .width(96)
            .height(96)
        }
        .width('100%')
        .height('100%')
        .justifyContent(FlexAlign.Center)
        .backgroundColor($r('app.color.start_window_background'))
      }
    }
    .width('100%')
    .height('100%')
    .backgroundColor('#ffffff')
  }
}
