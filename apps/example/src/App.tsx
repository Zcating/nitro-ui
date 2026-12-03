import {
  AnimationCurve,
  Application,
  GestureRecognizerState,
  LongPressGestureRecognizer,
  ScrollView,
  ScrollViewContent,
  View,
  useSafeAreaInsets,
} from "nitro-ui-renderer";
import { Text } from './Text';
import { useLayoutEffect, useMemo } from "react";
import {
  createBottomTabNavigator,
  createStackNavigator,
  NavigationContainer,
  useNavigation,
  zoomBackTransition,
  type StackNavigationProp,
  type TabNavigationProp,
} from 'nitro-ui-navigation';
import { BundledImagesProvider, ImageDetailScreen, ImagesScreen, type ImageRoutes } from "./ImagesScreen";
import { TextInputScreen } from "./TextInputScreen";
import { ListScreen } from './ListScreen';
import { TypographyScreen } from './TypographyScreen';
import { LinearGradientScreen } from './LinearGradientScreen';
import { ColorsScreen } from './ColorsScreen';
import { AnimationsScreen } from './AnimationsScreen';
import { AppearanceScreen } from './AppearanceScreen';
import { MaskedViewScreen } from './MaskedViewScreen';
import { Platform } from 'nitro-ui-core';
import { PlatformScreen } from './PlatformScreen';
import { ShadowsScreen } from './ShadowsScreen';
import { SplitViewScreen } from './SplitViewScreen';
import {
  ChatListScreen, ChatPhotoScreen, ChatPlaygroundProvider, ChatPreview, ChatScreen, getConversation, useChatPreviewMenu, type ChatRoutes,
} from './ChatPlayground';
import homeIcon from './assets/icons/home.svg';
import sidebarIcon from './assets/icons/sidebar.svg';
import textIcon from './assets/icons/text.svg';
import chatIcon from './assets/icons/chat.svg';

type Routes = {
  Home: undefined
  Animations: undefined
  TextInput: undefined
  Typography: undefined
  List: undefined
  LinearGradient: undefined
  Colors: undefined
  Appearance: undefined
  Shadows: undefined
  MaskedView: undefined
  Platform: undefined
  Modal: undefined
  NestedModal: undefined
  SheetOptions: undefined
} & ImageRoutes

type NestedModalRoutes = { NestedModalHome: undefined; NestedModalPlatform: undefined }
const NestedModalStack = createStackNavigator<NestedModalRoutes>();

const Stack = createStackNavigator<Routes>();
type RootRoutes = { Tabs: undefined } & ChatRoutes
type TabRoutes = { Examples: undefined; TypographyTab: undefined; SplitTab: undefined; Playground: undefined }
const RootStack = createStackNavigator<RootRoutes>();
const Tab = createBottomTabNavigator<TabRoutes>();
const TypographyStack = createStackNavigator<{ Typography: undefined }>();

function ModalScreen() {
  const navigation = useNavigation<StackNavigationProp<Routes>>();
  return (
    <ScrollView>
      <ScrollViewContent>
        <Item text="Open another modal" onTap={() => navigation.push('Modal')} />
        <Item text="Close" onTap={() => navigation.goBack()} />
        <Item text="Close all" onTap={() => navigation.popToTop()} />
        <Item text="Replace" onTap={() => navigation.replace('Modal')} />
      </ScrollViewContent>
    </ScrollView>
  );
}

function NestedModalHome() {
  const navigation = useNavigation<StackNavigationProp<NestedModalRoutes>>();
  return (
    <ScrollView>
      <ScrollViewContent>
        <Item text="Push a screen" onTap={() => navigation.push('NestedModalPlatform')} />
      </ScrollViewContent>
    </ScrollView>
  );
}

function NestedModal() {
  return (
    <NestedModalStack.Navigator>
      <NestedModalStack.Screen name="NestedModalHome" component={NestedModalHome} options={{ title: 'Nested modal' }} />
      <NestedModalStack.Screen name="NestedModalPlatform" component={PlatformScreen} options={{ title: 'Platform select' }} />
    </NestedModalStack.Navigator>
  );
}

