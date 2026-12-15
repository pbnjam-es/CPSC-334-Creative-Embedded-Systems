"""Build the Pi bundle: the sim page wired to the physical board.
Writes pi/board.html (sim + hardware hook) and pi/data.json (sim data + pixel tags + pad order).
Usage: python3 make_pi_bundle.py sim_dir board_pixels.csv out_dir
"""
import csv, json, math, os, sys

SIM, CSV, OUT = sys.argv[1:4]
os.makedirs(OUT, exist_ok=True)
D = json.load(open(os.path.join(SIM, "data.json")))
rows = list(csv.DictReader(open(CSV)))
pts = [(r["tag"], float(r["x_mm"]), float(r["y_mm"])) for r in rows]


def tag_at(x, y):
    t = min(pts, key=lambda p: math.dist((x, y), p[1:]))
    assert math.dist((x, y), t[1:]) < 0.5, (x, y, t)
    return t[0]


for l in D["leds"]:
    l["tag"] = tag_at(l["x"], l["y"])
for r in D["railLeds"]:
    r["tag"] = tag_at(r["x"], r["y"])
tags = [l["tag"] for l in D["leds"]] + [r["tag"] for r in D["railLeds"]]
assert len(set(tags)) == len(rows) == 95
# pad numbers as the ESP32 reports them: order of pads in pixel_map.h (HUB, W, G, E, S; by pixel number)
order = {"HUB": 0, "W": 1, "G": 2, "E": 3, "S": 4}
padrows = sorted([r for r in rows if r["touch_pad"] == "yes"], key=lambda r: (order[r["strip"]], int(r["pixel"])))
D["padTags"] = [r["tag"] for r in padrows]
json.dump(D, open(os.path.join(OUT, "data.json"), "w"), separators=(",", ":"))

html = open(os.path.join(SIM, "index.html")).read()

HW = r"""
/* ---------- physical board link (talks to bridge.py) ---------- */
const HW={on:location.protocol.startsWith('http'),last:{},busy:false,t:0,fails:0,
  IDLE_BUS:.05, IDLE_PAD:.10, IDLE_RAIL:.03};   // idle glow levels: raise if the board looks too dark
function hexRgb(h){h=h.replace('#','');return[0,2,4].map(i=>parseInt(h.substr(i,2),16));}
function hslRgb(h,s,l){s/=100;l/=100;const k=n=>(n+h/30)%12,a=s*Math.min(l,1-l),f=n=>l-a*Math.max(-1,Math.min(k(n)-3,9-k(n),1));return[f(0),f(8),f(4)].map(v=>v*255);}
const pRgb=i=>hslRgb(Math.round(i/MAXI*280),85,55);
const sc=(c,v)=>c.map(x=>Math.round(Math.max(0,Math.min(255,x*v))/6)*6);   // steps of 6 keep serial traffic low
const mix=(a,b,f)=>a.map((x,i)=>x+(b[i]-x)*f);
function hwFrame(now,uf,stS,kf){
  if(!HW.on||HW.busy||now-HW.t<40)return;HW.t=now;
  const out={},blink=(Math.sin(now/140)+1)/2,keyRgb=hslRgb(keyHue(),80,55);
  L.forEach((l,k)=>{
    const fl=flash[k]!=null&&now>=flash[k]?Math.max(0,1-(now-flash[k])/(l.pad?500:300)):0;
    const base=l.hub?[255,255,255]:hexRgb(D.routes[l.route].color);
    if(!l.pad){const v=Math.max(gl[k]*.8,fl);out[l.tag]=sc(base,HW.IDLE_BUS+(1-HW.IDLE_BUS)*v*v);return;}
    const idx=P[k];let c=idx==null?[255,255,255]:pRgb(idx),v=HW.IDLE_PAD+(1-HW.IDLE_PAD)*fl;
    if(idx==null)v*=.5;
    if(sel===k){c=mix(c,[255,255,255],blink*.6);v=Math.max(v,.35+.5*blink);}
    out[l.tag]=sc(c,v);
  });
  D.railLeds.forEach((r,i)=>{
    let v=r.station==='Union Station'?Math.max(.15,uf):r.station?Math.max(.12,stS):HW.IDLE_RAIL+(1-HW.IDLE_RAIL)*RAILG[i];
    let c=[255,240,220];if(kf>0)c=mix(c,keyRgb,Math.min(1,kf*1.5));
    out[r.tag]=sc(c,Math.max(v,kf*.8));
  });
  let body='';for(const t in out){const c=out[t].join(' ');if(HW.last[t]!==c){HW.last[t]=c;body+=t+' '+c+'\n';}}
  HW.busy=true;
  fetch('/frame',{method:'POST',body}).then(r=>r.text()).then(txt=>{HW.fails=0;
    for(const line of txt.split('\n')){const [c,a]=line.trim().split(/\s+/);
      if(c==='T'){const k=L.findIndex(l=>l.tag===D.padTags[+a]);if(k>=0)select(k);}
      else if(c==='E')nudge(+a>0?1:-1);
      else if(c==='K')togglePlay();}
  }).catch(()=>{if(++HW.fails>20)HW.on=false;}).finally(()=>{HW.busy=false;});
}
"""
anchor = "function nextTrain(t)"
assert anchor in html
html = html.replace(anchor, HW + anchor, 1)
hook_anchor = "  $('stat').textContent=`${active} buses on the board · next train ${nextTrain(t)}`;\n  requestAnimationFrame(frame);"
assert hook_anchor in html
html = html.replace(hook_anchor, "  $('stat').textContent=`${active} buses on the board · next train ${nextTrain(t)}`;\n  hwFrame(now,uf,stS,kf);\n  requestAnimationFrame(frame);", 1)
# start playing on load when the bridge asks for it (?autoplay=1), e.g. kiosk mode on the Pi
html = html.replace("build();seed();chordLabel();updDial();requestAnimationFrame(frame);",
                    "build();seed();chordLabel();updDial();requestAnimationFrame(frame);\n  if(new URLSearchParams(location.search).has('autoplay'))togglePlay();", 1)
open(os.path.join(OUT, "board.html"), "w").write(html)
print("pads:", D["padTags"])