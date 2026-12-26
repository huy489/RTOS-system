package com.rtos.rfidgw

import android.Manifest
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Bluetooth
import androidx.compose.material.icons.outlined.Dns
import androidx.compose.material.icons.outlined.Nfc
import androidx.compose.material.icons.outlined.Terminal
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.core.content.ContextCompat
import com.rtos.rfidgw.ble.BleGatewayManager
import com.rtos.rfidgw.ble.ConnectionState
import com.rtos.rfidgw.ui.screens.ConnectScreen
import com.rtos.rfidgw.ui.screens.MonitorScreen
import com.rtos.rfidgw.ui.screens.NodesScreen
import com.rtos.rfidgw.ui.screens.ReaderScreen
import com.rtos.rfidgw.ui.screens.StatusPill
import com.rtos.rfidgw.ui.theme.OnlineGreen
import com.rtos.rfidgw.ui.theme.RtosRfidTheme

private data class NavTab(val label: String, val icon: ImageVector)

class MainActivity : ComponentActivity() {
    private lateinit var bleManager: BleGatewayManager

    private val permissionLauncher = registerForActivityResult(
        ActivityResultContracts.RequestMultiplePermissions()
    ) {
        bleManager.updateEnvironment(hasBlePermissions())
    }

    private fun requiredBlePermissions(): Array<String> =
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            arrayOf(
                Manifest.permission.BLUETOOTH_SCAN,
                Manifest.permission.BLUETOOTH_CONNECT,
            )
        } else {
            arrayOf(Manifest.permission.ACCESS_FINE_LOCATION)
        }

    private fun hasBlePermissions(): Boolean =
        requiredBlePermissions().all {
            ContextCompat.checkSelfPermission(this, it) == PackageManager.PERMISSION_GRANTED
        }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        bleManager = BleGatewayManager(this)
        bleManager.updateEnvironment(hasBlePermissions())
        if (!hasBlePermissions()) {
            permissionLauncher.launch(requiredBlePermissions())
        }

        setContent {
            RtosRfidTheme {
                RtosRfidApp(
                    bleManager = bleManager,
                    onRequestPermissions = {
                        permissionLauncher.launch(requiredBlePermissions())
                    },
                )
            }
        }
    }

    override fun onResume() {
        super.onResume()
        bleManager.updateEnvironment(hasBlePermissions())
    }

    override fun onDestroy() {
        bleManager.release()
        super.onDestroy()
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun RtosRfidApp(
    bleManager: BleGatewayManager,
    onRequestPermissions: () -> Unit,
) {
    val state by bleManager.uiState.collectAsState()
    val tabs = remember {
        listOf(
            NavTab("Connect", Icons.Outlined.Bluetooth),
            NavTab("Nodes", Icons.Outlined.Dns),
            NavTab("Reader", Icons.Outlined.Nfc),
            NavTab("Monitor", Icons.Outlined.Terminal),
        )
    }
    var selectedTab by remember { mutableIntStateOf(0) }

    Scaffold(
        containerColor = MaterialTheme.colorScheme.background,
        topBar = {
            TopAppBar(
                title = { Text("RTOS RFID", fontWeight = FontWeight.SemiBold) },
                actions = {
                    if (state.connectionState == ConnectionState.CONNECTED) {
                        Box(modifier = Modifier.padding(end = 12.dp)) {
                            StatusPill("BLE ON", OnlineGreen)
                        }
                    }
                },
                colors = TopAppBarDefaults.topAppBarColors(
                    containerColor = MaterialTheme.colorScheme.surface,
                    titleContentColor = MaterialTheme.colorScheme.onSurface,
                ),
            )
        },
        bottomBar = {
            NavigationBar(
                containerColor = MaterialTheme.colorScheme.surface,
                tonalElevation = 0.dp,
            ) {
                tabs.forEachIndexed { idx, tab ->
                    NavigationBarItem(
                        selected = selectedTab == idx,
                        onClick = { selectedTab = idx },
                        icon = { Icon(tab.icon, contentDescription = tab.label) },
                        label = { Text(tab.label) },
                    )
                }
            }
        },
    ) { innerPadding ->
        Box(modifier = Modifier.padding(innerPadding)) {
            when (selectedTab) {
                0 -> ConnectScreen(
                    state = state,
                    onRequestPermissions = onRequestPermissions,
                    onStartScan = { bleManager.startScan() },
                    onStopScan = { bleManager.stopScan() },
                    onConnect = { addr, name -> bleManager.connect(addr, name) },
                    onDisconnect = { bleManager.disconnect() },
                    onRefreshStatus = { bleManager.sendCommand("STATUS") },
                )
                1 -> NodesScreen(
                    state = state,
                    onSendCommand = { bleManager.sendCommand(it) },
                )
                2 -> ReaderScreen(
                    state = state,
                    onSelectReader = { bleManager.selectReader(it) },
                    onSendCommand = { bleManager.sendCommand(it) },
                )
                3 -> MonitorScreen(
                    state = state,
                    onSendCommand = { bleManager.sendCommand(it) },
                    onClearTags = { bleManager.clearTags() },
                    onClearLogs = { bleManager.clearLogs() },
                )
            }
        }
    }
}
