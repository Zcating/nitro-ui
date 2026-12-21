import nitroui from 'libnitroui.so'
import { NodeContent, UIContext, window } from '@kit.ArkUI'
import { resourceManager } from '@kit.LocalizationKit'
import {
  AbilityConstant,
  common,
  Configuration,
  ConfigurationConstant,
  EnvironmentCallback,
  Want,
} from '@kit.AbilityKit'
import { inputMethod } from '@kit.IMEKit'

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
   * The app window observed for keyboard height, window size and avoid-area
   * changes. Pass the window returned by `window.getLastWindow` to keep the
   * keyboard inset, safe-area insets and viewport current after startup.
   */
  window?: window.Window
  /**
   * Initial system color mode. When omitted, the runtime reads the device color
   * mode from {@linkcode resourceManager} once at startup and follows
   * `ApplicationContext.on('environment')` afterwards.
   */
  colorScheme?: 'light' | 'dark'
  /**
   * Registers a font file written by the native renderer with ArkUI's font
   * manager. Call text.FontCollection.getGlobalInstance().loadFontSync with
   * `file://` + filePath so native text nodes can use the family name set
   * through NODE_FONT_FAMILY.
   */
  registerFont?: (familyName: string, filePath: string) => void
  /**
   * Opens a URL requested by `Linking.openURL`. Call `complete(true)` once the
   * target ability started, or `complete(false, message)` when it could not.
   * The default starts `ohos.want.action.viewData` for the URL through the
   * host UIAbility's context.
   */
  openURL?: (url: string, complete: (success: boolean, error?: string) => void) => void
  /**
   * Hides the software keyboard for `Keyboard.dismiss`. Call `complete(true)`
   * once the keyboard hide request was accepted; the runtime resolves the
   * promise when the keyboard height reports 0. `keepFocus` keeps the text input
   * focused while the keyboard hides. The default stops the input session and
   * clears focus when `keepFocus` is false.
   */
  dismissKeyboard?: (
    keepFocus: boolean,
    animated: boolean,
    complete: (success: boolean, error?: string) => void,
  ) => void
  /**
   * Called when the runtime shows or hides its launch splash. Hosts that render
   * a splash overlay switch its visibility from this callback; it pairs with
   * `Window.showSplashScreen` and `Window.hideSplashScreen`.
   */
  onSplashScreenChange?: (visible: boolean) => void
}

/** Observes system environment changes (color mode) for {@linkcode NitroUI.start}. */
class HostEnvironmentCallback extends EnvironmentCallback {
  private readonly onColorMode: (dark: boolean) => void

  constructor(onColorMode: (dark: boolean) => void) {
    super()
    this.onColorMode = onColorMode
  }

  onConfigurationUpdated(config: Configuration): void {
    const mode: ConfigurationConstant.ColorMode | undefined = config.colorMode
    if (mode === undefined) {
      return
    }
    if (mode === ConfigurationConstant.ColorMode.COLOR_MODE_DARK) {
      this.onColorMode(true)
    } else if (mode === ConfigurationConstant.ColorMode.COLOR_MODE_LIGHT) {
      this.onColorMode(false)
    }
  }

  onMemoryLevel(_level: AbilityConstant.MemoryLevel): void {
    // The bridge only follows the environment configuration.
  }
}

let hostCleanup: (() => void) | undefined

function readInitialColorScheme(options: NitroUIOptions): 'light' | 'dark' {
  if (options.colorScheme !== undefined) {
    return options.colorScheme
  }
  try {
    const configuration: resourceManager.Configuration = options.resourceManager.getConfigurationSync()
    return configuration.colorMode === resourceManager.ColorMode.DARK ? 'dark' : 'light'
  } catch (error) {
    console.warn(`NitroUI: could not read the system color mode: ${error}`)
    return 'light'
  }
}

function defaultOpenURL(options: NitroUIOptions, url: string, complete: (success: boolean, error?: string) => void): void {
  try {
    const context = options.uiContext.getHostContext() as common.UIAbilityContext
    const want: Want = {
      action: 'ohos.want.action.viewData',
      entities: ['entity.system.browsable'],
      uri: url,
    }
    context.startAbility(want).then(() => {
      complete(true)
    }).catch((error: Error) => {
      console.warn(`NitroUI: openURL failed for ${url}: ${error.message}`)
      complete(false, error.message)
    })
  } catch (error) {
    console.warn(`NitroUI: openURL failed for ${url}: ${error}`)
    complete(false, `${error}`)
  }
}

function defaultDismissKeyboard(
  options: NitroUIOptions,
  keepFocus: boolean,
  animated: boolean,
  complete: (success: boolean, error?: string) => void,
): void {
  void animated
  const clearFocus = (): void => {
    if (keepFocus) {
      return
    }
    try {
      options.uiContext.getFocusController().clearFocus()
    } catch (error) {
      console.warn(`NitroUI: clearFocus failed: ${error}`)
    }
  }
  try {
    inputMethod.getController().stopInputSession().then(() => {
      clearFocus()
      complete(true)
    }).catch((error: Error) => {
      clearFocus()
      complete(false, error.message)
    })
  } catch (error) {
    clearFocus()
    complete(false, `${error}`)
  }
}

