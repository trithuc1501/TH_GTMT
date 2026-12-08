package com.nhom7.blepositioning

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.DashPathEffect
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Typeface
import android.util.AttributeSet
import android.view.MotionEvent
import android.view.View
import kotlin.math.min

class IndoorMapView @JvmOverloads constructor(
    context: Context,
    attrs: AttributeSet? = null
) : View(context, attrs) {

    var nodes: Map<Int, NodeState> = emptyMap()
    var estimatedPos: Pair<Double, Double>? = null
    var simTruePos: Pair<Double, Double>? = null
    var trail: List<Pair<Double, Double>> = emptyList()
    var activeRoom: String = "--"
    var showCircles: Boolean = true
    var showTrail: Boolean = true
    var isSimMode: Boolean = false
    var pathLossN: Double = 2.2
    var metersPerUnit: Double = 1.0
    var onSimTouch: ((Double, Double) -> Unit)? = null

    private val bgPaint = Paint().apply { color = Color.WHITE; style = Paint.Style.FILL }
    private val activeRoomPaint = Paint().apply { color = Color.parseColor("#EFF6FF"); style = Paint.Style.FILL }
    private val gridPaint = Paint().apply { color = Color.parseColor("#E5E7EB"); strokeWidth = 2f; style = Paint.Style.STROKE }
    private val borderPaint = Paint().apply { color = Color.parseColor("#111111"); strokeWidth = 4f; style = Paint.Style.STROKE }
    private val wallPaint = Paint().apply { color = Color.parseColor("#111111"); strokeWidth = 5f; style = Paint.Style.STROKE }
    private val circlePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#9CA3AF")
        strokeWidth = 2.5f
        style = Paint.Style.STROKE
        pathEffect = DashPathEffect(floatArrayOf(10f, 8f), 0f)
    }
    private val trailPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#FCA5A5")
        strokeWidth = 5f
        style = Paint.Style.STROKE
    }
    private val nodeOnlinePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.parseColor("#16A34A"); style = Paint.Style.FILL }
    private val nodeOfflinePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.parseColor("#9CA3AF"); style = Paint.Style.FILL }
    private val nodeStrokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.parseColor("#111111"); strokeWidth = 3f; style = Paint.Style.STROKE }
    private val userHaloPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.parseColor("#33DC2626"); style = Paint.Style.FILL }
    private val userDotPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.parseColor("#DC2626"); style = Paint.Style.FILL }
    private val simCrossPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.parseColor("#2563EB"); strokeWidth = 4f; style = Paint.Style.STROKE }

    private val tickTextPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#6B7280")
        textSize = 26f
        typeface = Typeface.MONOSPACE
        textAlign = Paint.Align.CENTER
    }
    private val roomTextPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#6B7280")
        textSize = 34f
        typeface = Typeface.create(Typeface.MONOSPACE, Typeface.BOLD)
        textAlign = Paint.Align.CENTER
    }
    private val nodeIdTextPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.WHITE
        textSize = 26f
        typeface = Typeface.create(Typeface.MONOSPACE, Typeface.BOLD)
        textAlign = Paint.Align.CENTER
    }
    private val tagTextPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#111111")
        textSize = 26f
        typeface = Typeface.create(Typeface.MONOSPACE, Typeface.BOLD)
    }
    private val userCoordPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.parseColor("#DC2626")
        textSize = 28f
        typeface = Typeface.create(Typeface.MONOSPACE, Typeface.BOLD)
        textAlign = Paint.Align.CENTER
    }

    private fun mapRect(): Triple<Float, Float, Float> {
        val pad = 54f
        val size = min(width.toFloat(), height.toFloat()) - 2f * pad
        val x0 = (width - size) / 2f
        val y0 = (height - size) / 2f
        return Triple(x0, y0, size)
    }

    private fun gridToPx(gx: Double, gy: Double): Pair<Float, Float> {
        val (x0, y0, size) = mapRect()
        val px = x0 + ((gx / GRID_MAX) * size).toFloat()
        val py = y0 + ((1.0 - gy / GRID_MAX) * size).toFloat()
        return Pair(px, py)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (!isSimMode) return super.onTouchEvent(event)
        if (event.action == MotionEvent.ACTION_DOWN || event.action == MotionEvent.ACTION_MOVE) {
            val (x0, y0, size) = mapRect()
            if (size > 10f) {
                val gx = (((event.x - x0) / size) * GRID_MAX).coerceIn(0.0, GRID_MAX)
                val gy = ((1.0 - (event.y - y0) / size) * GRID_MAX).coerceIn(0.0, GRID_MAX)
                onSimTouch?.invoke(gx, gy)
            }
            return true
        }
        return super.onTouchEvent(event)
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        canvas.drawRect(0f, 0f, width.toFloat(), height.toFloat(), bgPaint)

        val (x0, y0, size) = mapRect()
        if (size <= 40f) return

        // Highlight active room
        val box = when (activeRoom) {
            "Phòng 1" -> floatArrayOf(0f, 0f, 4f, 4f)
            "Phòng 2" -> floatArrayOf(4f, 0f, 8f, 4f)
            "Phòng 3" -> floatArrayOf(4f, 4f, 8f, 8f)
            "Phòng 4" -> floatArrayOf(0f, 4f, 4f, 8f)
            else -> null
        }
        if (box != null) {
            val (px1, py1) = gridToPx(box[0].toDouble(), box[3].toDouble())
            val (px2, py2) = gridToPx(box[2].toDouble(), box[1].toDouble())
            canvas.drawRect(px1, py1, px2, py2, activeRoomPaint)
        }

        // 8x8 grid lines and axis ticks
        for (i in 0..8) {
            val (px, _) = gridToPx(i.toDouble(), 0.0)
            val (_, py) = gridToPx(0.0, i.toDouble())
            canvas.drawLine(px, y0, px, y0 + size, gridPaint)
            canvas.drawLine(x0, py, x0 + size, py, gridPaint)
            canvas.drawText("$i", px, y0 + size + 34f, tickTextPaint)
            canvas.drawText("$i", x0 - 24f, py + 9f, tickTextPaint)
        }

        // Outer border and room dividers
        canvas.drawRect(x0, y0, x0 + size, y0 + size, borderPaint)
        val (mx, my) = gridToPx(4.0, 4.0)
        canvas.drawLine(mx, y0, mx, y0 + size, wallPaint)
        canvas.drawLine(x0, my, x0 + size, my, wallPaint)

        // Room labels
        val rooms = listOf(
            Triple("Phòng 1", 2.0, 2.0),
            Triple("Phòng 2", 6.0, 2.0),
            Triple("Phòng 3", 6.0, 6.0),
            Triple("Phòng 4", 2.0, 6.0)
        )
        for ((name, cx, cy) in rooms) {
            val (px, py) = gridToPx(cx, cy)
            canvas.drawText(name, px, py + 10f, roomTextPaint)
        }

        // Distance circles & Nodes
        val nowMs = System.currentTimeMillis()
        val scale = metersPerUnit.coerceAtLeast(0.05)
        for ((nid, node) in nodes) {
            val (nx, ny) = gridToPx(node.x, node.y)
            val online = node.isOnline(nowMs)
            val ema = node.emaRssi
            if (showCircles && online && ema != null) {
                val dGrid = rssiToDistance(ema, node.effectiveTx1m(), pathLossN) / scale
                val rPx = ((dGrid / GRID_MAX) * size).toFloat()
                canvas.save()
                canvas.clipRect(x0, y0, x0 + size, y0 + size)
                canvas.drawCircle(nx, ny, rPx, circlePaint)
                canvas.restore()
            }

            canvas.drawCircle(nx, ny, 20f, if (online) nodeOnlinePaint else nodeOfflinePaint)
            canvas.drawCircle(nx, ny, 20f, nodeStrokePaint)
            canvas.drawText("$nid", nx, ny + 9f, nodeIdTextPaint)

            val label = if (online && node.tempC != null && node.humPct != null) {
                String.format("N%d: %.1f°C %.0f%%", nid, node.tempC, node.humPct)
            } else {
                "N$nid: --"
            }
            tagTextPaint.textAlign = if (node.x < 4.0) Paint.Align.LEFT else Paint.Align.RIGHT
            val tx = if (node.x < 4.0) nx + 26f else nx - 26f
            val ty = if (node.y > 4.0) ny + 38f else ny - 26f
            canvas.drawText(label, tx, ty, tagTextPaint)
        }

        // Simulation true crosshair
        val st = simTruePos
        if (isSimMode && st != null) {
            val (tx, ty) = gridToPx(st.first, st.second)
            canvas.drawLine(tx - 16f, ty, tx + 16f, ty, simCrossPaint)
            canvas.drawLine(tx, ty - 16f, tx, ty + 16f, simCrossPaint)
        }

        // Trail
        if (showTrail && trail.size >= 2) {
            val path = Path()
            trail.forEachIndexed { idx, pt ->
                val (px, py) = gridToPx(pt.first, pt.second)
                if (idx == 0) path.moveTo(px, py) else path.lineTo(px, py)
            }
            canvas.drawPath(path, trailPaint)
        }

        // Estimated user position
        val ep = estimatedPos
        if (ep != null) {
            val (ux, uy) = gridToPx(ep.first, ep.second)
            canvas.drawCircle(ux, uy, 32f, userHaloPaint)
            canvas.drawCircle(ux, uy, 16f, userDotPaint)
            canvas.drawCircle(ux, uy, 16f, nodeStrokePaint)
            canvas.drawText(String.format("(%.1f, %.1f)", ep.first, ep.second), ux, uy + 44f, userCoordPaint)
        }
    }
}
