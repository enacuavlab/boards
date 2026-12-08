export class Chart {
  constructor(canvas, onSelect) {
    this.canvas = canvas;
    this.onSelect = onSelect;
    this.samples = [];
    this.fit = [];
    this.selection = null;
    this.dragSelection = null;
    this.hoverX = null;
    this.interactive = true;
    this.view = null;
    this.mode = "select";
    this.pending = false;
    this.pointers = new Map();
    new ResizeObserver(() => this.draw()).observe(canvas);
    canvas.addEventListener(
      "wheel",
      (e) => {
        e.preventDefault();
        this.zoom(e.offsetX, Math.exp(Math.sign(e.deltaY) * 0.18));
      },
      { passive: false },
    );
    canvas.addEventListener("pointerdown", (e) => {
      if (e.button !== 0) return;
      canvas.setPointerCapture(e.pointerId);
      this.pointers.set(e.pointerId, e.offsetX);
      this.drag = { x: e.offsetX, range: [...this.bounds()] };
      if (this.pointers.size === 2) {
        this.dragSelection = null;
        this.pinch = {
          distance: Math.abs(
            [...this.pointers.values()][0] - [...this.pointers.values()][1],
          ),
          range: [...this.bounds()],
        };
      }
    });
    canvas.addEventListener("pointermove", (e) => {
      this.hoverX =
        e.pointerType === "mouse" &&
        e.offsetX >= 55 &&
        e.offsetX <= canvas.clientWidth - 25 &&
        e.offsetY >= 25 &&
        e.offsetY <= canvas.clientHeight - 40
          ? e.offsetX
          : null;
      this.draw();
      if (!this.pointers.has(e.pointerId)) return;
      this.pointers.set(e.pointerId, e.offsetX);
      if (this.pointers.size === 2 && this.pinch) {
        const vals = [...this.pointers.values()],
          distance = Math.abs(vals[0] - vals[1]);
        if (distance > 10) {
          const [a, b] = this.pinch.range,
            center = (a + b) / 2,
            span = ((b - a) * this.pinch.distance) / distance;
          this.view = [center - span / 2, center + span / 2];
          this.draw();
        }
      } else if (this.drag && this.mode === "pan") {
        const [a, b] = this.drag.range,
          shift =
            ((this.drag.x - e.offsetX) / (canvas.clientWidth - 80)) * (b - a);
        this.view = [a + shift, b + shift];
        this.draw();
      } else if (this.drag && this.mode === "select" && this.interactive) {
        this.dragSelection = this.dragRange(e.offsetX);
        this.draw();
      }
    });
    const up = (e) => {
      const wasPinch = !!this.pinch;
      if (
        !wasPinch &&
        this.drag &&
        this.interactive &&
        this.mode === "select" &&
        Math.abs(e.offsetX - this.drag.x) > 5
      ) {
        this.onSelect(this.dragRange(e.offsetX));
      }
      this.pointers.delete(e.pointerId);
      this.drag = null;
      this.dragSelection = null;
      if (e.pointerType !== "mouse") this.hoverX = null;
      if (!this.pointers.size) this.pinch = null;
      this.draw();
    };
    canvas.addEventListener("pointerup", up);
    canvas.addEventListener("pointercancel", () => {
      this.pointers.clear();
      this.drag = this.pinch = null;
      this.dragSelection = this.hoverX = null;
      this.draw();
    });
    canvas.addEventListener("pointerleave", () => {
      this.hoverX = null;
      this.draw();
    });
  }
  dragRange(px) {
    const [a, b] = this.drag.range;
    const t = (x) =>
      a +
      Math.max(0, Math.min(1, (x - 55) / (this.canvas.clientWidth - 80))) *
        (b - a);
    return [Math.min(t(px), t(this.drag.x)), Math.max(t(px), t(this.drag.x))];
  }
  bounds() {
    return (
      this.view ?? [
        this.samples[0]?.t ?? 0,
        Math.max((this.samples[0]?.t ?? 0) + 1, this.samples.at(-1)?.t ?? 10),
      ]
    );
  }
  zoom(px, factor) {
    const [a, b] = this.bounds(),
      r = Math.max(0, Math.min(1, (px - 55) / (this.canvas.clientWidth - 80))),
      center = a + r * (b - a);
    this.view = [
      center - r * (b - a) * factor,
      center + (1 - r) * (b - a) * factor,
    ];
    this.draw();
  }
  draw() {
    if (this.pending) return;
    this.pending = true;
    requestAnimationFrame(() => {
      this.pending = false;
      this.render();
    });
  }
  render() {
    const c = this.canvas,
      w = c.clientWidth,
      h = c.clientHeight,
      dpr = devicePixelRatio || 1;
    c.width = w * dpr;
    c.height = h * dpr;
    const ctx = c.getContext("2d");
    ctx.scale(dpr, dpr);
    ctx.clearRect(0, 0, w, h);
    const [lo, hi] = this.bounds(),
      left = 55,
      right = w - 25,
      top = 25,
      bottom = h - 40;
    let min = -0.01,
      max = 0.01;
    for (const s of this.samples)
      if (s.t >= lo && s.t <= hi) {
        min = Math.min(min, s.omega);
        max = Math.max(max, s.omega);
      }
    const pad = (max - min) * 0.1;
    min -= pad;
    max += pad;
    const x = (t) => left + ((t - lo) / (hi - lo)) * (right - left),
      y = (v) => bottom - ((v - min) / (max - min)) * (bottom - top);
    ctx.font = "12px system-ui";
    ctx.strokeStyle = "#dce7e0";
    ctx.fillStyle = "#526b5f";
    for (let i = 0; i <= 5; i++) {
      const t = lo + ((hi - lo) * i) / 5,
        v = min + ((max - min) * i) / 5;
      ctx.beginPath();
      ctx.moveTo(left, y(v));
      ctx.lineTo(right, y(v));
      ctx.stroke();
      ctx.fillText(v.toFixed(3), 2, y(v) + 4);
      ctx.fillText(t.toFixed(2), x(t) - 10, h - 20);
    }
    ctx.fillText("rad/s", 4, 14);
    ctx.fillText("time (s)", w - 75, h - 3);
    ctx.save();
    ctx.beginPath();
    ctx.rect(left, top, right - left, bottom - top);
    ctx.clip();
    const selection = this.dragSelection ?? this.selection;
    if (selection) {
      ctx.fillStyle = "#d9a33e25";
      ctx.fillRect(
        x(selection[0]),
        top,
        x(selection[1]) - x(selection[0]),
        bottom - top,
      );
    }
    for (const [series, color] of [
      [this.samples, "#176b54"],
      [this.fit, "#d17926"],
    ]) {
      ctx.strokeStyle = color;
      ctx.lineWidth = 1.6;
      ctx.beginPath();
      let previous = null;
      const steps = series
        .slice(1, 129)
        .map((s, i) => s.t - series[i].t)
        .sort((a, b) => a - b);
      const dt = steps.length ? steps[Math.floor(steps.length / 2)] : Infinity;
      for (const s of series) {
        if (s.t < lo || s.t > hi) {
          previous = null;
          continue;
        }
        if (!previous || s.t - previous.t > 1.5 * dt)
          ctx.moveTo(x(s.t), y(s.omega));
        else ctx.lineTo(x(s.t), y(s.omega));
        previous = s;
      }
      ctx.stroke();
    }
    if (this.hoverX !== null) {
      ctx.strokeStyle = "#526b5f";
      ctx.lineWidth = 1;
      ctx.setLineDash([4, 4]);
      ctx.beginPath();
      ctx.moveTo(this.hoverX, top);
      ctx.lineTo(this.hoverX, bottom);
      ctx.stroke();
    }
    ctx.restore();
    ctx.fillStyle = "#176b54";
    ctx.fillText("Raw", w - 140, 16);
    ctx.fillStyle = "#d17926";
    ctx.fillText("Fit", w - 80, 16);
  }
}
