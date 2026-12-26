package com.rtos.rfidgw.ui.screens

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.rtos.rfidgw.ble.ConnectionState
import com.rtos.rfidgw.ble.GatewayUiState
import com.rtos.rfidgw.ui.theme.BorderGray

@Composable
fun MonitorScreen(
    state: GatewayUiState,
    onSendCommand: (String) -> Unit,
    onClearTags: () -> Unit,
    onClearLogs: () -> Unit,
) {
    val connected = state.connectionState == ConnectionState.CONNECTED
    var tagFilter by remember { mutableStateOf("ALL") }
    var rawCmd by remember { mutableStateOf("") }

    val filterOptions = remember(state.registeredNodes, state.tagEvents) {
        val dynamicDids = (state.registeredNodes.map { it.didHex } + state.tagEvents.map { it.didHex })
            .distinct()
            .sorted()
        listOf("ALL" to "All") + dynamicDids.map { it to it }
    }

    val filteredTags = remember(state.tagEvents, tagFilter) {
        if (tagFilter == "ALL") state.tagEvents
        else state.tagEvents.filter { it.didHex == tagFilter }
    }

    Column(
        modifier = Modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        // Live Tag Feed Card
        Card(
            modifier = Modifier.fillMaxWidth(),
            colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface),
            border = BorderStroke(1.dp, BorderGray),
        ) {
            Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        "Live Tag Feed (${filteredTags.size})",
                        style = MaterialTheme.typography.titleMedium,
                        fontWeight = FontWeight.SemiBold,
                    )
                    TextButton(onClick = onClearTags) { Text("Clear") }
                }
                Row(
                    modifier = Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    filterOptions.forEach { (id, label) ->
                        FilterChip(
                            selected = tagFilter == id,
                            onClick = { tagFilter = id },
                            label = { Text(label) },
                        )
                    }
                }
                if (filteredTags.isEmpty()) {
                    Text(
                        "Chưa có sự kiện thẻ. Bật Active Mode & INV START trên tab Reader.",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                } else {
                    LazyColumn(modifier = Modifier.fillMaxWidth().heightIn(max = 220.dp)) {
                        items(filteredTags) { ev ->
                            Row(
                                modifier = Modifier.fillMaxWidth().padding(vertical = 6.dp),
                                horizontalArrangement = Arrangement.SpaceBetween,
                            ) {
                                Text(
                                    "TAG:${ev.didHex}  UID=${ev.uidHex}",
                                    fontFamily = FontFamily.Monospace,
                                    fontWeight = FontWeight.Medium,
                                    style = MaterialTheme.typography.bodySmall,
                                )
                                Text(
                                    ev.timestamp,
                                    fontFamily = FontFamily.Monospace,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    style = MaterialTheme.typography.bodySmall,
                                )
                            }
                            HorizontalDivider(color = BorderGray)
                        }
                    }
                }
            }
        }

        // Raw ASCII CLI Card
        Card(
            modifier = Modifier.fillMaxWidth(),
            colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface),
            border = BorderStroke(1.dp, BorderGray),
        ) {
            Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text("Raw ASCII Console", style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold)
                    TextButton(onClick = onClearLogs) { Text("Clear") }
                }
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    OutlinedTextField(
                        value = rawCmd,
                        onValueChange = { rawCmd = it },
                        label = { Text("Lệnh (vd: STATUS, 0001:PING)") },
                        singleLine = true,
                        modifier = Modifier.weight(1f),
                    )
                    Button(
                        onClick = {
                            if (rawCmd.isNotBlank()) {
                                onSendCommand(rawCmd)
                                rawCmd = ""
                            }
                        },
                        enabled = connected && rawCmd.isNotBlank(),
                    ) { Text("Gửi") }
                }
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .background(Color(0xFFF3F4F6), MaterialTheme.shapes.small)
                        .padding(10.dp)
                        .heightIn(min = 120.dp, max = 260.dp)
                        .verticalScroll(rememberScrollState()),
                    verticalArrangement = Arrangement.spacedBy(4.dp),
                ) {
                    if (state.consoleLogs.isEmpty()) {
                        Text(
                            "(Trống)",
                            fontFamily = FontFamily.Monospace,
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    } else {
                        state.consoleLogs.takeLast(80).forEach { log ->
                            val color = when (log.direction) {
                                "TX" -> MaterialTheme.colorScheme.primary
                                "RX" -> if (log.text.startsWith("ERR:")) Color(0xFFDC2626) else Color(0xFF111827)
                                else -> Color(0xFF6B7280)
                            }
                            Text(
                                "[${log.timestamp}] ${log.direction}: ${log.text}",
                                fontFamily = FontFamily.Monospace,
                                style = MaterialTheme.typography.bodySmall,
                                color = color,
                            )
                        }
                    }
                }
            }
        }
    }
}
