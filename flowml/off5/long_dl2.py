import json, subprocess, time
for u, s, r in json.load(open("/dev/shm/fc/long_dl2.json")):
    t = time.time(); p = subprocess.run(["curl", "-4", "-sL", "-A", "Mozilla/5.0", "-o", "/dev/null", "-m", str(s)] + (["--limit-rate", r] if r else []) + ["-w", "%{local_port} %{remote_ip} %{remote_port} %{size_download} %{http_code}", u], capture_output=True, text=True); print(f"{t:.1f} {time.time():.1f} {p.stdout} {u}", flush=True)
