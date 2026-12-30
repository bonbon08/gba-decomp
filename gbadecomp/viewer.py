"""Eigenstaendige HTML-Seite, um ungepackte Kacheln und Bilder im Modul zu suchen."""
from __future__ import annotations

import base64
import html

PAGE = r"""<!DOCTYPE html>
<html lang="de"><head><meta charset="utf-8"><title>Grafik: __TITLE__</title>
<style>
body{font:14px system-ui,sans-serif;margin:0;display:flex;height:100vh;background:#1c1f24;color:#e4e6ea}
form{width:250px;padding:16px;box-sizing:border-box;overflow:auto;background:#262a31;flex:none}
label{display:block;margin:0 0 10px}input,select,button{width:100%;box-sizing:border-box;font:inherit;padding:4px;
background:#1c1f24;color:inherit;border:1px solid #59606c;border-radius:4px}input[type=range]{padding:0}
main{flex:1;overflow:auto;padding:16px}canvas{image-rendering:pixelated;background:#000}
h1{font-size:15px;margin:0 0 12px;overflow-wrap:anywhere}p{color:#aeb4bf;font-size:12px}
#pal{display:flex;flex-wrap:wrap;margin:0 0 10px}#pal i{width:13px;height:13px}
</style></head><body>
<form onsubmit="return false"><h1>__TITLE__</h1>
<label>Adresse (hex)<input id="off" value="0"></label>
<label>Position<input id="pos" type="range" min="0" step="4" value="0"></label>
<label>Art<select id="kind"><option value="4">Kacheln, 16 Farben</option><option value="8">Kacheln, 256 Farben</option><option value="f">Bild, 15 Bit je Punkt</option><option value="g">Bild, 256 Farben</option></select></label>
<label>Spalten<input id="w" type="number" min="1" max="64" value="32"></label>
<label>Reihen<input id="h" type="number" min="1" max="64" value="20"></label>
<label>Figurbreite in Kacheln (0 = Bogen)<input id="m" type="number" min="0" max="8" value="0"></label>
<label>Palette an Adresse (hex, leer = grau)<input id="pa" value=""></label><div id="pal"></div>
<label>Zoom<input id="z" type="number" min="1" max="8" value="2"></label>
<button id="save" type="button">PNG speichern</button>
<p>Tasten (außerhalb der Felder): Pfeil auf/ab = eine Reihe, Bild auf/ab = eine Seite, Pfeil links/rechts = 4 Bytes. Gepackte Grafik zeigt „gbadecomp gfx“.</p></form><main><canvas id="c"></canvas></main>
<script>
const D=Uint8Array.from(atob("__DATA__"),c=>c.charCodeAt(0));
const $=i=>document.getElementById(i),num=(i,a,b)=>Math.min(b,Math.max(a,parseInt($(i).value)||a));
$("pos").max=D.length-1;let off=__START__;
const kind=()=>$("kind").value,tile=()=>kind()=="4"?32:kind()=="8"?64:kind()=="f"?128:64;
function colors(){
 const a=parseInt($("pa").value,16),n=kind()=="4"?16:256,p=[];
 for(let i=0;i<n;i++){
  if(isNaN(a)){const v=n==16?i*17:i;p.push([v,v,v])}
  else{const b=(a&0x1ffffff)+i*2,v=(D[b]||0)|(D[b+1]||0)<<8;p.push([v&31,v>>5&31,v>>10&31].map(x=>x*255/31|0))}}
 return p}
function draw(){
 const cols=num("w",1,64),rows=num("h",1,64),c=$("c"),k=kind(),flat=k=="f"||k=="g",P=colors(),W=cols*8;
 const fig=flat?0:Math.min(8,parseInt($("m").value)||0);c.width=W;c.height=rows*8;c.style.width=W*num("z",1,8)+"px";
 const g=c.getContext("2d"),im=g.createImageData(W,rows*8);
 for(let y=0;y<rows*8;y++)for(let x=0;x<W;x++){
  let q;
  if(k=="f"){const b=off+(y*W+x)*2,v=(D[b]||0)|(D[b+1]||0)<<8;q=[v&31,v>>5&31,v>>10&31].map(x=>x*255/31|0)}
  else if(k=="g")q=P[D[off+y*W+x]||0];
  else{
   const tx=x>>3,ty=y>>3;let t=ty*cols+tx;
   if(fig){const f=tx/fig|0,per=cols/fig|0;t=f<per?((ty/fig|0)*per+f)*fig*fig+ty%fig*fig+tx%fig:-1}
   const i=(y&7)*8+(x&7),b=t<0?0:k=="4"?(D[off+t*32+(i>>1)]||0)>>(i&1)*4&15:D[off+t*64+i]||0;q=P[b]}
  const o=(y*W+x)*4;im.data[o]=q[0];im.data[o+1]=q[1];im.data[o+2]=q[2];im.data[o+3]=255}
 g.putImageData(im,0,0);
 $("pal").innerHTML=k=="f"?"":P.slice(0,256).map(q=>`<i style="background:rgb(${q})"></i>`).join("");
}
function go(n){off=Math.max(0,Math.min(D.length-1,n));$("off").value=off.toString(16);$("pos").value=off;draw()}
$("off").onchange=()=>go(parseInt($("off").value,16)||0);$("pos").oninput=()=>go(+$("pos").value);
["w","h","m","z","kind","pa"].forEach(i=>$(i).oninput=draw);
$("save").onclick=()=>{const a=document.createElement("a");a.href=$("c").toDataURL();a.download="grafik_"+off.toString(16)+".png";a.click()};
addEventListener("keydown",e=>{if(/INPUT|SELECT/.test(e.target.tagName))return;
 const row=num("w",1,64)*tile(),n={ArrowDown:row,ArrowUp:-row,PageDown:row*num("h",1,64),PageUp:-row*num("h",1,64),ArrowRight:4,ArrowLeft:-4}[e.key];
 if(n){go(off+n);e.preventDefault()}});
go(off);
</script></body></html>
"""


def build(data: bytes, title: str, start: int = 0) -> str:
    # DATA zuletzt ersetzen, damit nichts in den Nutzdaten ersetzt wird
    return PAGE.replace("__TITLE__", html.escape(title)).replace("__START__", str(start)).replace("__DATA__", base64.b64encode(data).decode())
