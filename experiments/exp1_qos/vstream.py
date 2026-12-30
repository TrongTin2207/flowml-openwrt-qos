#!/usr/bin/env python3
"""vstream.py URL[,URL...] SECONDS OUT.csv -- runs ON pi42: plays video pages in Chromium and writes the state of the
player once a second. Every SEG seconds (env, default 40) it opens the next URL of the list: YouTube stops feeding a browser
that is not signed in after the first minute of a video, and every new page gives one more start-up time to measure.
A line "# navigate <epoch> <url>" marks each page load. Columns: t (epoch), ct (position in the video, s), buf (seconds buffered ahead), w, h (resolution being shown),
paused, ready (HTML readyState; < 3 = no data to show the next frame), frames, dropped (decoder), err,
ad (1 while YouTube shows an advert; the script presses "skip" as soon as the button is there).
What the analysis reads from it: time until the picture starts, seconds the picture stood still, resolution.
Needs: chromium, python3 websocket-client."""
import sys, os, json, time, subprocess, urllib.request, shutil, websocket
urls, secs, out = sys.argv[1].split(","), float(sys.argv[2]), sys.argv[3]; port = 9333; prof = "/dev/shm/hml/chrome"; seg = float(os.environ.get("SEG", 40))
shutil.rmtree(prof, ignore_errors=True)
# A headless Chromium gets only the first minute of a YouTube video, so the browser opens on the desktop of pi42 (the xrdp session, DISPLAY :10).
env = dict(os.environ, DISPLAY=os.environ.get("DISPLAY", ":10"))
ch = subprocess.Popen(["chromium"] + (["--headless=new"] if os.environ.get("HEADLESS") else ["--start-maximized"]) + [ f"--remote-debugging-port={port}", "--remote-allow-origins=*", f"--user-data-dir={prof}", "--no-first-run",
    "--user-agent=Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/142.0.0.0 Safari/537.36",      # the headless one gets only the first minute of a video
    "--autoplay-policy=no-user-gesture-required", "--mute-audio", "--window-size=1920,1080", "--disable-background-networking", "--disable-component-update", "about:blank"],
    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env)
try:
    for _ in range(60):
        try: tg = [x for x in json.load(urllib.request.urlopen(f"http://127.0.0.1:{port}/json", timeout=2)) if x["type"] == "page"]; break
        except Exception: time.sleep(.5)
    ws = websocket.create_connection(tg[0]["webSocketDebuggerUrl"], timeout=10); n = [0]
    def cdp(m, **p):
        n[0] += 1; ws.send(json.dumps(dict(id=n[0], method=m, params=p)))
        while True:
            r = json.loads(ws.recv())
            if r.get("id") == n[0]: return r.get("result", {})
    JS = """(()=>{const v=document.querySelector('video'); if(!v) return null;
      if(v.paused){v.muted=true; try{v.play()}catch(e){}; const p=document.getElementById('movie_player'); if(p&&p.playVideo) try{p.playVideo()}catch(e){}}
      const mp=document.getElementById('movie_player'); const ad=mp&&mp.classList.contains('ad-showing')?1:0;
      const sk=document.querySelector('.ytp-skip-ad-button,.ytp-ad-skip-button,.ytp-ad-skip-button-modern'); if(sk) try{sk.click()}catch(e){}
      const b=v.buffered; let e=0; for(let i=0;i<b.length;i++) if(b.start(i)<=v.currentTime+.5&&b.end(i)>e) e=b.end(i);
      const q=v.getVideoPlaybackQuality?v.getVideoPlaybackQuality():{};
      return {ct:v.currentTime,buf:Math.max(0,e-v.currentTime),w:v.videoWidth,h:v.videoHeight,paused:v.paused?1:0,ready:v.readyState,frames:q.totalVideoFrames||0,dropped:q.droppedVideoFrames||0,err:v.error?v.error.code:0,ad:ad}})()"""
    f = open(out, "w"); f.write("t,ct,buf,w,h,paused,ready,frames,dropped,err,ad\n"); t0 = time.time(); k = 0; nav = -1
    while time.time() - t0 < secs:
        if int((time.time() - t0) // seg) != nav and secs - (time.time() - t0) > 10:
            nav = int((time.time() - t0) // seg); u = urls[nav % len(urls)]; f.write(f"# navigate {time.time():.2f} {u}\n"); cdp("Page.navigate", url=u)
        k += 1; d = t0 + k - time.time()
        if d > 0: time.sleep(d)
        try: v = cdp("Runtime.evaluate", expression=JS, returnByValue=True).get("result", {}).get("value")
        except Exception as e: v = None
        t = time.time()
        f.write(f"{t:.2f},{v['ct']:.2f},{v['buf']:.2f},{v['w']},{v['h']},{v['paused']},{v['ready']},{v['frames']},{v['dropped']},{v['err']},{v['ad']}\n" if v else f"{t:.2f},,,,,,,,,,\n"); f.flush()
finally:
    ch.terminate()
    try: ch.wait(5)
    except Exception: ch.kill()
