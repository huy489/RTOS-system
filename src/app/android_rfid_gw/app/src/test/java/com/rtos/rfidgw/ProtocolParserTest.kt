package com.rtos.rfidgw

import com.rtos.rfidgw.ble.ParsedMessage
import com.rtos.rfidgw.ble.ProtocolParser
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ProtocolParserTest {

    @Test
    fun parseTagEvent() {
        val res = ProtocolParser.parseLine("TAG:0001:UID=E7164E64", "13:55:00")
        assertTrue(res is ParsedMessage.Tag)
        val ev = (res as ParsedMessage.Tag).event
        assertEquals("0001", ev.didHex)
        assertEquals("E7164E64", ev.uidHex)
        assertEquals("13:55:00", ev.timestamp)
    }

    @Test
    fun parseStatus() {
        val res = ProtocolParser.parseLine(
            "OK:STATUS:HEAP=187536B:I2C_HWM=1104:IRQ_HWM=2216:CLI_HWM=2124:BLE_HWM=896:BLE=CONN"
        )
        assertTrue(res is ParsedMessage.Status)
        val st = (res as ParsedMessage.Status).status
        assertEquals(187536, st.heapBytes)
        assertEquals(2216, st.irqHwm)
        assertEquals("CONN", st.bleState)
    }

    @Test
    fun parseFullConfigAndReadBlock() {
        val cfg = ProtocolParser.parseLine("OK:0001:MODE=ACTIVE:GAIN=6:BUZZER=ON:FILTER=5") as ParsedMessage.FullCfg
        assertEquals("0001", cfg.didHex)
        assertEquals("ACTIVE", cfg.mode)
        assertEquals(6, cfg.gain)
        assertTrue(cfg.buzzerOn)
        assertEquals(5, cfg.filterSec)

        val flt = ProtocolParser.parseLine("OK:0001:FILTER=10") as ParsedMessage.FilterUpdated
        assertEquals("0001", flt.didHex)
        assertEquals(10, flt.filterSec)

        val blk = ProtocolParser.parseLine("OK:0001:READ_B4=503454335F51415F504153535F303100") as ParsedMessage.BlockRead
        assertEquals(4, blk.block)
        assertEquals("P4T3_QA_PASS_01.", ProtocolParser.hexToAsciiPreview(blk.hexData))
    }

    @Test
    fun parseScanNodeAndErrors() {
        val scan = ProtocolParser.parseLine("SCAN:ADDR=20:VID=1A86:DID=0001") as ParsedMessage.ScanEntry
        assertEquals("20", scan.node.addrHex)
        val node = ProtocolParser.parseLine("NODE:0002:VID=1A86:ADDR=21:OFFLINE") as ParsedMessage.NodeEntry
        assertFalse(node.node.online)
        val emptyList = ProtocolParser.parseLine("OK:LIST_DEV:COUNT=0")
        assertTrue(emptyList is ParsedMessage.ListDevEmpty)
        val err = ProtocolParser.parseLine("ERR:PROTECTED_BLOCK") as ParsedMessage.Error
        assertEquals("PROTECTED_BLOCK", err.code)
    }

    @Test
    fun protectedBlockGuard() {
        assertTrue(ProtocolParser.isProtectedBlock(0))
        assertTrue(ProtocolParser.isProtectedBlock(3))
        assertTrue(ProtocolParser.isProtectedBlock(7))
        assertFalse(ProtocolParser.isProtectedBlock(4))
        assertFalse(ProtocolParser.isProtectedBlock(5))
    }
}
