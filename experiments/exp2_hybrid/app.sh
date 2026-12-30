#!/bin/bash
# app.sh KIND SECONDS [TAG] -- runs on pi42: one real application to the Internet, in headless Chromium.
#   vstream   plays a Vimeo video (10 minutes long, starts by itself). Truth VStream for the flows the video segments
#             came over. Not YouTube: YouTube stops the player of a headless browser after about 40 s ("Something went
#             wrong"), whatever the flags.
#   voice     joins a room of a public Jitsi server with the microphone only; the other participant is a browser on the
#             lab server (peer.sh, started by run_inet.sh), so the pi runs one browser. Media goes through the
#             server's bridge on the Internet, not peer to peer. Truth Voice for the pi's UDP flow to the bridge.
#   rtvideo   the same with the camera on (truth RTVideo)
#   game      plays slither.io: starts a game, and a new one each time the snake dies (nobody steers it, a game lasts
#             10-20 s). Truth Game for each WebSocket flow to the game server.
# Microphone and camera are files: speech.wav (recorded speech, Open Speech Repository) and cam.mjpeg (20 s of the film
# Tears of Steel, 640x360, 15 pictures/s); both repeat. ROOM (environment) = the Jitsi room.
# Prints a line of page state every 2 s at first, then every 10 s; run_inet.sh keeps it as app.log.
KIND=$1; SECS=$2; TAG=${3:-x}; D=$(cd "$(dirname "$0")" && pwd); PYV=${PYV:-$D/venv/bin/python}
[ -n "$SECS" ] || { sed -n 2,14p "$0"; exit 2; }
CR="${CHROME:-chromium --headless=new} --no-sandbox --disable-gpu --use-fake-ui-for-media-stream --use-fake-device-for-media-stream --use-file-for-fake-audio-capture=${MEDIA_DIR:-$D}/speech.wav --use-file-for-fake-video-capture=${MEDIA_DIR:-$D}/cam.mjpeg --autoplay-policy=no-user-gesture-required --disable-component-update --disable-background-networking --mute-audio"
UA="Mozilla/5.0 (X11; Linux aarch64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/142.0.0.0 Safari/537.36"
JITSI=${JITSI:-meet.ffmuc.net}; ROOM=${ROOM:-hml$TAG$RANDOM$RANDOM}; PORT=${PORT:-9231}; WHO=${WHO:-pi}
open(){ timeout $SECS $CR --user-agent="$UA" --remote-debugging-port=$1 --user-data-dir=$(mktemp -d /dev/shm/crXXXXXX) "$2" >/dev/null 2>&1 & }
js(){ $PYV $D/cdp.py $1 "$2" 2>&1 | tail -1 | cut -c1-600; }
case $KIND in
vstream)
  open $PORT "${VIDEO_URL:-https://player.vimeo.com/video/1084537?autoplay=1&muted=1}"
  STATE='(()=>{const v=document.querySelector("video"); return v ? "video t="+v.currentTime.toFixed(1)+" paused="+v.paused+" "+v.videoWidth+"x"+v.videoHeight+" buffered="+(v.buffered.length?v.buffered.end(v.buffered.length-1).toFixed(1):0)+" hosts="+[...new Set(performance.getEntriesByType("resource").filter(e=>/\.(mp4|m4s|m4v|webm)(\?|$)|\/(range|segment)\/|videoplayback/.test(e.name)).map(e=>new URL(e.name).hostname))].join(",") : (performance.setResourceTimingBufferSize(5000), "no video element")})()';;
voice|rtvideo)
  [ $KIND = voice ] && X="&config.startAudioOnly=true&config.startWithVideoMuted=true" || X="&config.startWithVideoMuted=false&config.resolution=360&config.constraints.video.height.ideal=360"
  open $PORT "https://$JITSI/$ROOM#config.p2p.enabled=false&config.prejoinConfig.enabled=false&config.prejoinPageEnabled=false&config.disableDeepLinking=true&config.startWithAudioMuted=false&userInfo.displayName=%22$WHO%22$X"
  V=$([ $KIND = rtvideo ] && echo 'if(c.isLocalVideoMuted()) await c.muteVideo(false);')
  STATE='(async()=>{try{const c=APP.conference; if(!c._room||!c._room.isJoined()) return "not joined"; if(c.isLocalAudioMuted()) await c.muteAudio(false); '$V' return "joined others="+c._room.getParticipants().length+" audio_muted="+c.isLocalAudioMuted()+" video_muted="+c.isLocalVideoMuted()}catch(e){return "page not ready: "+e}})()';;
game)
  open $PORT "http://slither.io/"
  STATE='(()=>{try{ if(!window.playing && !window.connecting){ document.getElementById("nick").value="pi"; if(window.play_btn&&play_btn.elem&&play_btn.elem.onclick) play_btn.elem.onclick(); else {want_play=true; connect();} } return "playing="+window.playing+" connected="+window.connected+" games="+window.play_count+(window.ws&&ws.url?" hosts="+new URL(ws.url).hostname:"") }catch(e){return "page not ready: "+e}})()';;
*) echo "unknown kind $KIND"; exit 2;;
esac
T0=$(date +%s); N=0
while [ $(( $(date +%s) - T0 )) -lt $((SECS - 3)) ]; do
  # (the poll is also what unmutes the microphone once the page has joined, and what starts the next game)
  L=$(js $PORT "$STATE"); echo "$(date +%s.%N | cut -c1-14) +$(( $(date +%s) - T0 ))s $KIND $WHO $L"; for h in $(echo "$L" | grep -o 'hosts=[^" ]*' | cut -d= -f2 | tr , ' '); do MEDIA="$MEDIA$h $(getent ahostsv4 $h | awk '{print $1}' | sort -u | tr '\n' ' ')
"; done
  N=$((N + 1)); { [ $N -le 40 ] || [ $KIND = game ]; } && sleep 1 || sleep 9
done
# the servers the video / the game came from, as the page itself named them, with their addresses, for analyze_app.py
# (looked up at every poll, not once at the end: the CDN's name gave other addresses 2 minutes later, and the run's video flow was then not found)
printf "$MEDIA" | awk 'NF{for(i=2;i<=NF;i++) a[$1]=a[$1]" "$i} END{for(h in a){n=split(a[h],x," "); s=""; delete u; for(i=1;i<=n;i++) if(!u[x[i]]++) s=s" "x[i]; print "MEDIA "h s}}'
wait
