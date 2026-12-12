package dev.vthreex.manta.engine

import android.app.Activity
import android.content.Context
import android.content.Intent
import android.os.Bundle
import android.os.Process
import dev.vthreex.manta.MainActivity

/**
 * A power cycle of the TV = a fresh process: the native machine keeps global state (like the browser build, which makes a new WebAssembly
 * instance for a reboot), so the app relaunches itself instead of starting a second machine in the same process.
 * Runs in its own ":restart" process: waits for the main process to die, then launches the main activity with the requested boot.
 */
class ProcessRestart : Activity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        Process.killProcess(intent.getIntExtra(EXTRA_PID, -1))
        startActivity(Intent(this, MainActivity::class.java).apply {
            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_CLEAR_TASK)
            putExtra(MainActivity.EXTRA_AUTOBOOT, intent.getStringExtra(MainActivity.EXTRA_AUTOBOOT))
        })
        finish()
        Process.killProcess(Process.myPid())
    }

    companion object {
        private const val EXTRA_PID = "pid"

        /** [boot]: null = back to the home screen, otherwise a [BootMode] name to start right away. */
        fun restart(context: Context, boot: BootMode?) {
            context.startActivity(Intent(context, ProcessRestart::class.java).apply {
                addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                putExtra(EXTRA_PID, Process.myPid())
                putExtra(MainActivity.EXTRA_AUTOBOOT, boot?.name)
            })
            if (context is Activity) context.finishAffinity()
            Runtime.getRuntime().exit(0)
        }
    }
}
