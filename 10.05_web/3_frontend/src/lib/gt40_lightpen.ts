// GOLD lightpen protocol, scoped to the GT40 widget lifecycle.
export function attachGT40Lightpen(canvas: HTMLCanvasElement): () => void {
 let socket: WebSocket | null = null;
 let retry: ReturnType<typeof setTimeout> | null = null;
 let pressed=false, inside=false, last:{x:number;y:number}|null=null;
 let lastSend=0, active=true;
 const coordinates=(e:PointerEvent)=>{
  const screen=canvas.closest('.vt11-screen');if(!screen)return null;
  const r=screen.getBoundingClientRect();if(!r.width||!r.height)return null;
  const u=(e.clientX-r.left)/r.width,v=(e.clientY-r.top)/r.height;
  if(u<0||u>=1||v<0||v>=1)return null;
  const x=Math.min(1023,Math.floor(u*1024));
  const vr17=!!canvas.closest('.vt11-widget.vr17');
  const y=vr17?1023-Math.floor(v*1024):767-Math.floor(v*768);
  return {x,y};
 };
 const send=(force=false)=>{
  if(!socket||socket.readyState!==WebSocket.OPEN)return;
  const now=performance.now();if(!force&&now-lastSend<20)return;
  lastSend=now;const p=last||{x:0,y:0},enabled=inside&&!!last;
  socket.send(new Uint8Array([76,80,(enabled?1:0)|(enabled&&pressed?2:0),p.x>>8,p.x&255,p.y>>8,p.y&255]));
 };
 const release=()=>{pressed=false;inside=false;last=null;send(true)};
 const move=(e:PointerEvent)=>{last=coordinates(e);inside=!!last;send()};
 const down=(e:PointerEvent)=>{if(e.button!==0)return;last=coordinates(e);inside=!!last;pressed=true;send(true)};
 const up=(e:PointerEvent)=>{if(e.button===0){pressed=false;send(true)}};
 const globalUp=(e:PointerEvent)=>{if(e.button===0&&pressed){pressed=false;send(true)}};
 const visibility=()=>{if(document.hidden)release()};
 function connect(){
  if(!active||(socket&&socket.readyState<=WebSocket.OPEN))return;
  const protocol=location.protocol==='https:'?'wss:':'ws:';
  const ws=new WebSocket(protocol+'//'+location.host+'/ws/vt11-input');socket=ws;
  ws.onopen=()=>send(true);
  ws.onclose=()=>{if(socket!==ws)return;socket=null;pressed=false;if(active)retry=setTimeout(connect,1500)};
  ws.onerror=()=>ws.close();
 }
 canvas.addEventListener('pointermove',move);
 canvas.addEventListener('pointerdown',down);
 canvas.addEventListener('pointerup',up);
 canvas.addEventListener('pointerleave',release);
 canvas.addEventListener('pointercancel',release);
 window.addEventListener('pointerup',globalUp);
 window.addEventListener('blur',release);
 document.addEventListener('visibilitychange',visibility);
 connect();
 return ()=>{
  release();active=false;if(retry!==null)clearTimeout(retry);
  canvas.removeEventListener('pointermove',move);
  canvas.removeEventListener('pointerdown',down);
  canvas.removeEventListener('pointerup',up);
  canvas.removeEventListener('pointerleave',release);
  canvas.removeEventListener('pointercancel',release);
  window.removeEventListener('pointerup',globalUp);
  window.removeEventListener('blur',release);
  document.removeEventListener('visibilitychange',visibility);
  if(socket){const ws=socket;socket=null;ws.onclose=null;ws.close()}
 };
}
