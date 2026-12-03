package com.margelo.nitro.navigation

import android.app.AlertDialog
import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.drawable.BitmapDrawable
import android.view.GestureDetector
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.widget.ArrayAdapter
import android.widget.FrameLayout
import android.widget.TextView
import com.margelo.nitro.core.Callback
import com.margelo.nitro.core.ErrorSource
import com.margelo.nitro.core.GlobalErrorHandler
import com.margelo.nitro.core.callOnUI
import com.margelo.nitro.core.callSync
import com.margelo.nitro.renderer.AndroidHost
import com.margelo.nitro.renderer.HybridViewSpec
import com.margelo.nitro.renderer.ViewState
import kotlin.math.roundToInt

class HybridAndroidNavigationPreviewInteraction :
  HybridAndroidNavigationPreviewInteractionSpec(), View.OnAttachStateChangeListener {
  override var prepare: Callback<(Double, Double) -> NavigationPreviewConfiguration?>? = null
  private var session: PreviewSession? = null

  override fun present(source: HybridViewSpec) {
    val prepare = prepare ?: return
    val sourceView = ViewState.of(source).view
    if (session != null || !sourceView.isAttachedToWindow) return
    val activity = AndroidHost.activity
    val window = activity.window.decorView
    val density = sourceView.resources.displayMetrics.density
    val configuration = try {
      prepare.callSync(window.width.toDouble() / density, window.height.toDouble() / density)
    } catch (error: Throwable) {
      GlobalErrorHandler.reportError(ErrorSource.UI_CALLBACK, error)
      return
    } ?: return

    if (!sourceView.isAttachedToWindow) {
      configuration.onClose.callOnUI()
      return
    }

    try {
      val builder = AlertDialog.Builder(activity)
      val preview = ViewState.of(configuration.controller.view).view
      val previewHost = PreviewContentView(builder.context)
      previewHost.setOnClickListener {
        val current = session
        if (current?.previewHost === previewHost) open(current)
      }
      previewHost.addView(
        preview,
        FrameLayout.LayoutParams(
          ViewGroup.LayoutParams.MATCH_PARENT,
          (configuration.height * density).roundToInt(),
        ),
      )
      val actions = listOf(NavigationPreviewAction("Open", null, configuration.onOpen)) + configuration.actions
      val icons = actions.map { action -> renderIcon(action.icon) }
      val adapter = object : ArrayAdapter<String>(
        builder.context,
        android.R.layout.simple_list_item_1,
        actions.map { action -> action.title },
      ) {
        override fun getView(position: Int, convertView: View?, parent: ViewGroup): View {
          val row = super.getView(position, convertView, parent) as TextView
          row.compoundDrawablePadding = (12 * density).roundToInt()
          row.setCompoundDrawablesRelativeWithIntrinsicBounds(icons[position], null, null, null)
          return row
        }
      }

      val dialog = builder
        .setCustomTitle(previewHost)
        .setAdapter(adapter) { clickedDialog, index ->
          val current = session
          if (current?.dialog === clickedDialog) {
            if (index == 0) open(current)
            else current.selectedAction = actions[index].onPress
          }
        }
        .create()
      val next = PreviewSession(sourceView, previewHost, dialog, configuration)
      session = next
      sourceView.addOnAttachStateChangeListener(this)
      dialog.setOnDismissListener { finish(next, next.selectedAction) }
      dialog.show()
    } catch (error: Throwable) {
      val current = session
      if (current == null) configuration.onClose.callOnUI()
      else finish(current, null)
      GlobalErrorHandler.reportError(ErrorSource.UI_CALLBACK, error)
    }
  }

  override fun dismiss() {
    val current = session ?: return
    finish(current, null)
  }

  override fun onViewAttachedToWindow(view: View) {}

  override fun onViewDetachedFromWindow(view: View) {
    if (session?.source === view) dismiss()
  }

  private fun open(current: PreviewSession) {
    // Let navigation animate the commit. The dialog's exit would overlap the stack transition.
    current.dialog.window?.setWindowAnimations(0)
    finish(current, current.configuration.onOpen)
  }

  private fun finish(current: PreviewSession, action: Callback<() -> Unit>?) {
    if (session !== current) return
    session = null
    current.source.removeOnAttachStateChangeListener(this)
    current.dialog.setOnDismissListener(null)
    current.dialog.dismiss()
    current.previewHost.setOnClickListener(null)
    current.previewHost.removeAllViews()
    current.configuration.onClose.callOnUI()
    action?.callOnUI()
  }

  private fun renderIcon(icon: HybridViewSpec?): BitmapDrawable? {
    val view = icon?.let { ViewState.of(it).view } ?: return null
    if (view.width <= 0 || view.height <= 0) return null
    val bitmap = Bitmap.createBitmap(view.width, view.height, Bitmap.Config.ARGB_8888)
    bitmap.density = view.resources.displayMetrics.densityDpi
    view.draw(Canvas(bitmap))
    return BitmapDrawable(view.resources, bitmap)
  }

  private class PreviewSession(
    val source: View,
    val previewHost: FrameLayout,
    val dialog: AlertDialog,
    val configuration: NavigationPreviewConfiguration,
  ) {
    var selectedAction: Callback<() -> Unit>? = null
  }

  private class PreviewContentView(context: Context) : FrameLayout(context) {
    private val taps = GestureDetector(
      context,
      object : GestureDetector.SimpleOnGestureListener() {
        override fun onSingleTapUp(event: MotionEvent) = true
      },
    )

    override fun dispatchTouchEvent(event: MotionEvent): Boolean {
      val handled = taps.onTouchEvent(event)
      if (event.actionMasked != MotionEvent.ACTION_UP || !handled) {
        return super.dispatchTouchEvent(event)
      }

      // The preview recognises taps even when its scroll view received the touch.
      val cancel = MotionEvent.obtain(event)
      try {
        cancel.action = MotionEvent.ACTION_CANCEL
        super.dispatchTouchEvent(cancel)
      } finally {
        cancel.recycle()
      }
      return performClick()
    }
  }

  companion object : HybridAndroidNavigationPreviewInteractionSpec.Companion {
    override fun constructor() = HybridAndroidNavigationPreviewInteraction()
  }
}
