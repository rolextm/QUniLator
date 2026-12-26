const DELTA_X = [-1, 0, 1, -1, 1, -1, 0, 1],
  DELTA_Y = [-1, -1, -1, 0, 0, 1, 1, 1];
// Decode VTE2 absolute points, unit deltas, and repeated-direction runs.
function decodePoints(payload) {
  const points = [];
  let offset = 0;
  let previous = null;
  while (offset < payload.length) {
    const opcode = payload[offset++];
    if (opcode === 0) {
      if (offset + 5 > payload.length) throw new Error("Truncated ABS_POINT");
      const x = (payload[offset] << 8) | payload[offset + 1];
      const y = (payload[offset + 2] << 8) | payload[offset + 3];
      const intensity = payload[offset + 4];
      offset += 5;
      if (x >= 1024 || y >= 1024 || intensity > 7) throw new Error("Invalid ABS_POINT");
      previous = { x, y, intensity };
      points.push(previous);
    } else if (opcode >= 1 && opcode <= 9) {
      if (previous === null) throw new Error("Delta without absolute point");
      let direction;
      let count = 1;
      if (opcode === 9) {
        if (offset + 2 > payload.length) throw new Error("Truncated RUN");
        direction = payload[offset++];
        count = payload[offset++];
        if (direction >= 8 || count < 3) throw new Error("Invalid RUN");
      } else {
        direction = opcode - 1;
      }
      for (let step = 0; step < count; step++) {
        const x = previous.x + DELTA_X[direction];
        const y = previous.y + DELTA_Y[direction];
        if (x < 0 || x >= 1024 || y < 0 || y >= 1024) throw new Error("Point outside display");
        previous = { x, y, intensity: previous.intensity };
        points.push(previous);
      }
    } else {
      throw new Error("Unknown opcode: " + opcode);
    }
  }
  return points;
}
const PIXEL_COUNT = 1024 * 1024,
  VTE2_MAGIC = [86, 84, 69, 50];
// Validates VTE2 packet ordering and retains maximum intensity per pixel.
class VTE2Receiver {
  constructor() {
    this.pixels = new Uint8Array(PIXEL_COUNT);
    this.pointPresent = new Uint8Array(PIXEL_COUNT);
    this.generation = 0;
    this.nextSequence = 0;
    this.valid = false;
  }
  reset() {
    this.valid = false;
    this.generation = 0;
    this.nextSequence = 0;
    this.pixels.fill(0);
    this.pointPresent.fill(0);
  }
  isValid() {
    return this.valid;
  }
  feed(packet) {
    const resync = (reason) => {
      this.valid = false;
      throw new Error("VTE2_RESYNC_REQUIRED: " + reason);
    };
    if (packet.length < 17 || VTE2_MAGIC.some((byte, index) => packet[index] !== byte))
      resync("header");
    const header = new DataView(packet.buffer, packet.byteOffset, packet.byteLength);
    const type = packet[4];
    const generation = header.getUint32(5, false);
    const sequence = header.getUint32(9, false);
    const payloadLength = header.getUint32(13, false);
    if (
      type < 1 ||
      type > 3 ||
      payloadLength !== packet.length - 17 ||
      (type !== 2 && payloadLength !== 0)
    )
      resync("packet format");
    if (type === 1) {
      if (sequence !== 0 || generation <= this.generation) resync("invalid FRAME_BEGIN");
      this.pixels.fill(0);
      this.pointPresent.fill(0);
      this.generation = generation;
      this.nextSequence = 1;
      this.valid = true;
      return;
    }
    if (!this.valid || generation !== this.generation || sequence !== this.nextSequence)
      resync("sequence");
    if (type === 2) {
      let points;
      try {
        points = decodePoints(packet.subarray(17));
      } catch {
        resync("point payload");
      }
      for (const { x, y, intensity } of points) {
        const index = (1023 - y) * 1024 + x;
        if (this.pointPresent[index] === 0 || this.pixels[index] < intensity)
          this.pixels[index] = intensity;
        this.pointPresent[index] = 1;
      }
    }
    this.nextSequence++;
  }
}

const VR14_GAMMA_TEST_1 = [0.1, 0.16, 0.25, 0.35, 0.47, 0.62, 0.8, 1];
const SCREEN_SIZE = 1024,
  PHOSPHOR_HALF_LIFE_MS = 150,
  HOLD_PHOSPHOR = new URLSearchParams(window.location.search).get("vt11Hold") === "1";
