// SPDX-License-Identifier: GPL-3.0-or-later
package dev.idroid.panel;

import android.content.ClipData;
import android.content.ClipDescription;
import android.content.ClipboardManager;
import android.content.Context;
import android.os.Build;
import android.os.FileObserver;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

/**
 * One clipboard for macOS and Android, for text, while iDroid shows macOS (onStart to onStop):
 * a copy in macOS is on Android's clipboard, and Android's clipboard is on macOS's pasteboard.
 * They meet in two files of the guest user's Library/Caches/dev.idroid.clipboard, which the
 * clipboard agent (guest/clipboard/mac.m) watches on its side: each written whole, renamed into
 * place and removed by its reader. Android lets only the app in front read its clipboard, so a
 * copy made in another app reaches macOS when iDroid has the focus again (onFocus). Text Android
 * marks as sensitive stays in Android; nothing is logged.
 */
final class MacClipboard {
    private static final String TAG = "iDroid";
    private static final String DIR = "Users/darwin/Library/Caches/dev.idroid.clipboard";
    private static final int LIMIT = 1 << 20;  // bytes, as guest/clipboard/mac.m

    private final Context context;
    private final ClipboardManager clipboard;
    private final File dir;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final ClipboardManager.OnPrimaryClipChangedListener changed = this::send;
    private final Runnable retry = this::watch;
    private FileObserver observer;
    private boolean started;
    private String last;  // the text both sides have: not sent back where it came from

    MacClipboard(Context context, File root) {
        this.context = context;
        clipboard = context.getSystemService(ClipboardManager.class);
        dir = new File(root, DIR);
    }

    void start() {
        if (clipboard == null || started) return;
        started = true;
        clipboard.addPrimaryClipChangedListener(changed);
        watch();
    }

    void stop() {
        if (!started) return;
        started = false;
        clipboard.removePrimaryClipChangedListener(changed);
        ui.removeCallbacks(retry);
        if (observer != null) observer.stopWatching();
        observer = null;
    }

    /** iDroid has the focus: Android's clipboard may have changed in another app. */
    void onFocus() {
        if (!started) return;
        watch();
        send();
    }

    // The agent makes the directory, as macOS's user, at its login: looked for again until then.
    private void watch() {
        if (!started || observer != null) return;
        if (!dir.isDirectory()) {
            ui.removeCallbacks(retry);
            ui.postDelayed(retry, 5000);
            return;
        }
        observer = new FileObserver(dir.getPath(), FileObserver.MOVED_TO | FileObserver.CLOSE_WRITE) {
            @Override
            public void onEvent(int event, String path) {
                if ("to-android".equals(path)) ui.post(MacClipboard.this::receive);
            }
        };
        observer.startWatching();
        receive();  // copied in macOS while iDroid was elsewhere
    }

    private void receive() {
        File in = new File(dir, "to-android");
        byte[] bytes;
        try {
            if (in.length() > LIMIT) bytes = null;
            else bytes = Files.readAllBytes(in.toPath());
        } catch (IOException e) {
            return;  // none
        } finally {
            in.delete();
        }
        if (bytes == null || bytes.length == 0) return;
        last = new String(bytes, StandardCharsets.UTF_8);
        clipboard.setPrimaryClip(ClipData.newPlainText("macOS", last));
    }

    private void send() {
        if (observer == null) return;  // no agent yet
        ClipData clip = clipboard.getPrimaryClip();  // null while iDroid is not in front
        if (clip == null || clip.getItemCount() == 0) return;
        ClipDescription description = clip.getDescription();
        if (Build.VERSION.SDK_INT >= 33 && description.getExtras() != null
                && description.getExtras().getBoolean(ClipDescription.EXTRA_IS_SENSITIVE)) return;
        CharSequence text = clip.getItemAt(0).getText();
        if (text == null || text.length() == 0 || text.toString().equals(last)) return;
        byte[] bytes = text.toString().getBytes(StandardCharsets.UTF_8);
        if (bytes.length > LIMIT) return;
        last = text.toString();
        File tmp = new File(dir, ".to-mac");
        try (FileOutputStream out = new FileOutputStream(tmp)) {
            out.write(bytes);
        } catch (IOException e) {
            Log.w(TAG, "macOS clipboard: " + e.getMessage());
            tmp.delete();
            return;
        }
        if (!tmp.renameTo(new File(dir, "to-mac"))) tmp.delete();
    }
}
