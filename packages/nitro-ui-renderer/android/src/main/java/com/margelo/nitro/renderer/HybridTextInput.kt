package com.margelo.nitro.renderer

import android.graphics.Color
import android.text.InputType
import android.view.Gravity
import android.view.inputmethod.InputMethodManager
import com.margelo.nitro.core.Callback
import com.margelo.nitro.core.ErrorSource
import com.margelo.nitro.core.GlobalErrorHandler
import com.margelo.nitro.core.callOnUI
import com.margelo.nitro.core.callSync

class HybridTextInput
private constructor(
  private val editor: NativeTextInputView,
  override val multiline: Boolean,
  override val nativeState: ViewState,
) : HybridTextInputSpec(), NativeView, ViewOperations by nativeState {
  private var beforeChange: Callback<(TextInputEdit) -> String>? = null
  private var pendingText: String? = null
  private var previous: TextInputChange
  private val textListeners = mutableSetOf<Callback<(TextInputChange) -> Unit>>()
  private val selectionListeners = mutableSetOf<Callback<(TextInputChange) -> Unit>>()
  private val layoutListeners = mutableSetOf<Callback<() -> Unit>>()

  init {
    nativeState.bind(this)
    previous = snapshot()
    editor.decideEdit = { current, proposed ->
      val callback = beforeChange
      if (callback == null) proposed
      else {
        val edit = TextInputEdit(current, proposed)
        try {
          callback.callSync(edit)
        } catch (error: Throwable) {
          GlobalErrorHandler.reportError(ErrorSource.UI_CALLBACK, error)
          current
        }
      }
    }
    editor.onNativeChange = ::didChange
  }

  override val text: String
    get() = editor.text.toString()

  override val selectedTextRange: TextRange?
    get() {
      val start = editor.selectionStart
      val end = editor.selectionEnd
      if (start < 0 || end < 0) return null
      val first = minOf(start, end).toDouble()
      val last = maxOf(start, end).toDouble()
      return TextRange(first, last)
    }

  override val markedTextRange: TextRange?
    get() = editor.markedRange

  override var placeholder: String?
    get() = editor.hint?.toString()
    set(value) {
      val current = placeholder
      if (current == value) return
      editor.hint = value
      invalidateLayout()
    }

  override val isFocused: Boolean
    get() = editor.hasFocus()

  override fun setText(text: String) {
    if (this.text == text) {
      pendingText = null
      return
    }
    if (markedTextRange != null) {
      pendingText = text
      return
    }
    pendingText = null
    editor.replaceText(text)
    previous = snapshot()
    invalidateLayout()
  }

  override fun setOnBeforeTextChange(callback: Callback<(TextInputEdit) -> String>?) {
    beforeChange = callback
  }

  override fun focus(): Boolean {
    val focused = editor.requestFocus()
    if (focused) {
      val keyboard = editor.context.getSystemService(InputMethodManager::class.java)
      keyboard.showSoftInput(editor, InputMethodManager.SHOW_IMPLICIT)
    }
    return focused
  }

  override fun blur(): Boolean {
    editor.clearFocus()
    val keyboard = editor.context.getSystemService(InputMethodManager::class.java)
    keyboard.hideSoftInputFromWindow(editor.windowToken, 0)
    return !editor.hasFocus()
  }

  private fun snapshot() = TextInputChange(text, selectedTextRange, markedTextRange)

  private fun didChange() {
    val change = snapshot()
    val old = previous
    if (change == old) return
    previous = change
    val markedChanged = change.markedTextRange != old.markedTextRange
    if (change.text != old.text || markedChanged) {
      val current = textListeners.toList()
      for (listener in current) listener.callOnUI(change)
    }
    if (change.selectedTextRange != old.selectedTextRange || markedChanged) {
      val current = selectionListeners.toList()
      for (listener in current) listener.callOnUI(change)
    }
    if (change.text != old.text) invalidateLayout()
    if (change.markedTextRange == null) {
      val pending = pendingText
      if (pending != null) setText(pending)
    }
  }

  private fun invalidateLayout() {
    nativeState.layoutNode.markDirty()
    val current = layoutListeners.toList()
    for (listener in current) listener.callOnUI()
  }

  override fun addOnTextChangedListener(
    listener: Callback<(TextInputChange) -> Unit>
  ): ListenerSubscription = subscribe(textListeners, listener)

  override fun addOnSelectionChangedListener(
    listener: Callback<(TextInputChange) -> Unit>
  ): ListenerSubscription = subscribe(selectionListeners, listener)

  override fun addOnLayoutInvalidatedListener(
    listener: Callback<() -> Unit>
  ): ListenerSubscription = subscribe(layoutListeners, listener)

  private fun <T : Function<*>> subscribe(
    listeners: MutableSet<Callback<T>>,
    listener: Callback<T>,
  ): ListenerSubscription {
    listeners.add(listener)
    val remove: Callback<() -> Unit> =
      Callback.native {
        listeners.remove(listener)
        Unit
      }
    return ListenerSubscription(remove)
  }

  companion object : HybridTextInputSpec.Companion {
    fun create(multiline: Boolean): HybridTextInput {
      val editor = NativeTextInputView(AndroidHost.context)
      editor.setHintTextColor(Color.GRAY)
      editor.textSize = 17f
      editor.includeFontPadding = false
      editor.minWidth = 0
      editor.minHeight = 0
      editor.inputType =
        if (multiline) InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_MULTI_LINE
        else InputType.TYPE_CLASS_TEXT
      editor.setSingleLine(multiline == false)
      editor.gravity =
        if (multiline) Gravity.TOP or Gravity.START else Gravity.CENTER_VERTICAL or Gravity.START
      val measure = textMeasure(editor)
      val state = ViewState(editor, measure)
      return HybridTextInput(editor, multiline, state)
    }
  }
}
