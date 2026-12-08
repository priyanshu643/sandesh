package io.github.priyanshu643.sandesh

import android.Manifest
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.core.content.ContextCompat
import androidx.core.content.IntentCompat
import io.github.priyanshu643.sandesh.ui.Root
import io.github.priyanshu643.sandesh.ui.SandeshTheme

class MainActivity : ComponentActivity() {
    private val model get() = SandeshApp.model
    private var pending: ((Boolean) -> Unit)? = null
    private val asker = registerForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { results ->
        val callback = pending
        pending = null
        callback?.invoke(results.values.all { it })
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        enableEdgeToEdge()
        super.onCreate(savedInstanceState)
        handle(intent)
        setContent {
            SandeshTheme {
                Root(model, this)
            }
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        handle(intent)
    }

    private fun handle(intent: Intent?) {
        intent ?: return
        when (intent.action) {
            ACTION_ANSWER -> {
                intent.getStringExtra(EXTRA_OPEN)?.let { model.ui.openChat = null }
                withPermissions(callPermissions(model.call.video)) { model.call.accept() }
                return
            }
            Intent.ACTION_SEND -> {
                IntentCompat.getParcelableExtra(intent, Intent.EXTRA_STREAM, Uri::class.java)?.let {
                    model.ui.sharing.clear()
                    model.ui.sharing.add(it)
                    model.ui.openChat = null
                    model.ui.tab = "chats"
                }
            }
            Intent.ACTION_SEND_MULTIPLE -> {
                IntentCompat.getParcelableArrayListExtra(intent, Intent.EXTRA_STREAM, Uri::class.java)?.let {
                    model.ui.sharing.clear()
                    model.ui.sharing.addAll(it)
                    model.ui.openChat = null
                    model.ui.tab = "chats"
                }
            }
        }
        intent.getStringExtra(EXTRA_OPEN)?.let { model.show(it) }
        intent.removeExtra(EXTRA_OPEN)
    }

    // Asks for what's missing, then carries on either way (a call works
    // without the camera; it tells you if the microphone is missing).
    fun withPermissions(permissions: List<String>, then: (Boolean) -> Unit) {
        val missing = permissions.filter { ContextCompat.checkSelfPermission(this, it) != PackageManager.PERMISSION_GRANTED }
        if (missing.isEmpty()) {
            then(true)
            return
        }
        pending = then
        asker.launch(missing.toTypedArray())
    }

    fun callPermissions(video: Boolean): List<String> =
        listOf(Manifest.permission.RECORD_AUDIO) + if (video) listOf(Manifest.permission.CAMERA) else emptyList()

    // Notifications, and (on newer Android) the local network.
    fun firstRunPermissions(): List<String> = buildList {
        if (Build.VERSION.SDK_INT >= 33) add(Manifest.permission.POST_NOTIFICATIONS)
        if (Build.VERSION.SDK_INT >= 37) add(LOCAL_NETWORK)
    }

    // Shows over the lock screen and wakes it while a call rings or is on.
    fun overLockScreen(on: Boolean) {
        setShowWhenLocked(on)
        setTurnScreenOn(on)
    }

    companion object {
        const val EXTRA_OPEN = "open"
        const val ACTION_ANSWER = "io.github.priyanshu643.sandesh.ANSWER"
        const val LOCAL_NETWORK = "android.permission.ACCESS_LOCAL_NETWORK"
    }
}
