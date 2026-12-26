package com.rtos.rfidgw.ble

import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.os.Build
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import java.nio.charset.StandardCharsets
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.UUID

enum class ConnectionState {
    DISCONNECTED,
    SCANNING,
    CONNECTING,
    CONNECTED,
    RECONNECTING,
}

data class DiscoveredDevice(
    val name: String,
    val address: String,
    val rssi: Int,
)

data class ConsoleEntry(
    val timestamp: String,
    val direction: String, // "TX" or "RX" or "SYS"
    val text: String,
)

data class GatewayUiState(
    val connectionState: ConnectionState = ConnectionState.DISCONNECTED,
    val isBluetoothEnabled: Boolean = true,
    val hasBlePermissions: Boolean = false,
    val connectedName: String = "",
    val connectedAddress: String = "",
    val statusMessage: String = "Sẵn sàng quét ESP32_RFID_GW",
    val discoveredDevices: List<DiscoveredDevice> = emptyList(),
    val gatewayStatus: GatewayStatus? = null,
    val scannedNodes: List<ScannedNode> = emptyList(),
    val registeredNodes: List<RegisteredNode> = emptyList(),
    val selectedReaderDid: String = "",
    val readers: Map<String, ReaderConfig> = emptyMap(),
    val tagEvents: List<TagEvent> = emptyList(),
    val consoleLogs: List<ConsoleEntry> = emptyList(),
)

@SuppressLint("MissingPermission")
class BleGatewayManager(context: Context) {
    companion object {
        const val TARGET_NAME = "ESP32_RFID_GW"
        val UUID_SERVICE: UUID = UUID.fromString("0000abf0-0000-1000-8000-00805f9b34fb")
        val UUID_CHAR_CMD: UUID = UUID.fromString("0000abf1-0000-1000-8000-00805f9b34fb")
        val UUID_CHAR_RSP: UUID = UUID.fromString("0000abf2-0000-1000-8000-00805f9b34fb")
        val UUID_CCCD: UUID = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")
    }

