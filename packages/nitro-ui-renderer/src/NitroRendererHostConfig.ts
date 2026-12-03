import createReconciler from "react-reconciler";
import type {
  NLNodeRef,
} from "nitro-ui-layout";

import type {
  NitroUIReconcilerHostConfig,
  ReconcilerElementType,
  ReconcilerHostContext,
  ReconcilerProps,
} from "./types/NitroUIReconcilerHostConfig";
import { DefaultEventPriority } from "react-reconciler/constants";
import type { View } from "./specs/View.nitro";
import { viewRegistry } from "./ViewRegistry";
import { getViewLayoutNode } from "./getViewLayoutNode";
import { arePropArraysEqual } from "./utils/arePropArraysEqual";
import type { ReactNode } from "react";
import type { ReactRoot } from "./types/ReactRoot";

const emptyHostContext: ReconcilerHostContext = {};

// React's host callbacks don't preserve the relationship between type, props,
// and instance. Erase it only here; React pairs each instance with its host type.
const reconcilerViewRegistry = viewRegistry as {
  factories: Partial<
    Record<ReconcilerElementType, (props: ReconcilerProps) => View>
  >;
  propSetters: Partial<
    Record<
      ReconcilerElementType,
      Record<string, (view: View, propValue: unknown, previousPropValue?: unknown) => void>
    >
  >;
};

