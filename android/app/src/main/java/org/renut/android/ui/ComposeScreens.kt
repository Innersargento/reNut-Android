package org.renut.android.ui

import androidx.compose.ui.platform.ComposeView
import org.renut.android.MainActivity
import org.renut.android.RuntimeActivity
import org.renut.android.WelcomeActivity
import org.renut.android.input.ControllerSettingsActivity
import org.renut.android.input.LayoutEditorActivity

object ComposeScreens {
    @JvmStatic fun showMain(activity: MainActivity) {
        activity.setContentView(ComposeView(activity).apply { setContent { RenutTheme { MainScreen(activity) } } })
    }
    @JvmStatic fun showController(activity: ControllerSettingsActivity) {
        activity.setContentView(ComposeView(activity).apply { setContent { RenutTheme { ControllerScreen(activity) } } })
    }
    @JvmStatic fun showRuntime(activity: RuntimeActivity) {
        activity.setContentView(ComposeView(activity).apply { setContent { RenutTheme { RuntimeScreen(activity) } } })
    }
    @JvmStatic fun createGameMenu(activity: RuntimeActivity): GameMenu = GameMenu(activity)
    @JvmStatic fun showLayoutList(activity: LayoutEditorActivity, model: LayoutListModel) {
        activity.setContentView(ComposeView(activity).apply { setContent { RenutTheme { LayoutListScreen(activity, model) } } })
    }
    @JvmStatic fun showLayoutEditor(activity: LayoutEditorActivity, model: LayoutEditorModel) {
        activity.setContentView(ComposeView(activity).apply { setContent { RenutTheme { LayoutEditorScreen(activity, model) } } })
    }
    @JvmStatic fun showWelcome(activity: WelcomeActivity, model: WelcomeModel) {
        activity.setContentView(ComposeView(activity).apply { setContent { RenutTheme { WelcomeScreen(activity, model) } } })
    }
}
