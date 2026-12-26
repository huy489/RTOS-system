package com.rtos.rfidgw.ui.screens

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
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
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.rtos.rfidgw.ble.ConnectionState
import com.rtos.rfidgw.ble.GatewayUiState
import com.rtos.rfidgw.ui.theme.BorderGray
import com.rtos.rfidgw.ui.theme.OfflineRed
import com.rtos.rfidgw.ui.theme.OnlineGreen

@Composable
fun NodesScreen(
    state: GatewayUiState,
    onSendCommand: (String) -> Unit,
) {
    val connected = state.connectionState == ConnectionState.CONNECTED
    var showInitDialog by remember { mutableStateOf(false) }
    var initAddr by remember { mutableStateOf("20") }
    var initVid by remember { mutableStateOf("1A86") }
    var initDid by remember { mutableStateOf("0001") }

    Column(
        modifier = Modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        // Bus Actions
        Card(
            modifier = Modifier.fillMaxWidth(),
            colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface),
            border = BorderStroke(1.dp, BorderGray),
        ) {
            Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("Điều khiển Bus I2C", style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold)
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Button(
                        onClick = { onSendCommand("SCAN_BUS") },
                        enabled = connected,
                        modifier = Modifier.weight(1f),
                    ) { Text("SCAN_BUS") }
                    OutlinedButton(
                        onClick = { onSendCommand("LIST_DEV") },
                        enabled = connected,
                        modifier = Modifier.weight(1f),
                    ) { Text("LIST_DEV") }
                }
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedButton(
                        onClick = { showInitDialog = true },
                        enabled = connected,
                        modifier = Modifier.weight(1f),
                    ) { Text("INIT_DEV") }
                    OutlinedButton(
                        onClick = { onSendCommand("BUS_RECOVERY") },
                        enabled = connected,
                        modifier = Modifier.weight(1f),
                    ) { Text("BUS_RECOVERY") }
                }
            }
        }

        // Registered Nodes
        Card(
            modifier = Modifier.fillMaxWidth(),
            colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface),
            border = BorderStroke(1.dp, BorderGray),
        ) {
            Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(
                    "Node đã đăng ký (NVS Registry)",
                    style = MaterialTheme.typography.titleMedium,
                    fontWeight = FontWeight.SemiBold,
                )
                if (state.registeredNodes.isEmpty()) {
                    Text(
                        "Chưa có node nào. Bấm LIST_DEV hoặc INIT_DEV.",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                } else {
                    state.registeredNodes.forEachIndexed { idx, node ->
                        if (idx > 0) HorizontalDivider(color = BorderGray)
                        Column(
                            modifier = Modifier.fillMaxWidth().padding(vertical = 4.dp),
                            verticalArrangement = Arrangement.spacedBy(6.dp),
                        ) {
                            Row(
                                modifier = Modifier.fillMaxWidth(),
                                horizontalArrangement = Arrangement.SpaceBetween,
                                verticalAlignment = Alignment.CenterVertically,
                            ) {
                                Text(
                                    "DID ${node.didHex}  •  0x${node.addrHex}",
                                    fontWeight = FontWeight.SemiBold,
                                    fontFamily = FontFamily.Monospace,
                                )
                                StatusPill(
                                    label = if (node.online) "ONLINE" else "OFFLINE",
                                    color = if (node.online) OnlineGreen else OfflineRed,
                                )
                            }
                            Text(
                                "VID: 0x${node.vidHex}",
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                                fontFamily = FontFamily.Monospace,
                            )
                            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                OutlinedButton(
                                    onClick = { onSendCommand("${node.didHex}:PING") },
                                    enabled = connected,
                                ) { Text("PING") }
                                OutlinedButton(
                                    onClick = { onSendCommand("REMOVE_DEV ${node.didHex}") },
                                    enabled = connected,
                                ) { Text("REMOVE", color = OfflineRed) }
                            }
                        }
                    }
                }
            }
        }

        // Scanned Bus Nodes
        if (state.scannedNodes.isNotEmpty()) {
            Card(
                modifier = Modifier.fillMaxWidth(),
                colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface),
                border = BorderStroke(1.dp, BorderGray),
            ) {
                Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text(
                        "Thiết bị quét được trên Bus (SCAN_BUS)",
                        style = MaterialTheme.typography.titleMedium,
                        fontWeight = FontWeight.SemiBold,
                    )
                    state.scannedNodes.forEachIndexed { idx, s ->
                        if (idx > 0) HorizontalDivider(color = BorderGray)
                        Row(
                            modifier = Modifier.fillMaxWidth().padding(vertical = 4.dp),
                            horizontalArrangement = Arrangement.SpaceBetween,
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Text(
                                "0x${s.addrHex}  •  VID=${s.vidHex}  •  DID=${s.didHex}",
                                fontFamily = FontFamily.Monospace,
                                style = MaterialTheme.typography.bodySmall,
                            )
                            TextButton(
                                onClick = {
                                    initAddr = s.addrHex
                                    initVid = s.vidHex
                                    initDid = s.didHex
                                    showInitDialog = true
                                },
                                enabled = connected,
                            ) {
                                Text("Init")
                            }
                        }
                    }
                }
            }
        }
    }

    if (showInitDialog) {
        AlertDialog(
            onDismissRequest = { showInitDialog = false },
            containerColor = MaterialTheme.colorScheme.surface,
            title = { Text("Khởi tạo Node (INIT_DEV)") },
            text = {
                Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedTextField(
                        value = initAddr,
                        onValueChange = { initAddr = it.uppercase().take(2) },
                        label = { Text("I2C Addr (hex, vd: 20)") },
                        singleLine = true,
                    )
                    OutlinedTextField(
                        value = initVid,
                        onValueChange = { initVid = it.uppercase().take(4) },
                        label = { Text("Vendor ID (hex, vd: 1A86)") },
                        singleLine = true,
                    )
                    OutlinedTextField(
                        value = initDid,
                        onValueChange = { initDid = it.uppercase().take(4) },
                        label = { Text("Device ID (hex, vd: 0001)") },
                        singleLine = true,
                    )
                }
            },
            confirmButton = {
                Button(onClick = {
                    onSendCommand("INIT_DEV $initAddr $initVid $initDid ANSWER 4 OFF")
                    showInitDialog = false
                }) { Text("Thêm") }
            },
            dismissButton = {
                TextButton(onClick = { showInitDialog = false }) { Text("Hủy") }
            },
        )
    }
}