function installHostObservers(options: NitroUIOptions): () => void {
  const cleanups: Array<() => void> = []
  const mainWindow = options.window
  if (mainWindow !== undefined) {
    const syncMetrics = (): void => {
      try {
        const rect = mainWindow.getWindowProperties().windowRect
        if (rect.width > 0 && rect.height > 0) {
          nitroui.setViewport(rect.width, rect.height)
        }
        const system = mainWindow.getWindowAvoidArea(window.AvoidAreaType.TYPE_SYSTEM)
        let cutout = system
        try {
          cutout = mainWindow.getWindowAvoidArea(window.AvoidAreaType.TYPE_CUTOUT)
        } catch (ignored) {
        }
        nitroui.setSafeArea(
          Math.max(system.topRect.height, cutout.topRect.height),
          Math.max(system.rightRect.width, cutout.rightRect.width),
          Math.max(system.bottomRect.height, cutout.bottomRect.height),
          Math.max(system.leftRect.width, cutout.leftRect.width),
        )
      } catch (error) {
        console.warn(`NitroUI: could not read the window metrics: ${error}`)
      }
    }
    const onAvoidAreaChange = (_options: window.AvoidAreaOptions): void => {
      syncMetrics()
    }
    const onWindowSizeChange = (_size: window.Size): void => {
      syncMetrics()
    }
    const onKeyboardHeightChange = (height: number): void => {
      nitroui.setKeyboardHeight(height)
    }
    try {
      mainWindow.on('avoidAreaChange', onAvoidAreaChange)
      mainWindow.on('windowSizeChange', onWindowSizeChange)
      mainWindow.on('keyboardHeightChange', onKeyboardHeightChange)
      cleanups.push(() => {
        try {
          mainWindow.off('avoidAreaChange', onAvoidAreaChange)
          mainWindow.off('windowSizeChange', onWindowSizeChange)
          mainWindow.off('keyboardHeightChange', onKeyboardHeightChange)
        } catch (error) {
          console.warn(`NitroUI: removing window observers failed: ${error}`)
        }
      })
    } catch (error) {
      console.warn(`NitroUI: installing window observers failed: ${error}`)
    }
  }
  try {
    const context = options.uiContext.getHostContext() as common.UIAbilityContext
    const applicationContext: common.ApplicationContext = context.getApplicationContext()
    const callback = new HostEnvironmentCallback((dark: boolean) => {
      nitroui.setColorScheme(dark)
    })
    const callbackId: number = applicationContext.on('environment', callback)
    cleanups.push(() => {
      applicationContext.off('environment', callbackId).catch((error: Error) => {
        console.warn(`NitroUI: removing the environment observer failed: ${error.message}`)
      })
    })
  } catch (error) {
    console.warn(`NitroUI: installing the environment observer failed: ${error}`)
  }
  return () => {
    for (const cleanup of cleanups) {
      try {
        cleanup()
      } catch (error) {
        console.warn(`NitroUI: host observer cleanup failed: ${error}`)
      }
    }
  }
}

/**
 * The OpenHarmony host of NitroUI. Starts the Static Hermes runtime, the ArkUI
 * renderer and the JavaScript application inside the given NodeContent.
 */
export class NitroUI {
  static start(options: NitroUIOptions): void {
    if (hostCleanup !== undefined) {
      const previous = hostCleanup
      hostCleanup = undefined
      previous()
    }
    const openURL = options.openURL ?? ((url: string, complete: (success: boolean, error?: string) => void): void => {
      defaultOpenURL(options, url, complete)
    })
    const dismissKeyboard = options.dismissKeyboard ?? ((
      keepFocus: boolean,
      animated: boolean,
      complete: (success: boolean, error?: string) => void,
    ): void => {
      defaultDismissKeyboard(options, keepFocus, animated, complete)
    })
    nitroui.start({
      uiContext: options.uiContext,
      content: options.content,
      resourceManager: options.resourceManager,
      filesDirectory: options.filesDirectory,
      width: options.width,
      height: options.height,
      density: options.density,
      safeAreaTop: options.safeAreaTop,
      safeAreaRight: options.safeAreaRight,
      safeAreaBottom: options.safeAreaBottom,
      safeAreaLeft: options.safeAreaLeft,
      devServerURL: options.devServerURL,
      colorScheme: readInitialColorScheme(options),
      registerFont: options.registerFont,
      openURL: openURL,
      dismissKeyboard: dismissKeyboard,
      onSplashScreenChange: options.onSplashScreenChange,
    })
    hostCleanup = installHostObservers(options)
  }

  static stop(): void {
    if (hostCleanup !== undefined) {
      const cleanup = hostCleanup
      hostCleanup = undefined
      cleanup()
    }
    nitroui.stop()
  }

  /**
   * Routes a system back press (back key or back gesture) into the running
   * NitroUI app. Returns true when the app handled it (keyboard hidden, modal
   * or inspector dismissed, or a screen popped) and false when the caller
   * should apply the platform's default back behavior.
   */
  static dispatchBackPress(): boolean {
    return nitroui.dispatchBackPress() === true
  }
}

export { nitroui }
export default NitroUI
