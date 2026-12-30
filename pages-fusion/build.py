import json, operator, subprocess, shutil
from pathlib import Path
root=Path(__file__).resolve().parents[1]
out=root/"build-demo";out.mkdir(exist_ok=True)
raw=subprocess.check_output([str(root/"pages-fusion/capture")],text=True)
data=json.loads(raw)
assert len(data["rows"])==65 and len(data["cases"])==36
ops=[operator.eq,operator.ne,operator.lt,operator.le,operator.gt,operator.ge]
assert len({(c["op"],c["threshold"],c["product"]) for c in data["cases"]})==36
for c in data["cases"]:
    ids=[i for i,(k,a,b) in enumerate(data["rows"]) if ops[c["op"]](k,c["threshold"])]
    assert c["ids"]==ids and c["count"]==len(ids)
    assert c["sum"]==sum(data["rows"][i][1]*(data["rows"][i][2] if c["product"] else 1) for i in ids)
(out/"native.json").write_text(raw,encoding="utf-8")
for path in ["index.html","style.css","app.mjs"]:shutil.copy(root/"pages-fusion"/path,out/path)
print("36 actual native fused CPU dispatch cases; standalone exact scalar oracle matches all 65 rows.")
