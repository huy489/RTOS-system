package com.rtos.rfidgw.ble

data class GatewayStatus(
    val heapBytes: Int = 0,
    val i2cHwm: Int = 0,
    val irqHwm: Int = 0,
    val cliHwm: Int = 0,
    val bleHwm: Int = 0,
    val bleState: String = "",
)

data class ScannedNode(
    val addrHex: String,
    val vidHex: String,
    val didHex: String,
)

data class RegisteredNode(
    val didHex: String,
    val vidHex: String,
    val addrHex: String,
    val online: Boolean,
)

data class ReaderConfig(
    val didHex: String,
    val mode: String = "ANSWER",
    val gain: Int = 4,
    val buzzerOn: Boolean = false,
    val invRunning: Boolean = false,
    val filterSec: Int = 0,
    val lastUid: String = "",
    val lastReadBlock: Int? = null,
    val lastReadHex: String = "",
    val lastMessage: String = "",
    val lastIsError: Boolean = false,
)

data class TagEvent(
    val didHex: String,
    val uidHex: String,
    val timestamp: String,
)

sealed class ParsedMessage {
    data class Tag(val event: TagEvent) : ParsedMessage()
    data class Status(val status: GatewayStatus) : ParsedMessage()
    data class ScanEntry(val node: ScannedNode) : ParsedMessage()
    data class ScanDone(val count: Int) : ParsedMessage()
    data class NodeEntry(val node: RegisteredNode) : ParsedMessage()
    data object ListDevEmpty : ParsedMessage()
    data class FullCfg(
        val didHex: String,
        val mode: String,
        val gain: Int,
        val buzzerOn: Boolean,
        val filterSec: Int = 0,
    ) : ParsedMessage()
    data class ModeUpdated(val didHex: String, val mode: String) : ParsedMessage()
    data class GainUpdated(val didHex: String, val gain: Int) : ParsedMessage()
    data class BuzzerUpdated(val didHex: String, val buzzerOn: Boolean) : ParsedMessage()
    data class InvUpdated(val didHex: String, val started: Boolean) : ParsedMessage()
    data class FilterUpdated(val didHex: String, val filterSec: Int) : ParsedMessage()
    data class UidRead(val didHex: String, val uidHex: String) : ParsedMessage()
    data class BlockRead(val didHex: String, val block: Int, val hexData: String) : ParsedMessage()
    data class WriteOk(val didHex: String) : ParsedMessage()
    data class Pong(val didHex: String, val retries: Int) : ParsedMessage()
    data class NodeRemoved(val didHex: String) : ParsedMessage()
    data class NodeInitialized(val didHex: String, val addrHex: String) : ParsedMessage()
    data class Error(val code: String, val raw: String) : ParsedMessage()
    data class Other(val raw: String) : ParsedMessage()
}

object ProtocolParser {
    private val statusRegex = Regex(
        """^OK:STATUS:HEAP=(\d+)B:I2C_HWM=(\d+):IRQ_HWM=(\d+):CLI_HWM=(\d+):BLE_HWM=(\d+):BLE=(\S+)$"""
    )
    private val scanRegex = Regex("""^SCAN:ADDR=([0-9A-Fa-f]+):VID=([0-9A-Fa-f]+):DID=([0-9A-Fa-f]+)$""")
    private val scanDoneRegex = Regex("""^OK:SCAN_BUS:COUNT=(\d+)$""")
    private val nodeRegex = Regex("""^NODE:([0-9A-Fa-f]+):VID=([0-9A-Fa-f]+):ADDR=([0-9A-Fa-f]+):(ONLINE|OFFLINE)$""")
    private val fullCfgRegex = Regex("""^OK:([0-9A-Fa-f]+):MODE=(ANSWER|ACTIVE):GAIN=(\d+):BUZZER=(ON|OFF)(?::FILTER=(\d+))?$""")
    private val modeRegex = Regex("""^OK:([0-9A-Fa-f]+):MODE=(ANSWER|ACTIVE)$""")
    private val gainRegex = Regex("""^OK:([0-9A-Fa-f]+):GAIN=(\d+)$""")
    private val buzzerRegex = Regex("""^OK:([0-9A-Fa-f]+):BUZZER=(ON|OFF)$""")
    private val invRegex = Regex("""^OK:([0-9A-Fa-f]+):INV=(STARTED|STOPPED)$""")
    private val filterRegex = Regex("""^OK:([0-9A-Fa-f]+):FILTER=(\d+)$""")
    private val uidRegex = Regex("""^OK:([0-9A-Fa-f]+):UID=([0-9A-Fa-f]+)$""")
    private val readBlkRegex = Regex("""^OK:([0-9A-Fa-f]+):READ_B(\d+)=([0-9A-Fa-f]+)$""")
    private val writeOkRegex = Regex("""^OK:([0-9A-Fa-f]+):WRITE_OK$""")
    private val pongRegex = Regex("""^OK:([0-9A-Fa-f]+):PONG:R=(\d+)$""")
    private val tagRegex = Regex("""^TAG:([0-9A-Fa-f]+):UID=([0-9A-Fa-f]+)$""")
    private val removeRegex = Regex("""^OK:REMOVE_DEV:([0-9A-Fa-f]+)$""")
    private val initRegex = Regex("""^OK:INIT_DEV:([0-9A-Fa-f]+):ADDR=([0-9A-Fa-f]+):READY$""")

