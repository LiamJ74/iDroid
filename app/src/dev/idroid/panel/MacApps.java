// SPDX-License-Identifier: GPL-3.0-or-later
package dev.idroid.panel;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.os.storage.StorageManager;
import android.os.storage.StorageVolume;
import android.provider.DocumentsContract;
import android.provider.Settings;
import android.widget.Toast;

import java.io.BufferedReader;
import java.io.File;
import java.io.IOException;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.atomic.AtomicBoolean;

/** Settings actions for the Mac's Downloads folder. Extraction never starts an app. */
final class MacApps {
    private static final AtomicBoolean busy = new AtomicBoolean();

    private MacApps() {}

    static boolean extracting() {
        return busy.get();
    }

    static void downloads(Activity a) {
        if (IosFiles.macDownloads(a) != null) {
            Uri uri = DocumentsContract.buildDocumentUri(IosFiles.AUTHORITY, IosFiles.MAC_DOWNLOADS + ":");
            try {
                a.startActivity(new Intent(Intent.ACTION_VIEW)
                        .setDataAndType(uri, DocumentsContract.Document.MIME_TYPE_DIR)
                        .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION));
                return;
            } catch (ActivityNotFoundException | SecurityException ignored) {
                // Some phones have no file manager that accepts a directory URI.
            }
        }
        message(a, R.string.files_mac_downloads, a.getString(R.string.mac_downloads_help));
    }

    /** Whether the phone's shared storage shows in Finder: All files access, Android 11 and later. */
    static boolean phoneStorage() {
        return Build.VERSION.SDK_INT >= 30 && Environment.isExternalStorageManager();
    }

    /** The volume's name in Finder: the phone's name as Android shows it. */
    static String phoneStorageName(Context c) {
        String name = Settings.Global.getString(c.getContentResolver(), "device_name");
        return volumeName(name == null || name.trim().isEmpty() ? Build.MODEL : name, "Android");
    }

    /** A name Finder can show and a Terminal user can type: no '/', '=' or no-break spaces. */
    static String volumeName(String name, String fallback) {
        name = name == null ? "" : name.replaceAll("\\p{Zs}", " ").replace('/', '-').replace('=', '-').trim();
        return name.isEmpty() || name.startsWith(".") ? fallback : name;
    }

    /**
     * The drives Finder shows, as ikernel reads them (host-volumes beside the Mac's root,
     * "NAME=DIR" lines): the phone's shared storage, and the USB drives and SD cards Android
     * has mounted, when the app may read them all. Written only when it changes.
     */
    static void writeVolumes(Context c, File home) {
        StringBuilder list = new StringBuilder();
        if (phoneStorage()) {
            list.append(phoneStorageName(c)).append('=')
                    .append(Environment.getExternalStorageDirectory().getPath()).append('\n');
            StorageManager sm = c.getSystemService(StorageManager.class);
            for (StorageVolume v : sm.getStorageVolumes()) {
                File dir = v.getDirectory();
                if (v.isPrimary() || dir == null || !Environment.MEDIA_MOUNTED.equals(v.getState())) continue;
                list.append(volumeName(v.getDescription(c), dir.getName())).append('=')
                        .append(dir.getPath()).append('\n');
            }
        }
        byte[] bytes = list.toString().getBytes(java.nio.charset.StandardCharsets.UTF_8);
        File to = new File(home, "host-volumes"), part = new File(home, "host-volumes.part");
        try {
            if (to.exists() && Arrays.equals(Files.readAllBytes(to.toPath()), bytes)) return;
            Files.write(part.toPath(), bytes);
            Files.move(part.toPath(), to.toPath(), java.nio.file.StandardCopyOption.REPLACE_EXISTING,
                    java.nio.file.StandardCopyOption.ATOMIC_MOVE);
        } catch (java.io.IOException e) {
            android.util.Log.w("idroid", "host-volumes: " + e);
        }
    }

    private static boolean watching;

    /** The drives now, and again each time Android mounts or unmounts one while the app runs. */
    static synchronized void watchVolumes(Context c, File home) {
        writeVolumes(c, home);
        if (watching || Build.VERSION.SDK_INT < 30) return;
        watching = true;
        Context app = c.getApplicationContext();
        IntentFilter filter = new IntentFilter();
        filter.addAction(Intent.ACTION_MEDIA_MOUNTED);
        filter.addAction(Intent.ACTION_MEDIA_UNMOUNTED);
        filter.addAction(Intent.ACTION_MEDIA_REMOVED);
        filter.addAction(Intent.ACTION_MEDIA_BAD_REMOVAL);
        filter.addDataScheme("file");
        BroadcastReceiver receiver = new BroadcastReceiver() {
            @Override
            public void onReceive(Context context, Intent intent) {
                writeVolumes(app, home);
            }
        };
        if (Build.VERSION.SDK_INT >= 33) app.registerReceiver(receiver, filter, Context.RECEIVER_NOT_EXPORTED);
        else app.registerReceiver(receiver, filter);
    }

    /** Android's All files access page for this app: allowed there, or taken back. */
    static void choosePhoneStorage(Activity a) {
        if (Build.VERSION.SDK_INT < 30) return;
        try {
            a.startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                    Uri.parse("package:" + a.getPackageName())));
        } catch (ActivityNotFoundException e) {
            a.startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
        }
    }

    static String[] images(File downloads) {
        if (downloads == null) return null;
        String[] names = downloads.list((dir, name) ->
                !name.startsWith(".") && name.regionMatches(true, name.length() - 4, ".dmg", 0, 4)
                && Files.isRegularFile(new File(dir, name).toPath(), LinkOption.NOFOLLOW_LINKS));
        if (names != null) Arrays.sort(names, String.CASE_INSENSITIVE_ORDER);
        return names;
    }

    static void choose(Activity a) {
        if (extracting()) {
            Toast.makeText(a, R.string.mac_dmg_busy, Toast.LENGTH_SHORT).show();
            return;
        }
        new Thread(() -> {
            String[] names = images(IosFiles.macDownloads(a));
            a.runOnUiThread(() -> {
                if (a.isFinishing() || a.isDestroyed() || Device.current(a) != Device.MAC) return;
                if (names == null) {
                    message(a, R.string.files_mac_downloads, a.getString(R.string.mac_downloads_help));
                    return;
                }
                Dialogs.Builder picker = Dialogs.builder(a).setTitle(R.string.mac_dmg)
                        .setNegativeButton(android.R.string.cancel, null);
                if (names.length == 0) {
                    picker.setMessage(R.string.mac_dmg_none)
                            .setPositiveButton(R.string.files_mac_downloads, (d, w) -> downloads(a));
                } else {
                    picker.setMessage(R.string.mac_dmg_pick)
                            .setItems(names, (d, which) -> extract(a, names[which]));
                }
                picker.show();
            });
        }, "mac-downloads").start();
    }

    private static void message(Activity a, int title, String body) {
        Dialogs.builder(a).setTitle(title).setMessage(body)
                .setPositiveButton(android.R.string.ok, null).show();
    }

    private static void extract(Activity a, String name) {
        if (!busy.compareAndSet(false, true)) {
            Toast.makeText(a, R.string.mac_dmg_busy, Toast.LENGTH_SHORT).show();
            return;
        }
        Dialogs.Modal progress = Dialogs.builder(a).setTitle(R.string.mac_dmg)
                .setMessage(a.getString(R.string.mac_dmg_working, name)).show();
        File tool = new File(a.getApplicationInfo().nativeLibraryDir, "libfwprep.so");
        File home = Device.MAC.home(a);
        Installer.enqueue(() -> {
            int result;
            try {
                result = unpack(tool, home, name);
            } catch (RuntimeException e) {
                result = R.string.mac_dmg_failed;
            } finally {
                busy.set(false);
            }
            if (result == R.string.mac_dmg_done) {
                Uri children = DocumentsContract.buildChildDocumentsUri(IosFiles.AUTHORITY,
                        IosFiles.MAC_DOWNLOADS + ":");
                a.getContentResolver().notifyChange(children, null, false);
            }
            String body = a.getString(result, name.substring(0, name.length() - 4));
            a.runOnUiThread(() -> {
                if (a.isFinishing() || a.isDestroyed()) {
                    Toast.makeText(a.getApplicationContext(), body, Toast.LENGTH_LONG).show();
                    return;
                }
                progress.dismiss();
                message(a, R.string.mac_dmg, body);
            });
        });
    }

    static int unpack(File tool, File home, String name) {
        try {
            Process p = new ProcessBuilder(tool.getPath(), "mac-apps", home.getPath(), name)
                    .redirectErrorStream(true).start();
            String status;
            try (BufferedReader in = new BufferedReader(
                    new InputStreamReader(p.getInputStream(), StandardCharsets.UTF_8))) {
                status = in.readLine();
                while (in.readLine() != null) { }
            }
            if (p.waitFor() == 0) return R.string.mac_dmg_done;
            if ("dmg exists".equals(status)) return R.string.mac_dmg_exists;
            if ("dmg unsupported".equals(status)) return R.string.mac_dmg_unsupported;
            if ("dmg empty".equals(status)) return R.string.mac_dmg_no_apps;
            if ("dmg space".equals(status)) return R.string.mac_dmg_space;
        } catch (IOException ignored) {
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
        return R.string.mac_dmg_failed;
    }
}
