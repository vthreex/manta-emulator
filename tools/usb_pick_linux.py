#!/usr/bin/env python3
"""Native GTK3 folder picker for plugging a virtual USB pendrive into manta_native_linux."""
import ctypes
import os
import subprocess
import sys

GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER = 2
GTK_RESPONSE_ACCEPT = -3
GTK_RESPONSE_CANCEL = -6

def pick_folder():
    gtk = ctypes.CDLL("libgtk-3.so.0")
    gtk.gtk_init.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    gtk.gtk_init(None, None)

    gtk.gtk_file_chooser_dialog_new.restype = ctypes.c_void_p
    gtk.gtk_file_chooser_dialog_new.argtypes = [
        ctypes.c_char_p, ctypes.c_void_p, ctypes.c_int,
        ctypes.c_char_p, ctypes.c_int,
        ctypes.c_char_p, ctypes.c_int,
        ctypes.c_void_p,
    ]
    dlg = gtk.gtk_file_chooser_dialog_new(
        b"Select Folder for Virtual USB Pendrive",
        None,
        GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
        b"_Cancel", GTK_RESPONSE_CANCEL,
        b"_Plug In USB", GTK_RESPONSE_ACCEPT,
        None,
    )
    if not dlg:
        return None

    gtk.gtk_dialog_run.argtypes = [ctypes.c_void_p]
    gtk.gtk_dialog_run.restype = ctypes.c_int
    resp = gtk.gtk_dialog_run(dlg)

    folder = None
    if resp == GTK_RESPONSE_ACCEPT:
        gtk.gtk_file_chooser_get_filename.argtypes = [ctypes.c_void_p]
        gtk.gtk_file_chooser_get_filename.restype = ctypes.c_char_p
        raw = gtk.gtk_file_chooser_get_filename(dlg)
        if raw:
            folder = raw.decode("utf-8", errors="surrogateescape")

    gtk.gtk_widget_destroy.argtypes = [ctypes.c_void_p]
    gtk.gtk_widget_destroy(dlg)
    return folder

def main():
    folder = pick_folder()
    if not folder or not os.path.isdir(folder):
        return 1
    total_bytes = 0
    for root_dir, _, files in os.walk(folder):
        for fn in files:
            p = os.path.join(root_dir, fn)
            try:
                if os.path.isfile(p) and not os.path.islink(p):
                    total_bytes += os.path.getsize(p)
            except OSError:
                pass
    size_mib = max(128, (total_bytes // (1024 * 1024)) + 32)
    out_img = "/tmp/manta-usb-live.img"
    repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    maker = os.path.join(repo, "tools", "make_pendrive_image.py")
    res = subprocess.run(
        [sys.executable, maker, out_img, folder, "--size-mib", str(size_mib)],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    if res.returncode != 0:
        sys.stderr.write(res.stderr or res.stdout)
        return res.returncode
    print(out_img, flush=True)
    return 0

if __name__ == "__main__":
    sys.exit(main())
