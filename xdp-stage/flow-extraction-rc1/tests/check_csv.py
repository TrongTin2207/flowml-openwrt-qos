"""Contract CSV checks: one record per window, exactly 7+3*N columns."""
import csv
import sys
from pathlib import Path

path = Path(sys.argv[1])
with path.open(newline="") as f:
    records = list(csv.DictReader(f))
assert len(records) == 2, len(records)
n = 8
assert len(records[0]) == 7+3*n
assert list(records[0]) == (
    ["file", "category", "app", "platform", "flow_id", "subflow_idx", "num_packets"]
    + [f"len_{i}" for i in range(1,n+1)]
    + [f"iat_{i}" for i in range(1,n+1)]
    + [f"dir_{i}" for i in range(1,n+1)]
)
for window_idx,row in enumerate(records):
    assert row["file"] == "TEST"
    assert row["category"] == row["app"] == row["platform"] == ""
    assert row["num_packets"] == "", "online cannot know final flow packet count"
    assert row["subflow_idx"] == str(window_idx)
    assert row["flow_id"].isdigit()
    assert row["iat_1"] == "0.000000"
    assert [row[f"iat_{i}"] for i in range(2,n+1)] == ["0.000002"]*7
    assert [int(row[f"len_{i}"]) for i in range(1,n+1)] == [400+window_idx*8+i for i in range(n)]
    assert [int(row[f"dir_{i}"]) for i in range(1,n+1)] == [i%2 for i in range(n)]
print("PASS CSV order, row count, label blanks, total_packets unknown, IAT reset, direction")