function Item({ text, onTap }: { text: string; onTap?: () => void }) {
  const press = useMemo(() => {
    const gesture = new LongPressGestureRecognizer();
    gesture.minimumPressDuration = 0;
    gesture.onLongPress = ({ state }, view) => {
      if (state === GestureRecognizerState.Began) {
        const animator = view.animate(0.2, AnimationCurve.Linear, () => {
          view.setScale(0.98, 0.98, 0.98);
        });
        animator.startAnimation();
      }

      if (
        state === GestureRecognizerState.Ended ||
        state === GestureRecognizerState.Cancelled
      ) {
        const animator = view.animate(0.2, AnimationCurve.Linear, () => {
          view.setScale(1, 1, 1);
        });
        animator.startAnimation();
      }

      if (state === GestureRecognizerState.Ended) {
        onTap?.();
      }
    };
    return gesture;
  }, [onTap]);

  return (
    <Text
      layout={{
        paddingHorizontal: 10,
        paddingVertical: 12,
        margin: 10,
        overflow: 'hidden'
      }}
      style={{
        background: 'rgba(120, 120, 128, 0.16)',
        cornerRadius: 4,
        cornerCurve: 'continuous',
      }}
      gestureRecognizers={[press]}
    >
      {text}
    </Text>
  );
}

function HomeScreen() {
  const navigation = useNavigation<StackNavigationProp<Routes>>();
  const insets = useSafeAreaInsets();
  return (
    <View
      layout={{
        flex: 1,
        paddingTop: insets.top,
        paddingRight: insets.right,
        paddingBottom: insets.bottom,
        paddingLeft: insets.left,
      }}
    >
      <ScrollView layout={{ flex: 1 }}>
        <ScrollViewContent
          layout={{
            flexGrow: 1,
          }}
        >
          <Item text="Images" onTap={() => navigation.push('Images')} />
          <Item text="Animations" onTap={() => navigation.push('Animations')} />
          <Item text="Typography" onTap={() => navigation.push('Typography')} />
          <Item text="Text Input" onTap={() => navigation.push('TextInput')} />
          <Item text="Linear gradients" onTap={() => navigation.push('LinearGradient')} />
          {Application.supportsShadows && <Item text="Shadows" onTap={() => navigation.push('Shadows')} />}
          <Item text="Colors" onTap={() => navigation.push('Colors')} />
          <Item text="Appearance" onTap={() => navigation.push('Appearance')} />
          <Item text="Alpha masks" onTap={() => navigation.push('MaskedView')} />
          <Item text="Native List" onTap={() => navigation.push('List')} />
          <Item text="Platform select" onTap={() => navigation.push('Platform')} />
          <Item text="Modal" onTap={() => navigation.push('Modal')} />
          <Item text="Nested modal" onTap={() => navigation.push('NestedModal')} />
          <Item text="Sheet options" onTap={() => navigation.push('SheetOptions')} />
        </ScrollViewContent>
      </ScrollView>
    </View>
  );
}

function TypographyTab() {
  return (
    <TypographyStack.Navigator>
      <TypographyStack.Screen name="Typography" component={TypographyScreen} options={{ headerShown: false }} />
    </TypographyStack.Navigator>
  );
}

export function App({ onReady }: { onReady: () => void }) {
  useLayoutEffect(onReady, [onReady]);

  return (
    <BundledImagesProvider>
      <ChatPlaygroundProvider>
        <ExampleNavigator />
      </ChatPlaygroundProvider>
    </BundledImagesProvider>
  );
}

function ExampleNavigator() {
  const chatMenu = useChatPreviewMenu();
  return (
    <NavigationContainer>
      <RootStack.Navigator>
        <RootStack.Screen name="Tabs" component={ExampleTabs} options={{ headerShown: false, title: 'Playground' }} />
        <RootStack.Screen name="Chats" component={ChatListScreen} />
        <RootStack.Screen
          name="Chat"
          component={ChatScreen}
          options={({ route }) => ({
            title: getConversation(route.params.chatId)?.name ?? 'Chat',
            preview: { component: () => ChatPreview, menu: () => chatMenu(route.params.chatId) },
          })}
        />
        <RootStack.Screen
          name="ChatPhoto"
          component={ChatPhotoScreen}
          options={({ route }) => ({ title: 'Photo', sharedElementId: route.params.sharedElementId })}
        />
      </RootStack.Navigator>
    </NavigationContainer>
  );
}

