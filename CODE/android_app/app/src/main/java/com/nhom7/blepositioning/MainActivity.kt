package com.nhom7.blepositioning

import android.Manifest
import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothManager
import android.bluetooth.le.BluetoothLeScanner
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.content.pm.PackageManager
import android.graphics.Color
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.widget.LinearLayout
import android.widget.SeekBar
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.core.app.ActivityCompat
import androidx.core.content.ContextCompat
import kotlin.math.hypot
import kotlin.random.Random

class MainActivity : AppCompatActivity() {

    private val nodes = mapOf(
        1 to NodeState(1, 0.0, 8.0),
        2 to NodeState(2, 8.0, 8.0),
        3 to NodeState(3, 8.0, 0.0)
    )

    private lateinit var indoorMap: IndoorMapView
    private lateinit var tvSubtitle: TextView
    private lateinit var tvRoom: TextView
    private lateinit var tvCoord: TextView
    private lateinit var tvStatus: TextView
    private lateinit var btnMode: TextView
    private lateinit var btnScan: TextView
    private lateinit var btnCircles: TextView

    private data class NodeCardViews(
        val hdr: TextView,
        val temp: TextView,
        val hum: TextView,
        val rssi: TextView
    )
    private lateinit var cardViews: Map<Int, NodeCardViews>

    private var btAdapter: BluetoothAdapter? = null
    private var bleScanner: BluetoothLeScanner? = null
    private var isScanning = false
    private var isSimMode = false
    private var showCircles = true
    private var pathLossN = 2.2
    private var metersPerUnit = 0.5 // Default 4m x 4m room (8 * 0.5m)

    private var simTruePos = Pair(3.0, 6.0)
    private var simSeq = 0
    private var smoothedPos: Pair<Double, Double>? = null
    private val trail = ArrayDeque<Pair<Double, Double>>()
    private var currentRoom = "--"
    private var pendingRoom: String? = null
    private var pendingCount = 0

    private val handler = Handler(Looper.getMainLooper())
    private val tickRunnable = object : Runnable {
        override fun run() {
            onTick()
            handler.postDelayed(this, 200L)
        }
    }

    private val scanCallback = object : ScanCallback() {
        override fun onScanResult(callbackType: Int, result: ScanResult) {
            val record = result.scanRecord ?: return
            val mfg = record.getManufacturerSpecificData(NHOM7_COMPANY_ID) ?: return
            val pkt = decodeNhom7Payload(mfg) ?: return
            val node = nodes[pkt.nodeId] ?: return
            val nowMs = System.currentTimeMillis()
            synchronized(nodes) {
                node.pushSample(result.rssi.toDouble(), pkt, nowMs)
            }
        }

        override fun onScanFailed(errorCode: Int) {
            runOnUiThread {
                tvStatus.text = "BLE scan loi (code=$errorCode). Kiem tra Bluetooth & GPS."
            }
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_main)

        indoorMap = findViewById(R.id.indoorMap)
        tvSubtitle = findViewById(R.id.tvSubtitle)
        tvRoom = findViewById(R.id.tvRoom)
        tvCoord = findViewById(R.id.tvCoord)
        tvStatus = findViewById(R.id.tvStatus)
        btnMode = findViewById(R.id.btnMode)
        btnScan = findViewById(R.id.btnScan)
        btnCircles = findViewById(R.id.btnCircles)

        cardViews = mapOf(
            1 to NodeCardViews(
                findViewById(R.id.tvN1Hdr), findViewById(R.id.tvN1Temp),
                findViewById(R.id.tvN1Hum), findViewById(R.id.tvN1Rssi)
            ),
            2 to NodeCardViews(
                findViewById(R.id.tvN2Hdr), findViewById(R.id.tvN2Temp),
                findViewById(R.id.tvN2Hum), findViewById(R.id.tvN2Rssi)
            ),
            3 to NodeCardViews(
                findViewById(R.id.tvN3Hdr), findViewById(R.id.tvN3Temp),
                findViewById(R.id.tvN3Hum), findViewById(R.id.tvN3Rssi)
            )
        )

        indoorMap.nodes = nodes
        indoorMap.onSimTouch = { gx, gy ->
            simTruePos = Pair(gx, gy)
            indoorMap.simTruePos = simTruePos
            indoorMap.invalidate()
        }

        findViewById<LinearLayout>(R.id.cardNode1).setOnClickListener { calibrateNode1m(1) }
        findViewById<LinearLayout>(R.id.cardNode2).setOnClickListener { calibrateNode1m(2) }
        findViewById<LinearLayout>(R.id.cardNode3).setOnClickListener { calibrateNode1m(3) }

        btnMode.setOnClickListener { toggleMode() }
        btnScan.setOnClickListener {
            if (isScanning) stopBleScan() else ensurePermissionsAndScan()
        }
        btnCircles.setOnClickListener {
            showCircles = !showCircles
            btnCircles.text = if (showCircles) "VONG d: ON" else "VONG d: OFF"
            indoorMap.showCircles = showCircles
            indoorMap.invalidate()
        }
        findViewById<TextView>(R.id.btnSettings).setOnClickListener { showCalibrationDialog() }

        val bm = getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager
        btAdapter = bm.adapter

        ensurePermissionsAndScan()
    }