export function createNitroRenderer(rootView: View) {
  let currentUpdatePriority = DefaultEventPriority;

  const mountedViews = new Map<NLNodeRef, View>();
  const layoutRootNode = getViewLayoutNode(rootView);
  mountedViews.set(layoutRootNode, rootView);
  const portalRoots = new Set<ReactRoot>();

  const HostConfig: NitroUIReconcilerHostConfig = {
    // As react is running on the UI thread, we can use mutation mode directly!
    supportsMutation: true,
    // If mutation is true, this has to be false
    supportsPersistence: false,
    // For now we just try to roll with react's own queueMicrotask implementation instead of building our own scheduler
    supportsMicrotasks: true,
    // This is a standalone renderer, not build on top of any other react renderer:
    isPrimaryRenderer: true,
    // TODO: false for now, but check if we can use this as a performance optimization, e.g. for first frame rendering after an app restart
    supportsHydration: false,

    // TODO: is there an optimization chance in passing props directly in the view constructor? this could avoid optional prop's boxing
    createInstance(type, props) {
      const viewFactory = reconcilerViewRegistry.factories[type];
      if (viewFactory == null) {
        throw new Error(`No view registered for type: ${type}`);
      }
      const viewInstance = viewFactory(props);

      updatePropsOnView(viewInstance, type, props);
      return viewInstance;
    },

    createTextInstance() {
      throw new Error(
        `This should never be reached as we use the performance optimized shouldSetTextContent. Have you passed string as a children to a non-text component?`,
      );
    },

    shouldSetTextContent(type) {
      if (type === "Text") {
        return true;
      }
      return false;
    },
    resetTextContent(_instance) {
      throw new Error(
        "This should never be reached, as text components stay as text in NitroUI.",
      );
    },
    commitTextUpdate(textInstance, _oldText, newText) {
      textInstance.text = newText;
    },

    appendInitialChild: appendChild,

    appendChild,

    appendChildToContainer(container, child) {
      appendChild(container.rootView, child);
      mountedViews.set(getViewLayoutNode(child), child);
      if (container.rootView !== rootView) {
        portalRoots.add(container);
      }
    },

    insertBefore,

    insertInContainerBefore(container, child, beforeChild) {
      insertBefore(container.rootView, child, beforeChild);
      mountedViews.set(getViewLayoutNode(child), child);
      if (container.rootView !== rootView) {
        portalRoots.add(container);
      }
    },

    removeChild(parentInstance, child) {
      parentInstance.removeChild(child);
      const parentLayoutNode = getViewLayoutNode(parentInstance);
      const childLayoutNode = getViewLayoutNode(child);
      nitroLayout.NLRemoveChild(parentLayoutNode, childLayoutNode);
    },

    removeChildFromContainer(container, child) {
      container.rootView.removeChild(child);
      const parentLayoutNode = getViewLayoutNode(container.rootView);
      const childLayoutNode = getViewLayoutNode(child);
      nitroLayout.NLRemoveChild(parentLayoutNode, childLayoutNode);
      mountedViews.delete(childLayoutNode);
      const childCount = nitroLayout.NLChildCount(parentLayoutNode);
      if (childCount === 0) {
        if (container.rootView !== rootView) {
          performPortalLayout(container);
        }
        portalRoots.delete(container);
      }
    },

    detachDeletedInstance(instance) {
      // Break native gesture callback cycles, including callbacks that capture this view.
      instance.setGestureRecognizers(undefined);
      const layoutNode = getViewLayoutNode(instance);
      mountedViews.delete(layoutNode);
      // TODO: eagerly "gc", figure out if this is a good idea performance wise
      // TODO: disabled for now, measure memory impact of this!
      // instance.dispose();
    },

    clearContainer(container) {
      portalRoots.delete(container);
      const rootLayoutNode = getViewLayoutNode(container.rootView);
      const nullNode = nitroLayout.NLNullNode();
      let childNode = nitroLayout.NLFirstChild(rootLayoutNode);
      while (childNode !== nullNode) {
        const child = mountedViews.get(childNode);
        if (child == null) throw new Error("View not found for layout node");
        container.rootView.removeChild(child);
        nitroLayout.NLRemoveChild(rootLayoutNode, childNode);
        mountedViews.delete(childNode);
        childNode = nitroLayout.NLFirstChild(rootLayoutNode);
      }
      if (container.rootView !== rootView) {
        performPortalLayout(container);
      }
    },

    finalizeInitialChildren() {
      // Called when the render phase is finishing (next is committing it).
      // Returning false for now as at this point i don't see that there is any additional work we'd like to do.
      return false;
    },

    getRootHostContext() {
      // The reconciler uses null to represent a missing host context.
      return emptyHostContext;
    },
    getChildHostContext(parentHostContext) {
      return parentHostContext; // returning parent means opting out
    },

    getPublicInstance(instance) {
      return instance;
    },

    prepareForCommit() {
      return null;
    },
    resetAfterCommit() {
      performLayout();
      for (const container of portalRoots) {
        performPortalLayout(container);
      }
    },
    commitUpdate(instance, type, prevProps, nextProps) {
      updatePropsOnView(instance, type, nextProps, prevProps);
    },
    hideInstance(instance) {
      setInstanceHidden(instance, true);
    },
    unhideInstance(instance) {
      setInstanceHidden(instance, false);
    },

    preparePortalMount() {},

    scheduleTimeout(fn, delay) {
      return setTimeout(fn, delay ?? 0);
    },
    cancelTimeout(id) {
      clearTimeout(id);
    },
    noTimeout: -1,

    //#region scheduling
    setCurrentUpdatePriority(priority) {
      currentUpdatePriority = priority;
    },
    getCurrentUpdatePriority() {
      return currentUpdatePriority;
    },
    resolveUpdatePriority() {
      return currentUpdatePriority;
    },
    scheduleMicrotask(fn) {
      return globalThis.queueMicrotask(fn);
    },
    shouldAttemptEagerTransition() {
      // whether React should try rendering the current event’s transition synchronously.
      // returning true would force always sync rendering, maybe interesting to consider (basically disabling interrupted rendering phase)
      return false;
    },
    // react's scheduler performance tracking
    trackSchedulerEvent() {},
    resolveEventTimeStamp() {
      return performance.now();
    },
    resolveEventType() {
      return null;
    },
    requestPostPaintCallback() {
      // used for scheduling tracing
    },
    //#endregion

    //#region suspension
    maySuspendCommit() {
      return false;
    },
    preloadInstance() {
      return false;
    },
    startSuspendingCommit() {},
    suspendInstance() {},
    suspendOnActiveViewTransition() {
      // Nitro doesn't track active view transitions yet, so the commit can proceed immediately.
    },
    waitForCommitToBeReady() {
      return null;
    },
    //#endregion

    //#region not sure what those methods are yet
    getInstanceFromNode() {
      throw new Error("TODO: called getInstanceFromNode");
    },
    beforeActiveInstanceBlur() {},
    afterActiveInstanceBlur() {},
    prepareScopeUpdate() {
      throw new Error("TODO: called prepareScopeUpdate");
    },
    getInstanceFromScope() {
      throw new Error("TODO: called getInstanceFromScope");
    },
    //#endregion

    //#region irrelevant for mobile
    resetFormInstance() {},
    NotPendingTransition: null,
    HostTransitionContext: {
      $$typeof: Symbol.for("react.context"),
      // @ts-expect-error Wrongly typed, null is fine here
      Provider: null,
      // @ts-expect-error Wrongly typed, null is fine here
      Consumer: null,
      _currentValue: null,
      _currentValue2: null,
      _threadCount: 0,
    },
    //#endregion
  };

  let isLayoutPending = false;

  function requestLayout() {
    if (isLayoutPending) {
      return;
    }
    isLayoutPending = true;
    queueMicrotask(() => {
      if (isLayoutPending) {
        performLayout();
        for (const container of portalRoots) {
          performPortalLayout(container);
        }
      }
    });
  }

  function performPortalLayout(container: ReactRoot) {
    const node = getViewLayoutNode(container.rootView);
    nitroLayout.NLSolve(node, Number.NaN, Number.NaN);
    nitroLayout.NLApplyLayout(node);
  }

  function performLayout() {
    isLayoutPending = false;
    const node = getViewLayoutNode(rootView);
    const { width, height } = rootView.getFrame();
    nitroLayout.NLSolve(node, width, height);
    nitroLayout.NLApplyLayout(node);
  }

  const reconciler = createReconciler(HostConfig);
  if (__DEV__ === true) {
    reconciler.injectIntoDevTools();
  }

  function createPortal(children: ReactNode, container: ReactRoot, key: string) {
    return reconciler.createPortal(children, container, null, key);
  }

  function flushSync(update: () => void) {
    if (reconciler.isAlreadyRendering()) {
      throw new Error("Cannot flush React updates during a render or commit.");
    }
    reconciler.flushSyncFromReconciler(update);
  }

  function requestPortalLayout(container: ReactRoot) {
    queueMicrotask(() => {
      if (portalRoots.has(container)) {
        performPortalLayout(container);
      }
    });
  }

  return {
    reconciler: reconciler,
    requestLayout: requestLayout,
    createPortal: createPortal,
    flushSync: flushSync,
    layoutPortal: performPortalLayout,
    requestPortalLayout: requestPortalLayout,
  };
}

