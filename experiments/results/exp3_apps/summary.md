| app (truth) | background flows/s | flow | sent / received kB | kernel alone | labels given: age -> label conf% (who) | first right after | last label |
|---|---|---|---|---|---|---|---|
| rtvideo (RTVideo) | 0 | udp 5.1.66.13:10000 | 3723 / 1900 | RTVideo 67% | 0.9 s -> RTVideo 85% (user) | 0.9 s | RTVideo |
| rtvideo (RTVideo) | 0 | udp 5.1.66.13:10000 | 3739 / 1893 | RTVideo 67% | 0.9 s -> RTVideo 67% (user) | 0.9 s | RTVideo |
| rtvideo (RTVideo) | 30 | udp 185.150.99.9:10000 | 2604 / 1464 | RTVideo 67% | 0.7 s -> Other 70% (user); 3.7 s -> RTVideo 72% (user) | 3.7 s | RTVideo |
| rtvideo (RTVideo) | 30 | udp 185.150.99.9:10000 | 2653 / 1492 | RTVideo 54% | 0.8 s -> Other 70% (user); 5.7 s -> RTVideo 61% (user) | 5.7 s | RTVideo |
| voice (Voice) | 0 | udp 185.150.99.7:10000 | 228 / 183 | RTVideo 67% | 0.7 s -> RTVideo 90% (user); 12.9 s -> Voice 50% (user) | 12.9 s | Voice |
| voice (Voice) | 0 | udp 185.150.99.7:10000 | 233 / 183 | RTVideo 67% | 0.8 s -> RTVideo 89% (user); 12.3 s -> Voice 68% (user) | 12.3 s | Voice |
| voice (Voice) | 30 | udp 185.150.99.7:10000 | 247 / 193 | RTVideo 67% | 0.8 s -> Other 70% (user); 12.4 s -> Voice 37% (user); 21.2 s -> Other 38% (user); 31.2 s -> Voice 44% (user); 45.0 s -> Other 41% (user); 60.1 s -> Voice 40% (user) | 12.4 s | Voice |
| voice (Voice) | 30 | udp 185.150.99.7:10000 | 248 / 186 | RTVideo 67% | 0.7 s -> Other 53% (user); 12.8 s -> Voice 48% (user) | 12.8 s | Voice |
| voice (Voice) | 100 | udp 185.150.99.7:10000 | 180 / 46 | RTVideo 73% | 2.7 s -> RTVideo 73% (timeout); 2.8 s -> Other 48% (user); 6.5 s -> RTVideo 47% (user); 16.7 s -> Voice 45% (user); 20.4 s -> RTVideo 67% (user); 60.4 s -> Voice 62% (user) | 16.7 s | Voice |
| voice (Voice) | 100 | udp 185.150.99.7:10000 | 193 / 42 | RTVideo 80% | 1.4 s -> Other 51% (user); 8.6 s -> RTVideo 54% (user); 60.1 s -> Voice 55% (user) | 60.1 s | Voice |
| vstream (VStream) | 0 | udp 113.171.240.211:443 | 94 / 4069 | VStream 64% | 0.0 s -> VStream 86% (user) | 0.0 s | VStream |
| vstream (VStream) | 30 | udp 113.171.240.211:443 | 25 / 1305 | Other 54% | 0.0 s -> Other 73% (user); 1.0 s -> VStream 76% (user) | 1.0 s | VStream |
| vstream (VStream) | 30 | udp 113.171.240.211:443 | 98 / 4121 | VStream 58% | 0.0 s -> Other 62% (user); 1.1 s -> VStream 80% (user) | 1.1 s | VStream |

13 application flows; first label right 3, right at some time 13, last label right 13

Traceback (most recent call last):
  File "/home/user/vnpt/experiments/hybrid_ml/exp2_hybrid/analyze.py", line 62, in <module>
    RS = sorted((run(d) for d in sys.argv[1:]), key=lambda r: (r["fps"], r["conf"])); f = lambda x, n=0: "-" if x is None else f"{x:.{n}f}"
         ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
  File "/home/user/vnpt/experiments/hybrid_ml/exp2_hybrid/analyze.py", line 62, in <genexpr>
    RS = sorted((run(d) for d in sys.argv[1:]), key=lambda r: (r["fps"], r["conf"])); f = lambda x, n=0: "-" if x is None else f"{x:.{n}f}"
                 ^^^^^^
  File "/home/user/vnpt/experiments/hybrid_ml/exp2_hybrid/analyze.py", line 40, in run
    n = len(T); first = [v[0] for v in E.values()]; R["flows"] = n; R["labelled_pct"] = 100 * len(first) / n
                                                                                        ~~~~~~~~~~~~~~~~~^~~
ZeroDivisionError: division by zero