    override fun onResume() {
        super.onResume()
        handler.post(tickRunnable)
    }

    override fun onPause() {
        super.onPause()
        handler.removeCallbacks(tickRunnable)
    }

    override fun onDestroy() {
        stopBleScan()
        super.onDestroy()
    }

    private fun requiredPermissions(): Array<String> {
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            arrayOf(
                Manifest.permission.BLUETOOTH_SCAN,
                Manifest.permission.BLUETOOTH_CONNECT,
                Manifest.permission.ACCESS_FINE_LOCATION
            )
        } else {
            arrayOf(Manifest.permission.ACCESS_FINE_LOCATION)
        }
    }

    private fun hasAllPermissions(): Boolean {
        return requiredPermissions().all {
            ContextCompat.checkSelfPermission(this, it) == PackageManager.PERMISSION_GRANTED
        }
    }

    private fun ensurePermissionsAndScan() {
        if (isSimMode) return
        if (!hasAllPermissions()) {
            ActivityCompat.requestPermissions(this, requiredPermissions(), 1001)
            return
        }
        startBleScan()
    }

    override fun onRequestPermissionsResult(
        requestCode: Int,
        permissions: Array<out String>,
        grantResults: IntArray
    ) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == 1001 && hasAllPermissions()) {
            startBleScan()
        } else {
            tvStatus.text = "Can cap quyen Bluetooth & Vi tri de quet 3 board BLE."
        }
    }

    @SuppressLint("MissingPermission")
    private fun startBleScan() {
        val adapter = btAdapter
        if (adapter == null || !adapter.isEnabled) {
            tvStatus.text = "Bluetooth dang tat! Hay bat Bluetooth & GPS roi bam SCAN."
            btnScan.text = "SCAN"
            return
        }
        if (isScanning) return
        bleScanner = adapter.bluetoothLeScanner
        val settings = ScanSettings.Builder()
            .setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY)
            .build()
        try {
            bleScanner?.startScan(null, settings, scanCallback)
            isScanning = true
            btnScan.text = "STOP"
            tvStatus.text = "Dang quet BLE (Company ID 0x1221: NHOM7_1/2/3)..."
        } catch (e: Exception) {
            tvStatus.text = "Khong bat duoc BLE scan: ${e.message}"
        }
    }

    @SuppressLint("MissingPermission")
    private fun stopBleScan() {
        if (!isScanning) return
        try {
            bleScanner?.stopScan(scanCallback)
        } catch (_: Exception) {
        }
        isScanning = false
        btnScan.text = "SCAN"
        tvStatus.text = "Da dung quet BLE."
    }

    private fun toggleMode() {
        trail.clear()
        smoothedPos = null
        synchronized(nodes) {
            nodes.values.forEach { it.reset() }
        }
        isSimMode = !isSimMode
        if (isSimMode) {
            stopBleScan()
            btnMode.text = "SIM"
            btnMode.setBackgroundColor(Color.parseColor("#2563EB"))
            indoorMap.isSimMode = true
            indoorMap.simTruePos = simTruePos
            tvStatus.text = "Che do SIM: cham & keo ngon tay tren ban do 8x8 de test."
        } else {
            btnMode.text = "LIVE"
            btnMode.setBackgroundColor(Color.parseColor("#111111"))
            indoorMap.isSimMode = false
            indoorMap.simTruePos = null
            ensurePermissionsAndScan()
        }
        indoorMap.invalidate()
    }

    private fun calibrateNode1m(nid: Int) {
        val node = nodes[nid] ?: return
        val avg = synchronized(nodes) { node.avg20Rssi() }
        if (avg == null) {
            Toast.makeText(this, "Node $nid chua co du lieu RSSI", Toast.LENGTH_SHORT).show()
            return
        }
        node.txOverride = avg
        val msg = String.format("Da Cal 1m cho Node %d: Tx1m = %.1f dBm", nid, avg)
        tvStatus.text = msg
        Toast.makeText(this, msg, Toast.LENGTH_SHORT).show()
    }

    private fun showCalibrationDialog() {
        val container = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(48, 32, 48, 16)
        }

        val tvPreset = TextView(this).apply {
            text = "Kich thuoc phong demo (hien tai: ${String.format("%.1f", metersPerUnit * 8)}m x ${String.format("%.1f", metersPerUnit * 8)}m)"
            textSize = 13f
            setTextColor(Color.parseColor("#111111"))
        }
        container.addView(tvPreset)

        val presetRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            setPadding(0, 16, 0, 24)
        }
        val presets = listOf("2m x 2m" to 0.25, "4m x 4m" to 0.5, "8m x 8m" to 1.0)
        for ((label, sc) in presets) {
            val b = TextView(this).apply {
                text = label
                textSize = 12f
                setPadding(24, 16, 24, 16)
                setBackgroundResource(R.drawable.bg_btn_outline)
                setTextColor(Color.parseColor("#111111"))
                setOnClickListener {
                    metersPerUnit = sc
                    tvPreset.text = "Kich thuoc phong demo: $label (${sc}m/o)"
                    trail.clear()
                }
            }
            val lp = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { marginEnd = 16 }
            presetRow.addView(b, lp)
        }
        container.addView(presetRow)

        val tvN = TextView(this).apply {
            text = String.format("He so suy hao Path-loss n = %.1f", pathLossN)
            textSize = 13f
            setTextColor(Color.parseColor("#111111"))
        }
        container.addView(tvN)

        val seekN = SeekBar(this).apply {
            max = 25 // 1.5 .. 4.0 (step 0.1)
            progress = ((pathLossN - 1.5) * 10).toInt().coerceIn(0, 25)
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, p: Int, fromUser: Boolean) {
                    pathLossN = 1.5 + p * 0.1
                    tvN.text = String.format("He so suy hao Path-loss n = %.1f", pathLossN)
                }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }
        container.addView(seekN)

        val calInfo = TextView(this).apply {
            text = "\nMeo: Dat dien thoai cach tung board dung 1m roi cham truc tiep vao the NODE 1 / 2 / 3 o duoi man hinh de luu Tx1m."
            textSize = 11f
            setTextColor(Color.parseColor("#555555"))
        }
        container.addView(calInfo)

        AlertDialog.Builder(this)
            .setTitle("Hieu chuan & Cai dat")
            .setView(container)
            .setNeutralButton("Xoa vet di") { _, _ ->
                trail.clear()
                indoorMap.trail = emptyList()
                indoorMap.invalidate()
            }
            .setPositiveButton("Xong", null)
            .show()
    }

    private fun stepSimulation(nowMs: Long) {
        simSeq = (simSeq + 1) and 0xFF
        val baseEnv = mapOf(
            1 to Pair(27.5, 63.0),
            2 to Pair(28.2, 60.5),
            3 to Pair(29.0, 58.0)
        )
        synchronized(nodes) {
            for ((nid, node) in nodes) {
                val dM = hypot(simTruePos.first - node.x, simTruePos.second - node.y) * metersPerUnit
                val idealRssi = distanceToRssi(dM, -59.0, pathLossN)
                val noise = (Random.nextDouble() - 0.5) * 3.0
                val (bt, bh) = baseEnv[nid]!!
                val pkt = Nhom7Packet(
                    tempC = bt + (Random.nextDouble() - 0.5) * 0.15,
                    humPct = bh + (Random.nextDouble() - 0.5) * 0.4,
                    pressHpa = 0.0,
                    seq = simSeq,
                    filterMode = 2,
                    ahtReal = true,
                    bmpReal = false,
                    nodeId = nid,
                    txPower1m = -59
                )
                node.pushSample(idealRssi + noise, pkt, nowMs)
            }
        }
    }

    private fun onTick() {
        val nowMs = System.currentTimeMillis()
        if (isSimMode) {
            stepSimulation(nowMs)
        }

        val anchors = mutableListOf<AnchorReading>()
        var onlineCount = 0

        synchronized(nodes) {
            for (nid in 1..3) {
                val node = nodes[nid]!!
                val v = cardViews[nid]!!
                val online = node.isOnline(nowMs)
                val ema = node.emaRssi
                if (online && ema != null) {
                    onlineCount++
                    val dM = rssiToDistance(ema, node.effectiveTx1m(), pathLossN)
                    anchors.add(AnchorReading(node.x, node.y, dM / metersPerUnit.coerceAtLeast(0.05)))

                    val tag = if (isSimMode) "SIM" else if (node.isReal) "REAL" else "MOCK"
                    v.hdr.text = "N$nid [$tag]"
                    v.hdr.setTextColor(Color.parseColor("#16A34A"))
                    v.temp.text = String.format("%.2f °C", node.tempC ?: 0.0)
                    v.hum.text = String.format("%.1f %%", node.humPct ?: 0.0)
                    v.rssi.text = String.format("%.0fdBm · %.1fm", ema, dM)
                } else {
                    v.hdr.text = "N$nid [OFF]"
                    v.hdr.setTextColor(Color.parseColor("#9CA3AF"))
                    v.temp.text = "-- °C"
                    v.hum.text = "-- %"
                    v.rssi.text = "-- dBm | --m"
                }
            }
        }

        tvSubtitle.text = String.format(
            "%d/3 Nodes · %.2fm/o · n=%.1f",
            onlineCount, metersPerUnit, pathLossN
        )

        if (anchors.size >= 3) {
            val rawPos = trilaterateGridSearch(anchors, 0.2)
            if (rawPos != null) {
                val prev = smoothedPos
                val cur = if (prev == null) rawPos else Pair(
                    0.45 * rawPos.first + 0.55 * prev.first,
                    0.45 * rawPos.second + 0.55 * prev.second
                )
                smoothedPos = cur
                trail.addLast(cur)
                if (trail.size > 20) trail.removeFirst()

                val room = coordToRoom(cur.first, cur.second)
                if (room == currentRoom) {
                    pendingRoom = null
                    pendingCount = 0
                } else if (room == pendingRoom) {
                    pendingCount++
                    if (pendingCount >= 2) {
                        currentRoom = room
                        pendingRoom = null
                        pendingCount = 0
                    }
                } else {
                    pendingRoom = room
                    pendingCount = 1
                }
                if (currentRoom == "--") currentRoom = room

                tvRoom.text = currentRoom.uppercase()
                tvCoord.text = String.format("Toa do: (%.1f, %.1f)", cur.first, cur.second)
            }
        } else {
            tvRoom.text = "CAN DU 3 NODE ($onlineCount/3)"
            tvCoord.text = "Toa do: (-- , --)"
        }

        indoorMap.pathLossN = pathLossN
        indoorMap.metersPerUnit = metersPerUnit
        indoorMap.estimatedPos = smoothedPos
        indoorMap.trail = trail.toList()
        indoorMap.activeRoom = currentRoom
        indoorMap.invalidate()
    }
}
