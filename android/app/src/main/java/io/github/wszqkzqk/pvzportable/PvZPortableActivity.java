/*
 * Copyright (C) 2026 Zhou Qiankang <wszqkzqk@qq.com>
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This file is part of PvZ-Portable.
 *
 * PvZ-Portable is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * PvZ-Portable is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with PvZ-Portable. If not, see <https://www.gnu.org/licenses/>.
 */

package io.github.wszqkzqk.pvzportable;

import android.app.AlertDialog;
import android.app.NativeActivity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.graphics.Color;
import android.hardware.input.InputManager;
import android.os.Build;
import android.os.Bundle;
import android.text.InputType;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;
import android.widget.FrameLayout;
import android.window.SplashScreen;
import android.window.SplashScreenView;

import java.io.File;
import java.util.Arrays;

public class PvZPortableActivity extends NativeActivity {
    private static final String TAG = "PvZPortable";
    private static volatile PvZPortableActivity sInstance;
    private static volatile boolean sGameReady;
    private View mInputView;
    private View mPreviousFocusView;
    private SplashScreenView mHeldSplashView;

    private static native void nativeCommitText(String text);
    private static native void nativeKeyEvent(int keyCode, int action);
    private static native void nativeDeleteBackward(int count);

    public static void showSoftKeyboard() {
        PvZPortableActivity activity = sInstance;
        if (activity == null) return;
        activity.runOnUiThread(() -> {
            if (activity.mInputView == null) return;
            activity.mInputView.setFocusable(true);
            activity.mInputView.setFocusableInTouchMode(true);
            View focused = activity.getCurrentFocus();
            if (focused != null && focused != activity.mInputView) {
                activity.mPreviousFocusView = focused;
            }
            activity.mInputView.requestFocus();
            InputMethodManager imm = activity.getSystemService(InputMethodManager.class);
            if (imm != null) imm.showSoftInput(activity.mInputView, 0);
        });
    }

    /**
     * Called from the native title screen as soon as the first real intro frame
     * is available. Releases the system splash view that we held across the
     * native startup so the launcher is never exposed through an empty window.
     */
    public static void notifyGameReady() {
        sGameReady = true;
        final PvZPortableActivity activity = sInstance;
        if (activity == null) return;
        activity.runOnUiThread(() -> {
            if (activity != sInstance || !sGameReady) return;
            SplashScreenView view = activity.mHeldSplashView;
            if (view != null) {
                activity.mHeldSplashView = null;
                view.remove();
            }
        });
    }

    public static void hideSoftKeyboard() {
        PvZPortableActivity activity = sInstance;
        if (activity == null) return;
        activity.runOnUiThread(() -> {
            if (activity.mInputView == null) return;
            InputMethodManager imm = activity.getSystemService(InputMethodManager.class);
            if (imm != null) imm.hideSoftInputFromWindow(activity.mInputView.getWindowToken(), 0);
            activity.mInputView.clearFocus();
            activity.mInputView.setFocusable(false);
            activity.mInputView.setFocusableInTouchMode(false);
            View previous = activity.mPreviousFocusView;
            activity.mPreviousFocusView = null;
            if (previous != null && previous.isAttachedToWindow()) previous.requestFocus();
        });
    }

    public static void setClipboardText(final String text) {
        final PvZPortableActivity activity = sInstance;
        if (activity == null || text == null) return;
        activity.runOnUiThread(() -> {
            try {
                ClipboardManager clipboard = activity.getSystemService(ClipboardManager.class);
                if (clipboard != null) {
                    clipboard.setPrimaryClip(ClipData.newPlainText("PvZ-Portable", text));
                }
            } catch (RuntimeException e) {
                Log.w(TAG, "Unable to set clipboard text", e);
            }
        });
    }

    public static String getClipboardText() {
        final PvZPortableActivity activity = sInstance;
        if (activity == null) return "";
        try {
            ClipboardManager clipboard = activity.getSystemService(ClipboardManager.class);
            if (clipboard == null || !clipboard.hasPrimaryClip()) return "";
            ClipData clip = clipboard.getPrimaryClip();
            if (clip == null || clip.getItemCount() == 0) return "";
            CharSequence text = clip.getItemAt(0).coerceToText(activity);
            return text != null ? text.toString() : "";
        } catch (RuntimeException e) {
            Log.w(TAG, "Unable to read clipboard text", e);
            return "";
        }
    }

