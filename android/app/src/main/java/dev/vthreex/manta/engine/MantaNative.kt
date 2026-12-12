package dev.vthreex.manta.engine

import android.graphics.Bitmap
import android.view.Surface

/**
 * JNI surface of libmanta.so (app/src/main/cpp/manta_jni.cpp): the browser build's step-wise session (manta_step / manta_key / manta_frame_*),
 * compiled natively. One machine per process: the native side keeps global state, so a power cycle restarts the process (see [ProcessRestart]).
 */
object MantaNative {
    init { System.loadLibrary("manta") }

    /** Emulator stdout/stderr lines (EXPLORATORY notes, stop reasons, the run summary). Called on a native reader thread. */
    @Volatile var logListener: ((String) -> Unit)? = null

    @Suppress("unused") // called from native code
    fun onNativeLog(line: String) { logListener?.invoke(line) }

    external fun nativeAttachLog()
    external fun nativeStart(root: String, args: Array<String>): Int
    external fun nativeStep(instructions: Double): Int
    external fun nativeDispatches(): Double
    external fun nativeKey(function: String)
    external fun nativePresent(): Double
    external fun nativeSetSurface(surface: Surface?)
    external fun nativeFrameWidth(): Int
    external fun nativeFrameHeight(): Int
    external fun nativeCopyFrame(bitmap: Bitmap): Boolean
    external fun nativeAudioRead(buf: ShortArray): Int
    external fun nativeAudioRate(): Int
    external fun nativeSaveFlash(path: String): Int
    external fun nativePinThread(mask: Long): Boolean
    external fun nativeTid(): Int
}
