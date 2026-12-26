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
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.rtos.rfidgw.ble.ConnectionState
import com.rtos.rfidgw.ble.GatewayUiState
import com.rtos.rfidgw.ui.theme.BorderGray
import com.rtos.rfidgw.ui.theme.OfflineRed
import com.rtos.rfidgw.ui.theme.OnlineGreen

@Composable
fun ConnectScreen(
    state: GatewayUiState,
    onRequestPermissions: () -> Unit,
    onStartScan: () -> Unit,
    onStopScan: () -> Unit,
    onConnect: (address: String, name: String) -> Unit,
    onDisconnect: () -> Unit,
    onRefreshStatus: () -> Unit,
) {
    val isConnected = state.connectionState == ConnectionState.CONNECTED
    val isScanning = state.connectionState == ConnectionState.SCANNING

    Column(
        modifier = Modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        if (!state.hasBlePermissions || !state.isBluetoothEnabled) {
            Card(
                modifier = Modifier.fillMaxWidth(),
                colors = CardDefaults.cardColors(containerColor = Color(0xFFFEF2F2)),
                border = BorderStroke(1.dp, Color(0xFFFECACA)),
            ) {
                Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text(
                        text = if (!state.hasBlePermissions) "Cần cấp quyền Bluetooth (BLE)" else "Bluetooth đang tắt",
                        fontWeight = FontWeight.SemiBold,
                        color = OfflineRed,
                    )
                    Text(
                        text = if (!state.hasBlePermissions)
                            "Ứng dụng cần quyền BLUETOOTH_SCAN và BLUETOOTH_CONNECT để kết nối ESP32_RFID_GW."
                        else
                            "Vui lòng bật Bluetooth trong cài đặt điện thoại rồi bấm Quét lại.",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                    if (!state.hasBlePermissions) {
                        Button(onClick = onRequestPermissions) {
                            Text("Cấp quyền BLE")
                        }
                    }
                }
            }
        }

        // Connection Status Card
        Card(
            modifier = Modifier.fillMaxWidth(),
            colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface),
            border = BorderStroke(1.dp, BorderGray),
        ) {
            Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text("Trạng thái BLE", style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold)
                    StatusPill(
                        label = state.connectionState.name,
                        color = when (state.connectionState) {
                            ConnectionState.CONNECTED -> OnlineGreen
                            ConnectionState.RECONNECTING -> Color(0xFFD97706)
                            ConnectionState.SCANNING, ConnectionState.CONNECTING -> MaterialTheme.colorScheme.primary
                            ConnectionState.DISCONNECTED -> MaterialTheme.colorScheme.onSurfaceVariant
                        }
                    )
                }
                Text(
                    text = state.statusMessage,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
                if (state.connectedAddress.isNotEmpty() && isConnected) {
                    Text(
                        text = "${state.connectedName}  •  ${state.connectedAddress}",
                        style = MaterialTheme.typography.bodySmall,
                        fontFamily = FontFamily.Monospace,
                    )
                }
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    if (isConnected || state.connectionState == ConnectionState.RECONNECTING) {
                        OutlinedButton(onClick = onDisconnect, modifier = Modifier.weight(1f)) {
                            Text("Ngắt kết nối")
                        }
                        Button(onClick = onRefreshStatus, modifier = Modifier.weight(1f)) {
                            Text("Làm mới STATUS")
                        }
                    } else {
                        Button(
                            onClick = { if (isScanning) onStopScan() else onStartScan() },
                            modifier = Modifier.weight(1f),
                        ) {
                            Text(if (isScanning) "Dừng quét" else "Quét ESP32_RFID_GW")
                        }
                    }
                }
            }
        }

        // Discovered Devices
        if (state.discoveredDevices.isNotEmpty()) {
            Card(
                modifier = Modifier.fillMaxWidth(),
                colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface),
                border = BorderStroke(1.dp, BorderGray),
            ) {
                Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text("Thiết bị tìm thấy", style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold)
                    state.discoveredDevices.forEachIndexed { idx, dev ->
                        if (idx > 0) HorizontalDivider(color = BorderGray)
                        Row(
                            modifier = Modifier.fillMaxWidth().padding(vertical = 4.dp),
                            horizontalArrangement = Arrangement.SpaceBetween,
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Column(modifier = Modifier.weight(1f)) {
                                Text(dev.name, fontWeight = FontWeight.Medium)
                                Text(
                                    "${dev.address}  •  ${dev.rssi} dBm",
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    fontFamily = FontFamily.Monospace,
                                )
                            }
                            Button(onClick = { onConnect(dev.address, dev.name) }) {
                                Text("Kết nối")
                            }
                        }
                    }
                }
            }
        }

        // Gateway STATUS Card
        val st = state.gatewayStatus
        Card(
            modifier = Modifier.fillMaxWidth(),
            colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface),
            border = BorderStroke(1.dp, BorderGray),
        ) {
            Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Text("Gateway Telemetry (STATUS)", style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold)
                if (st == null) {
                    Text(
                        "Chưa có dữ liệu. Kết nối Gateway để tự động đồng bộ.",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                } else {
                    InfoRow("Free Heap", "${st.heapBytes} B")
                    InfoRow("BLE State", st.bleState)
                    InfoRow("I2C Task HWM", "${st.i2cHwm} words")
                    InfoRow("IRQ Task HWM", "${st.irqHwm} words")
                    InfoRow("CLI Task HWM", "${st.cliHwm} words")
                    InfoRow("BLE Notify HWM", "${st.bleHwm} words")
                }
            }
        }
    }
}

@Composable
fun StatusPill(label: String, color: Color) {
    Surface(
        color = color.copy(alpha = 0.12f),
        shape = MaterialTheme.shapes.small,
    ) {
        Text(
            text = label,
            color = color,
            style = MaterialTheme.typography.labelSmall,
            fontWeight = FontWeight.SemiBold,
            modifier = Modifier.padding(horizontal = 8.dp, vertical = 4.dp),
        )
    }
}

@Composable
private fun InfoRow(label: String, value: String) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.SpaceBetween,
    ) {
        Text(label, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Text(value, style = MaterialTheme.typography.bodyMedium, fontFamily = FontFamily.Monospace, fontWeight = FontWeight.Medium)
    }
}
