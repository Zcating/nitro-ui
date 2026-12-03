export { BaseNavigationContainer as NavigationContainer, useNavigation, useRoute } from '@react-navigation/core'
export { createBottomTabNavigator } from './createBottomTabNavigator'
export { createSplitNavigator } from './createSplitNavigator'
export { createStackNavigator } from './createStackNavigator'
export { defaultBackTransition, zoomBackTransition } from './androidBackTransitions'
export {
  AndroidBackSwipeEdge,
  type AndroidBackTransition,
  type AndroidBackTransitionFrame,
  type AndroidBackTransitionInput,
  type AndroidBackTransitionStyle,
} from './specs/AndroidBackTransition'
export { SharedElement, type SharedElementProps } from './SharedElement'
export { Preview, type StackPreviewOptions } from './Preview'
export type { SplitNavigationOptions } from './SplitNavigationOptions'
export type { SplitNavigationProp } from './SplitNavigationProp'
export type { StackNavigationOptions } from './StackNavigationOptions'
export type { StackNavigationProp } from './StackNavigationProp'
export type { ScreenPresentation, TabBarImage } from './specs/NavigationScreen.nitro'
export type { SplitBehavior, SplitDisplayMode } from './specs/NavigationSplit.nitro'
export type { TabBarIcon, TabBarSymbol, TabNavigationOptions } from './TabNavigationOptions'
export type { TabNavigationProp } from './TabNavigationProp'
export { useSplitView, type SplitView } from './useSplitView'
