import { NavigationRouteContext } from '@react-navigation/core'
import type { Route } from '@react-navigation/routers'
import { NitroModules } from 'nitro-core'
import { View, ViewController, ViewControllerContext, type ViewProps, type ViewRef } from 'nitro-ui-renderer'
import { applyLayoutProps, RendererContext } from 'nitro-ui-renderer/internal'
import {
  Children, createContext, Fragment, isValidElement, useCallback, useContext, useLayoutEffect, useState,
  type ComponentType, type ReactElement, type ReactNode,
} from 'react'
import type { NavigationPreviewInteraction } from './specs/NavigationPreviewInteraction.nitro'

interface MenuActionProps {
  children: string
  icon?: ReactElement
  onPress(): void
}

interface MenuProps {
  children?: ReactNode
}

function MenuAction(_props: MenuActionProps): null { return null }
function Menu(_props: MenuProps): null { return null }

export interface StackPreviewOptions {
  /** Returns the component rendered in the preview. It can read the destination with useRoute. */
  component: () => ComponentType
  /** Returns the optional system menu alongside the preview. */
  menu?: () => ReactElement<MenuProps> | null
}

export interface StackPreviewDestination {
  route: Route<string>
  options: StackPreviewOptions
  open(): void
}

export const StackPreviewContext = createContext<((screen: string, params: object | undefined) => StackPreviewDestination | undefined) | null>(null)

interface LongPressProps extends Omit<ViewProps, 'children'> {
  screen: string
  params?: object
  children: ReactElement
}

interface PreviewContent {
  container: { rootView: ViewController['view'] }
  controller: ViewController
  route: Route<string>
  component: ComponentType
  actions: MenuActionProps[]
  icons: Map<number, ViewRef>
}

function getMenuActions(children: ReactNode): MenuActionProps[] {
  return Children.toArray(children).flatMap((child) => {
    if (isValidElement<MenuActionProps>(child) && child.type === MenuAction) return [child.props]
    if (isValidElement<MenuProps>(child) && child.type === Fragment) return getMenuActions(child.props.children)
    return []
  })
}

function PreviewBody({ content }: { content: PreviewContent }) {
  const renderer = useContext(RendererContext)
  useLayoutEffect(() => {
    const subscription = content.controller.addOnSizeChangedListener(({ width, height }) => {
      if (width <= 0 || height <= 0) return
      applyLayoutProps(content.container.rootView, { width: width, height: height })
      renderer?.requestPortalLayout(content.container)
    })
    return subscription.remove
  }, [content, renderer])

  const Component = content.component
  return (
    <ViewControllerContext.Provider value={content.controller}>
      <NavigationRouteContext.Provider value={content.route}>
        <Component />
      </NavigationRouteContext.Provider>
      {content.actions.map(({ icon }, index) => icon && (
        <View
          key={index}
          layout={{ position: 'absolute', left: -32, top: 0, width: 20, height: 20, alignItems: 'center', justifyContent: 'center' }}
          ref={(view) => {
            if (view === null) content.icons.delete(index)
            else content.icons.set(index, view)
          }}
        >
          {icon}
        </View>
      ))}
    </ViewControllerContext.Provider>
  )
}

const interactionClass = 'navigation.NavigationPreviewInteraction'

function LongPress({ screen, params, children, ...viewProps }: LongPressProps) {
  const resolve = useContext(StackPreviewContext)
  const renderer = useContext(RendererContext)
  const [content, setContent] = useState<PreviewContent | null>(null)
  const [interaction] = useState(() => {
    if (!NitroModules.hasHybridClass(interactionClass)) return undefined
    const Interaction = NitroModules.getHybridClass<typeof NavigationPreviewInteraction>(interactionClass)
    return new Interaction()
  })

  const attach = useCallback((view: ViewRef | null) => {
    if (view === null) interaction?.detach()
    else interaction?.attach(view)
  }, [interaction])

  useLayoutEffect(() => {
    if (interaction === undefined || renderer === undefined || resolve === null) return
    interaction.prepare = (windowWidth, windowHeight) => {
      const destination = resolve(screen, params)
      if (destination === undefined) return undefined
      const width = Math.min(windowWidth * 0.88, 440)
      const height = Math.min(windowHeight * 0.5, 460)
      const controller = new ViewController()
      const container = { rootView: controller.view }
      const menu = destination.options.menu?.()
      const actions = menu?.type === Menu ? getMenuActions(menu.props.children) : []
      const next: PreviewContent = {
        container: container,
        controller: controller,
        route: destination.route,
        component: destination.options.component(),
        actions: actions,
        icons: new Map(),
      }
      applyLayoutProps(container.rootView, { width: width, height: height })
      renderer.flushSync(() => setContent(next))
      renderer.layoutPortal(container)
      return {
        controller: controller,
        width: width,
        height: height,
        actions: actions.map((action, index) => ({
          title: action.children,
          icon: next.icons.get(index),
          onPress: action.onPress,
        })),
        onOpen: () => renderer.flushSync(destination.open),
        onClose: () => setContent((current) => current === next ? null : current),
      }
    }
    return () => { interaction.prepare = undefined }
  }, [interaction, renderer, resolve, screen, params])

  return (
    <>
      <View {...viewProps} ref={attach}>{children}</View>
      {content && renderer?.createPortal(<PreviewBody content={content} />, content.container, 'preview')}
    </>
  )
}

/** UIKit navigation previews and their system menu. On Android the trigger renders its children. */
export const Preview = {
  LongPress: LongPress,
  Menu: Object.assign(Menu, { Action: MenuAction }),
}
