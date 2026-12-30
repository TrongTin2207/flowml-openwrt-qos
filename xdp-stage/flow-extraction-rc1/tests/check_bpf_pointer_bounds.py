from pathlib import Path
s = Path('src/xdp_flow_window_kern.c').read_text()
assert '(void *)ip+ip_length' not in s
assert '(void *)tcp+hlen' not in s
assert 'captured_ipv4_len' in s
assert 'ip_length > captured_ipv4_len' in s
assert 'hlen > l4_len' in s
print('PASS BPF parser scalar length bounds (source regression checks)')
