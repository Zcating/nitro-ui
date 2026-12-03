internal import NitroModules
internal import NitroUIRenderer
internal import UIKit

final class HybridNavigationPreviewInteraction: HybridNavigationPreviewInteractionSpec {
  private let delegate = NavigationPreviewDelegate()
  private lazy var interaction = UIContextMenuInteraction(delegate: delegate)
  private weak var source: UIView?

  var prepare: (any Callback<(Double, Double), NavigationPreviewConfiguration?>)? {
    get { delegate.prepare }
    set { delegate.prepare = newValue }
  }

  func attach(source: any HybridViewSpec) throws {
    let view = source.view
    guard self.source !== view else { return }
    try detach()
    self.source = view
    view.addInteraction(interaction)
  }

  func detach() throws {
    delegate.session = nil
    if let source {
      interaction.dismissMenu()
      source.removeInteraction(interaction)
    }
    source = nil
  }
}

private final class NavigationPreviewSession {
  let configuration: NavigationPreviewConfiguration
  var openAfterDismissal = false
  var isCommitting = false

  init(configuration: NavigationPreviewConfiguration) {
    self.configuration = configuration
  }
}

private final class NavigationPreviewDelegate: NSObject, UIContextMenuInteractionDelegate {
  var prepare: (any Callback<(Double, Double), NavigationPreviewConfiguration?>)?
  var session: NavigationPreviewSession?

  func contextMenuInteraction(
    _ interaction: UIContextMenuInteraction,
    configurationForMenuAtLocation location: CGPoint
  ) -> UIContextMenuConfiguration? {
    guard session == nil, let prepare, let window = interaction.view?.window else { return nil }
    do {
      let size = window.bounds.size
      guard let configuration = try prepare.callSync((Double(size.width), Double(size.height))) else {
        return nil
      }
      let session = NavigationPreviewSession(configuration: configuration)
      self.session = session
      let controller = configuration.controller.viewController
      controller.preferredContentSize = CGSize(width: configuration.width, height: configuration.height)
      return UIContextMenuConfiguration(
        identifier: nil,
        previewProvider: { controller },
        actionProvider: { [weak session] _ in
          guard let session else { return nil }
          let open = UIAction(title: String(localized: "Open"), image: UIImage(systemName: "arrow.up.right")) { [weak session] _ in
            session?.openAfterDismissal = true
          }
          let actions = session.configuration.actions.map { action in
            UIAction(title: action.title, image: Self.renderIcon(action.icon?.view)) { [weak session] _ in
              guard session != nil else { return }
              Self.call(action.onPress)
            }
          }
          return UIMenu(children: [open] + actions)
        }
      )
    } catch {
      UIErrorHandler.report(error)
      return nil
    }
  }

  func contextMenuInteraction(
    _ interaction: UIContextMenuInteraction,
    willPerformPreviewActionForMenuWith configuration: UIContextMenuConfiguration,
    animator: any UIContextMenuInteractionCommitAnimating
  ) {
    guard let session else { return }
    session.isCommitting = true
    animator.preferredCommitStyle = .pop
    animator.addCompletion { [weak self, weak session] in
      guard let session, self?.session === session else { return }
      self?.session = nil
      UIView.performWithoutAnimation {
        Self.call(session.configuration.onOpen)
      }
      Self.call(session.configuration.onClose)
    }
  }

  func contextMenuInteraction(
    _ interaction: UIContextMenuInteraction,
    willEndFor configuration: UIContextMenuConfiguration,
    animator: (any UIContextMenuInteractionAnimating)?
  ) {
    guard let session else { return }
    let finish = { [weak self, weak session] in
      guard let session, self?.session === session, !session.isCommitting else { return }
      self?.session = nil
      if session.openAfterDismissal {
        Self.call(session.configuration.onOpen)
      }
      Self.call(session.configuration.onClose)
    }
    if let animator {
      animator.addCompletion(finish)
    } else {
      finish()
    }
  }

  private static func call(_ callback: any Callback<(), Void>) {
    do {
      try callback.callSync()
    } catch {
      UIErrorHandler.report(error)
    }
  }

  private static func renderIcon(_ view: UIView?) -> UIImage? {
    guard let view, !view.bounds.isEmpty else { return nil }
    view.layoutIfNeeded()
    let renderer = UIGraphicsImageRenderer(bounds: view.bounds)
    return renderer.image { context in
      view.layer.render(in: context.cgContext)
    }.withRenderingMode(.alwaysOriginal)
  }
}
