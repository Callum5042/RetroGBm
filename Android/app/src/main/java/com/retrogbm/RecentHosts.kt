package com.retrogbm

import android.content.Context
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import org.json.JSONArray
import org.json.JSONObject
import java.time.LocalDate
import java.time.format.DateTimeFormatter
import java.util.Locale

// A host this phone joined for link play. lastJoined is a local date, YYYY-MM-DD.
data class RecentHost(val address: String, val lastJoined: String)

// Hosts this phone joined, most recent first, kept with the other settings
class RecentHosts(context: Context) {

    companion object {
        private const val KEY = "recent_link_addresses"
        private const val MAX_RECENT = 5
    }

    private val prefs = context.getSharedPreferences("retrogbm_settings_prefs", Context.MODE_PRIVATE)

    private val _hosts = MutableStateFlow(load())
    val hosts = _hosts.asStateFlow()

    // Moves the address to the front, stamped with today's date
    @Synchronized
    fun add(address: String) {
        val updated = listOf(RecentHost(address, LocalDate.now().toString())) +
            _hosts.value.filter { it.address != address }

        _hosts.value = updated.take(MAX_RECENT)
        save(_hosts.value)
    }

    @Synchronized
    fun clear() {
        _hosts.value = emptyList()
        prefs.edit().remove(KEY).apply()
    }

    private fun load(): List<RecentHost> {
        val json = prefs.getString(KEY, null) ?: return emptyList()
        return try {
            val array = JSONArray(json)
            (0 until array.length()).mapNotNull { i ->
                val item = array.optJSONObject(i) ?: return@mapNotNull null
                val address = item.optString("address")
                if (address.isEmpty()) null else RecentHost(address, item.optString("lastJoined"))
            }
        } catch (e: Exception) {
            emptyList()
        }
    }

    private fun save(hosts: List<RecentHost>) {
        val array = JSONArray()
        hosts.forEach { array.put(JSONObject().put("address", it.address).put("lastJoined", it.lastJoined)) }
        prefs.edit().putString(KEY, array.toString()).apply()
    }
}

// "Today", or a short date such as 28 Nov (with the year if it isn't this year)
fun RecentHost.joinedLabel(): String {
    val date = try {
        LocalDate.parse(lastJoined)
    } catch (e: Exception) {
        return ""
    }

    val today = LocalDate.now()
    return when {
        date == today -> "Today"
        date.year == today.year -> date.format(DateTimeFormatter.ofPattern("d MMM", Locale.UK))
        else -> date.format(DateTimeFormatter.ofPattern("d MMM yyyy", Locale.UK))
    }
}
