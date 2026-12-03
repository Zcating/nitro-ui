import type { ColorValue } from 'nitro-ui-renderer'
import type { createStackNavigator } from './createStackNavigator'
import type { SharedElement } from './SharedElement'
import type { StackPreviewOptions } from './Preview'
import type { AndroidBackTransition } from './specs/AndroidBackTransition'
import type { ScreenPresentation } from './specs/NavigationScreen.nitro'

/** Screen options accepted by {@link createStackNavigator}. */
export interface StackNavigationOptions {
  /** Content shown when an iOS Preview.LongPress targets this screen. */
  preview?: StackPreviewOptions
  /** Whether to show this screen’s native navigation bar. Defaults to true. */
  headerShown?: boolean
  /** Handles Android system Back while this screen is focused, including the first screen in a stack. */
  onAndroidBackPress?: () => void
  /** Interpolates the predictive back transition for a screen on Android 14+. */
  androidBackTransition?: AndroidBackTransition
  /** The native navigation bar title. Defaults to the route name. */
  title?: string
  /** The color of the native navigation bar title and back button. Defaults to the system color, which follows light and dark mode. */
  headerTintColor?: ColorValue
  /** `card` pushes the screen onto the stack. `modal` shows it as a sheet over the screens below: a page sheet on iOS and a bottom sheet on Android. Defaults to `card`. */
  presentation?: ScreenPresentation
  /** The ID of the {@link SharedElement} on both screens for the transition into and out of this screen. Available on iOS 18+ and Android. */
  sharedElementId?: string
  /** Heights a `modal` sheet can rest at, as fractions of the screen height above 0 and at most 1, from lowest to highest. Android allows at most 3. Unset or empty, it defaults to full height on iOS, and half then full height on Android. */
  sheetAllowedDetents?: number[]
  /** The height a `modal` sheet opens at: an index into `sheetAllowedDetents`, or `'last'` for the highest. Defaults to the lowest height. */
  sheetInitialDetentIndex?: number | 'last'
  /** Whether a `modal` sheet shows a grabber at its top edge. Defaults to hidden on iOS and shown on Android. */
  sheetGrabberVisible?: boolean
  /** The corner radius of a `modal` sheet's top corners. Defaults to the platform's own. */
  sheetCornerRadius?: number
}