function ExampleTabs() {
  return (
    <Tab.Navigator>
      <Tab.Screen name="Examples" component={ExamplesTab} options={{ tabBarIcon: Platform.select({ ios: { sfSymbol: 'house' }, android: homeIcon }) }} />
      <Tab.Screen name="TypographyTab" component={TypographyTab} options={{ title: 'Typography', tabBarIcon: Platform.select({ ios: { sfSymbol: 'textformat' }, android: textIcon }), tabBarBadge: 'cool' }} />
      <Tab.Screen name="SplitTab" component={SplitViewScreen} options={{ title: 'Split', tabBarIcon: Platform.select({ ios: { sfSymbol: 'sidebar.left' }, android: sidebarIcon }) }} />
      <Tab.Screen name="Playground" component={PlaygroundScreen} options={{ tabBarIcon: Platform.select({ ios: { sfSymbol: 'bubble.left.and.bubble.right' }, android: chatIcon }) }} />
    </Tab.Navigator>
  );
}

function PlaygroundScreen() {
  const insets = useSafeAreaInsets();
  const navigation = useNavigation<TabNavigationProp<TabRoutes, 'Playground'>>();
  const root = navigation.getParent<StackNavigationProp<RootRoutes> | undefined>();
  return (
    <ScrollView contentInsetAdjustmentBehavior="never" showsHorizontalScrollIndicator={false}>
      <ScrollViewContent layout={{ paddingTop: insets.top + 16, paddingHorizontal: 8, paddingBottom: insets.bottom }}>
        <Text fontSize={34} fontWeight="bold" layout={{ marginHorizontal: 10, marginBottom: 6 }}>Playground</Text>
        <Item text="Chat" onTap={() => root?.push('Chats')} />
      </ScrollViewContent>
    </ScrollView>
  );
}

function ExamplesTab() {
  return (
        <Stack.Navigator initialRouteName="Home">
          <Stack.Screen name="Home" component={HomeScreen} />
          <Stack.Screen name="Animations" component={AnimationsScreen} options={{ androidBackTransition: zoomBackTransition }} />
          <Stack.Screen name="Images" component={ImagesScreen} />
          <Stack.Screen
            name="ImageDetail"
            component={ImageDetailScreen}
            options={({ route }) => ({ title: 'Image', sharedElementId: route.params.imageId })}
          />
          <Stack.Screen name="Typography" component={TypographyScreen} />
          <Stack.Screen name="TextInput" component={TextInputScreen} options={{ title: 'Text Input' }} />
          <Stack.Screen name="LinearGradient" component={LinearGradientScreen} options={{ title: 'Linear gradients' }} />
          <Stack.Screen name="Shadows" component={ShadowsScreen} />
          <Stack.Screen name="Colors" component={ColorsScreen} options={{ headerTintColor: '#e5484d' }} />
          <Stack.Screen name="Appearance" component={AppearanceScreen} />
          <Stack.Screen name="MaskedView" component={MaskedViewScreen} options={{ title: 'Alpha masks' }} />
          <Stack.Screen name="List" component={ListScreen} options={{ title: 'Native List' }} />
          <Stack.Screen name="Platform" component={PlatformScreen} options={{ title: 'Platform select' }} />
          <Stack.Screen name="Modal" component={ModalScreen} options={{ presentation: 'modal' }} />
          <Stack.Screen name="NestedModal" component={NestedModal} options={{ presentation: 'modal', headerShown: false }} />
          <Stack.Screen
            name="SheetOptions"
            component={ModalScreen}
            options={{
              title: 'Sheet options',
              presentation: 'modal',
              sheetAllowedDetents: [0.3, 0.6, 1],
              sheetInitialDetentIndex: 1,
              sheetGrabberVisible: true,
              sheetCornerRadius: 16,
            }}
          />
        </Stack.Navigator>
  );
}