function setInstanceHidden(instance: View, hidden: boolean): void {
  const node = getViewLayoutNode(instance);
  nitroLayout.NLSetHidden(node, hidden);
  instance.setHidden(hidden);
}

function appendChild(parent: View, child: View): void {
  const parentLayoutNode = getViewLayoutNode(parent);
  const childLayoutNode = getViewLayoutNode(child);
  parent.appendChild(child);
  nitroLayout.NLAppendChild(parentLayoutNode, childLayoutNode);
}

function insertBefore(parent: View, child: View, beforeChild: View): void {
  if (child === beforeChild) return;
  const parentNode = getViewLayoutNode(parent);
  const childNode = getViewLayoutNode(child);
  const beforeNode = getViewLayoutNode(beforeChild);
  parent.insertBefore(child, beforeChild);
  nitroLayout.NLInsertBefore(parentNode, childNode, beforeNode);
}

const updatePropsOnView = ((
  view: View,
  type: ReconcilerElementType,
  props: ReconcilerProps,
  prevProps?: ReconcilerProps,
) => {
  const propSetters = reconcilerViewRegistry.propSetters[type]

  // Check if a prop has been removed
  if (prevProps != null) {
    for (const key in prevProps) {
      if (key in props) {
        continue
      }
      if (prevProps[key] === undefined) {
        continue
      }
      // Prop was reset / removed:
      const propSetter = propSetters?.[key]
      if (propSetter != null) {
        propSetter(view, undefined, prevProps[key])
      }
    }
  }

  // A performance benchmark showed that Hermes favored scanning present keys
  // over Object.keys() allocations or checking every supported prop.
  for (const key in props) {
    const propSetter = propSetters?.[key]
    if (propSetter == null) {
      continue
    }
    const propValue = props[key]
    const previousPropValue = prevProps?.[key]
    if (propValue === previousPropValue) {
      continue
    }
    const isArray = Array.isArray(propValue)
    const wasArray = Array.isArray(previousPropValue)
    if (isArray && wasArray) {
      const sameArray = arePropArraysEqual(propValue, previousPropValue)
      if (sameArray) {
        continue
      }
    }
    propSetter(view, propValue, previousPropValue)
  }
  view.afterUpdate();
});
