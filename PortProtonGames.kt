package com.droiddeck.launcher.ui

import android.content.Context
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import com.droiddeck.launcher.R
import com.droiddeck.launcher.runtime.LinuxRuntime
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.json.JSONArray

private data class PortProtonGame(val name: String, val target: String)

private val storeTarget = Regex("(?:gog|egs)://launch/[a-zA-Z0-9_.-]+")
private val windowsSuffixes = setOf("exe", "bat", "cmd", "com", "msi", "reg", "iso", "mdf", "nrg")

private fun readPortProtonGames(context: Context): List<PortProtonGame> {
    val file = File(LinuxRuntime.sessionRoot(context), "portprotonqt-games.json")
    if (!file.isFile || file.length() > 4 * 1024 * 1024) return emptyList()
    return try {
        val values = JSONArray(file.readText())
        buildList {
            for (i in 0 until values.length()) {
                val row = values.optJSONObject(i) ?: continue
                val name = row.optString("name").trim()
                val target = row.optString("target")
                if (name.isEmpty() || target.any { it.isISOControl() }) continue
                val local = target.startsWith('/') && target.substringAfterLast('.').lowercase() in windowsSuffixes
                if (local || storeTarget.matches(target)) add(PortProtonGame(name, target))
            }
        }.distinctBy { it.target }
    } catch (_: java.io.IOException) {
        emptyList()
    } catch (_: org.json.JSONException) {
        emptyList()
    }
}

@Composable
internal fun PortProtonGamesPage(s: FrontEndState, a: FrontEndActions, modifier: Modifier) {
    val context = LocalContext.current
    val games by produceState(emptyList<PortProtonGame>(), s.ready, s.sessionRunning) {
        value = if (s.ready) withContext(Dispatchers.IO) { readPortProtonGames(context) } else emptyList()
    }
    Column(modifier.fillMaxSize().padding(24.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Text(stringResource(R.string.ppqt_games_title), style = MaterialTheme.typography.headlineSmall)
        if (games.isEmpty()) {
            Text(stringResource(R.string.ppqt_games_empty))
            PrimaryButton(stringResource(R.string.ppqt_games_open), enabled = !s.busy && !s.sessionRunning, onClick = a.onPortProton)
        } else {
            LazyColumn(Modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                items(games, key = { it.target }) { game ->
                    PrimaryButton(game.name, enabled = s.ready && !s.busy && !s.sessionRunning,
                        onClick = { a.onPortProtonGame(game.target) })
                }
            }
        }
    }
}