// Sparse phosphor renderer. VR14/VR17 cropping and zoom are handled by the widget.
class GT40Renderer {
  constructor() {
    this.receiver = new VTE2Receiver();
    this.phosphor = new Float32Array(SCREEN_SIZE * SCREEN_SIZE);
    this.activePixels = [];
    this.present = new Uint8Array(SCREEN_SIZE * SCREEN_SIZE);
    this.image = null;
    this.canvas = null;
    this.raf = 0;
    this.last = 0;
    this.dirty = false;
    this.active = false;
    this.profileStart = 0;
    this.profileFrames = 0;
    this.profileTotal = 0;
    this.profileMax = 0;
    this.paint = (timestamp) => {
      const started = performance.now();
      if (!this.active) return;
      const elapsed = this.last ? Math.min(1000, Math.max(0, timestamp - this.last)) : 0;
      this.last = timestamp;
      const decay = HOLD_PHOSPHOR ? 1 : Math.pow(0.5, elapsed / PHOSPHOR_HALF_LIFE_MS);
      const context = this.canvas?.getContext("2d");
      if (context && this.image) {
        const rgba = this.image.data;
        let retained = 0;
        const count = this.activePixels.length;
        for (let position = 0; position < count; position++) {
          const index = this.activePixels[position];
          let level = this.phosphor[index] * decay;
          if (level < 0.002) level = 0;
          this.phosphor[index] = level;
          const channel = index * 4;
          rgba[channel] = Math.round(190 * Math.pow(level, 1.55));
          rgba[channel + 1] = Math.round(255 * Math.pow(level, 0.82));
          rgba[channel + 2] = Math.round(215 * Math.pow(level, 1.35));
          rgba[channel + 3] = 255;
          if (level) this.activePixels[retained++] = index;
          else this.present[index] = 0;
        }
        this.activePixels.length = retained;
        if (count || this.dirty) context.putImageData(this.image, 0, 0);
        this.dirty = false;
      }
      const duration = performance.now() - started;
      if (!this.profileStart) this.profileStart = performance.now();
      this.profileFrames++;
      this.profileTotal += duration;
      this.profileMax = Math.max(this.profileMax, duration);
      const interval = performance.now() - this.profileStart;
      if (interval >= 5000) {
        console.info("VT11_RENDER_PROFILE", {
          fps: +((this.profileFrames * 1000) / interval).toFixed(1),
          avgMs: +(this.profileTotal / this.profileFrames).toFixed(2),
          maxMs: +this.profileMax.toFixed(2)
        });
        this.profileStart = performance.now();
        this.profileFrames = 0;
        this.profileTotal = 0;
        this.profileMax = 0;
      }
      this.raf = requestAnimationFrame(this.paint);
    };
  }
  attach(canvas) {
    this.stop();
    this.canvas = canvas;
    if (canvas.width !== SCREEN_SIZE || canvas.height !== SCREEN_SIZE) {
      canvas.width = SCREEN_SIZE;
      canvas.height = SCREEN_SIZE;
    }
    const context = canvas.getContext("2d");
    if (!context) throw new Error("VT11 canvas context unavailable");
    this.image = context.createImageData(SCREEN_SIZE, SCREEN_SIZE);
    this.clearImage();
    this.active = true;
    this.last = 0;
    this.dirty = true;
    this.raf = requestAnimationFrame(this.paint);
  }

  feed(packet) {
    this.receiver.feed(packet);
    if (packet[4] === 2) {
      for (const { x, y, intensity } of decodePoints(packet.subarray(17))) {
        const index = (SCREEN_SIZE - 1 - y) * SCREEN_SIZE + x;
        const level = VR14_GAMMA_TEST_1[intensity];
        if (level > this.phosphor[index]) this.phosphor[index] = level;
        if (level > 0 && !this.present[index]) {
          this.present[index] = 1;
          this.activePixels.push(index);
        }
      }
      this.dirty = true;
    }
  }

  reset() {
    this.receiver.reset();
    this.phosphor.fill(0);
    this.present.fill(0);
    this.activePixels.length = 0;
    this.clearImage();
    this.last = 0;
    this.dirty = true;
  }

  stop() {
    this.active = false;
    if (this.raf) cancelAnimationFrame(this.raf);
    this.raf = 0;
    this.last = 0;
  }

  clearImage() {
    if (!this.image) return;
    const rgba = this.image.data;
    for (let index = 0; index < rgba.length; index += 4) {
      rgba[index] = 0;
      rgba[index + 1] = 0;
      rgba[index + 2] = 0;
      rgba[index + 3] = 255;
    }
  }
}
export { GT40Renderer };
