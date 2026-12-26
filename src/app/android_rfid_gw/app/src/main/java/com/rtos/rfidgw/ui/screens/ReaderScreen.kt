package com.rtos.rfidgw.ui.screens

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.FilterChip
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Slider
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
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
import com.rtos.rfidgw.ble.ProtocolParser
import com.rtos.rfidgw.ble.ReaderConfig
import com.rtos.rfidgw.ui.theme.BorderGray
import com.rtos.rfidgw.ui.theme.OfflineRed
import kotlin.math.roundToInt

@Composable
fun ReaderScreen(
    state: GatewayUiState,
    onSelectReader: (String) -> Unit,
    onSendCommand: (String) -> Unit,
) {
    val connected = state.connectionState == ConnectionState.CONNECTED
    val nodes = state.registeredNodes
    if (nodes.isEmpty()) {
        Column(
            modifier = Modifier
                .fillMaxSize()
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            Card(
                modifier = Modifier.fillMaxWidth(),
                colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface),
                border = BorderStroke(1.dp, BorderGray),
            ) {
                Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text(
                        "Chưa có đầu đọc nào được đăng ký",
                        style = MaterialTheme.typography.titleMedium,
                        fontWeight = FontWeight.SemiBold,
                    )
                    Text(
                        "Kết nối ESP32_RFID_GW rồi bấm LIST_DEV hoặc sang tab Nodes để SCAN_BUS & INIT_DEV.",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                    Button(
                        onClick = { onSendCommand("LIST_DEV") },
                        enabled = connected,
                    ) { Text("Làm mới LIST_DEV") }
                }
            }
        }
        return
    }

    val did = if (state.selectedReaderDid.isNotEmpty() && nodes.any { it.didHex == state.selectedReaderDid }) {
        state.selectedReaderDid
    } else {
        nodes.first().didHex
    }
    val cfg = state.readers[did] ?: ReaderConfig(did)
    var blockText by remember { mutableStateOf("4") }
    var writeText by remember { mutableStateOf("HELLO_RTOS") }
    var sliderGain by remember(did, cfg.gain) { mutableFloatStateOf(cfg.gain.toFloat()) }
    var filterSecText by remember(did, cfg.filterSec) {
        mutableStateOf(if (cfg.filterSec > 0) cfg.filterSec.toString() else "5")
    }
    var filterModeSelected by remember(did, cfg.mode, cfg.filterSec) {
        mutableStateOf(cfg.mode == "ACTIVE" && cfg.filterSec > 0)
    }

    val blockNum = blockText.toIntOrNull()?.coerceIn(0, 63) ?: 4
    val isProtected = ProtocolParser.isProtectedBlock(blockNum)

    Column(
        modifier = Modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        // Dynamic Reader Selector
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .horizontalScroll(rememberScrollState()),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            nodes.forEach { node ->
                FilterChip(
                    selected = did == node.didHex,
                    onClick = { onSelectReader(node.didHex) },
                    label = {
                        Text(if (node.online) "Reader ${node.didHex}" else "${node.didHex} (OFF)")
                    },
                )
            }
            OutlinedButton(
                onClick = { onSendCommand("$did:GET_CFG") },
                enabled = connected,
            ) {
                Text("GET_CFG")
            }
        }

        if (cfg.lastMessage.isNotEmpty()) {
            Card(
                modifier = Modifier.fillMaxWidth(),
                colors = CardDefaults.cardColors(
                    containerColor = if (cfg.lastIsError) Color(0xFFFEF2F2) else Color(0xFFF0FDF4)
                ),
                border = BorderStroke(1.dp, if (cfg.lastIsError) Color(0xFFFECACA) else Color(0xFFBBF7D0)),
            ) {
                Text(
                    text = cfg.lastMessage,
                    modifier = Modifier.padding(12.dp),
                    color = if (cfg.lastIsError) OfflineRed else Color(0xFF15803D),
                    fontFamily = FontFamily.Monospace,
                    style = MaterialTheme.typography.bodySmall,
                )
            }
        }

        // Configuration Card
        Card(
            modifier = Modifier.fillMaxWidth(),
            colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface),
            border = BorderStroke(1.dp, BorderGray),
        ) {
            Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("Cấu hình RC522 ($did)", style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold)
                Text(
                    "Chế độ đọc thẻ",
                    style = MaterialTheme.typography.labelMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    FilterChip(
                        selected = cfg.mode == "ANSWER" && !filterModeSelected,
                        onClick = {
                            filterModeSelected = false
                            onSendCommand("$did:INV STOP")
                            onSendCommand("$did:MODE ANSWER")
                            onSendCommand("$did:FILTER 0")
                        },
                        enabled = connected,
                        label = { Text("Answer") },
                    )
                    FilterChip(
                        selected = cfg.mode == "ACTIVE" && cfg.filterSec == 0 && !filterModeSelected,
                        onClick = {
                            filterModeSelected = false
                            onSendCommand("$did:FILTER 0")
                            onSendCommand("$did:MODE ACTIVE")
                            onSendCommand("$did:INV START")
                        },
                        enabled = connected,
                        label = { Text("Active") },
                    )
                    FilterChip(
                        selected = filterModeSelected || (cfg.mode == "ACTIVE" && cfg.filterSec > 0),
                        onClick = {
                            filterModeSelected = true
                            val sec = (filterSecText.toIntOrNull() ?: 5).coerceIn(1, 300)
                            filterSecText = sec.toString()
                            onSendCommand("$did:FILTER $sec")
                            onSendCommand("$did:MODE ACTIVE")
                            onSendCommand("$did:INV START")
                        },
                        enabled = connected,
                        label = { Text("Filter") },
                    )
                }
                if (filterModeSelected || (cfg.mode == "ACTIVE" && cfg.filterSec > 0)) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        OutlinedTextField(
                            value = filterSecText,
                            onValueChange = { s -> filterSecText = s.filter { it.isDigit() }.take(3) },
                            label = { Text("Khoảng lọc n (1..300 giây)") },
                            singleLine = true,
                            modifier = Modifier.weight(1f),
                        )
                        Button(
                            onClick = {
                                val sec = (filterSecText.toIntOrNull() ?: 5).coerceIn(1, 300)
                                filterSecText = sec.toString()
                                onSendCommand("$did:FILTER $sec")
                                onSendCommand("$did:MODE ACTIVE")
                                onSendCommand("$did:INV START")
                            },
                            enabled = connected,
                        ) { Text("Áp dụng") }
                    }
                    Text(
                        "Fixed Cooldown (Kiểu A) + Last-UID (Kiểu 1): cùng 1 thẻ chỉ báo 1 lần mỗi ${cfg.filterSec.coerceAtLeast(1)}s; đổi thẻ khác báo ngay.",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
                SwitchRow(
                    title = "Còi Buzzer",
                    subtitle = if (cfg.buzzerOn) "ON" else "OFF",
                    checked = cfg.buzzerOn,
                    enabled = connected,
                    onCheckedChange = { on ->
                        onSendCommand("$did:BUZZER ${if (on) "ON" else "OFF"}")
                    },
                )
                Column {
                    Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                        Text("RF Rx Gain", fontWeight = FontWeight.Medium)
                        Text(
                            "Level ${sliderGain.roundToInt()} (${ProtocolParser.gainToDb(sliderGain.roundToInt())} dB)",
                            style = MaterialTheme.typography.bodySmall,
                            fontFamily = FontFamily.Monospace,
                        )
                    }
                    Slider(
                        value = sliderGain,
                        onValueChange = { sliderGain = it },
                        onValueChangeFinished = {
                            onSendCommand("$did:GAIN ${sliderGain.roundToInt()}")
                        },
                        valueRange = 0f..7f,
                        steps = 6,
                        enabled = connected,
                    )
                }
            }
        }

        // MIFARE Classic 1K Card
        Card(
            modifier = Modifier.fillMaxWidth(),
            colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface),
            border = BorderStroke(1.dp, BorderGray),
        ) {
            Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text("Thao tác thẻ MIFARE Classic 1K", style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold)
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Button(
                        onClick = { onSendCommand("$did:READ_UID") },
                        enabled = connected,
                    ) { Text("READ_UID") }
                    Text(
                        text = if (cfg.lastUid.isNotEmpty()) "UID: ${cfg.lastUid}" else "Chưa đọc UID",
                        fontFamily = FontFamily.Monospace,
                        fontWeight = FontWeight.Medium,
                    )
                }
                OutlinedTextField(
                    value = blockText,
                    onValueChange = { input -> blockText = input.filter { it.isDigit() }.take(2) },
                    label = { Text("Block (0..63)") },
                    supportingText = {
                        if (isProtected) {
                            Text(
                                "Cảnh báo: Block $blockNum là Block hệ thống — Firmware sẽ chặn (ERR:PROTECTED_BLOCK).",
                                color = OfflineRed,
                            )
                        } else {
                            Text("Data Block hợp lệ (có thể Read/Write)")
                        }
                    },
                    singleLine = true,
                    modifier = Modifier.fillMaxWidth(),
                )
                OutlinedTextField(
                    value = writeText,
                    onValueChange = { if (it.length <= 16) writeText = it },
                    label = { Text("Dữ liệu ghi (${writeText.length}/16 ASCII)") },
                    singleLine = true,
                    modifier = Modifier.fillMaxWidth(),
                )
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedButton(
                        onClick = { onSendCommand("$did:READ $blockNum") },
                        enabled = connected,
                        modifier = Modifier.weight(1f),
                    ) { Text("READ Block $blockNum") }
                    Button(
                        onClick = { onSendCommand("$did:WRITE $blockNum $writeText") },
                        enabled = connected && writeText.isNotBlank(),
                        modifier = Modifier.weight(1f),
                    ) { Text("WRITE Block $blockNum") }
                }
                if (cfg.lastReadHex.isNotEmpty()) {
                    Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                        Text(
                            "Kết quả đọc Block ${cfg.lastReadBlock ?: "?"}:",
                            style = MaterialTheme.typography.labelSmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                        Text(
                            cfg.lastReadHex,
                            fontFamily = FontFamily.Monospace,
                            style = MaterialTheme.typography.bodySmall,
                        )
                        Text(
                            "ASCII: ${ProtocolParser.hexToAsciiPreview(cfg.lastReadHex)}",
                            fontFamily = FontFamily.Monospace,
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.primary,
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun SwitchRow(
    title: String,
    subtitle: String,
    checked: Boolean,
    enabled: Boolean,
    onCheckedChange: (Boolean) -> Unit,
) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(modifier = Modifier.weight(1f)) {
            Text(title, fontWeight = FontWeight.Medium)
            Text(subtitle, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        Switch(checked = checked, onCheckedChange = onCheckedChange, enabled = enabled)
    }
}
