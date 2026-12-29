import QtQuick

// A damped spring solved exactly per frame, so a new target that arrives
// mid-flight keeps the current velocity. It only ticks while it is moving.
Item {
    id: spring
    visible: false

    property real target: 0
    property real value: 0
    property real velocity: 0
    property real response: 0.4   // seconds, one undamped period
    property real damping: 1      // 1 = critical, below 1 overshoots
    readonly property bool moving: value !== target || velocity !== 0

    function advance(dt) {
        const w = 2 * Math.PI / response
        const z = Math.min(damping, 1)
        const x = value - target
        let nx, nv
        if (z < 1) {
            const wd = w * Math.sqrt(1 - z * z)
            const b = (velocity + z * w * x) / wd
            const e = Math.exp(-z * w * dt)
            const c = Math.cos(wd * dt), s = Math.sin(wd * dt)
            nx = e * (x * c + b * s)
            nv = e * ((b * wd - z * w * x) * c - (x * wd + z * w * b) * s)
        } else {
            const b = velocity + w * x
            const e = Math.exp(-w * dt)
            nx = (x + b * dt) * e
            nv = (velocity - w * b * dt) * e
        }
        if (Math.abs(nx) < 0.25 && Math.abs(nv) < 6) {
            velocity = 0
            value = target
        } else {
            velocity = nv
            value = target + nx
        }
    }

    FrameAnimation {
        running: spring.moving
        // The first frame after a rest can report a stale, long frame time.
        onTriggered: spring.advance(currentFrame <= 1 ? 0.016
                                    : Math.min(Math.max(frameTime, 0.001), 0.05))
    }
}