    /**
     * NativeActivity has no device-added callback for the raw input queue, so
     * the native gamepad layer queries this list once per frame. Only devices
     * that actually expose gamepad/joystick sources are returned.
     */
    public static int[] getGamepadDeviceIds() {
        final PvZPortableActivity activity = sInstance;
        if (activity == null) return new int[0];
        try {
            InputManager inputManager = activity.getSystemService(InputManager.class);
            if (inputManager == null) return new int[0];
            int[] ids = inputManager.getInputDeviceIds();
            int[] gamepads = new int[ids.length];
            int count = 0;
            for (int id : ids) {
                InputDevice device = inputManager.getInputDevice(id);
                if (device == null) continue;
                int sources = device.getSources();
                boolean isGamepad =
                        (sources & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
                        || (sources & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
                if (isGamepad) gamepads[count++] = id;
            }
            return Arrays.copyOf(gamepads, count);
        } catch (RuntimeException e) {
            Log.w(TAG, "Unable to enumerate gamepads", e);
            return new int[0];
        }
    }

    public static void showMessageBox(final String title, final String text) {
        final PvZPortableActivity activity = sInstance;
        if (activity == null) return;
        activity.runOnUiThread(() -> {
            if (activity.isFinishing() || activity.isDestroyed()) return;
            try {
                new AlertDialog.Builder(activity)
                    .setTitle(title)
                    .setMessage(text)
                    .setCancelable(false)
                    .setPositiveButton(android.R.string.ok, null)
                    .show();
            } catch (RuntimeException e) {
                Log.e(TAG, "Unable to show message box", e);
            }
        });
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        sInstance = this;
        sGameReady = false;
        File extDir = getExternalFilesDir(null);
        if (extDir != null && !extDir.exists()) extDir.mkdirs();
        Log.i(TAG, "Resource dir: " + (extDir != null ? extDir.getAbsolutePath() : "null"));

        if (!hasGameResources(extDir)) {
            super.onCreate(savedInstanceState);
            startActivity(new Intent(this, ResourceImportActivity.class));
            finish();
            return;
        }

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            SplashScreen splashScreen = getSplashScreen();
            if (splashScreen != null) {
                splashScreen.setOnExitAnimationListener(view -> {
                    if (sGameReady) {
                        view.remove();
                    } else {
                        mHeldSplashView = view;
                    }
                });
            }
        }

        super.onCreate(savedInstanceState);
        installInputView();
        hideSystemUI();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) hideSystemUI();
    }

    @Override
    protected void onPause() {
        hideSoftKeyboard();
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        if (sInstance == this) sInstance = null;
        mHeldSplashView = null;
        super.onDestroy();
    }

    private void installInputView() {
        mInputView = new View(this) {
            @Override
            public boolean onCheckIsTextEditor() {
                return true;
            }

            @Override
            public InputConnection onCreateInputConnection(EditorInfo outAttrs) {
                return createInputConnection(outAttrs);
            }
        };
        mInputView.setFocusable(true);
        mInputView.setFocusableInTouchMode(true);
        mInputView.setBackgroundColor(Color.TRANSPARENT);
        ViewGroup content = findViewById(android.R.id.content);
        if (content != null) {
            content.addView(mInputView, new FrameLayout.LayoutParams(1, 1));
        }
    }

    private InputConnection createInputConnection(EditorInfo outAttrs) {
        outAttrs.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
        outAttrs.imeOptions = EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_EXTRACT_UI;
        return new BaseInputConnection(mInputView, false) {
            @Override
            public boolean commitText(CharSequence text, int newCursorPosition) {
                if (text != null) nativeCommitText(text.toString());
                return true;
            }

            @Override
            public boolean setComposingText(CharSequence text, int newCursorPosition) {
                return true;
            }

            @Override
            public boolean setComposingRegion(int start, int end) {
                return true;
            }

            @Override
            public boolean finishComposingText() {
                return true;
            }

            @Override
            public boolean deleteSurroundingText(int beforeLength, int afterLength) {
                if (beforeLength > 0) nativeDeleteBackward(beforeLength);
                for (int i = 0; i < afterLength; i++) {
                    nativeKeyEvent(KeyEvent.KEYCODE_FORWARD_DEL, KeyEvent.ACTION_DOWN);
                    nativeKeyEvent(KeyEvent.KEYCODE_FORWARD_DEL, KeyEvent.ACTION_UP);
                }
                return true;
            }

            @Override
            public boolean deleteSurroundingTextInCodePoints(int beforeLength, int afterLength) {
                return deleteSurroundingText(beforeLength, afterLength);
            }

            @Override
            public boolean sendKeyEvent(KeyEvent event) {
                if (event != null) nativeKeyEvent(event.getKeyCode(), event.getAction());
                return true;
            }

            @Override
            public boolean performEditorAction(int actionCode) {
                nativeKeyEvent(KeyEvent.KEYCODE_ENTER, KeyEvent.ACTION_DOWN);
                nativeKeyEvent(KeyEvent.KEYCODE_ENTER, KeyEvent.ACTION_UP);
                return true;
            }
        };
    }

    private void hideSystemUI() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            Window window = getWindow();
            window.setDecorFitsSystemWindows(false);
            WindowInsetsController controller = window.getInsetsController();
            if (controller != null) {
                controller.hide(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
                controller.setSystemBarsBehavior(
                    WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            }
        } else {
            getWindow().getDecorView().setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        }
    }

    private static boolean hasGameResources(File dir) {
        if (dir == null || !dir.isDirectory()) return false;
        File pak = new File(dir, "main.pak");
        File props = new File(dir, "properties");
        return pak.exists() && props.isDirectory();
    }
}
