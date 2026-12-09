package com.nhom7.blepositioning

import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.hypot
import kotlin.math.log10
import kotlin.math.max
import kotlin.math.pow

const val NHOM7_COMPANY_ID = 0x1221
const val GRID_MAX = 8.0

data class Nhom7Packet(
    val tempC: Double,
    val humPct: Double,
    val pressHpa: Double,
    val seq: Int,
    val filterMode: Int,
    val ahtReal: Boolean,
    val bmpReal: Boolean,
    val nodeId: Int,
    val txPower1m: Int
)

fun decodeNhom7Payload(payload: ByteArray): Nhom7Packet? {
    if (payload.size < 10) return null
    val bb = ByteBuffer.wrap(payload).order(ByteOrder.LITTLE_ENDIAN)
    val tempCdeg = bb.short.toInt()
    val humCpct = bb.short.toInt() and 0xFFFF
    val pressPa = bb.int.toLong() and 0xFFFFFFFFL
    val seq = bb.get().toInt() and 0xFF
    val flags = bb.get().toInt() and 0xFF
    val nodeId: Int
    val txPower1m: Int
    if (payload.size >= 12) {
        nodeId = bb.get().toInt() and 0xFF
        txPower1m = bb.get().toInt() // signed int8
    } else {
        nodeId = 1
        txPower1m = -59
    }
    return Nhom7Packet(
        tempC = tempCdeg / 100.0,
        humPct = humCpct / 100.0,
        pressHpa = pressPa / 100.0,
        seq = seq,
        filterMode = flags and 0x03,
        ahtReal = (flags and 0x04) != 0,
        bmpReal = (flags and 0x08) != 0,
        nodeId = nodeId,
        txPower1m = txPower1m
    )
}

fun rssiToDistance(rssi: Double, txPower1m: Double, pathLossN: Double): Double {
    return 10.0.pow((txPower1m - rssi) / (10.0 * max(pathLossN, 0.5)))
}

fun distanceToRssi(distM: Double, txPower1m: Double, pathLossN: Double): Double {
    val d = max(distM, 0.15)
    return txPower1m - 10.0 * pathLossN * log10(d)
}

data class AnchorReading(val x: Double, val y: Double, val distGrid: Double)

fun trilaterateGridSearch(anchors: List<AnchorReading>, step: Double = 0.2): Pair<Double, Double>? {
    if (anchors.isEmpty()) return null
    var bestX = GRID_MAX / 2.0
    var bestY = GRID_MAX / 2.0
    var bestErr = Double.POSITIVE_INFINITY
    val steps = (GRID_MAX / step).toInt()
    for (ix in 0..steps) {
        val gx = ix * step
        for (iy in 0..steps) {
            val gy = iy * step
            var err = 0.0
            for (a in anchors) {
                val w = 1.0 / (max(a.distGrid, 0.4) * max(a.distGrid, 0.4))
                val diff = hypot(gx - a.x, gy - a.y) - a.distGrid
                err += w * diff * diff
            }
            if (err < bestErr) {
                bestErr = err
                bestX = gx
                bestY = gy
            }
        }
    }
    return Pair(bestX, bestY)
}

fun coordToRoom(x: Double, y: Double): String {
    return when {
        x < 4.0 && y < 4.0 -> "Phòng 1"
        x >= 4.0 && y < 4.0 -> "Phòng 2"
        x >= 4.0 && y >= 4.0 -> "Phòng 3"
        else -> "Phòng 4"
    }
}

class NodeState(
    val nodeId: Int,
    var x: Double,
    var y: Double
) {
    private val medianBuf = ArrayDeque<Double>()
    private val avgBuf = ArrayDeque<Double>()

    var emaRssi: Double? = null
        private set
    var lastRssi: Double? = null
        private set
    var txPower1m: Double = -59.0
        private set
    var txOverride: Double? = null
    var tempC: Double? = null
        private set
    var humPct: Double? = null
        private set
    var pressHpa: Double? = null
        private set
    var seq: Int = 0
        private set
    var isReal: Boolean = false
        private set
    var lastSeenMs: Long = 0L
        private set

    fun pushSample(rssi: Double, pkt: Nhom7Packet, nowMs: Long) {
        lastRssi = rssi
        medianBuf.addLast(rssi)
        if (medianBuf.size > 5) medianBuf.removeFirst()

        avgBuf.addLast(rssi)
        if (avgBuf.size > 20) avgBuf.removeFirst()

        val sorted = medianBuf.sorted()
        val med = sorted[sorted.size / 2]
        val prev = emaRssi
        emaRssi = if (prev == null) med else (0.25 * med + 0.75 * prev)

        txPower1m = pkt.txPower1m.toDouble()
        tempC = pkt.tempC
        humPct = pkt.humPct
        pressHpa = pkt.pressHpa
        seq = pkt.seq
        isReal = pkt.ahtReal || pkt.bmpReal
        lastSeenMs = nowMs
    }

    fun effectiveTx1m(): Double = txOverride ?: txPower1m

    fun avg20Rssi(): Double? = if (avgBuf.isEmpty()) null else avgBuf.average()

    fun isOnline(nowMs: Long): Boolean = lastSeenMs > 0L && (nowMs - lastSeenMs) <= 5000L

    fun reset() {
        medianBuf.clear()
        avgBuf.clear()
        emaRssi = null
        lastRssi = null
        lastSeenMs = 0L
    }
}
