// Dashboard lifecycle adapter for the unchanged GT40 GOLD CRT.
import { GT40Renderer } from './gt40_gold_core.js';
import { wsURL } from './util';
const crt = new GT40Renderer();
let socket: WebSocket | null = null;
let retry: ReturnType<typeof setTimeout> | null = null;
let watchdog: ReturnType<typeof setTimeout> | null = null;
let active = false;
function clearWatchdog() {
 if (watchdog !== null) clearTimeout(watchdog);
 watchdog = null;
}
function connect() {
 if (!active || socket) return;
 const canvas = document.getElementById('vt11-canvas') as HTMLCanvasElement | null;
 if (!canvas) return;
 crt.attach(canvas);
 crt.reset();
 const ws = new WebSocket(wsURL('/ws/vt11-events'));
 socket = ws;
 ws.binaryType = 'arraybuffer';
 const armWatchdog = () => {
  clearWatchdog();
  watchdog = setTimeout(() => { if (socket === ws) ws.close(); }, 5000);
 };
 armWatchdog();
 ws.onmessage = (event: MessageEvent) => {
  if (!(event.data instanceof ArrayBuffer)) return;
  try { crt.feed(new Uint8Array(event.data)); armWatchdog(); }
  catch (error) { console.error(error); ws.close(); }
 };
 ws.onclose = () => {
  clearWatchdog();
  if (socket !== ws) return;
  socket = null;
  crt.reset(); crt.stop();
  if (active) retry = setTimeout(connect, 1500);
 };
 ws.onerror = () => ws.close();
}
export function gt40Start() { active = true; connect(); }
export function gt40Stop() {
 active = false;
 if (retry !== null) clearTimeout(retry);
 retry = null;
 clearWatchdog();
 if (socket) {
  const old = socket;
  socket = null;
  old.onclose = null;
  old.close();
 }
 crt.reset(); crt.stop();
}