    fun isProtectedBlock(block: Int): Boolean = block == 0 || (block % 4 == 3)

    fun gainToDb(gain: Int): Int = when (gain.coerceIn(0, 7)) {
        0 -> 18
        1 -> 23
        2 -> 18
        3 -> 23
        4 -> 33
        5 -> 38
        6 -> 43
        else -> 48
    }

    fun hexToAsciiPreview(hex: String): String {
        val clean = hex.trim()
        if (clean.length < 2) return ""
        val sb = StringBuilder()
        var i = 0
        while (i + 1 < clean.length) {
            val byteVal = clean.substring(i, i + 2).toIntOrNull(16) ?: break
            sb.append(if (byteVal in 32..126) byteVal.toChar() else '.')
            i += 2
        }
        return sb.toString()
    }

    fun parseLine(rawLine: String, timestamp: String = ""): ParsedMessage {
        val line = rawLine.trim()
        if (line.startsWith("ERR:")) {
            return ParsedMessage.Error(line.removePrefix("ERR:"), line)
        }
        tagRegex.matchEntire(line)?.let { m ->
            return ParsedMessage.Tag(
                TagEvent(m.groupValues[1].uppercase(), m.groupValues[2].uppercase(), timestamp)
            )
        }
        statusRegex.matchEntire(line)?.let { m ->
            return ParsedMessage.Status(
                GatewayStatus(
                    heapBytes = m.groupValues[1].toInt(),
                    i2cHwm = m.groupValues[2].toInt(),
                    irqHwm = m.groupValues[3].toInt(),
                    cliHwm = m.groupValues[4].toInt(),
                    bleHwm = m.groupValues[5].toInt(),
                    bleState = m.groupValues[6],
                )
            )
        }
        scanRegex.matchEntire(line)?.let { m ->
            return ParsedMessage.ScanEntry(
                ScannedNode(
                    addrHex = m.groupValues[1].uppercase(),
                    vidHex = m.groupValues[2].uppercase(),
                    didHex = m.groupValues[3].uppercase(),
                )
            )
        }
        scanDoneRegex.matchEntire(line)?.let { m ->
            return ParsedMessage.ScanDone(m.groupValues[1].toInt())
        }
        if (line == "OK:LIST_DEV:COUNT=0") {
            return ParsedMessage.ListDevEmpty
        }
        nodeRegex.matchEntire(line)?.let { m ->
            return ParsedMessage.NodeEntry(
                RegisteredNode(
                    didHex = m.groupValues[1].uppercase(),
                    vidHex = m.groupValues[2].uppercase(),
                    addrHex = m.groupValues[3].uppercase(),
                    online = m.groupValues[4] == "ONLINE",
                )
            )
        }
        fullCfgRegex.matchEntire(line)?.let { m ->
            return ParsedMessage.FullCfg(
                didHex = m.groupValues[1].uppercase(),
                mode = m.groupValues[2],
                gain = m.groupValues[3].toInt(),
                buzzerOn = m.groupValues[4] == "ON",
                filterSec = m.groupValues[5].toIntOrNull() ?: 0,
            )
        }
        modeRegex.matchEntire(line)?.let { m ->
            return ParsedMessage.ModeUpdated(m.groupValues[1].uppercase(), m.groupValues[2])
        }
        gainRegex.matchEntire(line)?.let { m ->
            return ParsedMessage.GainUpdated(m.groupValues[1].uppercase(), m.groupValues[2].toInt())
        }
        buzzerRegex.matchEntire(line)?.let { m ->
            return ParsedMessage.BuzzerUpdated(m.groupValues[1].uppercase(), m.groupValues[2] == "ON")
        }
        invRegex.matchEntire(line)?.let { m ->
            return ParsedMessage.InvUpdated(m.groupValues[1].uppercase(), m.groupValues[2] == "STARTED")
        }
        filterRegex.matchEntire(line)?.let { m ->
            return ParsedMessage.FilterUpdated(m.groupValues[1].uppercase(), m.groupValues[2].toInt())
        }
        uidRegex.matchEntire(line)?.let { m ->
            return ParsedMessage.UidRead(m.groupValues[1].uppercase(), m.groupValues[2].uppercase())
        }
        readBlkRegex.matchEntire(line)?.let { m ->
            return ParsedMessage.BlockRead(
                didHex = m.groupValues[1].uppercase(),
                block = m.groupValues[2].toInt(),
                hexData = m.groupValues[3].uppercase(),
            )
        }
        writeOkRegex.matchEntire(line)?.let { m ->
            return ParsedMessage.WriteOk(m.groupValues[1].uppercase())
        }
        pongRegex.matchEntire(line)?.let { m ->
            return ParsedMessage.Pong(m.groupValues[1].uppercase(), m.groupValues[2].toInt())
        }
        removeRegex.matchEntire(line)?.let { m ->
            return ParsedMessage.NodeRemoved(m.groupValues[1].uppercase())
        }
        initRegex.matchEntire(line)?.let { m ->
            return ParsedMessage.NodeInitialized(
                didHex = m.groupValues[1].uppercase(),
                addrHex = m.groupValues[2].uppercase(),
            )
        }
        return ParsedMessage.Other(line)
    }
}