    private val appContext = context.applicationContext
    private val btManager = appContext.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager
    private val btAdapter: BluetoothAdapter? = btManager.adapter
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)

    private val _uiState = MutableStateFlow(
        GatewayUiState(isBluetoothEnabled = btAdapter?.isEnabled == true)
    )
    val uiState: StateFlow<GatewayUiState> = _uiState.asStateFlow()

    private var activeGatt: BluetoothGatt? = null
    private var cmdChar: BluetoothGattCharacteristic? = null
    private var rspChar: BluetoothGattCharacteristic? = null
    private var userRequestedDisconnect = false
    private var lastAddress: String = ""
    private var lastName: String = TARGET_NAME
    private var scanJob: Job? = null
    private var reconnectJob: Job? = null
    private val pendingScanNodes = mutableListOf<ScannedNode>()
    private val pendingNodes = mutableMapOf<String, RegisteredNode>()
    private val txChannel = Channel<String>(capacity = 32)
    private val timeFmt = SimpleDateFormat("HH:mm:ss", Locale.US)

    init {
        scope.launch {
            for (cmd in txChannel) {
                writeCommandInternal(cmd)
                delay(120L)
            }
        }
    }

    private fun nowStr(): String = timeFmt.format(Date())

    private fun appendLog(dir: String, text: String) {
        val entry = ConsoleEntry(nowStr(), dir, text)
        _uiState.update { st ->
            st.copy(consoleLogs = (st.consoleLogs + entry).takeLast(150))
        }
    }

    fun updateEnvironment(hasPermissions: Boolean) {
        _uiState.update {
            it.copy(
                hasBlePermissions = hasPermissions,
                isBluetoothEnabled = btAdapter?.isEnabled == true,
            )
        }
    }

    private val scanCallback = object : ScanCallback() {
        override fun onScanResult(callbackType: Int, result: ScanResult) {
            val device = result.device ?: return
            val name = result.scanRecord?.deviceName ?: device.name ?: return
            if (name != TARGET_NAME && !name.contains("RFID", ignoreCase = true)) return
            val entry = DiscoveredDevice(name, device.address, result.rssi)
            _uiState.update { st ->
                val others = st.discoveredDevices.filterNot { it.address == entry.address }
                st.copy(discoveredDevices = (others + entry).sortedByDescending { it.rssi })
            }
        }

        override fun onScanFailed(errorCode: Int) {
            appendLog("SYS", "BLE Scan thất bại (code=$errorCode)")
            _uiState.update {
                it.copy(
                    connectionState = ConnectionState.DISCONNECTED,
                    statusMessage = "Quét BLE lỗi (code=$errorCode)",
                )
            }
        }
    }

    fun startScan() {
        val adapter = btAdapter
        if (adapter == null || !adapter.isEnabled) {
            _uiState.update {
                it.copy(isBluetoothEnabled = false, statusMessage = "Bluetooth đang tắt — vui lòng bật Bluetooth")
            }
            return
        }
        if (!_uiState.value.hasBlePermissions) {
            _uiState.update { it.copy(statusMessage = "Thiếu quyền BLE — vui lòng cấp quyền") }
            return
        }
        stopScan()
        _uiState.update {
            it.copy(
                isBluetoothEnabled = true,
                connectionState = ConnectionState.SCANNING,
                discoveredDevices = emptyList(),
                statusMessage = "Đang quét $TARGET_NAME...",
            )
        }
        val settings = ScanSettings.Builder()
            .setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY)
            .build()
        adapter.bluetoothLeScanner?.startScan(null, settings, scanCallback)
        scanJob = scope.launch {
            delay(8000L)
            stopScan()
        }
    }

    fun stopScan() {
        scanJob?.cancel()
        scanJob = null
        try {
            btAdapter?.bluetoothLeScanner?.stopScan(scanCallback)
        } catch (_: Exception) {
        }
        _uiState.update { st ->
            if (st.connectionState == ConnectionState.SCANNING) {
                val msg = if (st.discoveredDevices.isEmpty()) "Không tìm thấy $TARGET_NAME"
                else "Tìm thấy ${st.discoveredDevices.size} thiết bị"
                st.copy(connectionState = ConnectionState.DISCONNECTED, statusMessage = msg)
            } else st
        }
    }

    fun connect(address: String, name: String = TARGET_NAME) {
        val adapter = btAdapter ?: return
        if (!adapter.isEnabled) {
            _uiState.update { it.copy(isBluetoothEnabled = false, statusMessage = "Bluetooth đang tắt") }
            return
        }
        stopScan()
        reconnectJob?.cancel()
        userRequestedDisconnect = false
        lastAddress = address
        lastName = name
        closeGatt()

        _uiState.update {
            it.copy(
                connectionState = ConnectionState.CONNECTING,
                connectedAddress = address,
                connectedName = name,
                statusMessage = "Đang kết nối $name ($address)...",
            )
        }
        appendLog("SYS", "Connecting to $name ($address)")
        val device = adapter.getRemoteDevice(address)
        activeGatt = device.connectGatt(appContext, false, gattCallback, BluetoothDevice.TRANSPORT_LE)
    }

    fun disconnect() {
        userRequestedDisconnect = true
        reconnectJob?.cancel()
        closeGatt()
        _uiState.update {
            it.copy(
                connectionState = ConnectionState.DISCONNECTED,
                statusMessage = "Đã ngắt kết nối",
            )
        }
        appendLog("SYS", "Disconnected by user")
    }

    private fun closeGatt() {
        cmdChar = null
        rspChar = null
        try {
            activeGatt?.disconnect()
            activeGatt?.close()
        } catch (_: Exception) {
        }
        activeGatt = null
    }

    private val gattCallback = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(gatt: BluetoothGatt, status: Int, newState: Int) {
            if (newState == BluetoothProfile.STATE_CONNECTED) {
                appendLog("SYS", "GATT Connected -> Requesting MTU 256")
                if (!gatt.requestMtu(256)) {
                    gatt.discoverServices()
                }
            } else if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                cmdChar = null
                rspChar = null
                try {
                    gatt.close()
                } catch (_: Exception) {
                }
                if (activeGatt == gatt) activeGatt = null

                if (userRequestedDisconnect || lastAddress.isEmpty()) {
                    _uiState.update {
                        it.copy(connectionState = ConnectionState.DISCONNECTED, statusMessage = "Đã ngắt kết nối")
                    }
                } else {
                    _uiState.update {
                        it.copy(
                            connectionState = ConnectionState.RECONNECTING,
                            statusMessage = "Mất kết nối — Đang tự động kết nối lại...",
                        )
                    }
                    appendLog("SYS", "Link lost (status=$status) -> Auto-reconnect in 2s")
                    scheduleReconnect()
                }
            }
        }

        override fun onMtuChanged(gatt: BluetoothGatt, mtu: Int, status: Int) {
            appendLog("SYS", "MTU=$mtu (status=$status) -> Discovering services")
            gatt.discoverServices()
        }

        override fun onServicesDiscovered(gatt: BluetoothGatt, status: Int) {
            if (status != BluetoothGatt.GATT_SUCCESS) {
                appendLog("SYS", "discoverServices failed (status=$status)")
                return
            }
            val svc = gatt.getService(UUID_SERVICE)
            cmdChar = svc?.getCharacteristic(UUID_CHAR_CMD)
            rspChar = svc?.getCharacteristic(UUID_CHAR_RSP)
            val notifyChar = rspChar
            if (cmdChar == null || notifyChar == null) {
                appendLog("SYS", "Thiếu service 0xABF0 hoặc char 0xABF1/0xABF2")
                _uiState.update { it.copy(statusMessage = "Thiết bị không đúng Service 0xABF0") }
                return
            }
            gatt.setCharacteristicNotification(notifyChar, true)
            val cccd = notifyChar.getDescriptor(UUID_CCCD)
            if (cccd != null) {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                    gatt.writeDescriptor(cccd, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE)
                } else {
                    @Suppress("DEPRECATION")
                    cccd.value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
                    @Suppress("DEPRECATION")
                    gatt.writeDescriptor(cccd)
                }
            } else {
                onReadyForCommands()
            }
        }

        override fun onDescriptorWrite(
            gatt: BluetoothGatt,
            descriptor: BluetoothGattDescriptor,
            status: Int,
        ) {
            if (descriptor.uuid == UUID_CCCD && status == BluetoothGatt.GATT_SUCCESS) {
                onReadyForCommands()
            }
        }

        @Deprecated("Deprecated in Java")
        override fun onCharacteristicChanged(
            gatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
        ) {
            @Suppress("DEPRECATION")
            val raw = characteristic.value ?: return
            handleIncoming(characteristic.uuid, raw)
        }

        override fun onCharacteristicChanged(
            gatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            value: ByteArray,
        ) {
            handleIncoming(characteristic.uuid, value)
        }
    }

    private fun onReadyForCommands() {
        _uiState.update {
            it.copy(
                connectionState = ConnectionState.CONNECTED,
                statusMessage = "Đã kết nối $lastName (Notify 0xABF2 ON)",
            )
        }
        appendLog("SYS", "Notify 0xABF2 enabled -> Syncing Gateway")
        sendCommand("STATUS")
        refreshNodes()
    }

    private fun scheduleReconnect() {
        reconnectJob?.cancel()
        reconnectJob = scope.launch {
            delay(2000L)
            if (!userRequestedDisconnect && lastAddress.isNotEmpty()) {
                connect(lastAddress, lastName)
            }
        }
    }

    fun sendCommand(command: String) {
        val trimmed = command.trim()
        if (trimmed.isEmpty()) return
        if (trimmed.equals("SCAN_BUS", ignoreCase = true)) {
            pendingScanNodes.clear()
        } else if (trimmed.equals("LIST_DEV", ignoreCase = true)) {
            pendingNodes.clear()
        }
        txChannel.trySend(trimmed)
    }

    fun refreshNodes() {
        sendCommand("LIST_DEV")
    }

    fun selectReader(didHex: String) {
        _uiState.update { it.copy(selectedReaderDid = didHex) }
        if (_uiState.value.connectionState == ConnectionState.CONNECTED) {
            sendCommand("$didHex:GET_CFG")
        }
    }

    fun clearTags() {
        _uiState.update { it.copy(tagEvents = emptyList()) }
    }

    fun clearLogs() {
        _uiState.update { it.copy(consoleLogs = emptyList()) }
    }

    private fun writeCommandInternal(cmd: String) {
        val gatt = activeGatt
        val ch = cmdChar
        if (gatt == null || ch == null) {
            appendLog("SYS", "Chưa kết nối BLE — bỏ qua lệnh: $cmd")
            return
        }
        val bytes = cmd.toByteArray(StandardCharsets.UTF_8)
        val ok = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            gatt.writeCharacteristic(
                ch, bytes, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
            ) == android.bluetooth.BluetoothStatusCodes.SUCCESS
        } else {
            @Suppress("DEPRECATION")
            ch.value = bytes
            ch.writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
            @Suppress("DEPRECATION")
            gatt.writeCharacteristic(ch)
        }
        if (ok) {
            appendLog("TX", cmd)
        } else {
            appendLog("SYS", "Ghi BLE thất bại: $cmd")
        }
    }

    private fun handleIncoming(uuid: UUID, bytes: ByteArray) {
        if (uuid != UUID_CHAR_RSP) return
        val text = bytes.toString(StandardCharsets.UTF_8).trim()
        if (text.isEmpty()) return
        val ts = nowStr()
        appendLog("RX", text)
        val parsed = ProtocolParser.parseLine(text, ts)
        applyParsed(parsed)
    }

    private fun updateReader(did: String, transform: (ReaderConfig) -> ReaderConfig) {
        _uiState.update { st ->
            val current = st.readers[did] ?: ReaderConfig(did)
            st.copy(readers = st.readers + (did to transform(current)))
        }
    }

    private fun applyParsed(msg: ParsedMessage) {
        when (msg) {
            is ParsedMessage.Tag -> {
                _uiState.update { st ->
                    st.copy(tagEvents = (listOf(msg.event) + st.tagEvents).take(100))
                }
            }
            is ParsedMessage.Status -> {
                _uiState.update { it.copy(gatewayStatus = msg.status) }
            }
            is ParsedMessage.ScanEntry -> {
                pendingScanNodes.removeAll { it.addrHex == msg.node.addrHex }
                pendingScanNodes.add(msg.node)
                _uiState.update { it.copy(scannedNodes = pendingScanNodes.sortedBy { n -> n.addrHex }) }
            }
            is ParsedMessage.ScanDone -> {
                _uiState.update { it.copy(statusMessage = "SCAN_BUS: tìm thấy ${msg.count} node") }
            }
            is ParsedMessage.NodeEntry -> {
                pendingNodes[msg.node.didHex] = msg.node
                val sortedNodes = pendingNodes.values.sortedBy { n -> n.didHex }
                _uiState.update { st ->
                    val updatedReaders = if (st.readers.containsKey(msg.node.didHex)) {
                        st.readers
                    } else {
                        st.readers + (msg.node.didHex to ReaderConfig(msg.node.didHex))
                    }
                    val nextSelected = if (st.selectedReaderDid.isNotEmpty() && pendingNodes.containsKey(st.selectedReaderDid)) {
                        st.selectedReaderDid
                    } else {
                        sortedNodes.firstOrNull()?.didHex ?: ""
                    }
                    st.copy(
                        registeredNodes = sortedNodes,
                        readers = updatedReaders,
                        selectedReaderDid = nextSelected,
                    )
                }
                if (msg.node.online) {
                    sendCommand("${msg.node.didHex}:GET_CFG")
                }
            }
            is ParsedMessage.ListDevEmpty -> {
                pendingNodes.clear()
                _uiState.update {
                    it.copy(
                        registeredNodes = emptyList(),
                        readers = emptyMap(),
                        selectedReaderDid = "",
                    )
                }
            }
            is ParsedMessage.FullCfg -> updateReader(msg.didHex) {
                it.copy(
                    mode = msg.mode,
                    gain = msg.gain,
                    buzzerOn = msg.buzzerOn,
                    filterSec = msg.filterSec,
                    lastMessage = "Đã đồng bộ GET_CFG",
                    lastIsError = false,
                )
            }
            is ParsedMessage.ModeUpdated -> updateReader(msg.didHex) {
                it.copy(mode = msg.mode, lastMessage = "MODE=${msg.mode}", lastIsError = false)
            }
            is ParsedMessage.GainUpdated -> updateReader(msg.didHex) {
                it.copy(gain = msg.gain, lastMessage = "GAIN=${msg.gain}", lastIsError = false)
            }
            is ParsedMessage.BuzzerUpdated -> updateReader(msg.didHex) {
                it.copy(buzzerOn = msg.buzzerOn, lastMessage = "BUZZER=${if (msg.buzzerOn) "ON" else "OFF"}", lastIsError = false)
            }
            is ParsedMessage.InvUpdated -> updateReader(msg.didHex) {
                it.copy(invRunning = msg.started, lastMessage = "INV=${if (msg.started) "STARTED" else "STOPPED"}", lastIsError = false)
            }
            is ParsedMessage.FilterUpdated -> updateReader(msg.didHex) {
                it.copy(
                    filterSec = msg.filterSec,
                    lastMessage = if (msg.filterSec == 0) "FILTER=0 (Stream liên tục)" else "FILTER=${msg.filterSec}s",
                    lastIsError = false,
                )
            }
            is ParsedMessage.UidRead -> updateReader(msg.didHex) {
                it.copy(lastUid = msg.uidHex, lastMessage = "UID=${msg.uidHex}", lastIsError = false)
            }
            is ParsedMessage.BlockRead -> updateReader(msg.didHex) {
                it.copy(lastReadBlock = msg.block, lastReadHex = msg.hexData, lastMessage = "Đọc Block ${msg.block} OK", lastIsError = false)
            }
            is ParsedMessage.WriteOk -> updateReader(msg.didHex) {
                it.copy(lastMessage = "Ghi thẻ thành công (WRITE_OK)", lastIsError = false)
            }
            is ParsedMessage.Pong -> {
                _uiState.update {
                    it.copy(statusMessage = "PONG ${msg.didHex} (retries=${msg.retries})")
                }
            }
            is ParsedMessage.NodeRemoved -> {
                pendingNodes.remove(msg.didHex)
                val sortedNodes = pendingNodes.values.sortedBy { n -> n.didHex }
                _uiState.update { st ->
                    val updatedReaders = st.readers - msg.didHex
                    val nextSelected = if (st.selectedReaderDid == msg.didHex || !pendingNodes.containsKey(st.selectedReaderDid)) {
                        sortedNodes.firstOrNull()?.didHex ?: ""
                    } else {
                        st.selectedReaderDid
                    }
                    st.copy(
                        registeredNodes = sortedNodes,
                        readers = updatedReaders,
                        selectedReaderDid = nextSelected,
                        statusMessage = "Đã gỡ node ${msg.didHex}",
                    )
                }
            }
            is ParsedMessage.NodeInitialized -> {
                _uiState.update { it.copy(statusMessage = "Đã thêm node ${msg.didHex} @ 0x${msg.addrHex}") }
                refreshNodes()
            }
            is ParsedMessage.Error -> {
                val activeDid = _uiState.value.selectedReaderDid
                updateReader(activeDid) { it.copy(lastMessage = msg.raw, lastIsError = true) }
                _uiState.update { it.copy(statusMessage = msg.raw) }
            }
            is ParsedMessage.Other -> Unit
        }
    }

    fun release() {
        userRequestedDisconnect = true
        stopScan()
        reconnectJob?.cancel()
        closeGatt()
        txChannel.close()
        scope.cancel()
    }
}
